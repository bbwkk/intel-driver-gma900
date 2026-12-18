# Roadmap — gma900 WDDM 1.1 driver

The project proceeds in stages, each verified on the real hardware
(Acer Aspire 1640, 915GM, 1280×800 LVDS). A stage is marked done only when it
has been confirmed on the machine, not just compiled.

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

## Stage 3 — Aero / DWM (`v0.2.0`)
- [ ] VSync IRQ debugging: make the CRTC_VSYNC interrupt counter grow at 60 Hz
      (the ISR is installed, `GetScanLine` is actively used)
- [ ] `OpenResource` shared surfaces (cross-process shared primary for DWM)
- [ ] 2D rasterisation: `DrawPrimitive*` with textured quads and alpha
      blending (software renderer first)
- [ ] Enable Windows Aero / DWM (`UxSms`; `UseMachineCheck=0` may be needed)
- [ ] Smooth 60 Hz composition, no visible tearing/flicker

## Stage 4 — Hardware acceleration (`v0.3.0`)
- [ ] Primary Ring Buffer (`PRB0`) command submission
- [ ] Hardware 2D BLT engine (`XY_SRC_COPY_BLT`, `XY_COLOR_BLT`)
- [ ] Hardware 3D pipeline and PS 2.0 (reference: Mesa `i915`, Linux i915)
- [ ] Replace software `Clear`/`ColorFill`/`Blt`/quads with GPU commands

## Stage 5 — Full driver (`v1.0.0`)
- [ ] External VGA output (`ADPA`) + EDID over GMBUS
- [ ] S3 Sleep/Resume and DPMS
- [ ] S4 hibernate, stability and long-run testing
- [ ] Final signed package and documentation

## Ideas / backlog
- Dual-head (LVDS + VGA) with two present paths
- 16-bpp modes via R5G6B5
- Gamma ramp (currently reported as unsupported)
- Overlay / video overlay plane
