#!/usr/bin/env python3
"""Automated FM4 Stage 5 Zero-Xenos Full-Lifecycle Certification Verifier (+ negative controls).

Evaluates any run-fm4-render-test.py output directory against strict Zero-Xenos
gates across 100% of frames:
  - result.json: result == "pass"
  - *.perf.csv:  draw_calls, vertices_processed, gpu_renderings,
                 gpu_memory_allocations, resolve_readback_requests,
                 fh1_surface_count, d3d_census_visible_draws,
                 d3d_census_fallback_draws == 0 on EVERY row
  - *.jsonl:     perf.hitch events have xenos_gpu_ms == 0.0
  - runtime.log: zero PM4_DRAW_INDX_2 hits, zero unhandled crash/fault lines,
                 every Ui4Elide line has submitted=0 (and >=1 elided>0 on UI runs)

Usage:
  python tools/verify-zero-xenos-lifecycle.py --self-test
  python tools/verify-zero-xenos-lifecycle.py --check-dir <run_output_dir>
  python tools/verify-zero-xenos-lifecycle.py --run-lifecycle ^
    --state-root .local/seeds/bernese-race ^
    --out-dir .local/parity-work/stage5_lifecycle_cert
"""

from __future__ import annotations

import argparse
import csv
import json
import re
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

ZERO_PERF_COLUMNS: tuple[str, ...] = (
    "draw_calls",
    "vertices_processed",
    "gpu_renderings",
    "gpu_memory_allocations",
    "resolve_readback_requests",
    "fh1_surface_count",
    "d3d_census_visible_draws",
    "d3d_census_fallback_draws",
)

UI4_ELIDE_RE = re.compile(r"Ui4Elide \(frame=(\d+)\): elided=(\d+) submitted=(\d+)")
CRASH_RE = re.compile(
    r"(Unhandled exception|ACCESS_VIOLATION|Segmentation fault|ASSERT FAILED|Guest access violation)",
    re.IGNORECASE,
)


@dataclass(frozen=True)
class LifecycleSuite:
    name: str
    scenario_rel: str
    expect_ui4_elide: bool = True
    expect_xenos_nonzero: bool = False
    extra_args: tuple[str, ...] = ()
    timeout_sec: int = 300


DEFAULT_NATIVE_ARGS: tuple[str, ...] = (
    "--crimson_native_renderer=native",
    "--crimson_native_renderer_quality=4",
    "--crimson_native_renderer_bypass_stage=5",
)

DEFAULT_XENOS_BISECT_ARGS: tuple[str, ...] = (
    "--crimson_native_renderer=xenos",
)


def build_lifecycle_suites() -> dict[str, LifecycleSuite]:
    suites = [
        LifecycleSuite("bernese_race", "config/render-tests/parity/suite_01_bernese_race.fm4test", timeout_sec=360),
        LifecycleSuite("topgear", "config/render-tests/parity/suite_02_topgear_test.fm4test", timeout_sec=360),
        LifecycleSuite("lemans", "config/render-tests/parity/suite_03_lemans_tu4.fm4test", timeout_sec=360),
        LifecycleSuite("homespace_autovista", "config/render-tests/parity/suite_04_homespace_autovista.fm4test", timeout_sec=360),
        LifecycleSuite("disc2_tracks", "config/render-tests/parity/suite_05_disc2_tracks.fm4test", timeout_sec=360),
        LifecycleSuite("dlc_porsche", "config/render-tests/parity/suite_06_dlc_porsche_launch.fm4test", timeout_sec=360),
        LifecycleSuite("cockpit_gauges", "config/render-tests/parity/suite_07_cockpit_gauges.fm4test", timeout_sec=360),
        LifecycleSuite("hud_rivals", "config/render-tests/parity/suite_08_hud_rivals.fm4test", timeout_sec=360),
        LifecycleSuite(
            "xenos_bisect_nc",
            "config/render-tests/parity/suite_01_bernese_race.fm4test",
            expect_ui4_elide=False,
            expect_xenos_nonzero=True,
            extra_args=DEFAULT_XENOS_BISECT_ARGS,
            timeout_sec=300,
        ),
    ]
    return {s.name: s for s in suites}


def _find_logs_dir(out_dir: Path) -> Path | None:
    state_root = out_dir.with_name(out_dir.name + ".state")
    for cand in (state_root / "user" / "logs", state_root / "logs"):
        if cand.is_dir():
            return cand
    return None


