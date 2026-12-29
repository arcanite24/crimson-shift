#!/usr/bin/env python3
"""Replay a recorded FM4 frame dump offline and compare its front buffer.

A dump comes from a run with `--fh1_frame_dump_frame=<frame>` and
`--fh1_frame_dump_path=<file>`. Launches crimson_shift with the title suspended
(`--fh1_frame_replay`), executes the recorded packets, and writes
`<dump>.replay.json` + `<dump>.replay.bin`. With `--write-golden` or an existing
`<dump>.native.golden.bin`, verifies exact front-buffer determinism.
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import shutil
import subprocess
import sys
from pathlib import Path


def load_runner():
    path = Path(__file__).with_name("run-fm4-render-test.py")
    spec = importlib.util.spec_from_file_location("run_fm4_render_test", path)
    module = importlib.util.module_from_spec(spec)
    assert spec and spec.loader
    spec.loader.exec_module(module)
    return module


def replay(args: argparse.Namespace) -> dict[str, object]:
    runner = load_runner()
    dump = args.dump.resolve()
    if not dump.is_file():
        raise ValueError(f"missing frame dump: {dump}")
    result_path = Path(str(dump) + ".replay.json")
    result_bin = Path(str(dump) + ".replay.bin")
    for stale in (result_path, result_bin):
        stale.unlink(missing_ok=True)
    state = args.work.resolve()
    user_root = runner.prepare_isolated_state(args.state_root.resolve(), state)
    if args.shader_pack:
        subprocess.run(
            [
                sys.executable,
                str(Path(__file__).with_name("native-shader-pack.py")),
                "stage",
                str(args.shader_pack.resolve()),
                "--state-root",
                str(user_root),
            ],
            capture_output=True,
            text=True,
            check=True,
        )
    repo_root = Path(__file__).resolve().parents[1]
    build_dir = (
        args.build_directory.resolve()
        if getattr(args, "build_directory", None)
        else (repo_root / "out/build" / f"win-amd64-{(args.configuration or 'Release').lower()}").resolve()
    )
    exe = build_dir / ("crimson_shift.exe" if sys.platform == "win32" else "crimson_shift")
    disc = (getattr(args, "game_root", None) or (repo_root / ".local/game/disc")).resolve()
    upd = disc.parent / "update" / "disc001"
    logs_dir = user_root / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)
    cmd = [
        str(exe),
        f"--game_data_root={disc}",
        f"--user_data_root={user_root}",
        "--xex_apply_patches=true",
        "--xam_xstudio_request_unsupported=true",
        "--gpu_backend=vulkan",
        f"--fh1_frame_replay={dump}",
        "--async_shader_compilation=false",
        "--gpu_record_thread=false",
        f"--log_file={logs_dir / 'runtime.log'}",
        f"--perf_log_csv={logs_dir / 'perf.perf.csv'}",
    ]
    if upd.is_dir():
        cmd.insert(3, f"--update_data_root={upd}")
    if getattr(args, "hidden", False):
        cmd.append("--headless_hidden_window=true")
    cmd.extend(args.game_argument or [])

    proc = subprocess.run(cmd, cwd=str(build_dir), capture_output=True, text=True, timeout=args.timeout + 60, check=False)
    if not result_path.is_file():
        raise RuntimeError(f"replay wrote no result ({proc.returncode}):\n{proc.stdout}\n{proc.stderr}")
    result = json.loads(result_path.read_text(encoding="utf-8"))
    if proc.returncode:
        result["failure"] = f"replay process exited with code {proc.returncode}"
        return result
    if args.max_differing_words is not None and result.get("differing_words", 0) > args.max_differing_words:
        result["failure"] = "front buffer differs from the recording"
    golden = Path(f"{dump}.native.golden.bin")
    actual = result_bin.read_bytes() if result_bin.is_file() else b""
    if args.write_golden:
        golden.write_bytes(actual)
        result["golden"] = "written"
    elif golden.is_file():
        expected = golden.read_bytes()
        differing = sum(1 for i in range(0, min(len(actual), len(expected)), 4) if actual[i : i + 4] != expected[i : i + 4])
        differing += abs(len(actual) - len(expected)) // 4
        result["golden_differing_words"] = differing
        if differing:
            result["failure"] = "front buffer differs from the golden replay"
    return result


def main() -> int:
    ap = argparse.ArgumentParser(description="Replay one recorded FM4 frame dump.")
    ap.add_argument("dump", type=Path)
    ap.add_argument("--state-root", type=Path, required=True)
    ap.add_argument("--work", type=Path, default=Path(".local/parity-work/replay-state"))
    ap.add_argument("--shader-pack", type=Path, default=None)
    ap.add_argument("--configuration", default="Release")
    ap.add_argument("--build-directory", type=Path, default=None)
    ap.add_argument("--game-root", type=Path, default=None)
    ap.add_argument("--hidden", action="store_true")
    ap.add_argument("--timeout", type=int, default=300)
    ap.add_argument("--max-differing-words", type=int, default=None)
    ap.add_argument("--write-golden", action="store_true")
    ap.add_argument("--game-argument", action="append", default=[])
    args = ap.parse_args()
    res = replay(args)
    print(json.dumps(res, indent=2))
    return 1 if "failure" in res else 0


if __name__ == "__main__":
    raise SystemExit(main())
