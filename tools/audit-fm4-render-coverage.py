#!/usr/bin/env python3
"""Static AOT Retail Asset Inventory for Forza Motorsport 4 (INVENTORY ONLY — NOT behavioral coverage).

Scans retail FM4 visual archives across:
  - Disc 1 (<game_root>/Media/)
  - Disc 2 (<game_root>/../content/)
  - TU v4 (<game_root>/../update/disc001/media.zip)
  - Staged DLC packages (<game_root>/../dlc-raw/)

IMPORTANT: This script ONLY inventories retail assets on disk. It NEVER proves that a
shader, parser, or subsystem renders or behaves correctly. Behavioral verification MUST
use structural Xenos-vs-Native oracles (`tools/re/verify-fh1-frame-draws.py` /
`tools/compare-native-renderer.py`) with negative controls.
"""

from __future__ import annotations

import argparse
import json
import os
import zipfile
from collections import Counter
from pathlib import Path
from typing import Any


def classify_fxobj_family(name: str) -> str:
    lo = name.lower()
    if "sky" in lo or "cloud" in lo:
        return "sky_atmosphere"
    if "water" in lo or "lake" in lo or "puddle" in lo:
        return "water"
    if "tree" in lo or "foliage" in lo or "grass" in lo or "crowd" in lo:
        return "vegetation_crowd"
    if "road" in lo or "asphalt" in lo or "curb" in lo or "shldr" in lo or "skid" in lo:
        return "road_surface"
    if "terr" in lo or "blnd" in lo or "projlm" in lo:
        return "terrain_multiblend"
    if "car" in lo or "paint" in lo or "cockpit" in lo or "brake" in lo or "glass" in lo:
        return "vehicle_shader"
    if "emissive" in lo or "glow" in lo or "light" in lo:
        return "emissive_lighting"
    if "opac" in lo or "fade" in lo or "alpha" in lo:
        return "transparent_blend"
    return "opaque_prop_other"


def _inspect_zip(zp: Path) -> dict[str, Any]:
    ext_counts: Counter[str] = Counter()
    fxobjs: list[str] = []
    rmbs: list[str] = []
    carbins: list[str] = []
    try:
        with zipfile.ZipFile(zp, "r") as zf:
            names = zf.namelist()
            for n in names:
                ext = Path(n).suffix.lower() or "<none>"
                ext_counts[ext] += 1
                lo = n.lower()
                if lo.endswith(".fxobj"):
                    fxobjs.append(os.path.basename(n))
                elif lo.endswith(".rmb.bin"):
                    rmbs.append(os.path.basename(n))
                elif lo.endswith(".carbin"):
                    carbins.append(os.path.basename(n))
        return {
            "entries": len(names),
            "extensions": dict(ext_counts.most_common(12)),
            "fxobj_count": len(fxobjs),
            "rmb_count": len(rmbs),
            "carbin_count": len(carbins),
            "fxobjs": fxobjs,
        }
    except (OSError, zipfile.BadZipFile) as exc:
        return {"entries": 0, "error": str(exc), "fxobj_count": 0, "rmb_count": 0, "carbin_count": 0, "fxobjs": []}