def evaluate_run_dir(out_dir: Path, expect_ui4_elide: bool = True) -> dict[str, Any]:
    failures: list[str] = []
    stats: dict[str, Any] = {
        "out_dir": str(out_dir),
        "result_status": None,
        "perf_rows": 0,
        "perf_columns": {},
        "max_xenos_gpu_ms": 0.0,
        "pm4_draw_indx_2_hits": 0,
        "crash_hits": 0,
        "ui4_elide_max_elided": 0,
        "ui4_elide_max_submitted": 0,
        "ui4_elide_lines": 0,
    }

    res_path = out_dir / "result.json"
    if not res_path.exists():
        failures.append(f"missing_result_json: {res_path}")
    else:
        res_data = json.loads(res_path.read_text(encoding="utf-8"))
        stats["result_status"] = res_data.get("result")
        if res_data.get("result") != "pass":
            failures.append(f"render_test_result={res_data.get('result')!r}")

    state_logs = _find_logs_dir(out_dir)
    if state_logs is None:
        failures.append(f"missing_state_logs for {out_dir}")
        return {"ok": False, "failures": failures, "stats": stats}

    perf_files = sorted(state_logs.glob("*.perf.csv"))
    if not perf_files:
        failures.append(f"missing_perf_csv in {state_logs}")
    else:
        perf_path = perf_files[-1]
        with perf_path.open("r", newline="", encoding="utf-8", errors="replace") as f:
            reader = csv.DictReader(f)
            fieldnames = list(reader.fieldnames or [])
            col_stats: dict[str, dict[str, Any]] = {
                c: {"max": 0, "nonzero_rows": 0, "sum": 0, "first_nonzero_frame": None}
                for c in ZERO_PERF_COLUMNS
                if c in fieldnames
            }
            rows = 0
            for row in reader:
                rows += 1
                frame_id = row.get("frame", row.get("source_frame_count", str(rows)))
                for c, cs in col_stats.items():
                    raw = row.get(c, "")
                    val = int(float(raw)) if raw not in ("", None) else 0
                    if val != 0:
                        cs["nonzero_rows"] += 1
                        cs["sum"] += val
                        if val > cs["max"]:
                            cs["max"] = val
                        if cs["first_nonzero_frame"] is None:
                            cs["first_nonzero_frame"] = frame_id
            stats["perf_rows"] = rows
            stats["perf_columns"] = col_stats
            if rows == 0:
                failures.append("perf_csv_zero_rows")
            for c, cs in col_stats.items():
                if cs["nonzero_rows"] > 0:
                    failures.append(
                        f"nonzero_xenos_perf:{c} max={cs['max']} rows={cs['nonzero_rows']} "
                        f"first_frame={cs['first_nonzero_frame']}"
                    )

    for jl in sorted(state_logs.glob("*.jsonl")):
        for line in jl.read_text(encoding="utf-8", errors="ignore").splitlines():
            if not line.strip():
                continue
            try:
                obj = json.loads(line)
            except json.JSONDecodeError:
                continue
            if obj.get("event") == "perf.hitch":
                xg = float(obj.get("xenos_gpu_ms", 0.0) or 0.0)
                if xg > stats["max_xenos_gpu_ms"]:
                    stats["max_xenos_gpu_ms"] = xg
                if xg > 0.0:
                    failures.append(f"nonzero_xenos_gpu_ms_in_hitch:{xg:.2f}")

    rlog = state_logs / "runtime.log"
    if rlog.is_file():
        text = rlog.read_text(encoding="utf-8", errors="ignore")
        pm4_hits = text.count("PM4_DRAW_INDX_2")
        stats["pm4_draw_indx_2_hits"] = pm4_hits
        if pm4_hits > 0:
            failures.append(f"pm4_draw_indx_2_hits={pm4_hits}")
        crash_hits = len(CRASH_RE.findall(text))
        stats["crash_hits"] = crash_hits
        if crash_hits > 0:
            failures.append(f"crash_or_fault_lines={crash_hits}")
        for m in UI4_ELIDE_RE.finditer(text):
            stats["ui4_elide_lines"] += 1
            elided = int(m.group(2))
            submitted = int(m.group(3))
            stats["ui4_elide_max_elided"] = max(stats["ui4_elide_max_elided"], elided)
            stats["ui4_elide_max_submitted"] = max(stats["ui4_elide_max_submitted"], submitted)
        if stats["ui4_elide_max_submitted"] > 0:
            failures.append(f"ui4_elide_submitted_nonzero={stats['ui4_elide_max_submitted']}")
        if expect_ui4_elide and stats["ui4_elide_max_elided"] == 0:
            failures.append("ui4_elide_never_active")

    return {"ok": len(failures) == 0, "failures": failures, "stats": stats}


