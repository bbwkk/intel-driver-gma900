#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# scripts/package_release.sh - build the public release archive from dist/.
#
# Usage: scripts/package_release.sh
# Output: dist/gma900-wddm-v<VERSION>-win7-x86.zip
#         dist/SHA256SUMS
#
# Requires scripts/build_and_test.sh to have populated dist/ first.  The zip
# is built with python3 (no zip binary needed).  The development-only QEMU
# device IDs are stripped from the release INF.  The signature artefacts
# (gma900.cat + gma900-test.crt) are included only when the signing step
# produced them; the archive is unsigned otherwise.
# ---------------------------------------------------------------------------
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="$(tr -d '[:space:]' < "$ROOT/VERSION")"
DIST="$ROOT/dist"
OUT="$DIST/gma900-wddm-v${VERSION}-win7-x86.zip"

for f in gma900.inf gma900.sys gma900umd.dll; do
    [ -f "$DIST/$f" ] || {
        echo "error: $DIST/$f missing - run scripts/build_and_test.sh first" >&2
        exit 1
    }
done

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# release INF: drop the QEMU test devices (development / VM bring-up only)
grep -v -e 'PCI\\VEN_1B36&DEV_0005' -e 'PCI\\VEN_1234&DEV_1111' \
    "$DIST/gma900.inf" > "$TMP/gma900.inf"

cp "$DIST/gma900.sys" "$DIST/gma900umd.dll" "$TMP/"
[ -f "$DIST/gma900-diag.exe" ] && cp "$DIST/gma900-diag.exe" "$TMP/"
[ -f "$DIST/install.bat" ] && cp "$DIST/install.bat" "$TMP/"
[ -f "$DIST/uninstall.bat" ] && cp "$DIST/uninstall.bat" "$TMP/"
[ -f "$ROOT/LICENSE" ] && cp "$ROOT/LICENSE" "$TMP/LICENSE"
[ -f "$ROOT/NOTICE" ] && cp "$ROOT/NOTICE" "$TMP/NOTICE"
[ -f "$ROOT/docs/INSTALL.txt" ] && cp "$ROOT/docs/INSTALL.txt" "$TMP/INSTALL.txt"
[ -f "$ROOT/tools/enable_aero.cmd" ] && cp "$ROOT/tools/enable_aero.cmd" "$TMP/enable_aero.cmd"
[ -f "$ROOT/tools/disable_aero.cmd" ] && cp "$ROOT/tools/disable_aero.cmd" "$TMP/disable_aero.cmd"
if [ -f "$DIST/gma900.cat" ]; then
    cp "$DIST/gma900.cat" "$TMP/"
    [ -f "$DIST/gma900-test.crt" ] && cp "$DIST/gma900-test.crt" "$TMP/"
fi

python3 - "$TMP" "$OUT" "$DIST/SHA256SUMS" "$VERSION" <<'PY'
import hashlib, os, sys, zipfile
src, out, sums, version = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]

def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()

with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for name in sorted(os.listdir(src)):
        path = os.path.join(src, name)
        if os.path.isfile(path):
            z.write(path, name)

with open(sums, 'w') as f:
    f.write('# sha256 of the v%s release package files\n' % version)
    for name in sorted(os.listdir(src)):
        path = os.path.join(src, name)
        if os.path.isfile(path):
            f.write('%s  %s\n' % (sha(path), name))
    f.write('%s  %s\n' % (sha(out), os.path.basename(out)))
PY

echo "created: $OUT ($(stat -c '%s' "$OUT") bytes)"
echo "created: $DIST/SHA256SUMS"
