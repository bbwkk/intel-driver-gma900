#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# scripts/build_and_test.sh - the mandatory verification loop of this project.
#
#   1. build the platform independent core + the mock MMIO unit tests with
#      AddressSanitizer/UBSan and run them (must be 100 % green),
#   2. cross compile the WDDM kernel driver for Windows 7 x86 and for x64 with
#      -Wall -Wextra -Werror,
#   3. verify the ABI-gated variant (GMA900_WDDM_ABI_CONFIRMED=1) also builds,
#   4. lint inf/gma900.inf,
#   5. assemble the driver package for the GMA 900 family in dist/.
#
# Environment:
#   CC / CROSS_CC_X86 / CROSS_CC_X64   override the compilers
#   SKIP_TESTS=1                       skip step 1 (not for commit!)
#   NO_STRICT_INF=1                    downgrade INF linter warnings
#
# The script is deliberately bash only (no PowerShell/msbuild) and works on a
# plain Ubuntu/Debian x86_64 box.  When the host lacks a cross compiler the
# project-local toolchain in .toolchain/bin (see scripts/bootstrap_toolchain.sh)
# is used instead.
# ---------------------------------------------------------------------------
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build}"
DIST="$ROOT/dist"
TOOLCHAIN="$ROOT/.toolchain"

# Project-local helper binaries (python3, makensis, ... wrappers) win over the
# system ones; these are prepared outside git (see scripts/bootstrap_toolchain.sh).
[ -d "$TOOLCHAIN/bin" ] && PATH="$TOOLCHAIN/bin:$PATH"

# Single source of truth for the project version (SemVer: MAJOR.MINOR.PATCH).
# Windows requires a four-part driver version in the INF; inf_lint.py checks
# that the INF's four-part value is exactly this version plus a trailing .0.
[ -f "$ROOT/VERSION" ] || { echo "ERROR: VERSION file is missing" >&2; exit 1; }
VERSION="$(tr -d '[:space:]' < "$ROOT/VERSION")"
if ! printf '%s' "$VERSION" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?$'; then
    echo "ERROR: VERSION must be MAJOR.MINOR.PATCH[-prerelease], got '$VERSION'" >&2
    exit 1
fi

# Display drivers must use the WDDM file version layout A.BB.CC.DDDD, where
# A=8 for WDDM 1.1 on Windows 7 and BB is the DDI version (15 for the DX10 DDI
# set).  dxgkrnl checks it and DxgkInitialize returns STATUS_REVISION_MISMATCH
# (0xC0000059, SCM error 1306) for anything else.  The INF DriverVer and the
# KMD's VERSIONINFO resource must carry exactly these four numbers.
BASE_VERSION="${VERSION%%-*}"
IFS=. read -r VER_MAJOR VER_MINOR VER_PATCH <<<"$BASE_VERSION"
PREVIEW_NUMBER=0
case "$VERSION" in
    *-*)
        PRERELEASE_PART="${VERSION#*-}"
        LAST_PART="${PRERELEASE_PART##*.}"
        case "$LAST_PART" in
            ''|*[!0-9]*) PREVIEW_NUMBER=0 ;;
            *) PREVIEW_NUMBER="$LAST_PART" ;;
        esac
        ;;
esac
DRIVER_VERSION_CC=$((VER_MAJOR * 100 + VER_MINOR))
DRIVER_VERSION_DDDD=$((VER_PATCH * 100 + PREVIEW_NUMBER))
DRIVER_VERSION_NUM="8.15.$DRIVER_VERSION_CC.$DRIVER_VERSION_DDDD"
DRIVER_VERSION_COMMA="8,15,$DRIVER_VERSION_CC,$DRIVER_VERSION_DDDD"

STEP_LOG="$BUILD/steps.log"

if [ -t 1 ]; then
    C_INFO=$'\033[1;34m'; C_OK=$'\033[1;32m'; C_ERR=$'\033[1;31m'; C_OFF=$'\033[0m'
else
    C_INFO=''; C_OK=''; C_ERR=''; C_OFF=''
fi

step() {
    printf '%s==> %s%s\n' "$C_INFO" "$*" "$C_OFF"
    printf '%s\n' "$*" >>"$STEP_LOG"
}
info() { printf '    %s\n' "$*"; }
die()  { printf '%sERROR: %s%s\n' "$C_ERR" "$*" "$C_OFF" >&2; exit 1; }

mkdir -p "$BUILD"
: >"$STEP_LOG"

# ---------------------------------------------------------------------------
# Toolchain discovery
# ---------------------------------------------------------------------------
NATIVE_CC=""
MINGW32_CC=""
MINGW64_CC=""
DLLTOOL32=""
DLLTOOL64=""
OBJDUMP32=""

pick() { # pick <env override> <name...>
    local override="$1"; shift
    if [ -n "$override" ]; then printf '%s' "$override"; return 0; fi
    local candidate
    for candidate in "$@"; do
        if command -v "$candidate" >/dev/null 2>&1; then printf '%s' "$candidate"; return 0; fi
    done
    return 1
}

NATIVE_CC="$(pick "${CC:-}" gcc cc clang || true)"
if [ -z "$NATIVE_CC" ] && [ -x "$TOOLCHAIN/bin/gcc" ]; then
    NATIVE_CC="$TOOLCHAIN/bin/gcc"
fi
MINGW32_CC="$(pick "${CROSS_CC_X86:-}" i686-w64-mingw32-gcc i686-w64-mingw32-gcc-12 || true)"
if [ -z "$MINGW32_CC" ] && [ -x "$TOOLCHAIN/bin/i686-w64-mingw32-gcc" ]; then
    MINGW32_CC="$TOOLCHAIN/bin/i686-w64-mingw32-gcc"