def run_self_test() -> int:
    """Self-test with clean pass + 4 mandatory negative controls."""
    with tempfile.TemporaryDirectory(prefix="crimson_zx_selftest_") as td:
        root = Path(td)

        def make_run(name: str, perf_row: dict[str, int], log_text: str, hitch_xg: float = 0.0) -> Path:
            out_dir = root / name
            logs_dir = root / f"{name}.state" / "user" / "logs"
            out_dir.mkdir(parents=True)
            logs_dir.mkdir(parents=True)
            (out_dir / "result.json").write_text(json.dumps({"result": "pass"}), encoding="utf-8")
            cols = ["frame", *ZERO_PERF_COLUMNS]
            with (logs_dir / "perf.perf.csv").open("w", newline="", encoding="utf-8") as f:
                w = csv.DictWriter(f, fieldnames=cols)
                w.writeheader()
                row = {"frame": 1, **{c: 0 for c in ZERO_PERF_COLUMNS}}
                row.update(perf_row)
                w.writerow(row)
            if hitch_xg > 0.0:
                (logs_dir / "session.jsonl").write_text(
                    json.dumps({"event": "perf.hitch", "xenos_gpu_ms": hitch_xg}) + "\n",
                    encoding="utf-8",
                )
            (logs_dir / "runtime.log").write_text(log_text, encoding="utf-8")
            return out_dir

        clean = make_run("clean", {}, "Ui4Elide (frame=10): elided=42 submitted=0\n")
        r_clean = evaluate_run_dir(clean, expect_ui4_elide=True)
        assert r_clean["ok"], f"clean should pass: {r_clean}"

        # NC1: injected Xenos draw_calls > 0
        nc1 = make_run("nc_draw", {"draw_calls": 3}, "Ui4Elide (frame=10): elided=42 submitted=0\n")
        r1 = evaluate_run_dir(nc1)
        assert not r1["ok"] and any("draw_calls" in x for x in r1["failures"]), r1

        # NC2: injected EDRAM resolve readback > 0
        nc2 = make_run("nc_readback", {"resolve_readback_requests": 1}, "Ui4Elide (frame=10): elided=42 submitted=0\n")
        r2 = evaluate_run_dir(nc2)
        assert not r2["ok"] and any("resolve_readback_requests" in x for x in r2["failures"]), r2

        # NC3: injected PM4_DRAW_INDX_2 + Ui4Elide submitted > 0
        nc3 = make_run("nc_pm4", {}, "PM4_DRAW_INDX_2 leaked\nUi4Elide (frame=10): elided=40 submitted=2\n")
        r3 = evaluate_run_dir(nc3)
        assert not r3["ok"] and any("pm4_draw_indx_2" in x for x in r3["failures"]) and any("ui4_elide_submitted" in x for x in r3["failures"]), r3

        # NC4: injected xenos_gpu_ms > 0 in perf.hitch
        nc4 = make_run("nc_hitch", {}, "Ui4Elide (frame=10): elided=42 submitted=0\n", hitch_xg=4.5)
        r4 = evaluate_run_dir(nc4)
        assert not r4["ok"] and any("xenos_gpu_ms" in x for x in r4["failures"]), r4

    print("verify-zero-xenos-lifecycle.py --self-test: PASS (clean + 4/4 negative controls)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="FM4 Stage 5 Zero-Xenos lifecycle verifier.")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--check-dir", type=Path, default=None)
    ap.add_argument("--no-ui4-elide", action="store_true")
    ap.add_argument("--run-lifecycle", action="store_true")
    ap.add_argument("--state-root", type=Path, default=None)
    ap.add_argument("--build-dir", type=Path, default=Path("out/build/win-amd64-release"))
    ap.add_argument("--out-dir", type=Path, default=Path(".local/parity-work/stage5_lifecycle"))
    ap.add_argument("--suites", type=str, default="bernese_race,homespace_autovista,xenos_bisect_nc")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if args.check_dir:
        res = evaluate_run_dir(args.check_dir.resolve(), expect_ui4_elide=not args.no_ui4_elide)
        print(json.dumps(res, indent=2))
        return 0 if res["ok"] else 1
    if args.run_lifecycle:
        if not args.state_root:
            ap.error("--run-lifecycle requires --state-root")
        repo_root = Path(__file__).resolve().parents[1]
        catalog = build_lifecycle_suites()
        chosen = [s.strip() for s in args.suites.split(",") if s.strip()]
        out_root = args.out_dir.resolve()
        out_root.mkdir(parents=True, exist_ok=True)
        summary: dict[str, Any] = {
            "schema": "crimson-shift.zero-xenos-lifecycle.v1",
            "timestamp_utc": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "suites": {},
            "passed": True,
        }
        for name in chosen:
            suite = catalog[name]
            s_out = out_root / name
            if s_out.exists():
                shutil.rmtree(s_out)
            s_state = s_out.with_name(s_out.name + ".state")
            if s_state.exists():
                shutil.rmtree(s_state)
            game_args = suite.extra_args if suite.extra_args else DEFAULT_NATIVE_ARGS
            cmd = [
                sys.executable,
                str(repo_root / "tools" / "run-fm4-render-test.py"),
                str(repo_root / suite.scenario_rel),
                "--state-root",
                str(args.state_root.resolve()),
                "--build-directory",
                str(args.build_dir.resolve()),
                "--output",
                str(s_out),
                "--timeout",
                str(suite.timeout_sec),
                *[f"--game-argument={ga}" for ga in game_args],
            ]
            subprocess.run(cmd, cwd=str(repo_root), check=False)
            ev = evaluate_run_dir(s_out, expect_ui4_elide=suite.expect_ui4_elide)
            passed = (not ev["ok"]) if suite.expect_xenos_nonzero else ev["ok"]
            summary["suites"][name] = {"passed": passed, "expect_xenos_nonzero": suite.expect_xenos_nonzero, **ev}
            if not passed:
                summary["passed"] = False
        (out_root / "lifecycle_summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(summary, indent=2))
        return 0 if summary["passed"] else 1
    ap.print_help()
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
