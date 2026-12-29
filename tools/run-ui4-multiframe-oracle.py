#!/usr/bin/env python3
"""FM4 Multi-Frame Anark UI4 Lockstep Oracle Runner (compare=5 + SHIFT_UI4_ORACLE_DUMP_DIR).

Launches crimson_shift.exe via tools/run-fm4-render-test.py against a read-only
pinned FM4 render seed with:
  - --crimson_native_renderer=native
  - --crimson_native_renderer_quality=4
  - --crimson_native_renderer_compare=5 (HUD-inclusive side-by-side lockstep)
  - --crimson_ui4_passive_capture=true
  - --crimson_ui4_dump_dir=<out>/ui4_dump
  - env SHIFT_UI4_ORACLE_DUMP_DIR=<out>/native_ui4_oracle

Assembles paired frame_NNNN/ directories and scores them strictly through
tools/re/verify-ui4-multiframe.py (L1-L4 + negative controls).
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any

import numpy as np
from PIL import Image

REPO_ROOT = Path(__file__).resolve().parents[1]
VERIFY_SCRIPT = REPO_ROOT / "tools" / "re" / "verify-ui4-multiframe.py"
RENDER_TEST_SCRIPT = REPO_ROOT / "tools" / "run-fm4-render-test.py"


def _rgb_over_black_to_active_rgba(im: Image.Image, threshold: int = 5) -> Image.Image:
    rgb = np.asarray(im.convert("RGB"), dtype=np.uint8)
    peak = np.max(rgb, axis=2).astype(np.int16)
    alpha = np.where(peak > threshold, np.clip(peak - threshold, 1, 255), 0).astype(np.uint8)
    return Image.fromarray(np.dstack([rgb, alpha]), mode="RGBA")


def _load_native_stats_jsonl(native_oracle_dir: Path) -> dict[int, dict[str, Any]]:
    stats_by_frame: dict[int, dict[str, Any]] = {}
    jsonl = native_oracle_dir / "native_ui4_stats.jsonl"
    if not jsonl.is_file():
        return stats_by_frame
    for line in jsonl.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            row = json.loads(line)
        except json.JSONDecodeError:
            continue
        if "frame" in row:
            stats_by_frame[int(row["frame"])] = row
    return stats_by_frame


def _load_capture_frame_map(run_out: Path) -> dict[str, int]:
    """Map PPM filename -> output frame ordinal from result.json if available."""
    out: dict[str, int] = {}
    res_json = run_out / "result.json"
    if not res_json.is_file():
        return out
    try:
        data = json.loads(res_json.read_text(encoding="utf-8"))
    except json.JSONDecodeError:
        return out
    for cap in data.get("captures", []):
        f = cap.get("file")
        fr = cap.get("frame")
        if f and fr is not None:
            out[Path(f).name] = int(fr)
    return out


def _find_ui4_stream(ui4_dump_dir: Path, cap_frame: int | None, idx: int) -> dict[str, Any]:
    candidates: list[Path] = []
    if cap_frame is not None:
        candidates.append(ui4_dump_dir / f"frame_{cap_frame:04d}" / "xenos_ui4_stream.json")
        candidates.append(ui4_dump_dir / f"frame_{cap_frame}" / "xenos_ui4_stream.json")
    candidates.append(ui4_dump_dir / f"frame_{idx:04d}" / "xenos_ui4_stream.json")
    for c in candidates:
        if c.is_file():
            return json.loads(c.read_text(encoding="utf-8"))
    # Fallback: pick nearest dumped frame with draws if capture frame was slightly offset.
    if cap_frame is not None and ui4_dump_dir.is_dir():
        best: tuple[int, Path] | None = None
        for d in ui4_dump_dir.iterdir():
            if not d.is_dir() or not d.name.startswith("frame_"):
                continue
            try:
                fn = int(d.name.split("_", 1)[1])
            except ValueError:
                continue
            sf = d / "xenos_ui4_stream.json"
            if sf.is_file():
                dist = abs(fn - cap_frame)
                if best is None or dist < best[0]:
                    best = (dist, sf)
        if best is not None:
            return json.loads(best[1].read_text(encoding="utf-8"))
    return {"frame": cap_frame if cap_frame is not None else idx, "draws": [], "passes": []}


def assemble_paired_frames(
    run_out: Path,
    ui4_dump_dir: Path,
    native_oracle_dir: Path,
    pair_out: Path,
) -> int:
    """Pair compare=5 side-by-side PPMs + stream JSONs into frame_NNNN/ dirs."""
    pair_out.mkdir(parents=True, exist_ok=True)
    native_stats = _load_native_stats_jsonl(native_oracle_dir)
    cap_frames = _load_capture_frame_map(run_out)
    ppms = sorted(p for p in run_out.glob("*.ppm") if not p.name.endswith("-presented.ppm"))
    count = 0
    for idx, ppm in enumerate(ppms):
        im = Image.open(ppm).convert("RGB")
        w, h = im.size
        if w < 64 or (w % 2) != 0:
            raise ValueError(f"{ppm}: expected even side-by-side width, got {w}x{h}")
        half = w // 2
        x_im = _rgb_over_black_to_active_rgba(im.crop((0, 0, half, h)))
        n_im = _rgb_over_black_to_active_rgba(im.crop((half, 0, w, h)))
        fdir = pair_out / f"frame_{idx:04d}"
        fdir.mkdir(parents=True, exist_ok=True)
        x_im.save(fdir / "xenos_ui.png")
        n_im.save(fdir / "native_ui.png")

        cap_frame = cap_frames.get(ppm.name)
        x_stream = _find_ui4_stream(ui4_dump_dir, cap_frame, idx)
        n_stream = json.loads(json.dumps(x_stream))
        stat_key = cap_frame if (cap_frame is not None and cap_frame in native_stats) else idx
        if stat_key in native_stats:
            n_stream["native_stats"] = native_stats[stat_key]
        (fdir / "xenos_ui4_stream.json").write_text(json.dumps(x_stream, indent=2), encoding="utf-8")
        (fdir / "native_ui4_stream.json").write_text(json.dumps(n_stream, indent=2), encoding="utf-8")
        count += 1
    return count


def run_offline_self_test() -> int:
    proc = subprocess.run(
        [sys.executable, str(VERIFY_SCRIPT), "--self-test", "--negative-control"],
        capture_output=True,
        text=True,
        check=False,
    )
    if proc.returncode != 0:
        print(proc.stdout)
        print(proc.stderr, file=sys.stderr)
        return proc.returncode
    # Also test assemble_paired_frames on synthetic SBS PPM + missing-frame negative control
    with tempfile.TemporaryDirectory(prefix="crimson_ui4_oracle_test_") as td:
        root = Path(td)
        run_out = root / "run"
        run_out.mkdir()
        img = np.zeros((72, 256, 3), dtype=np.uint8)
        img[10:40, 10:60] = (220, 40, 50)
        img[10:40, 128 + 10 : 128 + 60] = (220, 40, 50)
        Image.fromarray(img, mode="RGB").save(run_out / "01_hud.ppm")
        n = assemble_paired_frames(run_out, root / "ui4", root / "native", root / "pairs")
        assert n == 1, f"expected 1 pair, got {n}"
        assert (root / "pairs" / "frame_0000" / "xenos_ui.png").is_file()
        assert (root / "pairs" / "frame_0000" / "native_ui.png").is_file()
    print("run-ui4-multiframe-oracle.py --offline-self-test: PASS")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="FM4 Anark UI4 multi-frame lockstep oracle runner.")
    ap.add_argument("--offline-self-test", action="store_true")
    ap.add_argument("--scenario", type=Path, default=None)
    ap.add_argument("--state-root", type=Path, default=None)
    ap.add_argument("--build-dir", type=Path, default=Path("out/build/win-amd64-release"))
    ap.add_argument("--out-dir", type=Path, default=Path(".local/parity-work/ui4_multiframe_oracle"))
    ap.add_argument("--timeout", type=int, default=300)
    args = ap.parse_args()

    if args.offline_self_test:
        return run_offline_self_test()
    if not args.scenario or not args.state_root:
        ap.error("--scenario and --state-root are required unless --offline-self-test is passed")

    out_dir = args.out_dir.resolve()
    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    run_out = out_dir / "run"
    ui4_dump = out_dir / "ui4_dump"
    native_oracle = out_dir / "native_ui4_oracle"
    pairs_dir = out_dir / "pairs"
    ui4_dump.mkdir(parents=True, exist_ok=True)
    native_oracle.mkdir(parents=True, exist_ok=True)

    env = dict(os.environ)
    env["SHIFT_UI4_ORACLE_DUMP_DIR"] = str(native_oracle)
    cmd = [
        sys.executable,
        str(RENDER_TEST_SCRIPT),
        str(args.scenario.resolve()),
        "--state-root",
        str(args.state_root.resolve()),
        "--build-directory",
        str(args.build_dir.resolve()),
        "--output",
        str(run_out),
        "--timeout",
        str(args.timeout),
        "--game-argument=--crimson_native_renderer=native",
        "--game-argument=--crimson_native_renderer_quality=4",
        "--game-argument=--crimson_native_renderer_compare=5",
        "--game-argument=--crimson_ui4_passive_capture=true",
        f"--game-argument=--crimson_ui4_dump_dir={ui4_dump}",
    ]
    proc = subprocess.run(cmd, cwd=str(REPO_ROOT), env=env, check=False)
    if proc.returncode != 0:
        return proc.returncode

    n_pairs = assemble_paired_frames(run_out, ui4_dump, native_oracle, pairs_dir)
    if n_pairs == 0:
        print("error: zero paired UI4 frames assembled", file=sys.stderr)
        return 1

    report_path = out_dir / "ui4_oracle_report.json"
    vproc = subprocess.run(
        [sys.executable, str(VERIFY_SCRIPT), "--capture-dir", str(pairs_dir), "--out-json", str(report_path)],
        check=False,
    )
    return vproc.returncode


if __name__ == "__main__":
    raise SystemExit(main())
