#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# scripts/gen_cert.sh - create the self-signed test signing certificate.
#
# The certificate is only good for "TESTSIGNING ON" experiments on the target
# laptop; it is not a real code signing certificate and cannot be used to sign
# a driver for normal distribution.  Outputs (git-ignored, never commit keys):
#
#   scripts/certs/gma900-test.key   RSA private key (PEM, unencrypted)
#   scripts/certs/gma900-test.crt   self-signed certificate (PEM)
#   scripts/certs/gma900-test.pfx   PKCS#12 bundle used by osslsigncode
# ---------------------------------------------------------------------------
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CERT_DIR="$ROOT/scripts/certs"
DAYS="${DAYS:-3650}"
SUBJECT="${SUBJECT:-/CN=gma900 WDDM test signing/O=gma900 project/OU=local}"

command -v openssl >/dev/null 2>&1 || {
    echo "error: openssl is not installed" >&2
    exit 1
}

mkdir -p "$CERT_DIR"

if [ -f "$CERT_DIR/gma900-test.crt" ] && [ "${FORCE:-0}" != "1" ]; then
    echo "certificate already exists: $CERT_DIR/gma900-test.crt"
    echo "use FORCE=1 to regenerate"
    exit 0
fi

echo "==> generating self-signed code signing certificate"
openssl req -x509 -newkey rsa:3072 -sha256 -days "$DAYS" -nodes \
    -keyout "$CERT_DIR/gma900-test.key" \
    -out "$CERT_DIR/gma900-test.crt" \
    -subj "$SUBJECT" \
    -addext "basicConstraints=critical,CA:TRUE" \
    -addext "keyUsage=critical,digitalSignature,keyCertSign" \
    -addext "extendedKeyUsage=codeSigning"

openssl pkcs12 -export \
    -inkey "$CERT_DIR/gma900-test.key" \
    -in "$CERT_DIR/gma900-test.crt" \
    -out "$CERT_DIR/gma900-test.pfx" \
    -passout pass:

echo "certificate : $CERT_DIR/gma900-test.crt"
echo "private key : $CERT_DIR/gma900-test.key"
echo "pkcs12      : $CERT_DIR/gma900-test.pfx (empty password)"
echo
echo "Install the certificate on Windows 7 (elevated cmd):"
echo "  certutil -addstore Root   gma900-test.crt"
echo "  certutil -addstore TrustedPublisher gma900-test.crt"
echo "then: bcdedit /set testsigning on"
