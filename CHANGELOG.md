# Changelog

All notable changes to this project are documented here.
Versions follow [Semantic Versioning](https://semver.org/).

## [0.1.0] - 2026-12-18

First public release: WDDM 1.1 display driver + D3D9Ex HAL bring-up
(`BBWK-GMA900`).

### Added
- **WDDM 1.1 miniport `gma900.sys`** for Intel GMA 900 (8086:2592 / 2582 /
  258A / 2782, function 0): native 1280×800 LVDS, panel-fitter scaling for
  1024×768 and 800×600, GTT aperture paging, hardware 64×64 ARGB cursor with
  outlined monochrome I-beam, `GetScanLine`, VSync interrupt handler, IRQ
  masking/synchronisation.
- **D3D9Ex user-mode driver `gma900umd.dll`**: `OpenAdapter`, `GetCaps`
  (D3DCAPS9, format table with `FORMATOP`, query caps), `CreateDevice`, all
  121 `D3DDDI_DEVICEFUNCS` slots, resource create/open/destroy via runtime
  callbacks, `Lock`/`Unlock`, `Present`, `Clear`, `ColorFill`, `Blt`.
- Optimised `Present` path: variable-length packet with all dirty subrects,
  SPSC queue between `Present` and `SubmitCommand`, `rep movsl`/`rep stosl`
  copies, Y/X-band same-buffer ordering, `sfence`.
- One-step INF installation (`gma900umd.dll` → System32,
  `UserModeDriverName = "gma900umd.dll"`, `InstalledDisplayDrivers =
  "gma900umd"`), provider `BBWK-GMA900`.
- Release packaging (`scripts/package_release.sh`) and documentation
  (`README.md`, `ROADMAP.md`, `docs/RELEASE_v0.1.0.md`).

### Changed
- Debug logging is opt-in: UMD log only with `C:\Users\Public\gma900umd.debug`,
  KMD registry trace only with `Gma900DebugTrace = 1`.

### Verified
- Real hardware: Acer Aspire 1640 (915GM), Windows 7 x86 — desktop 1280×800,
  `Direct3DCreate9Ex → CreateDeviceEx → Clear → PresentEx = S_OK`,
  `done 20 presents`.

### Known limitations
- No Aero/DWM composition yet; no hardware 2D/3D engine usage (software 2D
  only); no S3/S4; external VGA/EDID not driven.

[0.1.0]: ../../releases/tag/v0.1.0
