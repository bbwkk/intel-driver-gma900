#!/usr/bin/env python3
"""Make MSVC C++ literal symbols static inside a .lib so GNU ld can link it.

GNU ld's PE linker exports every global symbol when producing a DLL
(-shared).  displib.lib carries C++ string literals (``??_C@...``) that live in
discarded COMDAT sections, so ld aborts with "cannot export ...: symbol not
found".

Setting the storage class of those symbols to STATIC (3) keeps them usable by
the object that owns them but keeps them out of the export table.

  python3 scripts/wdk_localize_msvc.py displib.lib displib_v2.lib
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

ARCHIVE_MAGIC = b"!<arch>\n"
STATIC = 3
I386 = 0x014C


def patch_object(payload: bytearray) -> int:
    if len(payload) < 20:
        return 0
    machine = struct.unpack_from("<H", payload, 0)[0]
    if machine != I386:
        return 0
    pointer, count = struct.unpack_from("<II", payload, 8)
    if pointer == 0 or count == 0 or pointer + count * 18 > len(payload):
        return 0
    end = pointer + count * 18
    string_table = end
    raw_bytes = bytes(payload)
    patched = 0
    for index in range(count):
        offset = pointer + index * 18
        raw = bytes(payload[offset:offset + 8])
        if raw[:4] == b"\0\0\0\0":
            name_offset = struct.unpack_from("<I", raw, 4)[0]
            start = string_table + name_offset
            stop = raw_bytes.find(b"\0", start)
            name = raw_bytes[start:stop if stop > 0 else len(raw_bytes)]
        else:
            name = raw.rstrip(b"\0")
        if name.startswith(b"?"):
            payload[offset + 16] = STATIC
            patched += 1
    return patched


def process(source: Path, target: Path) -> int:
    data = bytearray(source.read_bytes())
    if not data.startswith(ARCHIVE_MAGIC):
        raise SystemExit(f"{source}: not a COFF archive")
    position = len(ARCHIVE_MAGIC)
    total = 0
    while position + 60 <= len(data):
        header = data[position:position + 60]
        try:
            size = int(header[48:58].decode("ascii").strip())
        except ValueError:
            break
        payload = position + 60
        if payload + size > len(data):
            break
        total += patch_object(memoryview(data)[payload:payload + size])
        position = payload + size + (size & 1)
    target.write_bytes(bytes(data))
    return total


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    source, target = Path(sys.argv[1]), Path(sys.argv[2])
    count = process(source, target)
    print(f"{source.name}: localized {count} C++ symbol(s) -> {target.name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
