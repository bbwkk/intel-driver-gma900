# Roadmap — gma900 WDDM 1.1 driver

The project proceeds in stages, each verified on the real hardware
(Acer Aspire 1640, 915GM, 1280×800 LVDS). A stage is marked done only when it
has been confirmed on the machine, not just compiled.

**Current release: `v0.4.0`** (Stage 5 done — WDDM UMD→KMD DMA pipeline,
`MI_BATCH_BUFFER_START` GGTT pool, hardware paging fill).
**Next active stage: `v0.5.0` — Stage 6, Gen3 hardware 3D pipeline.**

## Stage 0 — Bootstrap (done)
- [x] PCI binding (8086:2592 / 2582 / 258A / 2782, function 0 only)
- [x] BAR validation, MMIO / GMADR / GTT mapping, PCI resource parsing
- [x] WDDM 1.1 `DxgkInitialize`, full DDI table, device start/stop
- [x] Register map verified against i915 excerpts (machine-checked)

## Stage 1 — Native display (`stage1-display-ok`, done)
- [x] LVDS native 1280×800 (pipe B, plane B, 32 bpp)
- [x] Panel fitter: 1024×768 and 800×600 scaled, PFIT ratios reset
- [x] Erratum #28-safe mode switch (plane/pipe off while PIPESRC/PFIT change)
- [x] GTT aperture paging (MAP/UNMAP_APERTURE_SEGMENT)
- [x] Optimised Present: variable PRES packet, SPSC ring, `rep movsl`,
      Y/X-band overlap ordering, `sfence`
- [x] Hardware cursor 64×64 ARGB + monochrome I-beam outline
- [x] `GetScanLine` (PIPEB_DSL)
- [x] VSync interrupt handler skeleton (IMR/IER/PIPESTAT, notify)

## Stage 2 — D3D9Ex HAL bring-up (`v0.1.0`, done)
- [x] `gma900umd.dll` UMD: `OpenAdapter`, `GetCaps` (D3DCAPS9 SM 2.0,
      format table, query caps), `CreateDevice`
- [x] All 121 `D3DDDI_DEVICEFUNCS` slots populated (generated stubs with
      exact stdcall signatures)
- [x] Resource creation through `pfnAllocateCb` (`'UMLA'` private data),
      `OpenResource`, `DestroyResource`, `Lock`/`Unlock`, `GetPitch`,
      `SetRenderTarget`, `SetDisplayMode`, `Present` via `pfnPresentCb`
- [x] Software `Clear`, `ColorFill`, `Blt`
- [x] `Direct3DCreate9Ex → CreateDeviceEx → Clear → PresentEx = S_OK`,
      `done 20 presents` on hardware

## Stage 3 — Aero / DWM (`v0.2.0`, done)
- [x] VSync IRQ working (CRTC_VSYNC counter at 60 Hz, `GetScanLine` in use)
- [x] Shared surfaces for DWM (`OpenResource`, shared primary)
- [x] 2D rasterisation: `DrawPrimitive*` with textured quads and alpha
      blending (software renderer `umd/sw_rast.c`, vs_2_0 / ps_2_0
      interpreter, fast paths for the DWM shaders)
- [x] Enable Windows Aero / DWM (`enable_aero.cmd`; `CompositionPolicy=2`,
      `UseMachineCheck=0`, Aero theme)
- [x] Live Aero Glass composition: 8-tap blur, window shadows, transparent
      taskbar/frames (~30 FPS while dragging windows; full frame ~48-70 ms)
- [x] D3D10Level9 FL 9_1 (`d3d10l9_test`), `d3d9_test` green with Aero on
- [x] Apache License 2.0, `NOTICE`, `bbwk` branding (logo, .ico, installer)

## Stage 4 — Hardware acceleration (`v0.3.0`, done)
- [x] **Step 1 (preview.113): Primary Ring Buffer (`PRB0`) + Hardware
      Status Page + `MI_USER_INTERRUPT`** — `sys/gma900_ring.c`: 16 KiB ring
      in a GTT slot at the top of the aperture, HWS page (seqno at HWS dword
      0x20), QWORD-aligned tail, MI_FLUSH / MI_STORE_DATA_INDEX /
      MI_USER_INTERRUPT / XY_COLOR_BLT / XY_SRC_COPY_BLT encoders, 100 ms
      self-test at `StartDevice` (automatic disable on timeout,
      `Gma900EnableRing=0` kill-switch), ISR user-interrupt path, escape +
      `gma900-diag.exe --test-ring [N]`. Verified on hardware: 100/100
      iterations, seqno +100, user IRQ +100, HEAD == TAIL, EIR = ESR = 0,
      latency 1 us. Display path still on the v0.2.0 software renderer.
