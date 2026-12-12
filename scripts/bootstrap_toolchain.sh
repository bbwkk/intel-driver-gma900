#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# scripts/bootstrap_toolchain.sh - optional, rootless toolchain for sandboxes.
#
# On a normal Ubuntu/Debian machine the project only needs:
#
#     sudo apt-get install build-essential gcc-mingw-w64-i686 \
#                          gcc-mingw-w64-x86-64 osslsigncode python3
#
# Some CI sandboxes (including the one this project was developed in) run as an
# unprivileged user without a compiler.  This script bootstraps exactly the
# same toolchain *without root* by extracting the needed Debian packages into
# .toolchain/sysroot and generating compiler wrappers in .toolchain/bin that
# scripts/build_and_test.sh picks up automatically.
#
# Requirements: python3, curl (or wget), dpkg-deb, xz support in python.
# The script is a no-op when native and MinGW compilers are already installed.
# ---------------------------------------------------------------------------
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TOOLCHAIN="$ROOT/.toolchain"
SUITE="${DEBIAN_SUITE:-bookworm}"
MIRROR="${DEBIAN_MIRROR:-https://deb.debian.org/debian}"
ARCH="amd64"

log() { printf '==> %s\n' "$*"; }
die() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }

have_native=0
have_mingw=0
command -v gcc >/dev/null 2>&1 && have_native=1
if command -v i686-w64-mingw32-gcc >/dev/null 2>&1 &&
   command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
    have_mingw=1
fi

if [ "$have_native" = "1" ] && [ "$have_mingw" = "1" ]; then
    log "toolchain already installed (gcc + MinGW-w64) - nothing to do"
    exit 0
fi

command -v python3 >/dev/null 2>&1 || die "python3 is required"
command -v dpkg-deb >/dev/null 2>&1 || die "dpkg-deb is required"

mkdir -p "$TOOLCHAIN/debs" "$TOOLCHAIN/sysroot" "$TOOLCHAIN/bin"

INDEX="$TOOLCHAIN/debs/Packages.xz"
if [ ! -s "$INDEX" ]; then
    log "downloading package index ($SUITE/$ARCH)"
    curl -fsSL -o "$INDEX" \
        "$MIRROR/dists/$SUITE/main/binary-$ARCH/Packages.xz" ||
        die "could not download $MIRROR/dists/$SUITE/main/binary-$ARCH/Packages.xz"
fi

log "resolving and extracting gcc + MinGW-w64 packages"
INDEX="$INDEX" MIRROR="$MIRROR" TOOLCHAIN="$TOOLCHAIN" python3 - <<'PYEOF'
import lzma, os, re, subprocess, sys, urllib.request

index = os.environ['INDEX']
mirror = os.environ['MIRROR']
toolchain = os.environ['TOOLCHAIN']
debs = os.path.join(toolchain, 'debs')
root = os.path.join(toolchain, 'sysroot')

ROOTS = [
    'gcc-12', 'libc6-dev', 'binutils', 'libasan8', 'libubsan1', 'libc6',
    'gcc-mingw-w64-i686-win32', 'gcc-mingw-w64-x86-64-win32',
    'mingw-w64-i686-dev', 'mingw-w64-x86-64-dev',
    'binutils-mingw-w64-i686', 'binutils-mingw-w64-x86-64',
]

raw = lzma.open(index, 'rt', encoding='utf-8', errors='replace').read()
pkgs, provides = {}, {}
for block in raw.split('\n\n'):
    if not block.strip():
        continue
    fields, cur = {}, None
    for line in block.split('\n'):
        if line[:1] in (' ', '\t') and cur:
            fields[cur] += ' ' + line.strip()
        elif ':' in line:
            key, value = line.split(':', 1)
            cur = key.strip()
            fields[cur] = value.strip()
    name = fields.get('Package')
    if not name or fields.get('Architecture') not in ('amd64', 'all'):
        continue
    pkgs.setdefault(name, fields)

def deps(text):
    out = []
    for clause in text.split(','):
        first = clause.split('|')[0].strip()
        m = re.match(r'([A-Za-z0-9][A-Za-z0-9.+\-]+)', first)
        if m:
            out.append(m.group(1))
    return out

for name, fields in pkgs.items():
    for virtual in deps(fields.get('Provides', '')):
        provides.setdefault(virtual, name)

queue, seen, need, missing = list(ROOTS), set(), [], []
while queue:
    name = queue.pop(0)
    if name in seen:
        continue
    seen.add(name)
    fields = pkgs.get(name)
    if fields is None:
        (queue.append(provides[name]) if name in provides else missing.append(name))
        continue
    need.append(name)
    for dep in deps(fields.get('Depends', '')) + deps(fields.get('Pre-Depends', '')):
        if dep not in seen:
            queue.append(dep)

if missing:
    print('unresolved (ignored):', ', '.join(sorted(set(missing))))

for name in sorted(need):
    filename = pkgs[name]['Filename']
    path = os.path.join(debs, os.path.basename(filename))
    if not os.path.exists(path):
        url = mirror + '/' + filename
        print('fetch', url)
        urllib.request.urlretrieve(url, path)
    subprocess.check_call(['dpkg-deb', '-x', path, root])

print(f'extracted {len(need)} packages into {root}')
PYEOF

SYSROOT="$TOOLCHAIN/sysroot"
GCC_LIB_DIR="$SYSROOT/usr/lib/gcc/x86_64-linux-gnu/12"
[ -d "$GCC_LIB_DIR" ] || die "unexpected sysroot layout: $GCC_LIB_DIR missing"

write_wrapper() { # write_wrapper <name> <executable> <extra args...>
    local name="$1"; shift
    local exe="$1"; shift
    {
        echo '#!/bin/sh'
        echo "R=\"$SYSROOT\""
        echo 'export LD_LIBRARY_PATH="$R/usr/lib/x86_64-linux-gnu:$R/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"'
        printf 'exec "$R/usr/bin/%s" --sysroot="$R" ' "$exe"
        printf '%s ' "$@"
        echo '"$@"'
    } >"$TOOLCHAIN/bin/$name"
    chmod +x "$TOOLCHAIN/bin/$name"
}

log "generating compiler wrappers in .toolchain/bin"
write_wrapper gcc gcc-12 -B"$GCC_LIB_DIR" -B"$SYSROOT/usr/bin"
write_wrapper i686-w64-mingw32-gcc i686-w64-mingw32-gcc-12-win32
write_wrapper x86_64-w64-mingw32-gcc x86_64-w64-mingw32-gcc-12-win32
write_wrapper dlltool32 i686-w64-mingw32-dlltool
write_wrapper dlltool64 x86_64-w64-mingw32-dlltool

log "done"
echo
echo "native : $("$TOOLCHAIN/bin/gcc" --version | head -n 1)"
echo "x86    : $("$TOOLCHAIN/bin/i686-w64-mingw32-gcc" --version | head -n 1)"
echo "x64    : $("$TOOLCHAIN/bin/x86_64-w64-mingw32-gcc" --version | head -n 1)"
echo
echo "Now run: ./scripts/build_and_test.sh"