fi
MINGW64_CC="$(pick "${CROSS_CC_X64:-}" x86_64-w64-mingw32-gcc x86_64-w64-mingw32-gcc-12 || true)"
if [ -z "$MINGW64_CC" ] && [ -x "$TOOLCHAIN/bin/x86_64-w64-mingw32-gcc" ]; then
    MINGW64_CC="$TOOLCHAIN/bin/x86_64-w64-mingw32-gcc"
fi
DLLTOOL32="$(pick "" i686-w64-mingw32-dlltool || true)"
DLLTOOL64="$(pick "" x86_64-w64-mingw32-dlltool || true)"

if [ -z "$NATIVE_CC" ]; then
    die "no native C compiler found (install gcc, or run scripts/bootstrap_toolchain.sh)"
fi
if [ -z "$MINGW32_CC" ] || [ -z "$MINGW64_CC" ]; then
    die "no MinGW-w64 cross compiler found (install gcc-mingw-w64, or run scripts/bootstrap_toolchain.sh)"
fi
if [ -z "$DLLTOOL32" ] && [ -x "$TOOLCHAIN/bin/dlltool32" ]; then DLLTOOL32="$TOOLCHAIN/bin/dlltool32"; fi
if [ -z "$DLLTOOL64" ] && [ -x "$TOOLCHAIN/bin/dlltool64" ]; then DLLTOOL64="$TOOLCHAIN/bin/dlltool64"; fi
[ -n "$DLLTOOL32" ] || die "i686-w64-mingw32-dlltool not found"
[ -n "$DLLTOOL64" ] || die "x86_64-w64-mingw32-dlltool not found"

if [ -n "${MINGW32_INCLUDE_DDK:-}" ]; then
    DDK_INCLUDE="$MINGW32_INCLUDE_DDK"
elif [ -d "$TOOLCHAIN/sysroot/usr/share/mingw-w64/include/ddk" ]; then
    DDK_INCLUDE="$TOOLCHAIN/sysroot/usr/share/mingw-w64/include/ddk"
else
    DDK_INCLUDE="$(i686-w64-mingw32-gcc -print-sysroot 2>/dev/null || true)"
    DDK_INCLUDE="${DDK_INCLUDE%/}/usr/share/mingw-w64/include/ddk"
fi
[ -d "$DDK_INCLUDE" ] || die "MinGW DDK headers not found (looked in $DDK_INCLUDE)"

# Sanitizer runtime lookup: only needed when the project-local toolchain is used.
RUNNER=()
if [ -d "$TOOLCHAIN/sysroot/usr/lib/x86_64-linux-gnu" ]; then
    SAN_RUNTIME="$TOOLCHAIN/sysroot/usr/lib/x86_64-linux-gnu:$TOOLCHAIN/sysroot/lib/x86_64-linux-gnu"
else
    SAN_RUNTIME=""
fi

step "toolchain"
info "native : $("$NATIVE_CC" --version | head -n 1)"
info "x86    : $("$MINGW32_CC" --version | head -n 1)"
info "x64    : $("$MINGW64_CC" --version | head -n 1)"
info "ddk    : $DDK_INCLUDE"
info "python : $(python3 --version 2>&1)"
{
    echo "build date      : $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "native compiler : $("$NATIVE_CC" --version | head -n 1)"
    echo "x86 compiler    : $("$MINGW32_CC" --version | head -n 1)"
    echo "x64 compiler    : $("$MINGW64_CC" --version | head -n 1)"
    echo "ddk headers     : $DDK_INCLUDE"
    echo "uname           : $(uname -a)"
} >"$BUILD/env_report.txt"

CFLAGS_NATIVE_BASE="-std=c11 -Wall -Wextra -Werror -O1 -g -fno-omit-frame-pointer"
CFLAGS_NATIVE_SAN="-fsanitize=address,undefined -no-pie"
CFLAGS_CORE="-std=c11 -Wall -Wextra -Werror -O2 -fno-builtin -fno-tree-loop-distribute-patterns"
CFLAGS_KERNEL="-std=c11 -Wall -Wextra -Werror -O2 -fno-builtin -fno-tree-loop-distribute-patterns -fno-asynchronous-unwind-tables -fno-unwind-tables -D_WIN32_WINNT=0x0601"

