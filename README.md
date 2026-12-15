<div align="center">
  <img src="docs/assets/logo.svg" width="96" height="96" alt="Intel GMA 900">
  <h1>gma900</h1>
  <p><em>WDDM 1.1 display driver for Intel GMA 900 · Windows 7 x86</em></p>

  [![License](https://img.shields.io/badge/license-MIT-blue?style=flat-square)](LICENSE)
  [![Platform](https://img.shields.io/badge/platform-Windows%207%20x86-0078d4?style=flat-square)](#supported-hardware)
  [![WDDM](https://img.shields.io/badge/WDDM-1.1-2b6cb0?style=flat-square)](#why-wddm-11-and-not-kmdod)
  [![Stage](https://img.shields.io/badge/stage-1%20of%203-718096?style=flat-square)](#status)
  [![Release](https://img.shields.io/github/v/release/bbwkk/intel-driver-gma900?style=flat-square)](https://github.com/bbwkk/intel-driver-gma900/releases)

  [Features](#features) · [Build](#quick-start) · [Install](#installing-on-the-target-machine) · [Diagnostics](#diagnostics) · [Architecture](#architecture) · [Docs](#documentation)

  **English** · [Русский](README.ru.md)
</div>

Display driver for the integrated **Intel GMA 900** graphics (Gen 3.0
"Alviso", 915G / 915GM / 910GL / 910GML and the E7221 server chipset) on
Windows 7 x86. Development happens on Linux: the platform-independent logic
and the unit tests are built natively with ASan/UBSan, the kernel driver is
cross-compiled with MinGW-w64.

> The project is not tied to one machine: it supports the whole GMA 900
> family. The Acer Aspire 1640 laptop is only the reference machine used for
> testing on real hardware.

> [!WARNING]
> **1.3.0-preview** opens the ABI gate: `DriverEntry` calls `DxgkInitialize()`
> and hands dxgkrnl the full DDI table. The WDDM 1.1 structures are verified
> against the official WDK 10.0.26100 headers, but the DDIs themselves are
> Stage 1 stubs — the first start can hang or blue-screen the machine. Safe
> Mode + "Last Known Good Configuration" must be available before installing.
> The stable 1.2.x package keeps the gate closed and cannot blue-screen.
> See [docs/WDDM_ABI.md](docs/WDDM_ABI.md).

## Supported hardware

| PCI ID (function 0) | Chipsets | Notes |
| --- | --- | --- |
| `PCI\VEN_8086&DEV_2592` | mobile 915GM / 915GMS / 910GML | LVDS + VGA, second function `DEV_2792` is not bound |
| `PCI\VEN_8086&DEV_2582` | desktop 915G / 915GV / 910GL | VGA / DVI via SDVO |
| `PCI\VEN_8086&DEV_258A` | server E7221 | same display block |

The device ID list comes from `INTEL_I915G_IDS` / `INTEL_I915GM_IDS` in the
Linux kernel and lives in [core/pci.h](core/pci.h). The INF linter reads it
from there, so `.inf` and code cannot drift apart.

## Features

- **One driver for the whole GMA 900 family** — a shared ID list, no
  `SUBSYS`-specific entries in the INF.
- **Isolated logic** — register access, BAR validation and display state
  parsing live in `core/` (plain C11, no OS dependency); the kernel only
  forwards MMIO through `core/hal.h`.
- **Testable without hardware** — a 512 KiB mock MMIO with an access log,
  BIOS fixtures for 1280×800 LVDS and 1024×768 VGA, 152 assertions under
  ASan/UBSan.
- **Verified register addresses** — 43 constants from `core/regs.h` are
  machine-checked against the i915 excerpts on every build.
- **Safe resource validation** — BAR0 = 512 KiB MMIO, BAR1 = 8 bytes I/O,
  BAR2 = 256 MiB GMADR, BAR3 = 256 KiB GTT; type, size, alignment, overlaps
  and "window above 4 GiB on a 32-bit OS" are all checked.
- **On-target diagnostics** — `gma900-diag.exe` plus `.bat` scripts for
  install, removal and log collection (including BugCheck and `DbgPrint`).
- **INF linter** — validates package structure, ClassGUID, hardware IDs, the
  service section and the ban on binding the legacy `DEV_2792` function.

## Status

| Stage | Scope | State |
| --- | --- | --- |
| 1 | Project skeleton, mock tests, minimal WDDM driver, INF, packaging | Done; ABI verified against WDK 10.0.26100; 1.3.0-preview opens the gate |
| 2 | GMBUS/EDID, DPLL, native modesetting, VidPN | Not started |
| 3 | S3/S4, hardware cursor, output optimisation | Not started |

The detailed checklist, design decisions and the next step are in
[STATE.md](STATE.md).

## Quick start

You need Linux x86_64, `bash`, `python3`, a compiler with ASan/UBSan and
MinGW-w64:

```sh
# Debian / Ubuntu
sudo apt-get install build-essential gcc-mingw-w64-i686 gcc-mingw-w64-x86-64 \
                     osslsigncode python3

# if there is no compiler and no root (e.g. inside a CI sandbox)
./scripts/bootstrap_toolchain.sh

# the mandatory verification loop
./scripts/build_and_test.sh
```

The script builds the tests, cross-compiles the driver for x86 and x64,
link-checks the ABI variant, verifies the register map, lints the INF and
packages `dist/`:

```text
dist/
├── gma900.sys              WDDM 1.1 miniport, Windows 7 x86
├── gma900.inf              installation file
├── gma900-diag.exe         on-target diagnostics
├── install.bat             install (as Administrator)
├── uninstall.bat           removal
├── collect-logs.bat        logs and BugCheck collection
├── gma900-wddm-1.1.4.tar.gz
└── README-INSTALL.txt
```

> [!NOTE]
> Versions follow [SemVer](https://semver.org/) `MAJOR.MINOR.PATCH` (file
> `VERSION`). Windows requires a four-part driver version, so the INF carries
> the same version with a trailing `.0` (`1.1.0` → `1.1.0.0`); the INF linter
> enforces that match.

### Verification loop

| Step | What is checked |
| --- | --- |
| Unit tests | `core/` + mock MMIO under ASan/UBSan, 152 assertions |
| x86 cross-build | driver, PE native subsystem, `-Wall -Wextra -Werror` |
| x64 cross-build | type portability, `uintptr_t`/`SIZE_T` |
| ABI variant | `GMA900_WDDM_ABI_CONFIRMED=1` links against `dxgkrnl` |
| Registers | 43 constants of `core/regs.h` vs `docs/reference/i915_regs_gen3.h` |
| INF | `inf/inf_lint.py --strict` |
| Packaging | `dist/` + `sha256sums.txt` + archive |

## Installing on the target machine

Step-by-step instructions with the exact Russian UI labels:
[docs/INSTALL-ru.md](docs/INSTALL-ru.md).

1. Copy the contents of `dist/` (or the release archive) to a writable folder
   on a GMA 900 machine (the reference is the Acer Aspire 1640); a read-only
   USB stick will not work.
2. Right-click `install.bat` → **"Run as administrator"**. It enables
   `TESTSIGNING`, trusts the test certificate when shipped, stages the package
   (`pnputil -a gma900.inf`) and runs `gma900-bind.exe`, which forces the
   package onto the adapter (`UpdateDriverForPlugAndPlayDevices` with
   `INSTALLFLAG_FORCE`, the same API as `devcon update`). Confirm the
   "install this driver software anyway" prompt.
3. Reboot.
4. Install the staged driver from Device Manager: **Display adapters →
   Intel... → Update driver → Browse my computer → Let me pick → Have Disk →
   `gma900.inf` → "Intel GMA 900 ..." → "Install this driver software
   anyway"**.
5. Reboot and run `collect-logs.bat` (as Administrator).

The same manually:

```cmd
bcdedit /set testsigning on
certutil -addstore Root gma900-test.crt
certutil -addstore TrustedPublisher gma900-test.crt
pnputil -a gma900.inf
```

> [!IMPORTANT]
> Update the adapter under **Display adapters** ("Standard VGA Graphics
> Adapter"). The separate **"Video Controller"** device with a yellow mark is
> PCI function 1 (`DEV_2792`) — a legacy XPDM output that this driver
> intentionally does not bind. Leave it disabled or hidden; it does not affect
> the display. Pointing the wizard at it only produces "no drivers found".

> [!WARNING]
> `pnputil -i -a gma900.inf` cannot install this package. The driver is
> **unsigned**, and Windows ranks an unsigned package below the signed in-box
> "Standard VGA" driver, so the automatic device install picks the Microsoft
> driver instead. Staging (`pnputil -a`) succeeds — binding the driver must be
> done explicitly from Device Manager ("Have Disk"), which is the step above.
>
> The INF deliberately carries no `CatalogFile` line while the package is
> unsigned: naming a missing `.cat` makes the signature check fail. Signing
> the package with a test certificate (`scripts/gen_cert.sh`,
> `scripts/sign.sh`) removes the warning and the rank penalty.

Removal is `uninstall.bat` (as Administrator): it deletes the `oem*.inf`
package containing `gma900.sys` and the `gma900` service. The rollback is
also documented in `dist/README-INSTALL.txt`.

## Diagnostics

- `gma900-diag.exe` — adapter and hardware ID, bound driver and its version,
  device problem code, presence and build time of `gma900.sys`, service
  configuration and the current mode (1280×800 is expected on the reference
  machine).
- the driver also leaves a breadcrumb in its service key on every start
  (`Gma900DriverEntryRan`, `Gma900BuildStage`, `Gma900InterfaceVersion`), which
  `gma900-diag.exe` prints under `[driver entry marker]` — proof that the image
  loaded and `DriverEntry` ran, without any debugger;
- `gma900-report.exe` — **one click**: runs `gma900-diag.exe`, collects the same
  data as `collect-logs.bat` and packs it into
  `gma900-report-YYYYMMDD-HHMMSS.zip` next to itself (send that one file).
- `collect-logs.bat` — writes `systeminfo`, `bcdedit`, BugCheck events
  (Event ID 1001), `pnputil`, `driverquery`, the service configuration and
  the diag output into a timestamped folder. Put `dbgview.exe` (Sysinternals)
  next to it to also capture the driver's `DbgPrint` log (`gma900: ...`).
- Collected logs go to [logs/](logs/README.txt): a regression test is written
  from them first, then the fix.

> [!NOTE]
> GPU registers are not accessible from user mode: MMIO is privileged. The
> register snapshot is therefore printed by the driver itself through
> `DbgPrint`, while `gma900-diag.exe` reports the installation state and the
> current display mode.

## Architecture

```text
                    ┌──────────────────────────────┐
   Windows 7        │  sys/  (WDDM 1.1 miniport)   │
   dxgkrnl ───────► │  driver.c · hw.c · vidpn.c   │
                    │         │  gma900_hal        │
                    └─────────┼────────────────────┘
                              │ MMIO / delay / log
                    ┌─────────▼────────────────────┐
                    │  core/  (C11, no OS deps)    │
                    │  regs · bar · display · pci  │
                    └─────────▲────────────────────┘
                              │ the same HAL
                    ┌─────────┴────────────────────┐
                    │  tests/  mock MMIO 512 KiB   │
                    │  access log, fixtures, ASan  │
                    └──────────────────────────────┘
```

- **HAL** — the single entry point to the hardware: `read32`/`write32`/
  `delay_us`/`log`. In the kernel these are volatile MMIO loads/stores and
  `KeStallExecutionProcessor`; in tests a software simulator. (The WDK's
  `READ_REGISTER_ULONG` is a macro on x86 and Windows 7's ntoskrnl does not
  export it — importing it makes the driver fail to load with error 127.)
- **Registers** — byte offsets taken strictly from `i915_reg.h`; every block
  names its source `#define` in a comment. No "approximately like this"
  addresses.
- **BAR** — the `BAR0/BAR1/BAR2/BAR3` layout is validated before the first
  hardware access; on mismatch the driver refuses to start instead of
  guessing.
- **VidPN (Stage 1)** — the BIOS mode is passed through: the driver only
  reads the state and reports two outputs (LVDS and VGA) without
  reprogramming anything.

### Why WDDM 1.1 and not KMDOD

KMDOD (`DxgkInitializeDisplayOnlyDriver`) appeared in Windows 8 only and will
not load on Windows 7. Windows 7 needs the WDDM 1.0/1.1 interface
(`DXGKDDI_INTERFACE_VERSION_WIN7`, `0x2005`), which is what this driver
implements.

## Repository layout

```text
core/                platform independent logic (C11, no OS)
  hal.h              MMIO / delay / log interface
  regs.h             i915GM (Gen 3) register map with sources
  pci.h/.c           GMA 900 family device IDs
  bar.h/.c           PCI BAR decoding and validation
  display.h/.c       snapshot of the display state left by the BIOS
  format.h/.c        tiny snprintf for the kernel and tests
sys/                 Windows kernel driver (MinGW-w64)
  driver.c           DriverEntry and device lifecycle
  hw.c               resources → BAR, mapping, HAL over port I/O
  vidpn.c            Stage 1 VidPN stubs
  wddm_compat.h      reconstructed WDDM 1.1 (ABI unverified)
  support.c          memset/memcpy/memmove for the -nostdlib build
  imports/*.def      ntoskrnl/dxgkrnl import libraries
inf/                 INF + linter
tests/               native tests and mock MMIO
tools/               gma900_diag.c — Windows diagnostics
docs/                WDDM_ABI.md, reference/ (i915 excerpts), assets/
logs/                drop BSOD/DbgView logs here
scripts/             build, signing, certificate, toolchain bootstrap, windows/*.bat
```

## Tests

```text
$ ./scripts/build_and_test.sh
==> unit tests (ASan + UBSan)
    152 assertions, 0 failures
==> cross compile kernel driver (x86, Win7)
==> cross compile kernel driver (x64, portability check)
==> cross compile ABI-confirmed variant (x86, compile/link check only)
==> register map cross-check
    43 constants verified, 0 mismatch(es), 0 skipped
==> INF lint
gma900.inf: OK (0 warning(s))
BUILD AND TEST OK
```

## Documentation

- [STATE.md](STATE.md) — status, design decisions, limitations, next step.
- [docs/WDDM_ABI.md](docs/WDDM_ABI.md) — what to verify against the WDK
  before enabling real driver start-up.
- [docs/reference/NOTES.md](docs/reference/NOTES.md) — provenance and sha256
  of the i915 reference excerpts.

## Limitations

- The WDDM 1.1 structures are now verified against Microsoft's official WDK
  10.0.26100 headers (the WDK NuGet package), and the layout is asserted at
  compile time; the ABI gate stays on until the first gate-enabled run is
  tested on hardware.
- Only a subset of DDIs is registered: `CreateDevice`, `Present`, `Render`,
  `BuildPagingBuffer`, `SetPowerState` are Stage 2–3.
- EDID is not read yet (GMBUS is Stage 2), so VidPN does not enumerate modes.
- The first installation attempt on the reference laptop showed that
  `pnputil -i -a` cannot install this unsigned package unattended; the driver
  is staged correctly and must be bound from Device Manager. Installing it
  should then report code 10 because of the Stage 1 gate — that is expected.

The project is distributed under the MIT licence — see [LICENSE](LICENSE).
