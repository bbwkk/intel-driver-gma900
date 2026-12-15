#!/usr/bin/env python3
"""Rename the .drectve sections of MSVC objects inside a .lib, in place.

GNU ld honours the ``/EXPORT:...`` directives that MSVC stores in .drectve
sections.  Microsoft's libcntpr.lib carries CLR/native-DLL stubs whose
directives name C++ symbols (``?ProcessVerifier@NativeDll@...``) that GNU ld
cannot export, so linking a WDK static library with ld fails with
"cannot export ...: symbol not found".

Renaming the section header to ``.drectv0`` makes ld ignore the directives while
keeping the archive layout byte-compatible (nothing moves).

  python3 scripts/wdk_strip_drectve.py libcntpr.lib libcntpr_clean.lib
"""
from __future__ import annotations

import shutil
import struct
import sys
from pathlib import Path

ARCHIVE_MAGIC = b"!<arch>\n"
SECTION_NAME = b".drectve"
RENAMED = b".drectv0"
# MSVC library objects also carry their own VERSIONINFO (.rsrc).  Merging it
# with the driver's version resource makes GNU ld fail with "duplicate leaf";
# renaming the section keeps it out of the resource merge.
RESOURCE_NAME = b".rsrc"
RESOURCE_RENAMED = b".rsrcx"
I386 = 0x014C


def patch_object(payload: bytearray) -> int:
    if len(payload) < 20:
        return 0
    machine, nsections = struct.unpack_from("<HH", payload, 0)
    if machine != I386:
        return 0
    size_optional = struct.unpack_from("<H", payload, 16)[0]
    table = 20 + size_optional
    patched = 0
    for index in range(nsections):
        offset = table + index * 40
        if offset + 40 > len(payload):
            break
        name = bytes(payload[offset:offset + 8]).rstrip(b"\0")
        if payload[offset:offset + len(SECTION_NAME)] == SECTION_NAME:
            payload[offset:offset + 8] = RENAMED.ljust(8, b"\0")
            patched += 1
        elif name == RESOURCE_NAME:
            payload[offset:offset + 8] = RESOURCE_RENAMED.ljust(8, b"\0")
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
    patched = process(source, target)
    print(f"{source.name}: renamed {patched} .drectve section(s) -> {target.name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
