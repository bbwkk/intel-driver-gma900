# Changelog

All notable changes to this project are documented here.
Versions follow [Semantic Versioning](https://semver.org/).

## [0.4.0] - 2026-12-21

Stage 5 complete: the **end-to-end WDDM UMD → KMD DMA pipeline** is live —
the D3D9Ex user-mode driver builds validated Gen3 command buffers, the
miniport pre-patches them in `DxgkDdiRender` / `DxgkDdiPatch` and submits
them through a **hardware `MI_BATCH_BUFFER_START` GGTT pool** and the PRB0
ring with asynchronous WDDM fences.  Hardware 2D BLT, the `PRB0` command
processor and Windows 7 Aero Glass continue to work; 1000 host unit-test
assertions pass under ASan/UBSan.

### Added
- **End-to-End WDDM UMD→KMD DMA Pipeline** (`core/gma900_cmd.c`,
  `umd/umd_cmd.c`, `sys/ddi_stubs.c`):
  - shared validated command-buffer protocol: 16-byte `'G9CM'` header,
    28-byte `'G9DM'` DMA record (`cmd_offset`, `cmd_bytes`, `total_len`,
    `dma_va`, `flags` with `HAS_BLT` / `READY`), strict Gen3 opcode whitelist
    (`MI_NOOP` / `MI_FLUSH` / `XY_COLOR_BLT` / `XY_SRC_COPY_BLT` only) and
    `PatchOffset` validation (only the GTT-address DWORDs may be patched);
  - chain `gma900umd.dll (pfnRenderCb)` → `DxgkDdiRender` (validation,
    pre-patching of the GTT addresses, `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`
    when the DMA buffer / private data / patch list cannot take the Render)
    → `DxgkDdiPatch` → `DxgkDdiSubmitCommand` → `PRB0` → `HWS[0x84]` IRQ;
  - multiple Render records share one DMA buffer: the private-data pointer
    advances by one `'G9DM'` record per Render, Patch/Submit walk the
    submission slice (falling back to the whole private buffer and to the
    `'G9CM'` header inside the DMA buffer).
- **Hardware `MI_BATCH_BUFFER_START` GGTT Pool** (`sys/gma900_ring.c`):
  256 KiB `MmNonCached` pool in the GGTT (`0x0FF3C000`, 8 slots × 32 KiB),
  `GMA900_RING_RESERVE = 0xC4000`, constants from i915_reg.h v3.11
  (`MI_BATCH_BUFFER_START = 0x18800000`, `MI_BATCH_GTT = 0x80`,
  `MI_BATCH_BUFFER_END = 0x05000000`); the slots are split into independent
  WDDM (`0..5`) and Escape (`6..7`) sub-pools guarded by `batch_lock` with
  bounded waits (5 ms / 20 ms) — no TDR under parallel stress; throughput up
  to **~1.35–1.39 GB/s**; kill-switch `Gma900UseBatchBuffer`.
- **UMD Hardware `ColorFill` & 1:1 `Blt`**: GPU acceleration for
  `D3DDDIPOOL_VIDEOMEMORY` (`pool = 2`) and `D3DDDIPOOL_LOCALVIDMEM`
  (`pool = 3`) 32-bpp surfaces with `gpu_dirty` / `shadow` coherence and
  zero CPU copy on `Present` for GPU-rendered frames.
- **Hardware Paging Fill** (`DxgkDdiBuildPagingBuffer`): `DXGK_OPERATION_FILL`
  is executed with `XY_COLOR_BLT` stripes (1024-px wide, pitch 4096, up to
  4096 rows per command) and closed through the `HWS[0x84]` fence;
  `paging_hw_fills` / `paging_fill_bytes` counters.
- **Diagnostics & Tests**: `gma900-diag.exe --test-batch` (3-command batch +
  200 batches / 3200 BLT commands through the pool), extended
  `--blt-stats` (`umd_dma_*`, `batch_*`, `paging_*`, `patch_*`,
  `submit_priv_no_va`), native Direct3D 9 test `d3d9_dma_test.exe`
  (ColorFill / StretchRect / 64-op batch / 10 frames, pixel verification of
  `surfA`, `surfB` and the backbuffer: 0 / 65536 mismatches);
  **1000 host unit-test assertions** under ASan/UBSan.
- **Registry Kill-Switches** (service key `gma900`, all default `1`, `0`
  rolls back the layer): `Gma900EnableRing`, `Gma900EnableHwBlt`,
  `Gma900AsyncFence`, `Gma900EnableUmdDma`, `Gma900UseBatchBuffer`;
  `Gma900DebugTrace` (default `0`).

### Verified on hardware (Acer Aspire 1640, Windows 7 x86)
- `--test-batch`: `B1 0/65536`, `B2 200 batches / 3200 BLT cmds 0/65536`,
  ~1.39 GB/s, `result: PASS`;
- `--test-blt`: `result: PASS` (`t1..t4` 0/65536, ~1.33 GB/s HW BLT);
- `d3d9_dma_test.exe`: `A 0/65536`, `B 0/65536`, `D(backbuffer) 0/65536`,
  A–E `RESULT: PASS`; `umd_dma_rendered == umd_dma_submitted` (490/490),
  `umd_dma_cmds` grows by >= +142 per run, `submit_priv_no_va = 0`;
- parallel stress (2× `--test-batch` + `--test-blt` + 5× `d3d9_dma_test` +
  window drag): 0 `BugCheck 1001`, 0 Display TDR `4101`,
  `ring_reset_count = 0`, `EIR = ESR = 0`;
- Aero Glass (`DwmIsCompositionEnabled = 1`), `d3d9_test` (`done 10
  presents`), `d3d10l9_test` (`FeatureLevel=0x9100`).

### Known limitations
- 3D rendering / shaders and the Aero Glass blur still run on the CPU
  rasterizer in `gma900umd.dll`; the Gen3 hardware 3D pipeline is planned for
  `v0.5.0` (Stage 6), S3 Sleep + external VGA/EDID for `v0.6.0` (Stage 7).
- `Clear` / `TexBlt` / scaled blits inside the UMD remain software; the
  hardware path covers `ColorFill` / 1:1 `Blt` presents and the WDDM
  `Paging Fill`.

## [0.3.0] - 2026-12-21

Stage 4 complete: the **hardware command processor** (PRB0 ring + Hardware
Status Page + interrupts), the **hardware 2D BLT engine** (`XY_COLOR_BLT` /
`XY_SRC_COPY_BLT` wired into the WDDM present path) and **asynchronous WDDM
fences** (HWS[0x84] -> `MI_USER_INTERRUPT` -> `DXGK_INTERRUPT_DMA_COMPLETED`)
work live on the Acer Aspire 1640 under Windows 7 x86, in Basic and Aero.

### Added
- **Hardware Command Ring (`PRB0`) & `HWS`:**
  - 16 KiB `MmNonCached` Primary Ring Buffer in a GTT slot at the top of the
    aperture (GPU address `0x0FFFC000`; the WDDM aperture is reduced by the
    ring + 2x256 KiB BLT scratch surfaces = 528 KiB so no allocation can
    alias them) and a `MmNonCached` Hardware Status Page (`HWS_PGA`);
  - `MI_NOOP` / `MI_FLUSH` / `MI_STORE_DATA_INDEX` / `MI_USER_INTERRUPT`
    encoders, QWORD-aligned tail, posting read-back of the last ring DWORD +
    `mfence` before `PRB0_TAIL`;
  - `MI_USER_INTERRUPT` (`0x01000000`) handled in the ISR/DPC path
    (`IIR` bit 1, W1C, `user_irq_count`, `DxgkCbQueueDpc`);
  - 128-byte guard between `HEAD` and `TAIL` (the 915GM parser prefetches 64
    bytes) and wrap-boundary protection: multi-DWORD packets never straddle
    the 16 KiB wrap (the tail is padded with `MI_NOOP` to the boundary);
  - `DxgkDdiEscape` protocol + `gma900-diag.exe --test-ring [N]`.
- **Hardware 2D BLT Engine:**
  - `XY_COLOR_BLT` (PATCOPY) and `XY_SRC_COPY_BLT` (GXCOPY) 1:1 blits wired
    into `DxgkDdiPresent` (`ColorFill` / `Blt`), chunked by 24 sub-rectangles
    per ring reservation, `MI_FLUSH` at the end of the last chunk, CPU
    fallback counted in `hw_blt_fallbacks`;
  - `CLFLUSH` (via `__get_cpuid`, 64-byte line) for cached GDI/shadow source
    surfaces; same-surface copies keep the Y-band sub-rectangle ordering;
  - BLT + Flip in one packet waits for the BLT to land before `DSPxADDR`
    (pure Flip waits for nothing).
- **Async WDDM Fences & TDR Recovery:**
  - real asynchronous fences through a dedicated HWS DWORD slot `HWS[0x84]`
    (`MI_STORE_DATA_INDEX`), completion reported from the ISR as
    `DXGK_INTERRUPT_DMA_COMPLETED`;
  - wrap-safe monotone fence logic on `DIRQL` (`gma900_fence_gt/ge`,
    `gma900_wddm_fence_can_notify`) - a stale HWS value is never re-reported
    (fixes the `0x119` VIDEO_SCHEDULER_INTERNAL_ERROR found in preview.116);
  - hardware ring reset in `DxgkDdiResetFromTimeout` / checked in
    `DxgkDdiRestartFromTimeout` (`PRB0_CTL = 0`, wipe, restart, self-test).
- **Diagnostics & Benchmarks (`gma900-diag.exe`):**
  - `--test-ring [N]` (1000 iterations: `failed=0`, `HEAD == TAIL`,
    `EIR = ESR = 0`, latency 1 us);
  - `--test-blt` - 5 checks: `XY_COLOR_BLT` fill + sub-rect, `XY_SRC_COPY_BLT`
    pattern, overlapping dst->dst both directions, 1000-command wrap-around,
    benchmark (200 x 256x256x32 = 50 MiB): **~1300 MB/s hardware BLT**
    vs **~180-195 MB/s CPU `memcpy`** (~7x) - all pixel checks 0/65536;
  - `--blt-stats` - HW BLT counters, fence state, `HEAD/TAIL`, `EIR/ESR`.
- **Registry Kill-Switches** (service key `HKLM\SYSTEM\CurrentControlSet\Services\gma900`,
  all default `1`; `0` rolls back the corresponding layer):
  `Gma900EnableRing`, `Gma900EnableHwBlt`, `Gma900AsyncFence`.
- Unit tests: 822 assertions under ASan/UBSan (ring wrap/no-split, chunked
  sub-rects, WDDM fence slot, reset recovery, the 0x119 fence vector).

### Verified on hardware (Acer Aspire 1640, Windows 7 x86)
- `--test-ring 1000`: `failed=0`, seqno +1000, user IRQ +1000, `HEAD == TAIL`,
  `EIR = ESR = 0`;
- `--test-blt`: `result: PASS`, t1..t4 `0 / 65536` pixels, HW BLT batch
  ~1300 MB/s (196-202 us per 256x256 frame, ~1333 MB/s peak), CPU memcpy
  ~180-195 MB/s, max commit latency ~0.7 ms;
- HW BLT is exercised by the real WDDM path: 591-719 copy rectangles per
  session, 0 fallbacks, `wddm_async_submitted == wddm_async_completed_irq`,
  `ring_reset_count = 0`, `EIR = ESR = 0` (Basic and Aero, including a
  parallel stress: ring/BLT test + window drag + d3d9 x3);
- `DwmIsCompositionEnabled = 1`, `d3d9_test` (`done 20 presents`),
  `d3d10l9_test` (`FeatureLevel=0x9100`).

### Known limitations
- 3D shaders and the Aero Glass blur still run on the CPU rasterizer in
  `gma900umd.dll`; there is no hardware 3D pipeline / OpenGL yet.
- External VGA output / EDID, S3 sleep-resume and DPMS are not implemented.
- The hardware 2D BLT is used for `ColorFill`/`Blt` 1:1 presents; scaled
  blits, `TexBlt` and `Clear` remain on the software path (covered by the
  `hw_blt_fallbacks` counter).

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