def audit_fm4_render_inventory(
    disc_root: Path,
    disc2_root: Path | None = None,
    tu_root: Path | None = None,
    dlc_root: Path | None = None,
) -> dict[str, Any]:
    media = disc_root / "Media"
    if not media.is_dir():
        media = disc_root / "media"

    tracks_inventory: dict[str, dict[str, Any]] = {}
    core_archives: dict[str, dict[str, Any]] = {}
    fxobj_families: Counter[str] = Counter()
    total_fxobjs = 0
    total_rmbs = 0
    loose_carbins = 0
    zip_carbins = 0

    # 1. Disc 1 tracks
    tracks_dir = media / "Tracks" if (media / "Tracks").is_dir() else media / "tracks"
    if tracks_dir.is_dir():
        for td in sorted(p for p in tracks_dir.iterdir() if p.is_dir()):
            zips = sorted(td.glob("*.zip"))
            t_rmb = 0
            t_fx = 0
            for zp in zips:
                info = _inspect_zip(zp)
                t_rmb += info["rmb_count"]
                t_fx += info["fxobj_count"]
                for fx in info["fxobjs"]:
                    fxobj_families[classify_fxobj_family(fx)] += 1
            loose_rmb = len(list(td.rglob("*.rmb.bin")))
            loose_fx = list(td.rglob("*.fxobj"))
            for fx in loose_fx:
                fxobj_families[classify_fxobj_family(fx.name)] += 1
            t_rmb += loose_rmb
            t_fx += len(loose_fx)
            total_rmbs += t_rmb
            total_fxobjs += t_fx
            tracks_inventory[td.name] = {
                "zip_count": len(zips),
                "rmb_count": t_rmb,
                "fxobj_count": t_fx,
                "status": "INVENTORIED_UNVERIFIED",
            }

    # 2. Core Media zips & loose shaders/cars
    if media.is_dir():
        for zp in sorted(media.glob("*.zip")):
            info = _inspect_zip(zp)
            core_archives[zp.name] = {
                "entries": info["entries"],
                "fxobj_count": info["fxobj_count"],
                "rmb_count": info["rmb_count"],
                "carbin_count": info["carbin_count"],
                "extensions": info.get("extensions", {}),
            }
            total_fxobjs += info["fxobj_count"]
            total_rmbs += info["rmb_count"]
            zip_carbins += info["carbin_count"]
            for fx in info["fxobjs"]:
                fxobj_families[classify_fxobj_family(fx)] += 1

        cars_dir = media / "Cars" if (media / "Cars").is_dir() else media / "cars"
        if cars_dir.is_dir():
            for p in cars_dir.rglob("*.carbin"):
                loose_carbins += 1
            for zp in cars_dir.rglob("*.zip"):
                info = _inspect_zip(zp)
                zip_carbins += info["carbin_count"]

        shaders_dir = media / "Shaders" if (media / "Shaders").is_dir() else media / "shaders"
        if shaders_dir.is_dir():
            for fx in shaders_dir.rglob("*.fxobj"):
                total_fxobjs += 1
                fxobj_families[classify_fxobj_family(fx.name)] += 1

    # 3. Disc 2, TU v4, DLC census
    disc2_files = 0
    disc2_carbins = 0
    if disc2_root and disc2_root.is_dir():
        for p in disc2_root.rglob("*"):
            if p.is_file():
                disc2_files += 1
                if p.suffix.lower() == ".carbin":
                    disc2_carbins += 1
                elif p.suffix.lower() == ".zip":
                    info = _inspect_zip(p)
                    disc2_carbins += info["carbin_count"]
                    total_rmbs += info["rmb_count"]
                    total_fxobjs += info["fxobj_count"]

    tu_entries = 0
    if tu_root and tu_root.is_dir():
        for mz in sorted(tu_root.rglob("media.zip")):
            info = _inspect_zip(mz)
            tu_entries += info["entries"]
            total_fxobjs += info["fxobj_count"]
            total_rmbs += info["rmb_count"]

    dlc_packages = 0
    if dlc_root and dlc_root.is_dir():
        dlc_packages = sum(1 for p in dlc_root.rglob("*") if p.is_file() and p.stat().st_size > 1024 * 1024)

    return {
        "schema": "crimson-shift.fm4-render-inventory.v1",
        "disclaimer": "ASSET INVENTORY ONLY — NEVER behavioral or visual parity coverage.",
        "disc1_root": str(disc_root),
        "tracks_count": len(tracks_inventory),
        "core_archives_count": len(core_archives),
        "total_rmb_files": total_rmbs,
        "total_fxobj_files": total_fxobjs,
        "carbin_count": loose_carbins + zip_carbins + disc2_carbins,
        "disc2_files": disc2_files,
        "disc2_carbins": disc2_carbins,
        "tu4_media_zip_entries": tu_entries,
        "dlc_package_files": dlc_packages,
        "fxobj_families": dict(fxobj_families.most_common()),
        "core_archives": core_archives,
        "tracks": tracks_inventory,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="FM4 static retail render asset inventory (inventory only).")
    ap.add_argument("--disc-root", type=Path, default=Path(".local/game/disc"))
    ap.add_argument("--disc2-root", type=Path, default=Path(".local/game/content"))
    ap.add_argument("--tu-root", type=Path, default=Path(".local/game/update"))
    ap.add_argument("--dlc-root", type=Path, default=Path(".local/game/dlc-raw"))
    ap.add_argument("--out-json", type=Path, default=None)
    args = ap.parse_args()

    report = audit_fm4_render_inventory(
        args.disc_root.resolve(),
        args.disc2_root.resolve() if args.disc2_root else None,
        args.tu_root.resolve() if args.tu_root else None,
        args.dlc_root.resolve() if args.dlc_root else None,
    )
    if args.out_json:
        args.out_json.parent.mkdir(parents=True, exist_ok=True)
        args.out_json.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    summary = {k: v for k, v in report.items() if k not in ("tracks", "core_archives")}
    print(json.dumps(summary, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
