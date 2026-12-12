#!/usr/bin/env python3
"""Xbox 360 STFS (LIVE/PIRS/CON) package inspector and extractor.

Python port of the read-only STFS reader in saulob/hard-corps-uprising-recompiled
(src/stfs.cpp, GPL-2.0-only). Supports the read-only package layout used by XBLA
titles and Marketplace DLC (one hash table per level, consecutive file blocks).

Usage:
  python tools/stfs_extract.py info    <package>
  python tools/stfs_extract.py list    <package>
  python tools/stfs_extract.py extract <package> <out_dir>
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import sys
import zlib
from dataclasses import dataclass, field
from pathlib import Path, PurePosixPath

BLOCK = 0x1000
BLOCKS_PER_HASH_TABLE = 0xAA
BLOCKS_PER_LEVEL = (0xAA, 0x70E4, 0x4AF768)
LAST_BLOCK = 0xFFFFFF
HEADER_BYTES = 0x400
ENTRY_BYTES = 0x40
MAX_NAME = 0x28
ROOT_PARENT = 0xFFFF
FLAG_CONSECUTIVE = 0x40
FLAG_DIRECTORY = 0x80
MAGICS = (b"LIVE", b"PIRS", b"CON ")
UNSAFE_CHARS = set('\\/:*?"<>|')


def be32(b: bytes, o: int) -> int:
    return struct.unpack_from(">I", b, o)[0]


def be16(b: bytes, o: int) -> int:
    return struct.unpack_from(">H", b, o)[0]


def le24(b: bytes, o: int) -> int:
    return b[o] | b[o + 1] << 8 | b[o + 2] << 16


def le16(b: bytes, o: int) -> int:
    return b[o] | b[o + 1] << 8


def is_safe_name(name: str) -> bool:
    if not name or name in (".", ".."):
        return False
    if any(ord(c) < 0x20 or ord(c) >= 0x7F or c in UNSAFE_CHARS for c in name):
        return False
    if name[-1] in " .":
        return False
    stem = name.split(".", 1)[0].rstrip(" ").upper()
    if stem in ("CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"):
        return False
    if len(stem) == 4 and stem[:3] in ("COM", "LPT") and stem[3] in "123456789":
        return False
    return True


@dataclass
class Entry:
    path: str
    directory: bool
    start_block: int = 0
    size: int = 0


@dataclass
class Package:
    path: Path
    header: bytes = b""
    file_size: int = 0
    base: int = 0
    entries: list[Entry] = field(default_factory=list)

    # ---- header -------------------------------------------------------
    def open(self) -> None:
        self.file_size = self.path.stat().st_size
        with self.path.open("rb") as f:
            self.header = f.read(HEADER_BYTES)
        if len(self.header) < HEADER_BYTES or self.header[:4] not in MAGICS:
            raise ValueError("missing STFS header")

    @property
    def magic(self) -> str:
        return self.header[:4].decode("ascii").strip()

    @property
    def title_id(self) -> int:
        return be32(self.header, 0x360)

    @property
    def content_type(self) -> int:
        return be32(self.header, 0x344)

    @property
    def media_id(self) -> int:
        return be32(self.header, 0x354)

    @property
    def version(self) -> int:
        return be32(self.header, 0x358)

    @property
    def content_id(self) -> str:
        return self.header[0x32C:0x32C + 0x14].hex().upper()

    @property
    def license_mask(self) -> int:
        mask = 0
        for i in range(0x10):
            e = 0x22C + i * 0x10
            if be32(self.header, e + 12) != 0:
                mask |= be32(self.header, e + 8)
        return mask

    def display_name(self) -> str:
        with self.path.open("rb") as f:
            f.seek(0x411)
            raw = f.read(0x100)
        chars = []
        for i in range(0, len(raw) - 1, 2):
            c = raw[i] << 8 | raw[i + 1]
            if c == 0:
                break
            chars.append(chr(c))
        return "".join(chars)

    # ---- layout -------------------------------------------------------
    def block_offset(self, block: int) -> int:
        index = block
        for level in BLOCKS_PER_LEVEL:
            index += (block + level) // level
            if block < level:
                break
        return self.base + index * BLOCK

    def load_files(self) -> None:
        h = self.header
        self.base = (be32(h, 0x340) + 0xFFF) & ~0xFFF
        if not (0x1000 <= self.base <= 0x100000):
            raise ValueError("invalid header size")
        if h[0x379] != 0x24:
            raise ValueError("unknown volume descriptor")
        if not (h[0x37B] & 1):
            raise ValueError("read/write package layout (unsupported)")
        table_blocks = le16(h, 0x37C)
        first_block = le24(h, 0x37E)
        per_block = BLOCK // ENTRY_BYTES
        if table_blocks == 0 or table_blocks * per_block > 0x40000:
            raise ValueError("invalid file table size")

        table = bytearray()
        with self.path.open("rb") as f:
            for i in range(table_blocks):
                f.seek(self.block_offset(first_block + i))
                chunk = f.read(BLOCK)
                if len(chunk) != BLOCK:
                    raise ValueError("file table is outside the package")
                table += chunk

        count = table_blocks * per_block
        raw: list[dict | None] = [None] * count
        for i in range(count):
            p = i * ENTRY_BYTES
            name_len = table[p + 0x28] & 0x3F
            if name_len == 0:
                continue
            if name_len > MAX_NAME:
                raise ValueError("invalid entry name length")
            raw[i] = {
                "name": bytes(table[p:p + name_len]).decode("latin-1"),
                "flags": table[p + 0x28],
                "start": le24(table, p + 0x2F),
                "size": be32(table, p + 0x34),
                "parent": be16(table, p + 0x32),
            }

        self.entries = []
        for i, r in enumerate(raw):
            if r is None:
                continue
            parts = []
            idx, depth = i, 0
            while True:
                depth += 1
                if depth > 32:
                    raise ValueError("directories nested too deeply")
                e = raw[idx]
                if not is_safe_name(e["name"]):
                    raise ValueError(f"unsafe entry name: {e['name']!r}")
                parts.append(e["name"])
                if e["parent"] == ROOT_PARENT:
                    break
                par = e["parent"]
                if par >= count or raw[par] is None or not (raw[par]["flags"] & FLAG_DIRECTORY):
                    raise ValueError(f"entry has no parent directory: {e['name']}")
                idx = par
            path = "/".join(reversed(parts))
            if r["flags"] & FLAG_DIRECTORY:
                self.entries.append(Entry(path, True))
                continue
            size = r["size"]
            if size:
                blocks = (size + BLOCK - 1) // BLOCK
                last = r["start"] + blocks - 1
                if blocks > 1 and not (r["flags"] & FLAG_CONSECUTIVE):
                    raise ValueError(f"fragmented file (unsupported): {path}")
                if last >= LAST_BLOCK or self.block_offset(last) + (size - (blocks - 1) * BLOCK) > self.file_size:
                    raise ValueError(f"package is truncated: {path}")
            self.entries.append(Entry(path, False, r["start"], size))

    # ---- extraction ---------------------------------------------------
    def read_file(self, f, entry: Entry, sink) -> None:
        block, remaining = entry.start_block, entry.size
        while remaining > 0:
            blocks_left = (remaining + BLOCK - 1) // BLOCK
            run = min(blocks_left, BLOCKS_PER_HASH_TABLE - block % BLOCKS_PER_HASH_TABLE)
            nbytes = min(run * BLOCK, remaining)
            off = self.block_offset(block)
            if self.block_offset(block + run - 1) != off + (run - 1) * BLOCK:
                raise ValueError(f"non-contiguous run in {entry.path}")
            f.seek(off)
            data = f.read(nbytes)
            if len(data) != nbytes:
                raise ValueError(f"cannot read {entry.path}")
            sink(data)
            block += run
            remaining -= nbytes

    def extract(self, out_dir: Path) -> list[dict]:
        out_dir = out_dir.resolve()
        manifest = []
        total = sum(e.size for e in self.entries if not e.directory)
        done = 0
        with self.path.open("rb") as f:
            for e in self.entries:
                dest = (out_dir / PurePosixPath(e.path)).resolve()
                if out_dir not in dest.parents:
                    raise ValueError(f"entry leaves output dir: {e.path}")
                if e.directory:
                    dest.mkdir(parents=True, exist_ok=True)
                    continue
                dest.parent.mkdir(parents=True, exist_ok=True)
                sha = hashlib.sha256()
                crc = 0
                with dest.open("wb") as out:
                    def sink(data: bytes) -> None:
                        nonlocal crc
                        out.write(data)
                        sha.update(data)
                        crc = zlib.crc32(data, crc)
                    self.read_file(f, e, sink)
                done += e.size
                manifest.append({"path": e.path, "size": e.size,
                                 "crc32": f"{crc & 0xFFFFFFFF:08X}",
                                 "sha256": sha.hexdigest().upper()})
                print(f"\r  {done * 100 // max(total, 1):3d}%  {e.path[:60]:<60}", end="", flush=True)
        print()
        return manifest

    def info(self) -> dict:
        files = [e for e in self.entries if not e.directory]
        return {
            "package": str(self.path),
            "magic": self.magic,
            "display_name": self.display_name(),
            "title_id": f"{self.title_id:08X}",
            "content_type": f"{self.content_type:08X}",
            "media_id": f"{self.media_id:08X}",
            "version": f"{self.version >> 28}.{(self.version >> 24) & 0xF}.{(self.version >> 8) & 0xFFFF}.{self.version & 0xFF}",
            "content_id": self.content_id,
            "license_mask": f"{self.license_mask:08X}",
            "package_size": self.file_size,
            "file_count": len(files),
            "total_bytes": sum(e.size for e in files),
        }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["info", "list", "extract"])
    ap.add_argument("package", type=Path)
    ap.add_argument("out_dir", type=Path, nargs="?")
    ap.add_argument("--manifest", type=Path, help="write extracted file hashes as JSON")
    args = ap.parse_args()

    pkg = Package(args.package)
    pkg.open()
    pkg.load_files()
    if args.command == "info":
        print(json.dumps(pkg.info(), indent=2, ensure_ascii=False))
    elif args.command == "list":
        for e in pkg.entries:
            print(f"{'<DIR>' if e.directory else e.size:>12}  {e.path}")
    else:
        if not args.out_dir:
            ap.error("extract needs out_dir")
        args.out_dir.mkdir(parents=True, exist_ok=True)
        manifest = pkg.extract(args.out_dir)
        result = {"info": pkg.info(), "files": manifest}
        mpath = args.manifest or (args.out_dir / "_stfs_manifest.json")
        mpath.write_text(json.dumps(result, indent=2, ensure_ascii=False), encoding="utf-8")
        print(f"extracted {len(manifest)} files -> {args.out_dir}  (manifest: {mpath})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
