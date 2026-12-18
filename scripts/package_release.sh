#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# scripts/package_release.sh - build the public release archive from dist/.
#
# Usage: scripts/package_release.sh
# Output: dist/gma900-wddm-v<VERSION>-win7-x86.zip
#
# Requires scripts/build_and_test.sh to have populated dist/ first.  The zip
# is built with python3 (no zip binary needed).  The signature artefacts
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

cp "$DIST/gma900.inf" "$DIST/gma900.sys" "$DIST/gma900umd.dll" "$TMP/"
[ -f "$DIST/gma900-diag.exe" ] && cp "$DIST/gma900-diag.exe" "$TMP/"
[ -f "$DIST/install.bat" ] && cp "$DIST/install.bat" "$TMP/"
[ -f "$DIST/uninstall.bat" ] && cp "$DIST/uninstall.bat" "$TMP/"
[ -f "$ROOT/LICENSE" ] && cp "$ROOT/LICENSE" "$TMP/LICENSE"
[ -f "$ROOT/docs/INSTALL.txt" ] && cp "$ROOT/docs/INSTALL.txt" "$TMP/INSTALL.txt"
if [ -f "$DIST/gma900.cat" ]; then
    cp "$DIST/gma900.cat" "$TMP/"
    [ -f "$DIST/gma900-test.crt" ] && cp "$DIST/gma900-test.crt" "$TMP/"
fi

python3 - "$TMP" "$OUT" <<'PY'
import os, sys, zipfile
src, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for name in sorted(os.listdir(src)):
        path = os.path.join(src, name)
        if os.path.isfile(path):
            z.write(path, name)
PY

echo "created: $OUT ($(stat -c '%s' "$OUT") bytes)"
