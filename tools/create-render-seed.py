#!/usr/bin/env python3
"""Snapshot an FM4 preview save into a read-only pinned render-test seed.

Copies `user` and `config` (plus any FM4 shader catalogs in `cache/`) from a
source state directory into `.local/seeds/<name>` with SHA-256 verification
in `seed.json`. The source is only ever read.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path

OPTIONAL_CATALOGS = (
    "fm4-native-shaders-v2.bin",
    "fm4-native-pipelines-v1.bin",
    "fm4-gpu-prewarm-v3.txt",
)
SEED_ROOT = Path(".local/seeds")


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest().upper()


def game_running() -> bool:
    if sys.platform != "win32":
        return False
    listing = subprocess.run(
        ["tasklist", "/FI", "IMAGENAME eq crimson_shift.exe", "/NH"],
        capture_output=True,
        text=True,
        check=False,
    )
    return "crimson_shift.exe" in listing.stdout


def create_seed(source: Path, destination: Path, note: str = "") -> dict:
    source = source.resolve()
    user_src = source / "user" if (source / "user").is_dir() else source
    if not user_src.is_dir():
        raise ValueError(f"missing user directory under {source}")
    profiles = sorted(
        p for p in user_src.rglob("*")
        if p.is_file() and ("forzaprofile" in p.name.lower() or p.parent.name.lower() == "4d530910")
    )
    if destination.exists():
        raise ValueError(f"refusing to overwrite existing seed: {destination}")

    destination.mkdir(parents=True)
    try:
        shutil.copytree(
            user_src,
            destination / "user",
            ignore=shutil.ignore_patterns("backups", "crashes", "logs", "photos", "*.lock"),
        )
        if (source / "config").is_dir():
            shutil.copytree(source / "config", destination / "config")
        copied_catalogs: dict[str, str] = {}
        if (source / "cache").is_dir():
            for name in OPTIONAL_CATALOGS:
                src_cat = source / "cache" / name
                if src_cat.is_file():
                    (destination / "cache").mkdir(exist_ok=True)
                    dst_cat = destination / "cache" / name
                    shutil.copy2(src_cat, dst_cat)
                    copied_catalogs[name] = sha256(dst_cat)
        manifest = {
            "schema": "crimson-shift.render-seed.v1",
            "title_id": "4D530910",
            "created_utc": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "source": str(source),
            "note": note,
            "profiles": {
                str(p.relative_to(user_src)).replace("\\", "/"): sha256(p)
                for p in profiles[:32]
            },
            "catalogs": copied_catalogs,
        }
        for rel, digest in manifest["profiles"].items():
            copied = destination / "user" / rel
            if copied.is_file() and sha256(copied) != digest:
                raise RuntimeError(f"profile changed while copying: {rel}")
        (destination / "seed.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    except BaseException:
        shutil.rmtree(destination, ignore_errors=True)
        raise
    return manifest


def main() -> int:
    ap = argparse.ArgumentParser(description="Create a pinned FM4 render-test seed.")
    ap.add_argument("name", help="Seed directory name under --seed-root")
    ap.add_argument("--source", type=Path, default=Path(".local/user"))
    ap.add_argument("--seed-root", type=Path, default=SEED_ROOT)
    ap.add_argument("--note", default="")
    args = ap.parse_args()
    if game_running():
        print("error: crimson_shift.exe is currently running; close it before snapshotting a seed", file=sys.stderr)
        return 1
    dest = (args.seed_root / args.name).resolve()
    manifest = create_seed(args.source, dest, args.note)
    print(json.dumps(manifest, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
