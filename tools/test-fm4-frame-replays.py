#!/usr/bin/env python3
"""Replay every FM4 frame dump in a directory against its golden replay."""

from __future__ import annotations

import argparse
import importlib.util
import json
import sys
from pathlib import Path


def load_replay():
    path = Path(__file__).with_name("replay-fm4-frame.py")
    spec = importlib.util.spec_from_file_location("replay_fm4_frame", path)
    module = importlib.util.module_from_spec(spec)
    assert spec and spec.loader
    spec.loader.exec_module(module)
    return module


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("directory", type=Path)
    ap.add_argument("--state-root", type=Path, required=True)
    ap.add_argument("--shader-pack", type=Path, default=None)
    ap.add_argument("--configuration", default="Release")
    ap.add_argument("--build-directory", type=Path, default=None)
    ap.add_argument("--game-argument", action="append", default=[])
    ap.add_argument("--timeout", type=int, default=300)
    ap.add_argument("--write-golden", action="store_true")
    args = ap.parse_args()

    replay_mod = load_replay()
    dumps = sorted(args.directory.glob("*.fh1frame"))
    if not dumps:
        print(f"error: no frame dumps in {args.directory}", file=sys.stderr)
        return 1
    failures = 0
    for dump in dumps:
        opts = argparse.Namespace(
            dump=dump,
            state_root=args.state_root,
            work=Path(".local/parity-work/replay-state"),
            shader_pack=args.shader_pack,
            configuration=args.configuration,
            build_directory=args.build_directory,
            game_root=None,
            hidden=True,
            timeout=args.timeout,
            max_differing_words=None,
            write_golden=args.write_golden,
            game_argument=args.game_argument,
        )
        try:
            result = replay_mod.replay(opts)
        except (OSError, ValueError, RuntimeError) as exc:
            result = {"failure": str(exc)}
        if not args.write_golden and "golden_differing_words" not in result:
            result.setdefault("failure", "no golden replay")
        failures += int("failure" in result)
        print(json.dumps({"dump": dump.name, **result}))
    print(f"{len(dumps) - failures}/{len(dumps)} frame replays passed")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