# ---------------------------------------------------------------------------
# 1. native unit tests
# ---------------------------------------------------------------------------
if [ "${SKIP_TESTS:-0}" != "1" ]; then
    step "unit tests (ASan + UBSan)"
    TEST_BIN="$BUILD/unit_tests"
    # shellcheck disable=SC2086
    "$NATIVE_CC" $CFLAGS_NATIVE_BASE $CFLAGS_NATIVE_SAN \
        -I"$ROOT/core" -I"$ROOT/tests" -I"$ROOT/umd" -I"$ROOT/sys" \
        -DGMA900_RING_HOST \
        "$ROOT"/core/*.c "$ROOT"/tests/*.c "$ROOT/umd/sw_rast.c" \
        "$ROOT/umd/umd_cmd.c" "$ROOT/umd/gen3_ps.c" "$ROOT/umd/umd_3d.c" \
        "$ROOT/sys/gma900_ring.c" \
        -o "$TEST_BIN" -lm

    TEST_LOG="$BUILD/unit_tests.log"
    if [ -n "$SAN_RUNTIME" ]; then
        LD_LIBRARY_PATH="$SAN_RUNTIME${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
            "$TEST_BIN" >"$TEST_LOG" 2>&1 || {
                tail -n 40 "$TEST_LOG" >&2
                die "unit tests failed (full log: $TEST_LOG)"
            }
    else
        "$TEST_BIN" >"$TEST_LOG" 2>&1 || {
            tail -n 40 "$TEST_LOG" >&2
            die "unit tests failed (full log: $TEST_LOG)"
        }
    fi
    grep -q "RESULT: PASS" "$TEST_LOG" || die "unit tests did not report PASS"
    info "$(grep -E '^[0-9]+ assertions' "$TEST_LOG" | tail -n 1)"
else
    step "unit tests skipped (SKIP_TESTS=1)"
fi

# ---------------------------------------------------------------------------
# 2. cross compile the kernel driver
# ---------------------------------------------------------------------------
build_driver() { # build_driver <arch> <cc> <dlltool> <entry> <outdir> <gate>
    local arch="$1" cc="$2" dlltool="$3" entry="$4" outdir="$5" gate="$6"
    local objdir="$BUILD/obj_$arch"
    local implibdir="$BUILD/imports_$arch"
    local defsuffix=""

    [ "$arch" = "x86" ] || defsuffix="64"

    rm -rf "$objdir" "$implibdir"
    mkdir -p "$objdir" "$implibdir" "$outdir"

    "$dlltool" -k -d "$ROOT/sys/imports/ntoskrnl$defsuffix.def" \
        -l "$implibdir/libntoskrnl.a"
    "$dlltool" -k -d "$ROOT/sys/imports/hal$defsuffix.def" \
        -l "$implibdir/libhal.a"

    local src
    for src in "$ROOT"/sys/*.c; do
        # shellcheck disable=SC2086
        "$cc" $CFLAGS_KERNEL -DGMA900_WDDM_ABI_CONFIRMED="$gate" \
            -I"$ROOT/sys" -I"$ROOT/core" -I"$DDK_INCLUDE" \
            -c "$src" -o "$objdir/$(basename "${src%.c}").o"
    done
    for src in "$ROOT"/core/*.c; do
        # shellcheck disable=SC2086
        "$cc" $CFLAGS_CORE -I"$ROOT/core" -c "$src" \
            -o "$objdir/core_$(basename "${src%.c}").o"
    done

    # VERSIONINFO resource: dxgkrnl's driver-version check reads it, and the
    # numbers must equal the INF DriverVer (WDDM layout, A=8, BB=15).
    cat >"$objdir/version.rc" <<EOF
1 VERSIONINFO
FILEVERSION $DRIVER_VERSION_COMMA
PRODUCTVERSION $DRIVER_VERSION_COMMA
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS 0x40004L
FILETYPE 0x1L
FILESUBTYPE 0x0L
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "040904b0"
        BEGIN
            VALUE "CompanyName", "bbwk"
            VALUE "LegalCopyright", "Copyright (c) 2026 bbwk (Apache-2.0)"
            VALUE "FileDescription", "gma900 WDDM 1.1 display driver"
            VALUE "FileVersion", "$DRIVER_VERSION_NUM"
            VALUE "InternalName", "gma900.sys"
            VALUE "OriginalFilename", "gma900.sys"
            VALUE "ProductName", "gma900 WDDM driver"
            VALUE "ProductVersion", "$DRIVER_VERSION_NUM"
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x0409, 1200
    END
END
EOF
    local windres
    if [ "$arch" = "x64" ]; then
        windres="$TOOLCHAIN/sysroot/usr/bin/x86_64-w64-mingw32-windres"
    else
        windres="$TOOLCHAIN/sysroot/usr/bin/i686-w64-mingw32-windres"
    fi
    "$windres" -c 1252 -O coff "$objdir/version.rc" \
        -o "$objdir/version_rc.o" || die "windres failed"

    local wdk_libs="${WDK_LIBS:-$ROOT/.toolchain/wdklibs}"
    local link_libs=(-L"$implibdir" -lntoskrnl -lhal)
    if [ "$gate" = "1" ]; then
        local lib
        for lib in displib libcntpr BufferOverflowK; do
            [ -f "$wdk_libs/$lib.lib" ] || die "gate-open build needs $wdk_libs/$lib.lib (run scripts/fetch_wdk_libs.sh)"
        done
        link_libs=(-Wl,--start-group "${link_libs[@]}" -L"$wdk_libs" \
                   -ldisplib_v2 -lcntpr_v2 -lBufferOverflowK_v2 -Wl,--end-group)
    fi

    # Displib's MSVC objects rely on GNU ld's stdcall fixup (it maps their
    # __imp__ references onto the dlltool thunks); keep the fixup for the
    # gate-open link and disable it otherwise so our own code stays exact.
    local fixup=(-Wl,--disable-stdcall-fixup)
    [ "$gate" = "1" ] && fixup=()

    # Only DriverEntry has to be exported.  --exclude-all-symbols keeps the
    # MSVC objects' symbols (and a data symbol in the removed .sxdata section)
    # out of the export table; the .def names the single real export.
    local exports_def="$objdir/exports.def"
    if [ "$arch" = "x86" ]; then
        printf 'EXPORTS\nDriverEntry@8\n' >"$exports_def"
    else
        printf 'EXPORTS\nDriverEntry\n' >"$exports_def"
    fi


    "$cc" -shared -nostdlib -Wl,--subsystem,native \
        -Wl,--entry,"$entry" "${fixup[@]}" -Wl,--kill-at \
        -Wl,--exclude-all-symbols \
        -Wl,--major-image-version=8 -Wl,--minor-image-version=15 \
        -Wl,--major-os-version=6 -Wl,--minor-os-version=1 \
        -Wl,--major-subsystem-version=6 -Wl,--minor-subsystem-version=1 \
        -o "$outdir/gma900.sys" "$objdir"/*.o \
        "$exports_def" "${link_libs[@]}"

    # GNU ld places the MSVC .sxdata section below the image base (invalid
    # PE layout) and keeps GCC unwind frames that a driver does not need.
    # PE section names are eight characters, so the unwind frame is ".eh_fram".
    local triple="i686-w64-mingw32" objcopy="" candidate
    [ "$arch" = "x64" ] && triple="x86_64-w64-mingw32"
    for candidate in "$TOOLCHAIN/sysroot/usr/bin/$triple-objcopy" \
                     "${cc%gcc*}objcopy" \
                     "$(command -v objcopy 2>/dev/null || true)"; do
        if [ -n "$candidate" ] && [ -x "$candidate" ]; then objcopy="$candidate"; break; fi
    done
    [ -n "$objcopy" ] || die "objcopy not found for post-link cleanup"
    # Only .sxdata must go: ld places it outside the image (VMA 0x8f800000),
    # and Windows rejects an image with such a section or with unordered
    # sections.  Do NOT remove .eh_frame: deleting a section in the middle of
    # the VA range leaves a gap, and the Windows loader requires contiguous
    # sections (STATUS_INVALID_IMAGE_FORMAT -> error 193).
    "$objcopy" --remove-section=.sxdata "$outdir/gma900.sys" \
        || die "post-link section cleanup failed"
}

step "cross compile kernel driver (x86, Win7, ABI gate OPEN - preview)"
build_driver x86 "$MINGW32_CC" "$DLLTOOL32" "_DriverEntry@8" "$BUILD/sys_x86" 1
info "build/sys_x86/gma900.sys ($(stat -c '%s' "$BUILD/sys_x86/gma900.sys") bytes)"

step "cross compile kernel driver (x64, portability check)"
build_driver x64 "$MINGW64_CC" "$DLLTOOL64" "DriverEntry" "$BUILD/sys_x64" 0
info "build/sys_x64/gma900.sys ($(stat -c '%s' "$BUILD/sys_x64/gma900.sys") bytes)"

step "cross compile safe reference build (x86, gate closed, not shipped)"
build_driver x86 "$MINGW32_CC" "$DLLTOOL32" "_DriverEntry@8" "$BUILD/sys_x86_safe" 0
info "build/sys_x86_safe/gma900.sys (gate closed, kept as rollback reference)"

step "user mode tools (gma900-diag.exe, gma900-bind.exe)"
mkdir -p "$BUILD/tools"
# shellcheck disable=SC2086
"$MINGW32_CC" -std=c11 -Wall -Wextra -Werror -O2 -D_WIN32_WINNT=0x0601 \
    -c "$ROOT/tools/gma900_diag.c" -o "$BUILD/tools/gma900_diag.o"
TOOL_VERSION="${VER_MAJOR}.${VER_MINOR}.${VER_PATCH}.0"
TOOL_VERSION_COMMA="${VER_MAJOR},${VER_MINOR},${VER_PATCH},0"
cat >"$BUILD/tools/diag.rc" <<EOF
#define IDI_ICON1 101
IDI_ICON1 ICON "$ROOT/assets/bbwk.ico"
1 VERSIONINFO
FILEVERSION $TOOL_VERSION_COMMA
PRODUCTVERSION $TOOL_VERSION_COMMA
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS 0x40004L
FILETYPE 0x1L
FILESUBTYPE 0x0L
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "040904b0"
        BEGIN
            VALUE "CompanyName", "bbwk"
            VALUE "LegalCopyright", "Copyright (c) 2026 bbwk (Apache-2.0)"
            VALUE "FileDescription", "Intel GMA 900 WDDM 1.1 diagnostic tool"
            VALUE "FileVersion", "$TOOL_VERSION"
            VALUE "InternalName", "gma900-diag.exe"
            VALUE "OriginalFilename", "gma900-diag.exe"
            VALUE "ProductName", "Intel GMA 900 WDDM 1.1 Driver (bbwk)"
            VALUE "ProductVersion", "$TOOL_VERSION"
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x0409, 1200
    END
END
EOF
DIAG_WINDRES="$TOOLCHAIN/sysroot/usr/bin/i686-w64-mingw32-windres"
[ -x "$DIAG_WINDRES" ] || DIAG_WINDRES="$(command -v i686-w64-mingw32-windres || true)"
[ -n "$DIAG_WINDRES" ] && [ -x "$DIAG_WINDRES" ] || die "windres not found for gma900-diag"
"$DIAG_WINDRES" -c 1252 -O coff "$BUILD/tools/diag.rc" \
    -o "$BUILD/tools/gma900_diag_rc.o" || die "gma900-diag windres failed"
"$MINGW32_CC" -o "$BUILD/tools/gma900-diag.exe" "$BUILD/tools/gma900_diag.o" \
    "$BUILD/tools/gma900_diag_rc.o" -lsetupapi -ladvapi32 -luser32 -lgdi32
"$MINGW32_CC" -std=c11 -Wall -Wextra -Werror -O2 -D_WIN32_WINNT=0x0601 \
    -c "$ROOT/tools/gma900_bind.c" -o "$BUILD/tools/gma900_bind.o"
"$MINGW32_CC" -o "$BUILD/tools/gma900-bind.exe" "$BUILD/tools/gma900_bind.o" \
    -lnewdev
"$MINGW32_CC" -std=c11 -Wall -Wextra -Werror -O2 -D_WIN32_WINNT=0x0601 \
    -c "$ROOT/tools/gma900_pecheck.c" -o "$BUILD/tools/gma900_pecheck.o"
"$MINGW32_CC" -o "$BUILD/tools/gma900-pecheck.exe" "$BUILD/tools/gma900_pecheck.o"
"$MINGW32_CC" -std=c11 -Wall -Wextra -Werror -O2 -D_WIN32_WINNT=0x0601 \
    -c "$ROOT/tools/gma900_uninstall.c" -o "$BUILD/tools/gma900_uninstall.o"
"$MINGW32_CC" -o "$BUILD/tools/gma900-uninstall.exe" "$BUILD/tools/gma900_uninstall.o"
"$MINGW32_CC" -std=c11 -Wall -Wextra -Werror -O2 -D_WIN32_WINNT=0x0601 \
    -c "$ROOT/tools/gma900_report.c" -o "$BUILD/tools/gma900_report.o"
"$MINGW32_CC" -o "$BUILD/tools/gma900-report.exe" "$BUILD/tools/gma900_report.o" \
    -lshell32
"$MINGW32_CC" -std=c11 -Wall -Wextra -Werror -O2 -D_WIN32_WINNT=0x0601 \
    -c "$ROOT/tools/gma900_rootdev.c" -o "$BUILD/tools/gma900_rootdev.o"
"$MINGW32_CC" -o "$BUILD/tools/gma900-rootdev.exe" "$BUILD/tools/gma900_rootdev.o" \
    -lsetupapi
info "build/tools/gma900-rootdev.exe ($(stat -c '%s' "$BUILD/tools/gma900-rootdev.exe") bytes)"
info "build/tools/gma900-report.exe ($(stat -c '%s' "$BUILD/tools/gma900-report.exe") bytes)"
info "build/tools/gma900-diag.exe ($(stat -c '%s' "$BUILD/tools/gma900-diag.exe") bytes)"
info "build/tools/gma900-bind.exe ($(stat -c '%s' "$BUILD/tools/gma900-bind.exe") bytes)"
info "build/tools/gma900-pecheck.exe ($(stat -c '%s' "$BUILD/tools/gma900-pecheck.exe") bytes)"
info "build/tools/gma900-uninstall.exe ($(stat -c '%s' "$BUILD/tools/gma900-uninstall.exe") bytes)"

step "user mode display driver (gma900umd.dll)"
mkdir -p "$BUILD/umd"
if [ -f "$ROOT/.toolchain/umdinc/d3dumddi.h" ]; then
    "$DLLTOOL32" -k -d "$ROOT/umd/gma900umd.def" -l "$BUILD/umd/libgma900umd.a" || \
        die "dlltool for gma900umd failed"
    # shellcheck disable=SC2086
    cat >"$BUILD/umd/version.rc" <<EOF
1 VERSIONINFO
FILEVERSION $DRIVER_VERSION_COMMA
PRODUCTVERSION $DRIVER_VERSION_COMMA
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS 0x40004L
FILETYPE 0x1L
FILESUBTYPE 0x0L
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "040904b0"
        BEGIN
            VALUE "CompanyName", "bbwk"
            VALUE "LegalCopyright", "Copyright (c) 2026 bbwk (Apache-2.0)"
            VALUE "FileDescription", "GMA 900 D3D9Ex user-mode display driver"
            VALUE "FileVersion", "$DRIVER_VERSION_NUM"
            VALUE "InternalName", "gma900umd.dll"
            VALUE "OriginalFilename", "gma900umd.dll"
            VALUE "ProductName", "gma900 WDDM driver"
            VALUE "ProductVersion", "$DRIVER_VERSION_NUM"
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x0409, 1200
    END
END
EOF
    "$TOOLCHAIN/sysroot/usr/bin/i686-w64-mingw32-windres" -c 1252 -O coff \
        "$BUILD/umd/version.rc" -o "$BUILD/umd/version_rc.o" || die "gma900umd windres failed"
    "$MINGW32_CC" -O2 -s -shared -o "$BUILD/umd/gma900umd.dll" \
        "$ROOT/umd/gma900umd.c" "$ROOT/umd/sw_rast.c" "$ROOT/umd/umd_cmd.c" \
        "$ROOT/umd/gen3_ps.c" "$ROOT/umd/umd_3d.c" "$ROOT/core/gen3_3d.c" \
        "$ROOT/core/gma900_cmd.c" "$ROOT/umd/gma900umd.def" \
        "$BUILD/umd/version_rc.o" -idirafter "$ROOT/.toolchain/umdinc" \
        || die "gma900umd build failed"
    info "build/umd/gma900umd.dll ($(stat -c '%s' "$BUILD/umd/gma900umd.dll") bytes)"
else
    warn "WDK d3dumddi.h not extracted (.toolchain/umdinc) - skipping gma900umd.dll"
fi

# ---------------------------------------------------------------------------
# 2b. user-mode test tools (D3D9Ex end-to-end checks, not shipped)
# ---------------------------------------------------------------------------
step "user mode test tools (d3d9_test.exe, d3d9_dma_test.exe)"
"$MINGW32_CC" -std=c11 -O2 -o "$BUILD/tools/d3d9_test.exe" \
    "$ROOT/tools/d3d9_test.c" -ld3d9 -luser32 -lgdi32 \
    || die "d3d9_test.exe build failed"
"$MINGW32_CC" -std=c11 -O2 -o "$BUILD/tools/d3d9_dma_test.exe" \
    "$ROOT/tools/d3d9_dma_test.c" -ld3d9 -luser32 -lgdi32 \
    || die "d3d9_dma_test.exe build failed"
"$MINGW32_CC" -std=c11 -O2 -o "$BUILD/tools/d3d9_3d_test.exe" \
    "$ROOT/tools/d3d9_3d_test.c" -ld3d9 -luser32 -lgdi32 \
    || die "d3d9_3d_test.exe build failed"
info "build/tools/d3d9_dma_test.exe ($(stat -c '%s' "$BUILD/tools/d3d9_dma_test.exe") bytes)"

# ---------------------------------------------------------------------------
# 3. register map cross-check (core/regs.h against the i915 excerpts)
# ---------------------------------------------------------------------------
step "PE import policy check"
OBJDUMP32="$TOOLCHAIN/sysroot/usr/bin/i686-w64-mingw32-objdump"
[ -x "$OBJDUMP32" ] || OBJDUMP32="$(command -v i686-w64-mingw32-objdump || true)"
if [ -n "$OBJDUMP32" ] && [ -x "$OBJDUMP32" ]; then
    check_pe_imports() {
        local file="$1"; shift
        local allowed=" $* " dll bad=0 dl
        for dll in $("$OBJDUMP32" -p "$file" 2>/dev/null | sed -n 's/^[[:space:]]*DLL Name: //p'); do
            dl="$(printf '%s' "$dll" | tr 'A-Z' 'a-z')"
            case "$dl" in
                libgcc*|libwinpthread*|libstdc*)
                    error "forbidden runtime import '$dll' in $(basename "$file")"; bad=1 ;;
            esac
            case "$allowed" in
                *" $dl "*) ;;
                *) error "unexpected import '$dll' in $(basename "$file")"; bad=1 ;;
            esac
        done
        [ "$bad" = 0 ] || die "PE import policy violated ($(basename "$file"))"
    }
    if [ -f "$BUILD/umd/gma900umd.dll" ]; then
        check_pe_imports "$BUILD/umd/gma900umd.dll" kernel32.dll msvcrt.dll
    fi
    if [ -f "$BUILD/sys_x86/gma900.sys" ]; then
        check_pe_imports "$BUILD/sys_x86/gma900.sys" ntoskrnl.exe hal.dll dxgkrnl.sys
    fi
    info "PE imports OK (UMD: KERNEL32/msvcrt, KMD: ntoskrnl/hal/dxgkrnl)"

    # preview.123: the Gen3 3D packet emitters run in the kernel without
    # KeSaveFloatingPointState - no x87 (or SSE) instructions allowed.
    if [ -f "$BUILD/sys_x86/gma900.sys" ]; then
        x87="$("$OBJDUMP32" -d "$BUILD/sys_x86/gma900.sys" 2>/dev/null | \
            awk '/<_?gma900_3d_/,/^$/' | \
            grep -cE "(^|[[:space:]])(fld|fild|fstp|fmul|fadd|fsub|fdiv|fst|fistp|flds|fldl|fscale|fsqrt|fcom|fchs|fabs)([[:space:]]|$)" || true)"
        if [ "${x87:-0}" != "0" ]; then
            die "x87 instructions found in gma900_3d_* in gma900.sys ($x87)"
        fi
        info "no x87 in gma900_3d_* (gma900.sys)"
    fi
else
    warn "i686-w64-mingw32-objdump not found - PE import policy check skipped"
fi

step "register map cross-check"
python3 "$ROOT/docs/reference/verify_regs.py" || die "register map drifted from i915 reference"

# ---------------------------------------------------------------------------
# 4. INF lint
# ---------------------------------------------------------------------------
step "INF lint"
LINT_ARGS=(inf/gma900.inf)
if [ "${NO_STRICT_INF:-0}" != "1" ]; then LINT_ARGS+=(--strict); fi
if ! python3 "$ROOT/inf/inf_lint.py" "${LINT_ARGS[@]}"; then
    die "INF lint failed"
fi

# ---------------------------------------------------------------------------
# 4b. Windows batch helper lint (cmd.exe parsing traps)
# ---------------------------------------------------------------------------
step "batch helper lint"
python3 "$ROOT/scripts/bat_lint.py" || die "batch helper lint failed"

# ---------------------------------------------------------------------------
# 5. package dist/
# ---------------------------------------------------------------------------
step "package dist/"
rm -rf "$DIST"
mkdir -p "$DIST"
cp "$BUILD/sys_x86/gma900.sys" "$DIST/gma900.sys"
cp "$BUILD/sys_x64/gma900.sys" "$DIST/gma900-x64.sys"
cp "$ROOT/inf/gma900.inf" "$DIST/gma900.inf"
cp "$BUILD/tools/gma900-diag.exe" "$DIST/gma900-diag.exe"
cp "$BUILD/tools/d3d9_dma_test.exe" "$DIST/d3d9_dma_test.exe"
cp "$BUILD/tools/d3d9_3d_test.exe" "$DIST/d3d9_3d_test.exe"
cp "$BUILD/tools/gma900-bind.exe" "$DIST/gma900-bind.exe"
cp "$BUILD/tools/gma900-pecheck.exe" "$DIST/gma900-pecheck.exe"
cp "$BUILD/tools/gma900-uninstall.exe" "$DIST/gma900-uninstall.exe"
cp "$BUILD/tools/gma900-report.exe" "$DIST/gma900-report.exe"
cp "$BUILD/tools/gma900-rootdev.exe" "$DIST/gma900-rootdev.exe"
if [ -f "$BUILD/umd/gma900umd.dll" ]; then
    cp "$BUILD/umd/gma900umd.dll" "$DIST/gma900umd.dll"
    chmod 755 "$DIST/gma900umd.dll"
fi
cp "$ROOT"/scripts/windows/*.bat "$DIST/"
chmod 644 "$DIST/gma900.inf" "$DIST/"*.bat
chmod 755 "$DIST/gma900.sys" "$DIST/gma900-x64.sys" "$DIST/gma900-diag.exe" \
    "$DIST/gma900-bind.exe" "$DIST/gma900-pecheck.exe" "$DIST/gma900-uninstall.exe" \
    "$DIST/gma900-report.exe" "$DIST/gma900-rootdev.exe"

cat >"$DIST/PREVIEW.txt" <<EOF
PREVIEW BUILD - WDDM ABI GATE OPEN
==================================
Version $VERSION.

Unlike the 1.2.x packages, this gma900.sys actually calls DxgkInitialize()
and hands dxgkrnl the full DDI table.  The structures were verified against
the official WDK 10.0.26100 headers, but the DDIs themselves are still Stage 1
stubs, so the first run can hang or blue-screen the machine.

Read dist/README-INSTALL.txt ("PREVIEW BUILD") for the rollback procedure
before installing, and keep a way to boot into Safe Mode.

To go back to the safe build, install the 1.2.0 release or run uninstall.bat
from Safe Mode.
EOF

CERT="$ROOT/scripts/certs/gma900-test.pfx"
if command -v osslsigncode >/dev/null 2>&1 && [ -f "$CERT" ]; then
    step "sign gma900.sys (test certificate)"
    bash "$ROOT/scripts/sign.sh" "$DIST/gma900.sys"
else
    info "osslsigncode or scripts/certs/gma900-test.pfx missing - shipping"
    info "the driver UNSIGNED (see dist/README-INSTALL.txt)."
    {
        echo "UNSIGNED BUILD"
        echo "osslsigncode: $(command -v osslsigncode || echo 'not installed')"
        echo "certificate : $CERT"
        echo "Sign on Windows with the WDK, or install osslsigncode and run"
        echo "  scripts/gen_cert.sh && ./scripts/build_and_test.sh"
    } >"$DIST/UNSIGNED.txt"
fi

cat >"$DIST/README-INSTALL.txt" <<EOF
gma900 WDDM 1.1 driver package, version $VERSION
Built $(date -u +%Y-%m-%dT%H:%M:%SZ) on $(uname -s)/$(uname -m)

Contents
  gma900.sys        WDDM 1.1 kernel miniport for Windows 7 x86 (target)
  gma900-x64.sys    x64 build, portability check only - do NOT install on a
                    32-bit-only machine (e.g. the reference Acer 1640)
  gma900.inf        driver installation file
  gma900.cat        catalogue (only when the package was signed)
  gma900-diag.exe   user mode diagnostic tool (adapters, driver, mode, service)
  gma900-bind.exe   force-binds gma900.inf to the display adapter (newdev API)
  gma900-pecheck.exe checks that every imported symbol exists in ntoskrnl/hal/dxgkrnl
  gma900-uninstall.exe native uninstaller used by the NSIS setup
  gma900-report.exe  one-click report: diag + logs, packed into a zip
  gma900-rootdev.exe creates a root-enumerated GMA 900 test device (VM testing)
  gma900-setup-$VERSION.exe  graphical installer (recommended)
  install.bat       elevated script installer: testsigning + certificate + pnputil
  uninstall.bat     removes the driver package and the gma900 service
  gma900-report.exe one-click: diag + logs, packed into gma900-report-*.zip
  collect-logs.bat  gathers BugCheck events, driver/device state and, if
                    a Windows 7 compatible DebugView is next to it, the
                    kernel DbgPrint log
  diagnostics.bat   runs gma900-diag.exe and keeps the window open

Install with the graphical installer (recommended)
  1. Copy gma900-setup-$VERSION.exe to the target machine and run it.
  2. Leave "Enable test signing" and "Run diagnostics" checked, click Next.
     The wizard copies the files to "C:\Program Files\gma900", enables test
     signing, stages the driver (pnputil -a), force-binds it to the GMA 900
     adapter (gma900-bind.exe), registers an entry in "Programs and Features"
     and creates Start Menu shortcuts.  Answer "Install this driver software
     anyway" when Windows asks about the unsigned driver.
  3. Reboot, then look at the diagnostic window (or Start Menu - gma900 -
     Diagnostics).  "Uninstall" in the same menu removes the package.
  Silent mode:  gma900-setup-$VERSION.exe /S     (no pages, defaults)
                "C:\Program Files\gma900\uninstall.exe" /S

Install on Windows 7 x86 (any Intel GMA 900 machine) with the scripts
  1. Copy this directory to the target machine (for example to C:\gma900).
  2. Right click install.bat - "Run as administrator".
     It enables test signing, trusts gma900-test.crt when present, stages the
     package (pnputil -a) and then runs gma900-bind.exe, which forces the
     package onto the adapter through UpdateDriverForPlugAndPlayDevices
     (INSTALLFLAG_FORCE, the same API devcon update uses).  An unverified
     driver prompt appears - choose "Install this driver software anyway".
  3. Reboot (test signing only takes effect after a reboot).
  4. If install.bat could not bind the driver (or you prefer the GUI), install
     it from Device Manager.  Update the adapter under "Display adapters"
     ("Standard VGA Graphics Adapter"), NOT the separate "Video Controller"
     device - that is PCI function 1 (DEV_2792), which this driver
     intentionally does not support.
       Display adapters - Standard VGA... - Update driver - Browse my computer -
       Let me pick - Have Disk - point to gma900.inf - select
       "Intel GMA 900 ..." - "Install this driver software anyway".
  5. Reboot, then run collect-logs.bat (as Administrator).

Manual alternative to install.bat:
     bcdedit /set testsigning on
     certutil -addstore Root gma900-test.crt
     certutil -addstore TrustedPublisher gma900-test.crt
     pnputil -a gma900.inf
  An unsigned build additionally needs the F8 boot menu entry
  "Disable Driver Signature Enforcement" for the boot used for installation.

Debug information
  * gma900-diag.exe prints the adapter, the bound driver package, the
    gma900.sys file timestamp, the service configuration and the current
    desktop mode (1280x800 on the reference laptop).
  * gma900-pecheck.exe verifies that every symbol gma900.sys imports really
    exists in ntoskrnl.exe / hal.dll / dxgkrnl.sys (use it when the loader
    returns error 127 / Device Manager code 39).
  * collect-logs.bat (run as Administrator) writes systeminfo, bcdedit, the
    BugCheck events (event 1001), pnputil, driverquery, the service
    configuration, a copy of %SystemRoot%\INF\setupapi.dev.log and the diag
    output into a gma900-logs folder next to the script.
  * Since 1.1.9 DriverEntry records a marker in the service key, so
    gma900-diag.exe proves the driver ran without any debugger:
        [driver entry marker]  DriverEntry ran  yes (1)
                               build stage      stage1-abi-gate
                               interface version 8197 (0x2005 = WDDM 1.1)
  * Put dbgview.exe (Sysinternals) next to collect-logs.bat to capture the
    driver's DbgPrint lines too - note that the current DebugView release
    needs Windows 8+ API sets and does not start on Windows 7.

PREVIEW BUILD - THE ABI GATE IS OPEN
  This gma900.sys calls the real DxgkInitialize() from Microsoft's Displib
  (linked out of the WDK 7.1 image) and hands dxgkrnl the full DDI table.
  The WDDM 1.1 structures were verified against the official WDK 10.0.26100
  headers, but the DDIs are still Stage 1 stubs, so the first start can hang
  or blue-screen the machine.  Treat this package as experimental.

  Expected happy path:
    * Device Manager shows the Intel GMA 900 adapter with no error (or code 10
      if dxgkrnl rejects the VidPN stubs);
    * gma900-diag.exe shows [driver entry marker] build stage "abi-gate-open";
    * DbgPrint (kernel debugger only) contains "gma900: calling DxgkInitialize"
      and then either "DxgkInitialize succeeded" or an error code.

  Rollback BEFORE installing:
    * make sure you can start in Safe Mode (F8 at boot);
    * System Restore point is created automatically by the driver store when
      the package is staged - its name mentions "gma900 WDDM project".

  If the machine blue-screens or the screen stays black:
    1. Hold the power button, boot with F8, choose "Safe Mode".
    2. In Safe Mode: Device Manager - Display adapters - Intel GMA 900 -
       Roll Back Driver (or Uninstall), then reboot;
       alternatively run uninstall.bat from this folder.
    3. Last Known Good Configuration (F8) also works if the driver was just
       installed.

Rollback
  pnputil -d oem<NN>.inf     (or Device Manager -> Roll Back Driver)
  bcdedit /set testsigning off
EOF

chmod 644 "$DIST/README-INSTALL.txt"

step "build Windows installer (NSIS)"
if command -v makensis >/dev/null 2>&1; then
    makensis -V2 -INPUTCHARSET UTF8 -DDIST="$DIST" \
        -DPRODUCT_VERSION="$VERSION" -DDRIVER_VERSION="$DRIVER_VERSION_NUM" \
        -DOUTFILE="$DIST/gma900-setup-$VERSION.exe" "$ROOT/installer/gma900.nsi" \
        || die "NSIS installer build failed"
    info "installer: dist/gma900-setup-$VERSION.exe ($(stat -c '%s' "$DIST/gma900-setup-$VERSION.exe") bytes)"
else
    info "makensis not found - installer skipped (apt install nsis)"
fi

cat >"$DIST/sha256sums.txt" <<EOF
# sha256 of the package files
EOF
(
    cd "$DIST"
    sha256sum gma900.sys gma900-x64.sys gma900.inf gma900-diag.exe \
        gma900-bind.exe gma900-pecheck.exe gma900-uninstall.exe \
        gma900-report.exe *.bat \
        README-INSTALL.txt PREVIEW.txt >>sha256sums.txt
    if [ -f "gma900-setup-$VERSION.exe" ]; then
        sha256sum "gma900-setup-$VERSION.exe" >>sha256sums.txt
    fi
)

ARCHIVE="$DIST/gma900-wddm-$VERSION.tar.gz"
PACKAGE_FILES=(gma900.sys gma900.inf gma900-diag.exe gma900-bind.exe
    gma900-pecheck.exe gma900-uninstall.exe gma900-report.exe
    gma900-rootdev.exe install.bat uninstall.bat
    collect-logs.bat diagnostics.bat README-INSTALL.txt PREVIEW.txt
    sha256sums.txt)
if [ -f "$DIST/gma900.cat" ]; then PACKAGE_FILES+=(gma900.cat); fi
tar -czf "$ARCHIVE" -C "$DIST" "${PACKAGE_FILES[@]}"
info "archive: dist/$(basename "$ARCHIVE")"

step "summary"
info "unit tests   : $([ "${SKIP_TESTS:-0}" = "1" ] && echo skipped || echo PASS)"
info "driver x86   : $(stat -c '%s' "$BUILD/sys_x86/gma900.sys") bytes (gate OPEN, preview)"
info "driver x64   : $(stat -c '%s' "$BUILD/sys_x64/gma900.sys") bytes"
info "registers    : 43 constants match i915"
info "INF lint     : OK"
info "batch lint   : OK"
info "diag tool    : $(stat -c '%s' "$BUILD/tools/gma900-diag.exe") bytes"
info "package      : $DIST"
printf '%sBUILD AND TEST OK%s\n' "$C_OK" "$C_OFF"
exit 0
