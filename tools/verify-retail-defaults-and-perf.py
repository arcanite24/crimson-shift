#!/usr/bin/env python3
"""Zero-CLI-Override Retail Defaults & 4K Interactive Performance Gate (Slice R1).

Verifies that a default launch (zero graphics CLI overrides) on a discrete desktop GPU:
  1. Detects the real GPU (NOT fallback `desktop_high` on an RTX/RX GPU).
  2. Applies true Retail Pure defaults: `quality=4`, `bypass_stage=5`, `msaa=2`,
     and `scene_cull=true` (no silent downgrade to Ultra `quality=3` or `4x MSAA` at 4K).
  3. Hits interactive 4K driving performance targets:
     - Driving `p95 frame_time <= 8.3 ms` (>= 120-144 fps)
     - 0 PPC render-thread (`Guest 82464108`) hitches > 50 ms
     - 0 driving hitches > 100 ms

Includes mandatory `--self-test` with negative controls proving every defect fails loudly.
"""

from __future__ import annotations

import argparse
import csv
import json
import re
import statistics
import sys
import tempfile
from pathlib import Path
from typing import Any

SCHEMA = "crimson-shift.verify-retail-defaults-and-perf.v1"

GPU_DEV_RE = re.compile(r"\*\s+0:\s+(?P<gpu>.+)")
HW_TIER_RE = re.compile(r"HardwareProfile: applied \d+ recommended default\(s\) for tier '(?P<tier>[^']+)'")
BRIDGE_INST_RE = re.compile(r"ForzaTech FM4 render bridge installed \([^\)]*mode=(?P<mode>\w+),\s*stage=(?P<stage>\d+)")
SET_GFX_RE = re.compile(r"set_graphics applied \(preset=(?P<preset>\d+),\s*msaa=(?P<msaa>\d+)x")
SCENE_CULL_RE = re.compile(r"scene_cull=(?P<val>true|false|1|0)", re.IGNORECASE)

DEFAULT_MAX_P95_MS = 8.3
DEFAULT_MAX_PPC_HITCH_MS = 50.0
DEFAULT_MAX_DRIVING_HITCH_MS = 100.0


