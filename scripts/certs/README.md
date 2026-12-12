# Test signing certificate

`scripts/gen_cert.sh` creates a **self-signed** code signing certificate for
"TESTSIGNING ON" experiments on the target GMA 900 machine:

| file | purpose |
| --- | --- |
| `gma900-test.key` | RSA-3072 private key (PEM, unencrypted) |
| `gma900-test.crt` | self-signed certificate (PEM) |
| `gma900-test.pfx` | PKCS#12 bundle with empty password, used by `osslsigncode` |

The private key and the bundle are **not** committed (see `.gitignore`); they
are local build artefacts. Never reuse this certificate for anything but the
test machine: it is not trusted by any real CA, it has no timestamping and it
expires like any other self-signed certificate.

## On the laptop (Windows 7 x86)

```cmd
certutil -addstore Root gma900-test.crt
certutil -addstore TrustedPublisher gma900-test.crt
bcdedit /set testsigning on
```

Reboot, install the driver, and remember that a test-signed driver only loads
while testsigning is enabled (and, on a 64-bit kernel, with the WDK's own
signing as well - not applicable to this x86-only target).
