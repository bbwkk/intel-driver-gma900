# gma900 WDDM 1.1 driver — v0.1.0 (BBWK-GMA900)

First public release: an open-source WDDM 1.1 display driver for the Intel
GMA 900 family on Windows 7 x86, with a D3D9Ex user-mode display driver that
passes the Direct3D 9Ex device-creation path on real hardware.

## What's inside

- `gma900.sys` — WDDM 1.1 kernel-mode display miniport (x86):
  native 1280×800 LVDS, panel-fitter modes 1024×768 / 800×600, GTT aperture
  paging, hardware cursor 64×64 ARGB (+ outlined monochrome I-beam),
  `GetScanLine`, VSync interrupt handler skeleton.
- `gma900umd.dll` — D3D9Ex user-mode driver: `OpenAdapter`, `D3DCAPS9`
  (PS 2.0 / VS 2.0, MaxTex 2048), `FORMATOP` table, all 121
  `D3DDDI_DEVICEFUNCS` slots, resource create/open/destroy, `Lock`/`Unlock`,
  `Present`, `Clear`, `ColorFill`, `Blt` (software).
- `gma900.inf` — one-step installation, copies the UMD to System32 and sets
  `UserModeDriverName = "gma900umd.dll"`, `InstalledDisplayDrivers =
  "gma900umd"`, provider `BBWK-GMA900`.
- `gma900-diag.exe`, `install.bat`, `uninstall.bat`, `LICENSE`, `INSTALL.txt`.

## Supported hardware (function 0)

| PCI ID | Chipsets |
| --- | --- |
| `8086:2592` | mobile 915GM / 915GMS / 910GML |
| `8086:2582` | desktop 915G / 915GV / 910GL |
| `8086:258A` | server E7221 |
| `8086:2782` | desktop 915G / 915GV / 910GL |

Function 1 (`8086:2792`) is intentionally not bound.

## Verified on hardware

Acer Aspire 1640 (915GM, 1280×800 LVDS), Windows 7 x86:

- desktop runs at 1280×800, 1024×768 and 800×600 (panel fitter);
- `Direct3DCreate9Ex` → `CreateDeviceEx` → `Clear` → `PresentEx` all return
  `S_OK`; 20 presents without crash;
- `GetAdapterModeCount(X8R8G8B8) = 3`, `GetAdapterDisplayModeEx = S_OK`;
- hardware cursor, I-beam outline, `GetScanLine` active (`get-scanline`
  counter in the thousands).

## Known limitations

- No Windows Aero / DWM composition yet (Basic theme only); software
  rasterizer for `DrawPrimitive*` is the next stage.
- No hardware 2D/3D engine usage yet (no Ring Buffer / PS 2.0); blits are
  CPU `rep movsl` into the write-combined aperture.
- No S3/S4 sleep-resume, no DPMS, external VGA/EDID not driven.
- Unsigned build: install through Device Manager → *Update driver* →
  *Have Disk* → `gma900.inf` (`pnputil -a` only works for a signed test
  build with `gma900.cat`; then enable test signing and import the test
  certificate).

## Installation

See `INSTALL.txt` in the archive, or `README.md` in the repository.

## Checksums

`SHA256SUMS` accompanies the archive assets on the release page.
