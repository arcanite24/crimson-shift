#!/usr/bin/env python3
"""Static AOT Retail Audio Inventory for Forza Motorsport 4 (INVENTORY ONLY — NOT behavioral coverage).

Scans retail FM4 audio assets across Disc 1, Disc 2, TU v4, and staged DLCs
(.fev, .fsb, .xma, .xml, .soundscape, plus gamedb.slt audio tables).

IMPORTANT: This script ONLY inventories retail audio assets on disk. Behavioral audio
verification requires live post-mix LUFS/pop/click/XMA-stall audits (`tools/check-fm4-audio-sanity.py`).
"""

from __future__ import annotations

import argparse
import json
import sqlite3
import struct
import zipfile
from collections import Counter
from pathlib import Path
from typing import Any


def inspect_fev_header(data: bytes) -> dict[str, Any]:
    if len(data) < 8 or data[:4] != b"FEV1":
        return {"valid": False}
    ver = struct.unpack_from("<I", data, 4)[0]
    if ver > 0x01000000:
        ver = struct.unpack_from(">I", data, 4)[0]
    return {"valid": True, "version": f"0x{ver:08X}"}


def inspect_fsb_header(data: bytes) -> dict[str, Any]:
    if len(data) < 24 or data[:4] != b"FSB4":
        return {"valid": False, "samples": 0}
    num_samples, _shdr, _dsz, ver, mode = struct.unpack_from("<IIIII", data, 4)
    return {"valid": True, "samples": num_samples, "version": f"0x{ver:08X}", "mode": f"0x{mode:08X}"}


def audit_fm4_audio_inventory(
    disc_root: Path,
    disc2_root: Path | None = None,
    tu_root: Path | None = None,
    dlc_root: Path | None = None,
) -> dict[str, Any]:
    media = disc_root / "Media"
    if not media.is_dir():
        media = disc_root / "media"

    ext_counts: Counter[str] = Counter()
    fev_names: set[str] = set()
    fsb_count = 0
    fsb_total_samples = 0
    xma_count = 0
    soundscape_count = 0
    audio_xml_count = 0

    def scan_dir(root: Path | None) -> None:
        nonlocal fsb_count, fsb_total_samples, xma_count, soundscape_count, audio_xml_count
        if not root or not root.is_dir():
            return
        for p in root.rglob("*"):
            if not p.is_file():
                continue
            ext = p.suffix.lower()
            if ext == ".fev":
                ext_counts[ext] += 1
                fev_names.add(p.name.lower())
            elif ext == ".fsb":
                ext_counts[ext] += 1
                fsb_count += 1
                try:
                    with p.open("rb") as f:
                        info = inspect_fsb_header(f.read(48))
                    fsb_total_samples += int(info.get("samples", 0))
                except OSError:
                    pass
            elif ext in (".xma", ".xma2"):
                ext_counts[ext] += 1
                xma_count += 1
            elif ext == ".soundscape":
                ext_counts[ext] += 1
                soundscape_count += 1
            elif ext == ".xml" and "audio" in p.as_posix().lower():
                audio_xml_count += 1
            elif ext == ".zip":
                try:
                    with zipfile.ZipFile(p, "r") as zf:
                        for name in zf.namelist():
                            lo = name.lower()
                            if lo.endswith(".fev"):
                                fev_names.add(Path(name).name.lower())
                                ext_counts[".fev(zip)"] += 1
                            elif lo.endswith(".fsb"):
                                fsb_count += 1
                                ext_counts[".fsb(zip)"] += 1
                            elif lo.endswith(".soundscape"):
                                soundscape_count += 1
                                ext_counts[".soundscape(zip)"] += 1
                            elif lo.endswith(".xma"):
                                xma_count += 1
                                ext_counts[".xma(zip)"] += 1
                except (OSError, zipfile.BadZipFile):
                    pass

    scan_dir(media)
    scan_dir(disc2_root)
    scan_dir(tu_root)

    # Check gamedb.slt audio tables if present
    gamedb_tables: list[str] = []
    for cand in (media / "DB" / "gamedb.slt", media / "db" / "gamedb.slt"):
        if cand.is_file():
            try:
                con = sqlite3.connect(f"file:{cand}?mode=ro", uri=True)
                cur = con.execute("SELECT name FROM sqlite_master WHERE type='table' ORDER BY name")
                gamedb_tables = [
                    r[0] for r in cur.fetchall()
                    if any(k in r[0].lower() for k in ("audio", "sound", "engine", "exhaust", "music"))
                ]
                con.close()
            except sqlite3.Error:
                pass
            break

    dlc_packages = 0
    if dlc_root and dlc_root.is_dir():
        dlc_packages = sum(1 for p in dlc_root.rglob("*") if p.is_file() and p.stat().st_size > 1024 * 1024)

    return {
        "schema": "crimson-shift.fm4-audio-inventory.v1",
        "disclaimer": "ASSET INVENTORY ONLY — NEVER behavioral audio coverage.",
        "disc1_root": str(disc_root),
        "unique_fev_banks": len(fev_names),
        "fsb_wavebanks": fsb_count,
        "fsb_total_samples": fsb_total_samples,
        "xma_streams": xma_count,
        "soundscape_files": soundscape_count,
        "audio_xml_files": audio_xml_count,
        "gamedb_audio_tables": gamedb_tables,
        "dlc_package_files": dlc_packages,
        "extension_counts": dict(ext_counts.most_common()),
        "fev_banks_sample": sorted(fev_names)[:30],
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="FM4 static retail audio asset inventory (inventory only).")
    ap.add_argument("--disc-root", type=Path, default=Path(".local/game/disc"))
    ap.add_argument("--disc2-root", type=Path, default=Path(".local/game/content"))
    ap.add_argument("--tu-root", type=Path, default=Path(".local/game/update"))
    ap.add_argument("--dlc-root", type=Path, default=Path(".local/game/dlc-raw"))
    ap.add_argument("--out-json", type=Path, default=None)
    args = ap.parse_args()

    report = audit_fm4_audio_inventory(
        args.disc_root.resolve(),
        args.disc2_root.resolve() if args.disc2_root else None,
        args.tu_root.resolve() if args.tu_root else None,
        args.dlc_root.resolve() if args.dlc_root else None,
    )
    if args.out_json:
        args.out_json.parent.mkdir(parents=True, exist_ok=True)
        args.out_json.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
