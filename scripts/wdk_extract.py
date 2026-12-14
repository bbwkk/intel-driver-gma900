#!/usr/bin/env python3
"""Minimal ISO9660 reader used to pull displib.lib out of the WDK 7.1 ISO.

The WDK 7.1 image (GRMWDK_EN_7600_1.ISO, 619 MB) is a plain ISO9660 image.
This script lists or extracts files without mounting (no root needed).

  python3 scripts/wdk_extract.py list  .toolchain/wdk71.iso "*.LIB"
  python3 scripts/wdk_extract.py find  .toolchain/wdk71.iso displib
  python3 scripts/wdk_extract.py extract .toolchain/wdk71.iso "WDK/LIB/i386/DISPLIB.LIB" out/
"""
from __future__ import annotations

import argparse
import fnmatch
import sys
from pathlib import Path

SECTOR = 2048


class Iso:
    def __init__(self, path: Path):
        self.path = path
        self.file = path.open("rb")
        self.joliet = False
        self.root = None
        self._read_volume()

    def _sector(self, lba: int, count: int = 1) -> bytes:
        self.file.seek(lba * SECTOR)
        return self.file.read(SECTOR * count)

    def _read_volume(self) -> None:
        for lba in range(16, 16 + 8):
            data = self._sector(lba)
            kind = data[0]
            if kind == 255:
                break
            if kind not in (1, 2):
                continue
            if data[1:6] != b"CD001":
                continue
            if kind == 2 and data[88:91] == b"%/E":
                self.joliet = True
            if kind == 1 and self.root is None:
                self.root = self._parse_record(data[156:])
            if kind == 2:
                self.root = self._parse_record(data[156:])
        if self.root is None:
            raise SystemExit("not an ISO9660 image")

    @staticmethod
    def _both32(data: bytes, offset: int) -> int:
        return int.from_bytes(data[offset:offset + 4], "little")

    def _parse_record(self, data: bytes) -> dict:
        length = data[0]
        if length == 0:
            return {}
        extent = self._both32(data, 2)
        size = self._both32(data, 10)
        flags = data[25]
        name_len = data[32]
        raw = data[33:33 + name_len]
        if self.joliet:
            name = raw.decode("utf-16-be", "replace")
        else:
            name = raw.decode("ascii", "replace")
        return {
            "extent": extent,
            "size": size,
            "is_dir": bool(flags & 0x02),
            "name": name.split(";")[0],
        }

    def entries(self, record: dict):
        data = self._sector(record["extent"], (record["size"] + SECTOR - 1) // SECTOR)
        offset = 0
        while offset < len(data):
            length = data[offset]
            if length == 0:
                offset = (offset // SECTOR + 1) * SECTOR
                continue
            entry = self._parse_record(data[offset:offset + length])
            offset += length
            if not entry:
                continue
            name = entry["name"]
            # "." and ".." are stored as control bytes 0x00/0x01 in ISO9660
            if name in (".", "..") or (name and ord(name[0]) < 0x20):
                continue
            if entry["is_dir"] and entry["extent"] == record["extent"]:
                continue
            yield entry

    def walk(self, record=None, prefix=""):
        record = record or self.root
        for entry in self.entries(record):
            path = f"{prefix}/{entry['name']}" if prefix else entry['name']
            if entry["is_dir"]:
                yield from self.walk(entry, path)
            else:
                yield path, entry

    def read(self, entry: dict) -> bytes:
        self.file.seek(entry["extent"] * SECTOR)
        return self.file.read(entry["size"])


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["list", "find", "extract"])
    parser.add_argument("iso", type=Path)
    parser.add_argument("pattern")
    parser.add_argument("output", type=Path, nargs="?")
    args = parser.parse_args()

    iso = Iso(args.iso)
    files = list(iso.walk())
    if args.action == "list":
        for path, entry in files:
            if fnmatch.fnmatch(path.upper(), args.pattern.upper()):
                print(f"{entry['size']:>10}  {path}")
        return 0
    if args.action == "find":
        needle = args.pattern.lower()
        for path, _ in files:
            if needle in path.lower():
                print(path)
        return 0
    matches = [(path, entry) for path, entry in files
               if path.upper() == args.pattern.upper()]
    if not matches:
        print(f"not found: {args.pattern}", file=sys.stderr)
        return 1
    out_dir = args.output or Path(".")
    out_dir.mkdir(parents=True, exist_ok=True)
    for path, entry in matches:
        data = iso.read(entry)
        target = out_dir / Path(path).name
        target.write_bytes(data)
        print(f"{len(data)} bytes -> {target}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