def analyze_defaults_and_perf(
    log_path: Path,
    *,
    perf_csv_path: Path | None = None,
    jsonl_path: Path | None = None,
    max_p95_ms: float = DEFAULT_MAX_P95_MS,
    max_ppc_hitch_ms: float = DEFAULT_MAX_PPC_HITCH_MS,
    max_driving_hitch_ms: float = DEFAULT_MAX_DRIVING_HITCH_MS,
    require_perf: bool = True,
) -> dict[str, Any]:
    failures: list[str] = []
    if not log_path.is_file():
        return {"schema": SCHEMA, "ok": False, "failures": [f"missing_log:{log_path}"]}

    txt = log_path.read_text(encoding="utf-8", errors="replace")
    m_gpu = GPU_DEV_RE.search(txt)
    gpu_name = m_gpu.group("gpu").strip() if m_gpu else ""
    m_tier = HW_TIER_RE.search(txt)
    hw_tier = m_tier.group("tier") if m_tier else None
    m_bridge = BRIDGE_INST_RE.search(txt)
    bypass_stage = int(m_bridge.group("stage")) if m_bridge else None
    m_gfx = list(SET_GFX_RE.finditer(txt))
    quality_preset = int(m_gfx[-1].group("preset")) if m_gfx else None
    msaa = int(m_gfx[-1].group("msaa")) if m_gfx else None
    m_cull = SCENE_CULL_RE.search(txt)
    scene_cull = (m_cull.group("val").lower() in ("true", "1")) if m_cull else False

    # 1. Retail Default Checks
    is_rtx = any(k in gpu_name.lower() for k in ("rtx", "rx 7", "rx 9", "geforce"))
    if is_rtx and hw_tier == "desktop_high":
        failures.append(f"wrong_hardware_tier:gpu='{gpu_name}' fell back to tier='desktop_high' instead of desktop_ultra")
    if bypass_stage is not None and bypass_stage != 5:
        failures.append(f"non_retail_bypass_stage:stage={bypass_stage} (expected 5)")
    if quality_preset is not None and quality_preset != 4:
        failures.append(f"non_retail_quality_preset:quality={quality_preset} (expected 4=Retail Pure)")
    if msaa is not None and msaa != 2:
        failures.append(f"non_retail_msaa:msaa={msaa}x (expected 2x retail baseline, not 4x at 4K)")
    if not scene_cull:
        failures.append("scene_cull_disabled:crimson_guest_native_scene_cull=false")

    # 2. Perf CSV & Hitch Checks
    p95_ms: float | None = None
    median_fps: float | None = None
    ppc_hitches_gt50 = 0
    driving_hitches_gt100 = 0
    driving_frames = 0

    if jsonl_path and jsonl_path.is_file():
        evs = [json.loads(l) for l in jsonl_path.read_text(encoding="utf-8", errors="replace").splitlines() if l.strip()]
        caps = [int(e["trigger_output_frame"]) for e in evs if e.get("event") == "fm4.render_test.capture"]
        cap_set = set(caps)

        def near_cap(fr: int) -> bool:
            return any(abs(fr - c) <= 4 for c in cap_set)

        for e in evs:
            if e.get("event") != "perf.hitch":
                continue
            ms = float(e.get("frame_ms", 0.0))
            culprit = str(e.get("culprit", ""))
            phase = str(e.get("phase", ""))
            fr = int(e.get("frame_seq", 0))
            if "82464108" in culprit and ms > max_ppc_hitch_ms:
                ppc_hitches_gt50 += 1
            if phase == "gameplay" and not near_cap(fr) and ms > max_driving_hitch_ms:
                driving_hitches_gt100 += 1

    if perf_csv_path and perf_csv_path.is_file():
        rows = list(csv.DictReader(perf_csv_path.open()))
        if rows:
            # Use last 25% of frames (steady driving) if no capture window is supplied
            start = int(len(rows) * 0.75) if len(rows) > 200 else 0
            drv = rows[start:]
            fms = [float(r["frame_time_us"]) / 1000.0 for r in drv if float(r.get("frame_time_us", 0)) > 0]
            fps = [float(r["fps"]) for r in drv if float(r.get("fps", 0)) > 0]
            driving_frames = len(fms)
            if fms:
                fms_sorted = sorted(fms)
                p95_ms = round(fms_sorted[int(len(fms_sorted) * 0.95)], 3)
            if fps:
                median_fps = round(statistics.median(fps), 1)

    if require_perf:
        if p95_ms is None:
            failures.append("missing_perf_csv_metrics")
        elif p95_ms > max_p95_ms:
            failures.append(f"4k_p95_frametime_exceeded:{p95_ms:.3f}ms > {max_p95_ms:.1f}ms (median_fps={median_fps})")
        if ppc_hitches_gt50 > 0:
            failures.append(
                f"ppc_render_thread_hitches:Guest 82464108 had {ppc_hitches_gt50} hitches > {max_ppc_hitch_ms:.0f}ms"
            )
        if driving_hitches_gt100 > 0:
            failures.append(
                f"driving_hitches_gt100ms:count={driving_hitches_gt100} > 0"
            )

    return {
        "schema": SCHEMA,
        "ok": len(failures) == 0,
        "defaults": {
            "gpu_name": gpu_name,
            "hardware_tier": hw_tier,
            "bypass_stage": bypass_stage,
            "quality_preset": quality_preset,
            "msaa": msaa,
            "scene_cull": scene_cull,
        },
        "perf": {
            "driving_frames": driving_frames,
            "median_fps": median_fps,
            "p95_frame_ms": p95_ms,
            "ppc_render_hitches_gt50ms": ppc_hitches_gt50,
            "driving_hitches_gt100ms": driving_hitches_gt100,
        },
        "failures": failures,
    }


