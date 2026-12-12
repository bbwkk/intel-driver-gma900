#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# scripts/sign.sh - sign gma900.sys with the project test certificate.
#
# Requires osslsigncode (Debian/Ubuntu: apt-get install osslsigncode) and the
# certificate produced by scripts/gen_cert.sh.  The resulting binary is only
# usable with "TESTSIGNING ON" on Windows 7.
#
# Usage: scripts/sign.sh [path/to/gma900.sys]
# ---------------------------------------------------------------------------
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CERT_DIR="$ROOT/scripts/certs"
PFX="$CERT_DIR/gma900-test.pfx"
TARGET="${1:-$ROOT/dist/gma900.sys}"
SIGNED="${TARGET%.sys}-signed.sys"

command -v osslsigncode >/dev/null 2>&1 || {
    echo "error: osslsigncode is not installed (apt-get install osslsigncode)" >&2
    exit 1
}
[ -f "$PFX" ] || {
    echo "error: $PFX missing - run scripts/gen_cert.sh first" >&2
    exit 1
}
[ -f "$TARGET" ] || {
    echo "error: $TARGET missing - run scripts/build_and_test.sh first" >&2
    exit 1
}

echo "==> signing $(basename "$TARGET")"
osslsigncode sign \
    -pkcs12 "$PFX" -pass "" \
    -n "gma900 WDDM 1.1 test driver" \
    -i "https://example.invalid/gma900" \
    -h sha256 \
    -in "$TARGET" -out "$SIGNED"

mv "$SIGNED" "$TARGET"
echo "signed: $TARGET"
echo
echo "NOTE: this is a self-signed test signature. The laptop needs"
echo "      'bcdedit /set testsigning on' and the certificate in the"
echo "      Trusted Root / Trusted Publishers stores."
