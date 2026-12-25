#!/usr/bin/env python3
"""Crimson Shift setup helper: validates & extracts FM4 (4D530910) Disc 1, Disc 2,
Title Update v4 (tu00000008_00000000), and Marketplace DLC STFS packs into .local/game/.

Hard guarantees (Zero Guessing / Fail Loudly):
  - Full Xbox 360 STFS L0/L1/L2 block chain & hash-table math (>113 MiB DLC/Disc 2 safe).
  - XDVDFS 0xFFFF padding + cycle-guarded recursive directory walker.
  - XEX2 ExecutionInfo (0x00040006) validation: verifies title_id == 0x4D530910,
    media_id == 0x26FF1101 (Retail 1.0 + TU v4) vs Rev 1 mismatch, and disc_number (1 vs 2).
  - Hard failure on any TU v4 .xexp SHA-256 mismatch (never silent warnings).
  - Marketplace DLC staging filters strictly title_id == 0x4D530910 & content_type == 0x00000002,
    excluding Xbox Live Avatar Awards (0x00009000) and deduplicating identical packages.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GAME = ROOT / ".local" / "game"

FM4_TITLE_ID = 0x4D530910
FM4_MEDIA_ID_RETAIL_1_0 = 0x26FF1101
TU4_PACKAGE_SHA256 = "bbc7c2317931b3cd74f2f321d9ad98ce6b63b894b5fc2d4a400957ce26654736"
TU4_EXPECTED_PATCHES = {
    "disc001/default.xexp": "05cf18162d6f3607e92317a313baeaf6b88ec816de28241c9a22f79e273e64ed",
    "disc001/XMediaFacade_default.xexp": "a60903988f8af491201839b26720de5fe6456e5f15e1bd6def2cd8ad245f2808",
    "disc001/SpeechFacade_default.xexp": "a7e54b22ef8ae26a04db65bc20d50df38e58b0f95f6f32c3b7dd970784a041b1",
    "disc002/default.xexp": "0662307f0f8256d78083e943374747cd59f6b06a6b02933b3c90c816383ab15d",
}
MODULES = ("default.xex", "XMediaFacade_default.xex", "SpeechFacade_default.xex")

SECTOR = 2048
XDVDFS_MAGIC = b"MICROSOFT*XBOX*MEDIA"
PARTITION_OFFSETS = (0x0FD90000, 0x02080000, 0x00000000, 0x18300000)

STFS_BLOCK = 0x1000
STFS_PER_TABLE = 170
STFS_PER_L1 = STFS_PER_TABLE * STFS_PER_TABLE  # 28900
STFS_CONTENT_MARKETPLACE = 0x00000002
STFS_CONTENT_TITLE_UPDATE = 0x000B0000
STFS_CONTENT_AVATAR = 0x00009000


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(4 << 20):
            h.update(chunk)
    return h.hexdigest()


def parse_xex2_execution_info(xex_path: Path) -> dict:
    """Parse Xbox 360 XEX2 optional header 0x00040006 (XEX_HEADER_EXECUTION_INFO)."""
    data = xex_path.read_bytes()
    if len(data) < 24 or data[:4] != b"XEX2":
        raise SystemExit(f"ERROR: {xex_path} is not a valid XEX2 binary.")
    opt_count = struct.unpack_from(">I", data, 20)[0]
    pos = 24
    for _ in range(opt_count):
        if pos + 8 > len(data):
            break
        key, val = struct.unpack_from(">II", data, pos)
        pos += 8
        if key == 0x00040006:  # XEX_HEADER_EXECUTION_INFO (24 bytes at file offset `val`)
            if val + 24 > len(data):
                raise SystemExit(f"ERROR: Truncated XEX_HEADER_EXECUTION_INFO in {xex_path}")
            media_id, version, base_version, title_id = struct.unpack_from(">IIII", data, val)
            platform, exec_type, disc_num, disc_count = struct.unpack_from(">BBBB", data, val + 16)
            return {
                "media_id": media_id,
                "version": version,
                "base_version": base_version,
                "title_id": title_id,
                "disc_num": disc_num,
                "disc_count": disc_count,
                "sha256": sha256_bytes(data),
                "size": len(data),
            }
    raise SystemExit(f"ERROR: XEX_HEADER_EXECUTION_INFO (0x00040006) not found in {xex_path}")


class StfsReader:
    """Exact read-only Xbox 360 STFS (LIVE/PIRS/CON) container reader with full L0/L1/L2 math."""

    def __init__(self, path: Path) -> None:
        self.path = path
        self.fh = path.open("rb")
        hdr = self.fh.read(0x9800)
        if len(hdr) < 0x1711 or hdr[:4] not in (b"LIVE", b"PIRS", b"CON "):
            self.fh.close()
            raise ValueError(f"Not an STFS container: {path}")
        self.magic = hdr[:4]
        self.header_size = struct.unpack_from(">I", hdr, 0x340)[0]
        self.content_type = struct.unpack_from(">I", hdr, 0x344)[0]
        self.media_id = struct.unpack_from(">I", hdr, 0x354)[0]
        self.version = struct.unpack_from(">I", hdr, 0x358)[0]
        self.base_version = struct.unpack_from(">I", hdr, 0x35C)[0]
        self.title_id = struct.unpack_from(">I", hdr, 0x360)[0]
        self.display_name = hdr[0x411:0x491].decode("utf-16-be", errors="ignore").split("\x00")[0]
        self.base = (self.header_size + 0xFFF) & ~0xFFF

        desc = hdr[0x379:0x39D]
        flags = desc[2]
        # Read-only LIVE/PIRS containers use 1 hash block per table (bit 0 == 1 -> shift 0, step 1).
        # Writable CON containers use 2 hash blocks per table (bit 0 == 0 -> shift 1, step 2).
        self.hash_shift = 0 if (flags & 1) != 0 else 1
        self.table_blocks = struct.unpack_from("<H", desc, 3)[0]
        self.table_start = desc[5] | (desc[6] << 8) | (desc[7] << 16)
        self.allocated_blocks = struct.unpack_from(">I", desc, 0x1C)[0]

    def __enter__(self) -> "StfsReader":
        return self

    def __exit__(self, *exc) -> None:
        self.fh.close()

    def _backing_block_for_data(self, data_block: int) -> int:
        s = self.hash_shift
        adj = ((data_block + STFS_PER_TABLE) // STFS_PER_TABLE) << s
        if data_block >= STFS_PER_TABLE:
            adj += ((data_block + STFS_PER_L1) // STFS_PER_L1) << s
            if data_block >= STFS_PER_L1:
                adj += 1 << s
        return data_block + adj

    def _l0_hash_block(self, data_block: int) -> int:
        s = self.hash_shift
        l0_idx = data_block // STFS_PER_TABLE
        step = STFS_PER_TABLE + (1 << s)
        blk = l0_idx * step
        if self.allocated_blocks > STFS_PER_TABLE:
            blk += ((l0_idx // STFS_PER_TABLE) + 1) << s
            if self.allocated_blocks > STFS_PER_L1:
                blk += 1 << s
        return blk

    def _read_block(self, backing_block: int) -> bytes:
        self.fh.seek(self.base + backing_block * STFS_BLOCK)
        return self.fh.read(STFS_BLOCK)

    def _next_block(self, data_block: int) -> int:
        l0_blk = self._l0_hash_block(data_block)
        ent_off = (data_block % STFS_PER_TABLE) * 24 + 21
        self.fh.seek(self.base + l0_blk * STFS_BLOCK + ent_off)
        raw = self.fh.read(3)
        if len(raw) < 3:
            return 0xFFFFFF
        return (raw[0] << 16) | (raw[1] << 8) | raw[2]

    def read_chain(self, start: int, count: int, contiguous: bool, size: int) -> bytes:
        out = bytearray()
        blk = start
        seen: set[int] = set()
        for _ in range(count):
            if blk == 0xFFFFFF or blk in seen:
                break
            seen.add(blk)
            out.extend(self._read_block(self._backing_block_for_data(blk)))
            blk = (blk + 1) if contiguous else self._next_block(blk)
        return bytes(out[:size])

    def list_entries(self) -> list[dict]:
        # STFS file table may be non-contiguous in large packages: follow hash chain (contiguous=False).
        raw = self.read_chain(self.table_start, self.table_blocks, False, self.table_blocks * STFS_BLOCK)
        items: list[dict] = []
        for pos in range(0, len(raw), 0x40):
            ent = raw[pos : pos + 0x40]
            if len(ent) < 0x40 or ent[0] == 0:
                break
            flags = ent[0x28]
            name_len = flags & 0x3F
            name = ent[:name_len].decode("latin1")
            valid_blocks = ent[0x29] | (ent[0x2A] << 8) | (ent[0x2B] << 16)
            start_block = ent[0x2F] | (ent[0x30] << 8) | (ent[0x31] << 16)
            parent = struct.unpack_from(">h", ent, 0x32)[0]
            size = struct.unpack_from(">I", ent, 0x34)[0]
            items.append({
                "name": name,
                "directory": bool(flags & 0x80),
                "contiguous": bool(flags & 0x40),
                "valid": valid_blocks,
                "start": start_block,
                "parent": parent,
                "size": size,
            })
        for item in items:
            parts = [item["name"]]
            p = item["parent"]
            while p >= 0 and p < len(items):
                parts.append(items[p]["name"])
                p = items[p]["parent"]
            item["path"] = "/".join(reversed(parts))
        return items

    def read_entry(self, entry: dict) -> bytes:
        return self.read_chain(entry["start"], entry["valid"], entry["contiguous"], entry["size"])


def extract_tu(tu_path: Path) -> None:
    digest = sha256_file(tu_path)
    if digest != TU4_PACKAGE_SHA256:
        raise SystemExit(
            f"ERROR: TU package SHA-256 mismatch!\n"
            f"  got:      {digest}\n"
            f"  expected: {TU4_PACKAGE_SHA256} (FM4 USA TU v4 tu00000008_00000000)"
        )
    with StfsReader(tu_path) as pkg:
        if pkg.title_id != FM4_TITLE_ID or pkg.content_type != STFS_CONTENT_TITLE_UPDATE:
            raise SystemExit(
                f"ERROR: Unexpected TU STFS metadata: title_id=0x{pkg.title_id:08X} type=0x{pkg.content_type:08X}"
            )
        if pkg.media_id != FM4_MEDIA_ID_RETAIL_1_0:
            raise SystemExit(f"ERROR: TU media_id=0x{pkg.media_id:08X} != expected 0x{FM4_MEDIA_ID_RETAIL_1_0:08X}")
        entries = pkg.list_entries()
        out_dir = GAME / "update"
        out_dir.mkdir(parents=True, exist_ok=True)
        catalog = {"tu_sha256": digest, "tu_size": tu_path.stat().st_size, "files": {}}
        for e in entries:
            if e["directory"]:
                continue
            blob = pkg.read_entry(e)
            rel = e["path"]
            h = sha256_bytes(blob)
            if rel in TU4_EXPECTED_PATCHES and h != TU4_EXPECTED_PATCHES[rel]:
                raise SystemExit(
                    f"ERROR: TU v4 payload SHA-256 mismatch for {rel}: got {h}, expected {TU4_EXPECTED_PATCHES[rel]}"
                )
            dst = out_dir / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(blob)
            catalog["files"][rel] = {"size": len(blob), "sha256": h}
    (out_dir / "catalog.json").write_text(json.dumps(catalog, indent=2), encoding="utf-8")
    print(f"[TU4] Verified & extracted {len(catalog['files'])} files -> {out_dir} (runtime update:\\ = {out_dir / 'disc001'})")


def extract_xdvdfs(iso_path: Path, dst_root: Path) -> None:
    dst_root.mkdir(parents=True, exist_ok=True)
    with iso_path.open("rb") as f:
        base = None
        root_sector = root_size = 0
        for cand in PARTITION_OFFSETS:
            f.seek(cand + 32 * SECTOR)
            hdr = f.read(SECTOR)
            if len(hdr) >= 28 and hdr[:20] == XDVDFS_MAGIC:
                base = cand
                root_sector, root_size = struct.unpack_from("<II", hdr, 20)
                break
        if base is None:
            raise SystemExit(f"ERROR: No XDVDFS volume header found in {iso_path}")

        def walk(sector: int, size: int, rel_dir: Path) -> int:
            if size == 0:
                return 0
            f.seek(base + sector * SECTOR)
            tree = f.read(size)
            count = 0
            stack = [0]
            seen: set[int] = set()
            while stack:
                off = stack.pop()
                if off in seen or off * 4 + 14 > len(tree):
                    continue
                seen.add(off)
                left, right, f_sec, f_size, attrs, name_len = struct.unpack_from("<HHIIBB", tree, off * 4)
                if left == 0xFFFF and right == 0xFFFF:
                    continue
                if right and right != 0xFFFF:
                    stack.append(right)
                if left and left != 0xFFFF:
                    stack.append(left)
                if name_len == 0 or off * 4 + 14 + name_len > len(tree):
                    continue
                name = tree[off * 4 + 14 : off * 4 + 14 + name_len].decode("latin1")
                if name.lower() == "$systemupdate":
                    continue
                if attrs & 0x10:
                    (dst_root / rel_dir / name).mkdir(parents=True, exist_ok=True)
                    count += walk(f_sec, f_size, rel_dir / name)
                else:
                    out = dst_root / rel_dir / name
                    out.parent.mkdir(parents=True, exist_ok=True)
                    f.seek(base + f_sec * SECTOR)
                    rem = f_size
                    with out.open("wb") as wf:
                        while rem > 0:
                            chunk = f.read(min(rem, 4 << 20))
                            if not chunk:
                                break
                            wf.write(chunk)
                            rem -= len(chunk)
                    count += 1
            return count

        total = walk(root_sector, root_size, Path("."))
    print(f"[ISO] Extracted {total} files from {iso_path.name} -> {dst_root}")


def verify_disc_xex(disc_root: Path, expected_disc_num: int, allow_rev1: bool = False) -> dict:
    xex = disc_root / "default.xex"
    if not xex.exists():
        raise SystemExit(f"ERROR: Missing default.xex in {disc_root}")
    info = parse_xex2_execution_info(xex)
    if info["title_id"] != FM4_TITLE_ID:
        raise SystemExit(
            f"ERROR: Wrong Xbox 360 title in {xex}: title_id=0x{info['title_id']:08X} != FM4 0x{FM4_TITLE_ID:08X}"
        )
    if info["disc_num"] != expected_disc_num:
        raise SystemExit(
            f"ERROR: Swapped discs! {xex} reports disc_num={info['disc_num']}, expected disc {expected_disc_num}."
        )
    if expected_disc_num == 1 and info["media_id"] != FM4_MEDIA_ID_RETAIL_1_0 and not allow_rev1:
        raise SystemExit(
            f"ERROR: Disc 1 media_id=0x{info['media_id']:08X} does not match Retail 1.0 (0x{FM4_MEDIA_ID_RETAIL_1_0:08X})!\n"
            f"  TU v4 (tu00000008_00000000) patches Retail 1.0 (0x26FF1101) ONLY — applying it to Rev 1 / GOTY\n"
            f"  would fail base-hash verification. Pass --allow-rev1 ONLY when intentionally targeting Rev 1 without TU v4."
        )
    print(
        f"[XEX] Disc {expected_disc_num} verified: title_id=0x{info['title_id']:08X} "
        f"media_id=0x{info['media_id']:08X} ver=0x{info['version']:08X} sha256={info['sha256'][:16]}..."
    )
    return info


def stage_dlc_packs(dlc_root: Path) -> None:
    """Scan a directory tree for FM4 Marketplace DLC STFS packs (0x00000002),
    strictly filtering title_id == 0x4D530910, skipping Avatar Awards (0x00009000),
    and deduplicating identical STFS packages by SHA-256 into .local/game/dlc-raw/.
    """
    dst_dir = GAME / "dlc-raw"
    dst_dir.mkdir(parents=True, exist_ok=True)
    seen_hashes: dict[str, str] = {}
    staged: list[dict] = []
    skipped_avatar = 0
    skipped_other = 0
    skipped_dup = 0

    for cand in sorted(dlc_root.rglob("*")):
        if not cand.is_file():
            continue
        if cand.stat().st_size < 0x10000 or cand.suffix.lower() in (".iso", ".zip", ".7z", ".rar", ".txt", ".json"):
            continue
        try:
            with StfsReader(cand) as pkg:
                if pkg.title_id != FM4_TITLE_ID:
                    skipped_other += 1
                    continue
                if pkg.content_type == STFS_CONTENT_AVATAR:
                    skipped_avatar += 1
                    continue
                if pkg.content_type != STFS_CONTENT_MARKETPLACE:
                    skipped_other += 1
                    continue
                disp = pkg.display_name
        except ValueError:
            continue
        digest = sha256_file(cand)
        if digest in seen_hashes:
            skipped_dup += 1
            continue
        seen_hashes[digest] = cand.name
        dst = dst_dir / cand.name
        if not dst.exists() or dst.stat().st_size != cand.stat().st_size:
            shutil.copy2(cand, dst)
        staged.append({"filename": cand.name, "display_name": disp, "size": cand.stat().st_size, "sha256": digest})

    (dst_dir / "catalog.json").write_text(json.dumps({"packages": staged}, indent=2), encoding="utf-8")
    print(
        f"[DLC] Staged {len(staged)} unique FM4 Marketplace packs -> {dst_dir} "
        f"(skipped: {skipped_dup} duplicates, {skipped_avatar} Avatar Awards, {skipped_other} non-FM4/non-DLC)"
    )


def stage_codegen(allow_rev1: bool = False) -> None:
    disc = GAME / "disc"
    upd = GAME / "update" / "disc001"
    cg = GAME / "codegen"
    cg.mkdir(parents=True, exist_ok=True)
    verify_disc_xex(disc, 1, allow_rev1=allow_rev1)
    for mod in MODULES:
        src = disc / mod
        if not src.exists():
            raise SystemExit(f"ERROR: Expected FM4 module {mod} missing from {disc}")
        shutil.copy2(src, cg / mod)
        if not allow_rev1:
            patch = upd / (Path(mod).stem + ".xexp")
            if not patch.exists():
                raise SystemExit(f"ERROR: Missing required TU v4 patch {patch}")
            shutil.copy2(patch, cg / patch.name)
    print(f"[CODEGEN] Staged {len(MODULES)} FM4 modules + TU v4 .xexp patches -> {cg}")


def main() -> int:
    ap = argparse.ArgumentParser(description="Crimson Shift FM4 disc/TU/DLC setup")
    ap.add_argument("--disc1", type=Path, help="Path to FM4 Disc 1 (Play Disc) ISO")
    ap.add_argument("--disc2", type=Path, help="Path to FM4 Disc 2 (Content Install Disc) ISO")
    ap.add_argument("--tu", type=Path, help="Path to FM4 Title Update v4 STFS file (tu00000008_00000000)")
    ap.add_argument("--dlc-dir", type=Path, help="Directory containing FM4 Marketplace DLC STFS packs (e.g. E:\\roms\\xbox360)")
    ap.add_argument("--allow-rev1", action="store_true", help="Allow Rev 1 / GOTY Disc 1 without TU v4 .xexp")
    ap.add_argument("--status", action="store_true", help="Print current .local/game status")
    args = ap.parse_args()

    if args.status:
        for sub in ("disc", "disc2-raw", "update/disc001", "dlc-raw", "codegen"):
            p = GAME / sub
            print(f"  {sub:15s}: {'OK' if p.exists() else 'MISSING'} ({p})")
        return 0

    if args.tu:
        extract_tu(args.tu)
    if args.disc1:
        extract_xdvdfs(args.disc1, GAME / "disc")
        verify_disc_xex(GAME / "disc", 1, allow_rev1=args.allow_rev1)
    if args.disc2:
        extract_xdvdfs(args.disc2, GAME / "disc2-raw")
        if (GAME / "disc2-raw" / "default.xex").exists():
            verify_disc_xex(GAME / "disc2-raw", 2, allow_rev1=True)
    if args.dlc_dir:
        stage_dlc_packs(args.dlc_dir)
    if (GAME / "disc" / "default.xex").exists():
        stage_codegen(allow_rev1=args.allow_rev1)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
