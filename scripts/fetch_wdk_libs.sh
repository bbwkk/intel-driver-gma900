#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# scripts/fetch_wdk_libs.sh - fetch the Microsoft licensing-protected pieces
# that the gate-open driver needs, straight from Microsoft.
#
# DxgkInitialize() is not an export of ntoskrnl.exe or dxgkrnl.sys: it lives in
# Displib.lib, a static library that ships only with the Windows Driver Kit.
# Windows 7 miniport drivers therefore need these three WDK 7.1 libraries:
#
#   displib.lib        DxgkInitialize() and the WDK display glue
#   libcntpr.lib       the kernel C runtime that Displib was built against
#   BufferOverflowK.lib /GS security cookie support
#
# They are NOT redistributable, so this repository does not contain them and
# never will.  This script downloads the official WDK 7.1.0 image from
# Microsoft (GRMWDK_EN_7600_1.ISO, 619.8 MB), extracts the one cabinet that
# holds the libraries and prepares them for GNU ld:
#
#   .toolchain/wdklibs/displib_v2.lib
#   .toolchain/wdklibs/libcntpr_v2.lib
#   .toolchain/wdklibs/BufferOverflowK_v2.lib
#
# Requirements: curl, python3 and cabextract (apt install cabextract).
# Usage: ./scripts/fetch_wdk_libs.sh
# ---------------------------------------------------------------------------
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TOOLCHAIN="$ROOT/.toolchain"
ISO="$TOOLCHAIN/wdk71.iso"
LIBS="$TOOLCHAIN/wdklibs"
CAB="$TOOLCHAIN/wdk_iso/libs_x86fre_cab001.cab"
ISO_URL="https://download.microsoft.com/download/4/A/2/4A25C7D5-EFBE-4182-B6A9-AE6850409A78/GRMWDK_EN_7600_1.ISO"
ISO_SHA256="5edc723b50ea28a070cad361dd0927df402b7a861a036bbcf11d27ebba77657d"
LIB_NAMES=(displib libcntpr BufferOverflowK)

mkdir -p "$TOOLCHAIN" "$LIBS" "$TOOLCHAIN/wdk_iso"

need() {
    command -v "$1" >/dev/null 2>&1 || {
        echo "ERROR: $1 is required: $2" >&2
        exit 1
    }
}
need curl "apt install curl"
need python3 "apt install python3"
if ! command -v cabextract >/dev/null 2>&1; then
    LOCAL="$TOOLCHAIN/cabextract-root/usr/bin/cabextract"
    if [ -x "$LOCAL" ]; then
        export LD_LIBRARY_PATH="$TOOLCHAIN/mspack-root/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
        CABEXTRACT="$LOCAL"
    else
        echo "ERROR: cabextract is required: sudo apt install cabextract" >&2
        echo "       (or place the binary in .toolchain/cabextract-root/usr/bin/)" >&2
        exit 1
    fi
else
    CABEXTRACT="$(command -v cabextract)"
fi

if [ ! -f "$ISO" ]; then
    echo "==> downloading WDK 7.1.0 (619.8 MB) from Microsoft"
    curl -L --fail --progress-bar -o "$ISO.part" "$ISO_URL"
    mv "$ISO.part" "$ISO"
else
    echo "==> using existing $ISO"
fi

echo "==> verifying the image"
actual="$(sha256sum "$ISO" | cut -d' ' -f1)"
if [ "$actual" != "$ISO_SHA256" ]; then
    echo "ERROR: unexpected ISO checksum: $actual" >&2
    exit 1
fi

echo "==> extracting $CAB from the image"
python3 "$ROOT/scripts/wdk_extract.py" extract "$ISO" "WDK/libs_x86fre_cab001.cab" "$TOOLCHAIN/wdk_iso"

echo "==> extracting the libraries"
for name in "${LIB_NAMES[@]}"; do
    rm -f "$LIBS"/"_${name}.lib"_*
    "$CABEXTRACT" -q -F "*${name}.lib*" -d "$LIBS" "$CAB" || true
done
for name in "${LIB_NAMES[@]}"; do
    found="$(ls "$LIBS"/"_${name}.lib"_* 2>/dev/null | head -n 1)"
    if [ -z "$found" ]; then
        echo "ERROR: ${name}.lib not found in the cabinet" >&2
        exit 1
    fi
    mv "$found" "$LIBS/$name.lib"
    python3 "$ROOT/scripts/wdk_strip_drectve.py" "$LIBS/$name.lib" "$LIBS/${name}_clean.lib"
    python3 "$ROOT/scripts/wdk_localize_msvc.py" "$LIBS/${name}_clean.lib" "$LIBS/${name}_v2.lib"
done

echo "==> done: $LIBS"
ls -l "$LIBS"/*_v2.lib
