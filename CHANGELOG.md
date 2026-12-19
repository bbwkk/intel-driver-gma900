# Changelog

All notable changes to this project are documented here.
Versions follow [Semantic Versioning](https://semver.org/).

## [0.2.0] - 2026-12-19

Windows 7 Aero Glass (DWM) works live through the software 2D pipeline, the
driver is relicensed under Apache License 2.0 and the release package ships
`NOTICE`.

### Added
- **Software 2D rasterizer with vs_2_0 / ps_2_0 interpreter**
  (`umd/sw_rast.c`): triangle list/strip/fan, scissor, viewport, colour write
  mask, alpha blending, A8R8G8B8/X8R8G8B8/A8/L8/A8L8 textures, fast integer
  scanline paths for axis-aligned quads, 8-tap Aero Glass blur (496B/604B
  shader fast paths with horizontal bilinear interpolation), 112B/76B/88B/96B
  DWM shader fast paths, fixed-point scaled sampling.
- **RAM shadow buffers + dirty-rect Present**: GPU resources are cached in a
  RAM shadow (`malloc` for non-primary pool-2), `Present` flushes only the
  dirty rectangle into the WDDM allocation (0 ms when nothing changed),
  `copy_ms` / `cb_ms` / `dirty=WxH` / `frame(draw/blt/texblt/create)` logging.
- **Fast `Blt` / `TexBlt` / `sw_rast`**: 1:1 `Blt` via row `memmove`, scaled
  `Blt` via 16.16 fixed point, `TexBlt` via row `memcpy`, frame profiling in
  `Present`.
- **Aero enable/disable helpers**: `tools/enable_aero.cmd`,
  `tools/disable_aero.cmd` (now shipped in the release zip), atomic
  screenshot helper.
- **PE import policy check** in `scripts/build_and_test.sh` (UMD may import
  only `KERNEL32.dll` + `msvcrt.dll`; KMD only `ntoskrnl.exe` / `hal.dll` /
  `dxgkrnl.sys`).
- **License change**: project relicensed from MIT to **Apache License 2.0**
  across the whole history, `NOTICE` added.

### Verified on hardware (Acer Aspire 1640, Windows 7 x86)
- Live Windows 7 Aero Glass desktop with DWM: 8-tap blur, window shadows,
  transparent taskbar/window frames, hover highlight; `DwmIsCompositionEnabled
  = 1`, `d3d9_test` / `d3d10l9_test` pass with composition enabled,
  `D3D10CreateDevice1(HARDWARE, FEATURE_LEVEL_9_1) = 0` (`0x9100`).
- Full Aero frame in ~48-70 ms; window drag: `blt` ≈ 0 ms , draw ≈ 31 ms per
  ~6 draws, `copy_ms` 0-16 ms, `cb_ms` = 0.

### Known limitations
- The 2D pipeline is a **CPU software rasterizer** — no hardware 2D/3D engine
  (ring buffer, `XY_SRC_COPY_BLT`, PS pipeline) yet; no OpenGL.
- No S3/S4 sleep-resume, no external VGA output / EDID (only the internal
  LVDS panel).
- 304B ClearType (BLENDFACTOR) shader still uses the float interpreter.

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