- [x] **Step 2 (v0.3.0): Hardware 2D BLT engine (`XY_SRC_COPY_BLT`,
      `XY_COLOR_BLT`) verified on hardware** - 1:1 `ColorFill`/`Blt` in
      `DxgkDdiPresent`, chunks of 24 sub-rects, `CLFLUSH` for cached GDI
      sources; `--test-blt` 0/65536 mismatches, ~1.3 GB/s vs ~185 MB/s CPU
- [x] **Step 3 (v0.3.0): Write commands through the ring from the miniport** -
      hardware 2D BLT from the WDDM present path; async WDDM fences via
      `HWS[0x84]` + `MI_USER_INTERRUPT` -> `DXGK_INTERRUPT_DMA_COMPLETED`;
      TDR ring reset in `DxgkDdiResetFromTimeout`/`RestartFromTimeout`
- [ ] Route the remaining software path (`Clear`/`TexBlt`, scaled blits) to
      the BLT engine (UMD -> KMD command submission)
- [ ] Hardware 3D pipeline and PS 2.0 (reference: Mesa `i915`, Linux i915)
- [ ] Replace software quads with GPU commands (3D render path)

## Stage 5 — WDDM UMD->KMD DMA pipeline (`v0.4.0`, done)
- [x] **Step 1 (preview.118): end-to-end DMA command-buffer pipeline** —
  `core/gma900_cmd.c` whitelist validator ('G9CM' header, MI_NOOP / MI_FLUSH /
  XY_COLOR_BLT / XY_SRC_COPY_BLT only, patch-offset validation), `'G9DM'`
  signature in `DxgkDdiRender` -> `DxgkDdiPatch` (GTT addresses) ->
  `DxgkDdiSubmitCommand` -> PRB0 -> HWS[0x84] async fence; UMD builder
  `umd/umd_cmd.c` + `pfnRenderCb`, HW ColorFill/Blt with shadow coherence
  (`gpu_dirty`/`cpu_used`, CLFLUSH-free GPU frames), `d3d9_dma_test.exe`
  (0/65536 mismatches), kill-switch `Gma900EnableUmdDma`
- [x] **Step 2 (v0.4.0): `MI_BATCH_BUFFER_START` GGTT pool + hardware paging
      fill** — 256 KiB pool (`0x0FF3C000`, 8 x 32 KiB slots, WDDM 0..5 /
      escape 6..7 sub-pools, `batch_lock`, bounded waits), `--test-batch`
      (B1 3 commands, B2 200 batches / 3200 BLT cmds, 0/65536, ~1.39 GB/s),
      `DXGK_OPERATION_FILL` via `XY_COLOR_BLT` stripes, kill-switch
      `Gma900UseBatchBuffer`
- [x] **Step 3 (v0.4.0): Render pre-patch + direct Submit** — `DxgkDdiRender`
      patches the GTT addresses and stores `dma_va` + `READY`, so
      `DxgkDdiSubmitCommand` executes without `DxgkDdiPatch` when WDDM 1.1
      skips it; `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER` contract,
      `umd_dma_submitted == umd_dma_rendered`, `submit_priv_no_va = 0`,
      `d3d9_dma_test` Test D backbuffer verification; 0 TDR under doubled
      parallel stress
- [x] **Step 3 (preview.124): Direct3D 9 hardware 3D pipeline** —
      UMD 3D DMA batches (umd/umd_3d.c), ps_2_0 -> Gen3 compiler with
      constants, hardware alpha blend/sampler, d3d9_3d_test.exe T1..T6 PASS
      on the GPU (T1/T3/T4/T5 0/65536, T2 18432 px, T6 10/10), kill-switch
      Gma900EnableHw3D / env GMA900_HW3D, dwm.exe stays on sw_rast
- [x] **UMD hardware 2D path** — `ColorFill` / 1:1 `Blt` for pool 2/3 with
      `gpu_dirty`/`shadow` coherence; `Clear` / `TexBlt` / scaled blits remain
      CPU inside the UMD (targeted for Stage 6 alongside the 3D pipeline)

## Stage 6 — Hardware 3D pipeline, Gen3 (`v0.5.0`)
- [ ] `3DSTATE_*` state packets (pipeline, viewpoint, depth/stencil, buffer)
- [ ] `3DPRIMITIVE` + primitive dispatch, vertex fetch
- [ ] PS 2.0 -> Gen3 shader microcode translation (vs/ps 2.0 subset used by DWM)
- [ ] Hardware 3D draw path for the D3D9Ex UMD, `d3d9_test`/`d3d10l9_test` on GPU

## Stage 7 — Power, external output, full driver (`v0.6.0` / `v1.0.0`)
- [ ] S3 Sleep/Resume and DPMS
- [ ] External VGA output (`ADPA`) + GMBUS EDID
- [ ] Dual-pipe / dual-head (LVDS + VGA)
- [ ] S4 hibernate, stability and long-run testing
- [ ] Final signed package and documentation

## Ideas / backlog
- 16-bpp modes via R5G6B5
- Gamma ramp (currently reported as unsupported)
- Overlay / video overlay plane