def run_self_test() -> int:
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        # Clean Retail Pure defaults + 148 fps 4K driving
        clean_log = tmp / "clean.log"
        clean_log.write_text(
            "\n".join(
                [
                    "* 0: NVIDIA GeForce RTX 4080",
                    "HardwareProfile: applied 8 recommended default(s) for tier 'desktop_ultra'",
                    "ForzaTech FM4 render bridge installed (ABI v30, title=SHIFT_TITLE_FM4, mode=native, stage=5)",
                    "FM4 M8 debounced set_graphics applied (preset=4, msaa=2x, shadow=2048)",
                    "FM4 Stage 5 scene_cull=true active",
                ]
            ),
            encoding="utf-8",
        )
        clean_csv = tmp / "clean.csv"
        clean_csv.write_text("frame_time_us,fps\n" + "".join("6750,148.0\n" for _ in range(300)), encoding="utf-8")
        clean_jsonl = tmp / "clean.jsonl"
        clean_jsonl.write_text('{"event":"xex.loaded"}\n', encoding="utf-8")

        r_ok = analyze_defaults_and_perf(clean_log, perf_csv_path=clean_csv, jsonl_path=clean_jsonl)
        assert r_ok["ok"], f"clean retail defaults + 4K perf must pass: {r_ok}"

        # NC1: Non-retail defaults (desktop_high on RTX 4080, stage=4, quality=3, msaa=4x, scene_cull=false)
        nc1_log = tmp / "nc1.log"
        nc1_log.write_text(
            "\n".join(
                [
                    "* 0: NVIDIA GeForce RTX 4080",
                    "HardwareProfile: applied 8 recommended default(s) for tier 'desktop_high'",
                    "ForzaTech FM4 render bridge installed (ABI v30, title=SHIFT_TITLE_FM4, mode=native, stage=4)",
                    "FM4 M8 debounced set_graphics applied (preset=3, msaa=4x, shadow=2048)",
                ]
            ),
            encoding="utf-8",
        )
        r_nc1 = analyze_defaults_and_perf(nc1_log, perf_csv_path=clean_csv, jsonl_path=clean_jsonl)
        assert not r_nc1["ok"]
        for expected in ("wrong_hardware_tier", "non_retail_bypass_stage", "non_retail_quality_preset", "non_retail_msaa", "scene_cull_disabled"):
            assert any(expected in f for f in r_nc1["failures"]), f"NC1 missing {expected}: {r_nc1['failures']}"

        # NC2: Bad 4K p95 frametime (18.26 ms) + PPC Guest 82464108 hitches > 50 ms + driving hitch > 100 ms
        bad_csv = tmp / "bad.csv"
        bad_csv.write_text("frame_time_us,fps\n" + "".join("18260,54.8\n" for _ in range(300)), encoding="utf-8")
        bad_jsonl = tmp / "bad.jsonl"
        bad_jsonl.write_text(
            "\n".join(
                [
                    '{"event":"perf.hitch","phase":"gameplay","frame_seq":"1000","frame_ms":"88.4","culprit":"thread:Guest 82464108 (F8001A90)"}',
                    '{"event":"perf.hitch","phase":"gameplay","frame_seq":"1020","frame_ms":"224.4","culprit":"native_car_upload"}',
                ]
            )
            + "\n",
            encoding="utf-8",
        )
        r_nc2 = analyze_defaults_and_perf(clean_log, perf_csv_path=bad_csv, jsonl_path=bad_jsonl)
        assert not r_nc2["ok"]
        assert any("4k_p95_frametime_exceeded" in f for f in r_nc2["failures"]), r_nc2
        assert any("Guest 82464108" in f for f in r_nc2["failures"]), r_nc2
        assert any("driving_hitches_gt100ms" in f for f in r_nc2["failures"]), r_nc2

    print("verify-retail-defaults-and-perf.py --self-test: PASS (clean + 2/2 negative controls)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Zero-CLI-override Retail Pure defaults & 4K perf gate.")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--log-file", type=Path)
    ap.add_argument("--perf-csv", type=Path)
    ap.add_argument("--jsonl", type=Path)
    ap.add_argument("--check-dir", type=Path)
    ap.add_argument("--max-p95-ms", type=float, default=DEFAULT_MAX_P95_MS)
    ap.add_argument("--no-perf", action="store_true")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    log_path = args.log_file
    csv_path = args.perf_csv
    jsonl_path = args.jsonl
    if args.check_dir:
        cands = [
            args.check_dir.with_suffix(".state") / "user" / "logs",
            args.check_dir / "logs",
            args.check_dir,
        ]
        ldir = next((p for p in cands if (p / "runtime.log").is_file()), None)
        if ldir:
            log_path = log_path or (ldir / "runtime.log")
            csv_path = csv_path or (ldir / "perf.perf.csv")
            if jsonl_path is None:
                js = sorted(ldir.glob("*.jsonl"))
                jsonl_path = js[-1] if js else None

    if not log_path:
        ap.print_help()
        return 1

    rep = analyze_defaults_and_perf(
        log_path,
        perf_csv_path=csv_path,
        jsonl_path=jsonl_path,
        max_p95_ms=args.max_p95_ms,
        require_perf=not args.no_perf,
    )
    print(json.dumps(rep, indent=2))
    return 0 if rep["ok"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
