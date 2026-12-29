#!/usr/bin/env python3
"""Measure target-filtered draw knock-out cost in interleaved FM4 frame replays."""

from __future__ import annotations

import argparse
import csv
import hashlib
import importlib.util
import json
import shutil
import statistics
import sys
from pathlib import Path


def load_replay():
    path = Path(__file__).with_name("replay-fm4-frame.py")
    spec = importlib.util.spec_from_file_location("replay_fm4_frame", path)
    module = importlib.util.module_from_spec(spec)
    assert spec and spec.loader
    spec.loader.exec_module(module)
    return module


def timings(path: Path, warmup: int, minimum: int, metric: str = "gpu") -> dict:
    with path.open(newline="", encoding="utf-8-sig") as stream:
        rows = list(csv.DictReader(stream))[warmup:]
    complete = [r for r in rows if None not in r and all(v is not None for v in r.values())]
    gpu = [
        r for r in complete
        if int(r.get("guest_frame_gpu_timing_samples", 0)) == 1
        and int(r.get("native_gpu_timing_drops", 0)) == 0
        and int(r.get("guest_frame_gpu_time_ns", 0)) > 0
    ]
    valid = gpu if metric == "gpu" else [r for r in complete if int(r.get("frame_time_us", 0)) > 0]
    if len(valid) < minimum:
        raise ValueError(f"{path}: only {len(valid)} valid {metric} samples; need {minimum}")
    return {
        "samples": len(valid),
        "excluded": len(rows) - len(valid),
        "gpu_median_ms": (
            statistics.median(int(r["guest_frame_gpu_time_ns"]) / 1e6 for r in gpu)
            if len(gpu) >= minimum
            else None
        ),
        "frame_median_ms": statistics.median(int(r["frame_time_us"]) / 1e3 for r in valid),
        "decoded_draws_median": statistics.median(int(r.get("gpu_decoded_draws", 0)) for r in valid),
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("dump", type=Path)
    ap.add_argument("--state-root", type=Path, required=True)
    ap.add_argument("--output", type=Path, required=True)
    ap.add_argument("--build-directory", type=Path, required=True)
    ap.add_argument("--game-root", type=Path, default=None)
    ap.add_argument("--renderings", required=True)
    ap.add_argument("--pairs", type=int, default=3)
    ap.add_argument("--repeat", type=int, default=610)
    ap.add_argument("--warmup", type=int, default=300)
    ap.add_argument("--minimum-samples", type=int, default=100)
    ap.add_argument("--metric", choices=("gpu", "frame"), default="gpu")
    ap.add_argument("--timeout", type=int, default=300)
    ap.add_argument("--game-argument", action="append", default=[])
    args = ap.parse_args()

    if args.pairs < 1 or args.warmup < 0 or args.minimum_samples < 1 or not (args.warmup + args.minimum_samples <= args.repeat <= 100000):
        ap.error("invalid pairs/warmup/minimum-samples/repeat range")
    args.output.mkdir(parents=True, exist_ok=False)
    dump = args.output.resolve() / "input.fh1frame"
    shutil.copyfile(args.dump, dump)
    replay_mod = load_replay()
    runner = replay_mod.load_runner()
    report = {
        "schema": "crimson-shift.rendering-knockout.v1",
        "dump_sha256": hashlib.sha256(dump.read_bytes()).hexdigest(),
        "renderings": args.renderings,
        "build": runner.build_provenance(args.build_directory.resolve(), None),
        "blocks": [],
    }
    for block in range(args.pairs):
        measured = []
        for phase, enabled in enumerate((False, True, False)):
            name = f"block{block + 1}-{phase}-{'on' if enabled else 'off'}"
            work = args.output.resolve() / name
            opts = argparse.Namespace(
                dump=dump,
                state_root=args.state_root,
                work=work,
                shader_pack=None,
                configuration="Release",
                build_directory=args.build_directory,
                game_root=args.game_root,
                hidden=True,
                timeout=args.timeout,
                max_differing_words=None,
                write_golden=False,
                game_argument=args.game_argument + [
                    f"--fh1_frame_replay_repeat={args.repeat}",
                    "--fh1_frame_replay_present=false",
                    "--vsync=false",
                    "--host_present_fps_limit=0",
                    "--audio_mute=true",
                    f"--fh1_debug_skip_renderings={args.renderings}",
                    f"--fh1_debug_skip_rendering_draws={str(enabled).lower()}",
                ],
            )
            res = replay_mod.replay(opts)
            if res.get("failure"):
                raise RuntimeError(f"{name}: replay failed: {res}")
            perf = work / "user" / "logs" / "perf.perf.csv"
            measured.append(timings(perf, args.warmup, args.minimum_samples, args.metric))
        key = "gpu_median_ms" if args.metric == "gpu" else "frame_median_ms"
        off_avg = 0.5 * (measured[0][key] + measured[2][key])
        delta = off_avg - measured[1][key]
        report["blocks"].append({"block": block + 1, "off_ms": round(off_avg, 4), "on_ms": round(measured[1][key], 4), "delta_ms": round(delta, 4)})
    (args.output / "benchmark.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
