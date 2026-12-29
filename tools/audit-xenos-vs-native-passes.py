#!/usr/bin/env python3
"""Multi-Scenario FM4 Xenos Pass-Family & Lockstep Visual AOT Diff Harness.

Runs a canonical FM4 scenario matrix via tools/run-fm4-render-test.py
(--collect-pass-inventory) and tools/compare-native-renderer.py (--lockstep)
on a pinned read-only render seed, aggregating remaining Xenos pass families
and lockstep visual parity_loss into a ranked gap report.
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

DEFAULT_SCENARIOS = [
    ("bernese_race", "config/render-tests/parity/suite_01_bernese_race.fm4test"),
    ("topgear_test", "config/render-tests/parity/suite_02_topgear_test.fm4test"),
    ("lemans_tu4", "config/render-tests/parity/suite_03_lemans_tu4.fm4test"),
    ("homespace_autovista", "config/render-tests/parity/suite_04_homespace_autovista.fm4test"),
]


def run_scenario(
    repo_root: Path,
    name: str,
    script: str,
    state_root: Path,
    build_dir: Path,
    out_root: Path,
    lockstep: bool,
) -> dict:
    script_path = repo_root / script
    if not script_path.exists():
        return {"scenario": name, "script": script, "status": "skipped_missing_script"}
    out_dir = out_root / name
    cmd = [
        sys.executable,
        str(repo_root / "tools" / "run-fm4-render-test.py"),
        str(script_path),
        "--state-root",
        str(state_root),
        "--output",
        str(out_dir),
        "--build-directory",
        str(build_dir),
        "--collect-pass-inventory",
        "--game-argument=--crimson_native_renderer=native",
        "--game-argument=--crimson_perf_trace=true",
    ]
    proc = subprocess.run(cmd, capture_output=True, text=True)
    res_json = out_dir / "result.json"
    entry: dict = {"scenario": name, "script": script, "exit_code": proc.returncode}
    if res_json.exists():
        data = json.loads(res_json.read_text(encoding="utf-8"))
        entry["result"] = data.get("result")
        entry["pass_families"] = data.get("fm4_pass_families", [])
    if lockstep:
        ls_dir = out_root / f"{name}_lockstep"
        ls_cmd = [
            sys.executable,
            str(repo_root / "tools" / "compare-native-renderer.py"),
            "--lockstep",
            "--scenario",
            str(script_path),
            "--state-root",
            str(state_root),
            "--build-dir",
            str(build_dir),
            "--out-dir",
            str(ls_dir),
        ]
        ls_proc = subprocess.run(ls_cmd, capture_output=True, text=True)
        entry["lockstep_exit_code"] = ls_proc.returncode
        score_path = ls_dir / "score.json"
        if score_path.exists():
            sc = json.loads(score_path.read_text(encoding="utf-8"))
            entry["lockstep_aggregate_loss"] = sc.get("aggregate_parity_loss")
            entry["lockstep_frames"] = sc.get("frames", [])
    return entry


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--state-root", type=Path, required=True)
    ap.add_argument("--build-dir", type=Path, default=Path("out/build/win-amd64-release"))
    ap.add_argument("--out-dir", type=Path, default=Path(".local/parity-work/fm4-pass-audit"))
    ap.add_argument("--scenarios", nargs="*", default=None)
    ap.add_argument("--lockstep", action="store_true")
    args = ap.parse_args()

    repo_root = Path(__file__).resolve().parents[1]
    out_root = args.out_dir.resolve()
    out_root.mkdir(parents=True, exist_ok=True)
    selected = [(n, s) for n, s in DEFAULT_SCENARIOS if not args.scenarios or n in args.scenarios]
    results = [
        run_scenario(repo_root, n, s, args.state_root.resolve(), args.build_dir.resolve(), out_root, args.lockstep)
        for n, s in selected
    ]
    report = {"schema": "crimson-shift.xenos-vs-native-pass-audit.v1", "scenarios": results}
    out_file = out_root / "pass_audit_summary.json"
    out_file.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {out_file}")
    for r in results:
        print(
            f"  {r['scenario']:20s} result={r.get('result', r.get('status'))} "
            f"pass_families={len(r.get('pass_families', []))} "
            f"lockstep_loss={r.get('lockstep_aggregate_loss')}"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
