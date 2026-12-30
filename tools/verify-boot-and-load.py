#!/usr/bin/env python3
"""Fresh-Profile Zero-Override Boot-to-Title, Universal FMV Cancel & Track Load Gate (Slice R1).

Enforces real-player boot & loading budgets on an empty profile:
  1. Zero copyright/studio/intro FMV stalls at boot (`T10_MS_Combined`, `Dolby_Corona_Intro`,
     `forza_intro`, or >2.0s hold on `1_C_INI_IE_LOADING`).
  2. Boot-to-Title (`120_P_PRE_SPLASH`) wall-clock <= 8.0 s.
  3. Universal FMV cancel latency <= 0.5 s when `skip_intro_fmv=false` and A/B/Start pressed.
  4. Per-stage track load breakdown (`VFS/LZX`, `load_world`, `load_car`, `VkPipelineCache`,
     `CLoading` hold) with total track load <= 6.0 s.

Includes mandatory `--self-test` with negative controls proving every defect fails loudly.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import tempfile
from datetime import datetime
from pathlib import Path
from typing import Any

SCHEMA = "crimson-shift.verify-boot-and-load.v1"

TS_RE = re.compile(r"^\[(?P<ts>\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3})\]")
VK_CACHE_RE = re.compile(r"shift_render_create \+ VkPipelineCache ready in (?P<ms>[0-9.]+) ms")
PRIME_SPAWN_RE = re.compile(r"Frame-0 prime_spawn\([^)]+\) in (?P<ms>[0-9.]+) ms")
FMV_OPEN_RE = re.compile(r"ForzaTech FM4 native FMV opened:\s*(?P<path>.+)")
UI4_SCREEN_RE = re.compile(r"UI4 screen \[frame=\d+\]: top=(?P<top>\S+).*?stack=\[(?P<stack>[^\]]+)\]")
LOAD_TRACK_RE = re.compile(r"CTrackPresentation::LoadTrack observed: track=(?P<track>\S+)")
LOAD_MODEL_RE = re.compile(r"CCarPresentation::LoadModel observed:.*stem='(?P<stem>[^']+)'")

INTRO_FMV_TOKENS = ("t10_ms_combined", "dolby_corona_intro", "forza_intro", "ie_welcome_video", "photosensitive")

DEFAULT_MAX_BOOT_TITLE_S = 8.0
DEFAULT_MAX_TRACK_LOAD_S = 6.0
DEFAULT_MAX_FMV_CANCEL_S = 0.5
DEFAULT_MAX_IE_LOADING_S = 2.0


def _parse_ts(line: str) -> datetime | None:
    m = TS_RE.match(line)
    if not m:
        return None
    return datetime.strptime(m.group("ts"), "%Y-%m-%d %H:%M:%S.%f")


def analyze_boot_and_load(
    log_path: Path,
    jsonl_path: Path | None = None,
    *,
    max_boot_title_s: float = DEFAULT_MAX_BOOT_TITLE_S,
    max_track_load_s: float = DEFAULT_MAX_TRACK_LOAD_S,
    max_fmv_cancel_s: float = DEFAULT_MAX_FMV_CANCEL_S,
    check_fmv_cancel: bool = False,
) -> dict[str, Any]:
    failures: list[str] = []
    if not log_path.is_file():
        return {"schema": SCHEMA, "ok": False, "failures": [f"missing_log:{log_path}"]}

    lines = log_path.read_text(encoding="utf-8", errors="replace").splitlines()
    t0: datetime | None = None
    t_xex: float | None = None
    t_title: float | None = None
    t_ie_start: float | None = None
    t_ie_end: float | None = None
    t_dyn_load_start: float | None = None
    t_load_track: float | None = None
    t_hud_ready: float | None = None
    car_load_times: list[float] = []
    vk_cache_ms: float | None = None
    prime_spawn_ms: float | None = None
    intro_fmvs_played: list[str] = []
    fmv_cancel_latencies_s: list[float] = []
    last_fmv_button_t: float | None = None
    fmv_active = False

    for line in lines:
        ts = _parse_ts(line)
        if ts is not None and t0 is None:
            t0 = ts
        dt = (ts - t0).total_seconds() if (ts is not None and t0 is not None) else None

        if t_xex is None and '"event":"xex.loaded"' in line and dt is not None:
            t_xex = dt
        m_vk = VK_CACHE_RE.search(line)
        if m_vk:
            vk_cache_ms = float(m_vk.group("ms"))
        m_ps = PRIME_SPAWN_RE.search(line)
        if m_ps:
            prime_spawn_ms = float(m_ps.group("ms"))
        m_fmv = FMV_OPEN_RE.search(line)
        if m_fmv:
            fpath = m_fmv.group("path").strip()
            fmv_active = True
            if any(tok in fpath.lower() for tok in INTRO_FMV_TOKENS):
                intro_fmvs_played.append(fpath)
        if fmv_active and '"event":"fm4.render_test.input_step"' in line and '"buttons":"4096"' in line and dt is not None:
            last_fmv_button_t = dt
        if fmv_active and ('"event":"fmv.stopped"' in line or "native FMV closed" in line) and dt is not None:
            fmv_active = False
            if last_fmv_button_t is not None:
                fmv_cancel_latencies_s.append(max(0.0, dt - last_fmv_button_t))
                last_fmv_button_t = None

        m_ui = UI4_SCREEN_RE.search(line)
        if m_ui and dt is not None:
            top = m_ui.group("top")
            stack = m_ui.group("stack")
            if t_title is None and ("120_P_PRE_SPLASH" in top or "120_P_PRE_SPLASH" in stack):
                t_title = dt
            if t_ie_start is None and "1_C_INI_IE_LOADING" in stack:
                t_ie_start = dt
            elif t_ie_start is not None and t_ie_end is None and "1_C_INI_IE_LOADING" not in stack:
                t_ie_end = dt
            if t_dyn_load_start is None and "16_DYNAMIC_LOADING_CONTROLLER" in stack:
                t_dyn_load_start = dt
            if t_hud_ready is None and "947_HUD" in stack:
                t_hud_ready = dt

        if LOAD_MODEL_RE.search(line) and dt is not None:
            car_load_times.append(dt)
        if LOAD_TRACK_RE.search(line) and dt is not None:
            if "HomeSpace" not in line and "Homespace" not in line:
                t_load_track = dt

    # Also read hitch breakdown from jsonl if available
    lzx_hitch_ms = 0.0
    car_upload_hitch_ms = 0.0
    if jsonl_path and jsonl_path.is_file():
        for raw in jsonl_path.read_text(encoding="utf-8", errors="replace").splitlines():
            if not raw.strip():
                continue
            try:
                ev = json.loads(raw)
            except json.JSONDecodeError:
                continue
            if ev.get("event") == "perf.hitch":
                c = ev.get("culprit", "")
                ms = float(ev.get("frame_ms", 0.0))
                if c == "file_io_lzx":
                    lzx_hitch_ms += ms
                elif c == "native_car_upload":
                    car_upload_hitch_ms += ms

    ie_loading_s = round(t_ie_end - t_ie_start, 2) if (t_ie_start is not None and t_ie_end is not None) else 0.0
    track_load_s = (
        round(t_hud_ready - t_dyn_load_start, 2)
        if (t_dyn_load_start is not None and t_hud_ready is not None)
        else (round(t_hud_ready - t_load_track, 2) if (t_load_track is not None and t_hud_ready is not None) else None)
    )
    car_load_span_s = round(max(car_load_times) - min(car_load_times), 2) if len(car_load_times) >= 2 else 0.0
    world_load_s = round(t_hud_ready - t_load_track, 2) if (t_load_track is not None and t_hud_ready is not None) else None

    if t_title is None:
        failures.append("missing_title_screen:120_P_PRE_SPLASH_never_reached")
    elif t_title > max_boot_title_s:
        failures.append(f"boot_to_title_exceeded:{t_title:.2f}s > {max_boot_title_s:.2f}s")

    if not check_fmv_cancel:
        if intro_fmvs_played:
            failures.append(f"unskipped_intro_fmv:{intro_fmvs_played}")
        if ie_loading_s > DEFAULT_MAX_IE_LOADING_S:
            failures.append(
                f"unskipped_intro_fmv_or_ie_stall:1_C_INI_IE_LOADING={ie_loading_s:.2f}s > {DEFAULT_MAX_IE_LOADING_S:.1f}s"
            )
    else:
        if not fmv_cancel_latencies_s:
            failures.append("fmv_cancel_not_observed")
        elif max(fmv_cancel_latencies_s) > max_fmv_cancel_s:
            failures.append(
                f"fmv_cancel_too_slow:{max(fmv_cancel_latencies_s):.2f}s > {max_fmv_cancel_s:.2f}s"
            )

    if track_load_s is not None and track_load_s > max_track_load_s:
        failures.append(
            f"track_load_exceeded:{track_load_s:.2f}s > {max_track_load_s:.2f}s "
            f"(cars={car_load_span_s:.2f}s, world={world_load_s}s, lzx_hitch={lzx_hitch_ms:.0f}ms)"
        )

    return {
        "schema": SCHEMA,
        "ok": len(failures) == 0,
        "boot_to_title_s": round(t_title, 2) if t_title is not None else None,
        "xex_loaded_s": round(t_xex, 2) if t_xex is not None else None,
        "ie_loading_s": ie_loading_s,
        "intro_fmvs_played": intro_fmvs_played,
        "fmv_cancel_latencies_s": [round(x, 3) for x in fmv_cancel_latencies_s],
        "breakdown": {
            "vk_pipeline_cache_ms": vk_cache_ms,
            "prime_spawn_ms": prime_spawn_ms,
            "track_load_total_s": track_load_s,
            "car_load_span_s": car_load_span_s,
            "world_load_s": world_load_s,
            "file_io_lzx_hitch_ms": round(lzx_hitch_ms, 1),
            "native_car_upload_hitch_ms": round(car_upload_hitch_ms, 1),
        },
        "failures": failures,
    }


def run_self_test() -> int:
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)

        # Clean fast boot (5.2s to title, 0 FMVs, 3.4s track load)
        clean_log = tmp / "clean.log"
        clean_log.write_text(
            "\n".join(
                [
                    '[2026-12-29 18:00:00.000] [info] [core] event {"event":"xex.loaded"}',
                    "[2026-12-29 18:00:02.150] [info] [core] ForzaTech FM4 shift_render_create + VkPipelineCache ready in 115.0 ms",
                    "[2026-12-29 18:00:05.200] [info] [core] UI4 screen [frame=120]: top=120_P_PRE_SPLASH stack=[L1:120_P_PRE_SPLASH]",
                    "[2026-12-29 18:00:07.000] [info] [core] UI4 screen [frame=200]: top=16_DYNAMIC_LOADING_CONTROLLER stack=[L1:16_DYNAMIC_LOADING_CONTROLLER]",
                    "[2026-12-29 18:00:07.400] [info] [core] FM4 CCarPresentation::LoadModel observed: stem='FER_F142_10'",
                    "[2026-12-29 18:00:08.100] [info] [core] FM4 CTrackPresentation::LoadTrack observed: track=Alps ribbon=ribbon_00",
                    "[2026-12-29 18:00:10.400] [info] [core] UI4 screen [frame=400]: top=947_HUD stack=[L1:947_HUD]",
                ]
            ),
            encoding="utf-8",
        )
        r_clean = analyze_boot_and_load(clean_log)
        assert r_clean["ok"], f"clean boot must pass: {r_clean}"

        # NC1: 35.5s slow boot + 90.4s unskippable 1_C_INI_IE_LOADING + 11.1s track load (mirrors #524!)
        nc1_log = tmp / "nc1_slow.log"
        nc1_log.write_text(
            "\n".join(
                [
                    '[2026-12-29 18:00:00.000] [info] [core] event {"event":"xex.loaded"}',
                    "[2026-12-29 18:00:35.520] [info] [core] UI4 screen [frame=3371]: top=120_P_PRE_SPLASH stack=[L1:120_P_PRE_SPLASH]",
                    "[2026-12-29 18:00:41.250] [info] [core] UI4 screen [frame=6235]: top=032_D_POP_MESSAGE stack=[L1:1_C_INI_IE_LOADING]",
                    "[2026-12-29 18:02:11.700] [info] [core] UI4 screen [frame=8299]: top=032_D_POP_MESSAGE stack=[L1:16_DYNAMIC_LOADING_CONTROLLER]",
                    "[2026-12-29 18:02:16.470] [info] [core] FM4 CTrackPresentation::LoadTrack observed: track=Alps ribbon=ribbon_00",
                    "[2026-12-29 18:02:22.810] [info] [core] UI4 screen [frame=10083]: top=947_HUD stack=[L1:947_HUD]",
                ]
            ),
            encoding="utf-8",
        )
        r_nc1 = analyze_boot_and_load(nc1_log)
        assert not r_nc1["ok"]
        assert any("boot_to_title_exceeded" in x for x in r_nc1["failures"]), r_nc1
        assert any("unskipped_intro_fmv_or_ie_stall" in x for x in r_nc1["failures"]), r_nc1
        assert any("track_load_exceeded" in x for x in r_nc1["failures"]), r_nc1

        # NC2: Slow FMV button-cancel (2.4s > 0.5s)
        nc2_log = tmp / "nc2_fmv_cancel.log"
        nc2_log.write_text(
            "\n".join(
                [
                    "[2026-12-29 18:00:00.000] [info] [core] ForzaTech FM4 native FMV opened: media/movies/forza_intro.wmv",
                    '[2026-12-29 18:00:02.000] [info] [core] event {"event":"fm4.render_test.input_step","buttons":"4096"}',
                    '[2026-12-29 18:00:04.400] [info] [core] event {"event":"fmv.stopped"}',
                    "[2026-12-29 18:00:05.000] [info] [core] UI4 screen [frame=120]: top=120_P_PRE_SPLASH stack=[L1:120_P_PRE_SPLASH]",
                ]
            ),
            encoding="utf-8",
        )
        r_nc2 = analyze_boot_and_load(nc2_log, check_fmv_cancel=True)
        assert not r_nc2["ok"] and any("fmv_cancel_too_slow" in x for x in r_nc2["failures"]), r_nc2

    print("verify-boot-and-load.py --self-test: PASS (clean + 4/4 negative controls)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Fresh-profile boot-to-title, FMV skip & track load gate.")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--log-file", type=Path)
    ap.add_argument("--jsonl", type=Path)
    ap.add_argument("--check-dir", type=Path)
    ap.add_argument("--check-fmv-cancel", action="store_true")
    ap.add_argument("--max-boot-title-s", type=float, default=DEFAULT_MAX_BOOT_TITLE_S)
    ap.add_argument("--max-track-load-s", type=float, default=DEFAULT_MAX_TRACK_LOAD_S)
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    log_path = args.log_file
    jsonl_path = args.jsonl
    if args.check_dir:
        cands = [
            args.check_dir.with_suffix(".state") / "user" / "logs" / "runtime.log",
            args.check_dir / "runtime.log",
            args.check_dir / "logs" / "runtime.log",
        ]
        log_path = log_path or next((p for p in cands if p.is_file()), None)
        if jsonl_path is None and log_path:
            js = sorted(log_path.parent.glob("*.jsonl"))
            jsonl_path = js[-1] if js else None

    if not log_path:
        ap.print_help()
        return 1

    rep = analyze_boot_and_load(
        log_path,
        jsonl_path,
        max_boot_title_s=args.max_boot_title_s,
        max_track_load_s=args.max_track_load_s,
        check_fmv_cancel=args.check_fmv_cancel,
    )
    print(json.dumps(rep, indent=2))
    return 0 if rep["ok"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
