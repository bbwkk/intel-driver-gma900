<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="https://raw.githubusercontent.com/bbwkk/intel-driver-gma900/main/assets/bbwk-logo-dark.svg" type="image/svg+xml">
  <source media="(prefers-color-scheme: light)" srcset="https://raw.githubusercontent.com/bbwkk/intel-driver-gma900/main/assets/bbwk-logo-light.svg" type="image/svg+xml">
  <img src="https://raw.githubusercontent.com/bbwkk/intel-driver-gma900/main/assets/bbwk-logo-dark.svg" alt="bbwk" width="300">
</picture>

# gma900

**Open-source WDDM 1.1 display driver for the Intel GMA 900 — Windows 7 x86**

[Русская версия](README.ru.md)

[![Windows 7 x86](https://img.shields.io/badge/Windows%207-x86-0078d4?style=flat-square)](#supported-hardware)
[![WDDM 1.1](https://img.shields.io/badge/WDDM-1.1-2b6cb0?style=flat-square)](#architecture)
[![License](https://img.shields.io/badge/license-Apache%202.0-blue?style=flat-square)](LICENSE)
[![Release](https://img.shields.io/badge/release-v0.4.0-informational?style=flat-square)](https://github.com/bbwkk/intel-driver-gma900/releases/tag/v0.4.0)

</div>

The Intel GMA 900 (Gen 3 "Alviso", 2005) never received a Windows 7 WDDM 1.1
driver from Intel — the official support stopped at XPDM (Windows XP display
model). This project is a from-scratch WDDM 1.1 display miniport plus a
D3D9Ex user-mode display driver for 32-bit Windows 7, developed on Linux with
MinGW-w64 and tested on a real Acer Aspire 1640 laptop (915GM, 8086:2592).

The project is not tied to one machine: the whole GMA 900 family is supported.
The Aspire 1640 is only the reference test machine.

## Supported hardware

| PCI ID (function 0) | Chipsets | Status |
| --- | --- | --- |
| `8086:2592` | mobile 915GM / 915GMS / 910GML | Verified on hardware (Acer Aspire 1640) |
| `8086:2582` | desktop 915G / 915GV / 910GL | Family ID, untested on hardware |
| `8086:258A` | server E7221 | Family ID, untested on hardware |
| `8086:2782` | desktop 915G / 915GV / 910GL (second device ID) | Family ID, untested on hardware |

> **PCI function 1 (`8086:2792`) is intentionally not bound.** It is a legacy
> XPDM artefact; under WDDM both the LVDS panel and the VGA output are driven
> through function 0. Binding it would make two driver instances claim
> overlapping BAR2/GMADR apertures.

The ID list lives in [core/pci.h](core/pci.h) and is the single source of
truth for both the code and the INF (the INF linter cross-checks it).

![Windows 7 Aero desktop driven by gma900 v0.2.0](assets/aero-v020.png)

*Live Windows 7 Aero Glass desktop (DWM composition, 8-tap blur, shadows,
transparent frame and taskbar) rendered by the gma900 software 2D pipeline on
an Acer Aspire 1640 (Windows 7 x86).*

## What works in v0.4.0

- **End-to-end WDDM DMA pipeline (UMD → KMD)** — the D3D9Ex UMD builds
  validated Gen3 command buffers (`'G9CM'` header, strict opcode whitelist)
  that the miniport pre-patches in `DxgkDdiRender` and submits through the
  `PRB0` ring with asynchronous `HWS[0x84]` fences; hardware `ColorFill` and
  1:1 `Blt` for `D3DPOOL_DEFAULT` / local video-memory surfaces with zero
  CPU copy for GPU frames; native `d3d9_dma_test.exe` verifies the pipeline
  pixel-exactly (0 / 65536 mismatches on `surfA`, `surfB` and the backbuffer).
- **Hardware `MI_BATCH_BUFFER_START` GGTT pool** — 256 KiB `MmNonCached`
  pool at `0x0FF3C000` (8 × 32 KiB slots, WDDM 0..5 / escape 6..7 sub-pools
  with a spinlock, bounded waits): 200 batches / 3200 BLT commands at
  **~1.35–1.39 GB/s**, 0 TDR under parallel stress.
- **Hardware paging fill** — `DXGK_OPERATION_FILL` executed as
  `XY_COLOR_BLT` stripes and closed via the WDDM fence.
- **Hardware command processor** — 16 KiB `PRB0` command ring (MmNonCached)
  and Hardware Status Page, `MI_USER_INTERRUPT` interrupts, ring wrap-around
  protection, TDR reset recovery. Verified on hardware: 1000/1000 self-test
  iterations, `EIR = ESR = 0`.
- **Hardware 2D BLT engine** — `XY_COLOR_BLT` / `XY_SRC_COPY_BLT` connected
  to the WDDM `Present` path (`ColorFill` / `Blt` 1:1) with `CLFLUSH` for
  cached GDI sources and chunked ring submissions: **~1.3 GB/s** (50 MiB in
  ~40 ms) against ~185 MB/s for the CPU `memcpy` — about **7× faster**.
- **Asynchronous WDDM fences** — `HWS[0x84]` + `MI_USER_INTERRUPT` →
  `DXGK_INTERRUPT_DMA_COMPLETED` from the ISR, wrap-safe monotone fence
  tracking on DIRQL.
- **Windows 7 Aero Glass** (DWM) continues to work live: composition,
  8-tap blur, shadows, transparent frames/taskbar.
- **Native 1280×800 LVDS display** on the 915GM panel, 32 bpp, hardware
  cursor 64×64 ARGB, and scaled modes 1024×768 / 800×600 via the panel fitter
  (PFIT). The display path is 1:1 pixel mapping at the native mode.
- **WDDM 1.1 miniport** (`gma900.sys`): full DDI table, GTT aperture paging
  (`BuildPagingBuffer` MAP/UNMAP_APERTURE_SEGMENT), `Present` with all dirty
  subrects (variable-length packet, SPSC ring between Present and
  SubmitCommand), fast `rep movsl` blits, hardware `GetScanLine`, a VSync
  interrupt handler skeleton, and a 16 KiB physically contiguous cursor buffer.
- **D3D9Ex user-mode driver bring-up** (`gma900umd.dll`): `OpenAdapter`,
  D3D9Ex `D3DCAPS9` (PS 2.0 / VS 2.0, MaxTex 2048), `FORMATOP` table,
  all 121 `D3DDDI_DEVICEFUNCS` slots populated, software `Clear`, `ColorFill`,
  `Blt`, `Lock`/`Unlock`, resource create/open/destroy through the runtime
  callbacks. `Direct3DCreate9Ex → CreateDeviceEx → Clear → PresentEx` returns
  `S_OK` on the real hardware (`done 20 presents`).

### Aero Glass / DWM (v0.3.0)

- **Live Windows 7 Aero Glass desktop** through DWM/milcore:
  `DwmIsCompositionEnabled = 1`, 8-tap Aero Glass blur (DWM 496B/604B shader
  fast paths with horizontal bilinear interpolation), window shadows,
  transparent taskbar and window frames, hover highlight.
- D3D10Level9 (`d3d10level9.dll`) reaches **FEATURE_LEVEL_9_1**
  (`D3D10CreateDevice1(HARDWARE, FL 9_1) = 0`), `d3d9_test` and
  `d3d10l9_test` pass with composition active.
- The software 2D pipeline is heavily optimised: RAM shadow buffers, dirty-rect
  `Present` (0 ms when nothing changed), fast `Blt`/`TexBlt` (row `memmove` /
  `memcpy`, 16.16 fixed-point scaling), fast-path `sw_rast` scanline loops for
  the common DWM shaders (60B/68B/76B/88B/96B/112B/496B/604B/304B).
  Full Aero frame ~48-70 ms; window drag `blt` ≈ 0 ms, draw ≈ 31 ms per
  ~6 draws (~30 FPS while dragging).
- Enable Aero: `tools/enable_aero.cmd` (sets `Composition=1`,
  `CompositionPolicy=2`, `UseMachineCheck=0`, Aero theme, `Animations=0` and
  restarts `uxsms`); rollback: `tools/disable_aero.cmd`.
- The project is licensed under **Apache License 2.0** (see `LICENSE` and
  `NOTICE`).

### Stage 4 — Hardware `PRB0` ring + 2D BLT engine + async WDDM fences (v0.3.0)

- `sys/gma900_ring.c/.h`: Primary Ring Buffer **PRB0** (4 pages = 16 KiB
  `MmNonCached` in the GTT at `0x0FFFC000`, WDDM aperture reduced by 528 KiB
  for ring + BLT scratch surfaces), **Hardware Status Page** (`MmNonCached`,
  `HWS_PGA`; seqno at HWS byte `0x80`, WDDM fence at `0x84`), QWORD-aligned
  tail, posting read-back + `mfence`, 128-byte guard and wrap-boundary
  `MI_NOOP` padding (multi-DWORD packets never straddle the wrap).
- Ring self-test at `StartDevice`, TDR recovery in `DxgkDdiResetFromTimeout`
  / `DxgkDdiRestartFromTimeout`; `I915_USER_INTERRUPT` in the ISR/DPC path.
- Hardware 2D BLT: `XY_COLOR_BLT` (PATCOPY) / `XY_SRC_COPY_BLT` (GXCOPY)
  1:1, chunked by 24 sub-rectangles, `MI_FLUSH` per chunk, `CLFLUSH` for
  cached GDI/shadow sources, BLT+Flip ordering (wait before `DSPxADDR`).
- Async WDDM fences: `MI_STORE_DATA_INDEX(0x84, fence)` + `MI_USER_INTERRUPT`
  → ISR `DXGK_INTERRUPT_DMA_COMPLETED`; wrap-safe monotone comparisons on
  DIRQL; synchronous completion on DIRQL via `DxgkCbSynchronizeExecution`.
- Diagnostics: `gma900-diag.exe --test-ring [N]`, `--test-blt` (5 pixel
  checks + benchmark), `--blt-stats` (counters, fences, HEAD/TAIL, EIR/ESR).
- Registry kill-switches (service key `gma900`, default `1`):
  `Gma900EnableRing`, `Gma900EnableHwBlt`, `Gma900AsyncFence`.
- Verified on hardware (Acer Aspire 1640, Windows 7 x86): `--test-ring 1000`
  `failed=0`, `--test-blt` `PASS` (`0/65536` on t1..t4, HW BLT ~1.3 GB/s vs
  CPU ~185 MB/s), `--blt-stats` in Basic and Aero: 591-719 HW copy rects,
  0 fallbacks, `wddm_async_submitted == wddm_async_completed_irq`,
  `ring_reset_count = 0`, `EIR = ESR = 0`; Aero on, `d3d9`/`d3d10l9` green.
- Next: hardware 3D pipeline (PS 2.0), UMD → KMD command submission for
  `Clear`/`TexBlt`, external VGA/EDID, S3.

### Stage 5 — WDDM UMD→KMD DMA pipeline + `MI_BATCH_BUFFER_START` + hardware paging fill (v0.4.0)

- `core/gma900_cmd.c`: validated `'G9CM'` / `'G9DM'` protocol (16-byte
  header, 28-byte DMA record with `cmd_offset`, `cmd_bytes`, `total_len`,
  `dma_va`, `HAS_BLT`/`READY` flags), Gen3 opcode whitelist and
  `PatchOffset` validation (only the GTT-address DWORDs may be patched).
- Chain `gma900umd.dll (pfnRenderCb)` → `DxgkDdiRender` (validation,
  GTT-address pre-patch, `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`) →
  `DxgkDdiPatch` → `DxgkDdiSubmitCommand` → `PRB0` → `HWS[0x84]` IRQ;
  several Render records share one DMA buffer (private-data pointer
  advances by one record, Patch/Submit walk the slice).
- `sys/gma900_ring.c`: 256 KiB `MmNonCached` batch pool in the GGTT
  (`0x0FF3C000`, 8 × 32 KiB slots), `GMA900_RING_RESERVE = 0xC4000`,
  i915_reg.h v3.11 constants (`MI_BATCH_BUFFER_START = 0x18800000`,
  `MI_BATCH_GTT = 0x80`, `MI_BATCH_BUFFER_END = 0x05000000`); WDDM 0..5 /
  escape 6..7 sub-pools, `batch_lock`, bounded waits (5/20 ms); kill-switch
  `Gma900UseBatchBuffer`.
- UMD hardware `ColorFill` / 1:1 `Blt` for pool 2/3 (32 bpp) with
  `gpu_dirty`/`shadow` coherence and zero CPU copy on `Present` for GPU
  frames; hardware `DXGK_OPERATION_FILL` in `DxgkDdiBuildPagingBuffer`
  (1024-px stripes, pitch 4096, ≤ 4096 rows per `XY_COLOR_BLT`), closed via
  the `HWS[0x84]` fence.
- Diagnostics: `gma900-diag.exe --test-batch`, extended `--blt-stats`
  (`umd_dma_*`, `batch_*`, `paging_*`, `patch_*`, `submit_priv_no_va`),
  native `d3d9_dma_test.exe` (ColorFill / StretchRect / 64-op batch /
  10 frames; pixel check of `surfA`, `surfB` and the backbuffer: 0/65536).
- Registry kill-switches (default 1): `Gma900EnableRing`,
  `Gma900EnableHwBlt`, `Gma900AsyncFence`, `Gma900EnableUmdDma`,
  `Gma900UseBatchBuffer`; `Gma900DebugTrace` (default 0).
- Verified on hardware (Acer Aspire 1640, Windows 7 x86, Aero):
  `--test-batch` PASS (B1/B2 0/65536, ~1.07–1.39 GB/s), `--test-blt` PASS
  (`t1..t4` 0/65536, ~1.13 GB/s), `d3d9_dma_test` PASS
  (`A/B/D(backbuffer)` 0/65536), `umd_dma_rendered == umd_dma_submitted`
  (490/490), `submit_priv_no_va = 0`, `batch_fallbacks = 0`,
  `ring_reset_count = 0`, `EIR = ESR = 0`; 0 BugCheck 1001 / 0 Display TDR
  4101 under doubled parallel stress; 1000 host unit-test assertions.
- Next: **Stage 6 (`v0.5.0`) — Gen3 hardware 3D pipeline** (`3DSTATE_*`,
  `3DPRIMITIVE`, PS 2.0 → Gen3 microcode); then Stage 7 (`v0.6.0`) — S3
  Sleep/Resume, external VGA/GMBUS EDID, dual-pipe.

### Known limitations (v0.4.0)

- 3D shaders and the Aero Glass blur still run on the **CPU software
  rasterizer** in `gma900umd.dll`; the Gen3 hardware 3D pipeline is planned
  for `v0.5.0` (Stage 6), S3 Sleep + external VGA/EDID for `v0.6.0`
  (Stage 7). `Clear`/`TexBlt` and scaled blits are still software; the
  hardware path covers `ColorFill` / 1:1 `Blt` presents and the WDDM
  `Paging Fill`.
- No S3/S4 sleep-resume, no DPMS.
- **External VGA output / EDID** are not driven (the VGA child is reported but
  not enabled); only the internal LVDS panel is active.
See [ROADMAP.md](ROADMAP.md) for the plan up to v1.0.0 and
[CHANGELOG.md](CHANGELOG.md) for the history.

## Architecture

```
gma900.sys      WDDM 1.1 kernel-mode display miniport (Windows 7 x86)
gma900umd.dll   D3D9Ex user-mode display driver (System32)
core/           platform-independent logic (registers, BAR validation, display
                state parsing) — plain C11, unit-tested under ASan/UBSan
inf/            driver installation file + INF linter
tools/          diagnostics (gma900-diag.exe), UMD smoke test, D3D9Ex test
docs/           technical notes (WDDM ABI, register reference, install guide)
```

Key technical decisions (see [docs/AGENT_MEMORY.md](docs/AGENT_MEMORY.md) for
the full evidence-backed log):

- **Intel 915GM erratum #28**: `PIPESRC`/`PFIT_CONTROL` must only change while
  pipe B and plane B are disabled (plane off + arming write to `DSPBADDR`,
  pipe off, 20 ms, `PIPESRC_B = ((w-1)<<16)|(h-1)`, PFIT ratios reset, pipe on).
  `DPLL_B`, `LVDS` and the `HTOTAL..VSYNC` timings are never touched.
- The 915GM cursor reads a **physical** address from `CURBBASE` (Gen3
  `cursor_needs_physical`); the cursor buffer is 16 KiB physically contiguous
  (`MmAllocateContiguousMemory`) and flushed with `clflush`/`mfence`.
- The BIOS already programs the pipe for native 1280×800 (HTotal 1408, VTotal
  816); a 1024×768 source is scaled by the enabled panel fitter.
- The `DXGKARGCB_NOTIFY_INTERRUPT_DATA` union is at `+0x08` on x86
  (`CrtcVsync.PhysicalAddress` at `+0x10`), verified with static asserts.
- D3D9Ex UMD `D3DCAPS9` rules that are easy to get wrong: `A8R8G8B8` must not
  claim `FORMATOP_DISPLAYMODE | 3DACCELERATION`; `PrimitiveMiscCaps` needs the
  `0x2000` bit (and not `0x4`).

## Installing on the target machine

The installation is a single step — no manual registry edits:

1. Copy the release archive contents to a writable folder on the target
   machine.
2. In Device Manager → **Display adapters** → the GMA 900 device →
   *Update driver* → *Browse my computer* → *Let me pick* → *Have Disk* →
   `gma900.inf`, then reboot.
   (A signed test build with `gma900.cat` can be staged with
   `pnputil -a gma900.inf` or `install.bat`; the unsigned package is rejected
   by `pnputil` because it has no Authenticode-signed catalog.)

The INF copies `gma900umd.dll` to `Windows\System32` and writes
`UserModeDriverName = "gma900umd.dll"` and `InstalledDisplayDrivers =
"gma900umd"` into the adapter's driver key.

The driver is unsigned (test build). For a signed test build enable test
signing (`bcdedit /set testsigning on`) and import `gma900-test.crt` into
Trusted Root and Trusted Publishers. Details: [docs/INSTALL.txt](docs/INSTALL.txt).

Diagnostics: create `C:\Users\Public\gma900umd.debug` to enable the UMD log
(`C:\Users\Public\gma900umd.log`); set DWORD `Gma900DebugTrace = 1` in
`HKLM\SYSTEM\CurrentControlSet\Services\gma900` to enable the KMD trace
(`Gma900Trace` / `Gma900Milestones` / `Gma900Sticky` / `Gma900Regs`).

## Building from source

Linux x86_64 with `bash`, `python3`, GCC (ASan/UBSan for the tests) and
MinGW-w64:

```sh
sudo apt-get install build-essential gcc-mingw-w64-i686 gcc-mingw-w64-x86-64 python3

# unit tests + x86/x64 cross builds + register check + INF lint + dist/
./scripts/build_and_test.sh      # -> BUILD AND TEST OK

# public release archive: dist/gma900-wddm-v0.3.0-win7-x86.zip
./scripts/package_release.sh
```

The UMD build needs the WDK 7.1 `d3dumddi.h` extracted into
`.toolchain/umdinc/` (`d3dumddi.h d3dukmdt.h d3dkmdt.h d3dkmddi.h d3dkmthk.h
d3d9types.h d3d9caps.h dxgiddi.h wmidata.h`); without it `build_and_test.sh`
skips `gma900umd.dll` with a warning.

## Documentation

- [ROADMAP.md](ROADMAP.md) — stages up to v1.0.0
- [CHANGELOG.md](CHANGELOG.md) — release history
- [CHANGELOG.md](CHANGELOG.md) — v0.3.0 release notes
- [docs/RELEASE_v0.1.0.md](docs/RELEASE_v0.1.0.md) — v0.1.0 release notes
- [docs/INSTALL.txt](docs/INSTALL.txt) — installation details
- [docs/WDDM_ABI.md](docs/WDDM_ABI.md) — WDDM 1.1 ABI notes
- [docs/AGENT_MEMORY.md](docs/AGENT_MEMORY.md) — evidence-backed engineering log
- [docs/reference/](docs/reference/) — i915 / datasheet excerpts used as reference

## License

Licensed under the Apache License, Version 2.0 (see [LICENSE](LICENSE) and [NOTICE](NOTICE)).
