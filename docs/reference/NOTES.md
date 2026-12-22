# Reference excerpts: Linux i915 Gen 3 sources (v6.1)

This directory holds **read-only reference material** for the clean-room Intel
GMA 900 / i915GM (Gen 3, Alviso) Windows 7 WDDM driver in this repository.
The excerpts are used to check register semantics, pipe/DPLL readout and the
GMBUS state machine against the vendor-documented Linux implementation.

The driver's own facts live in [`core/regs.h`](../../core/regs.h). These files
are **not** a driver dependency, are not built, and are not linked.

## Upstream provenance

All files were downloaded from the mainline Linux kernel tree at tag **v6.1**
(repository `torvalds/linux`, tag `v6.1`). The SHA-256 values below are of the
files exactly as downloaded into a temporary working directory; the excerpts
were generated from those bytes.

| Source file (local copy) | Upstream path | Version | SHA-256 |
|---|---|---|---|
| `i915_reg.h` | `drivers/gpu/drm/i915/i915_reg.h` | v6.1 | `b77b0ba11364ed08355201c27e7a424803d56cb7d1dcf3ef8b710125b7dd4b15` |
| `i915_reg_defs.h` | `drivers/gpu/drm/i915/i915_reg_defs.h` | v6.1 | `d31d6165d8f5fffcc1fe4385957dafe667b3b347b8d26bf2b97d2edfc7e743b6` |
| `intel_display.c` | `drivers/gpu/drm/i915/display/intel_display.c` | v6.1 | `9a7325b537eeb16b67d1ee80e30cfe94660fc5c6431eccd01838d3831e1a5411` |
| `intel_gmbus.c` | `drivers/gpu/drm/i915/display/intel_gmbus.c` | v6.1 | `e9f703b1d11c50f73602256e09c89b5b29410d5a68782de7aef000789e0ddeb7` |
| `intel_gmbus_regs.h` | `drivers/gpu/drm/i915/display/intel_gmbus_regs.h` | v6.1 | `ce5f6978df207e8322d0527a4604fef8426f7686d7265018368b19aa0d6823ba` |

`i915_reg_defs.h` is listed for provenance only — it is not excerpted here,
but the register macros in `i915_regs_gen3.h` rely on its `_MMIO()`,
`REG_BIT()`, `REG_GENMASK()`, `REG_FIELD_PREP()` and `REG_FIELD_GET()`
helpers.

## What was excerpted, and why

### `intel_display_i9xx.c` — from `intel_display.c`

Verbatim function bodies, in upstream order, each preceded by a comment giving
its upstream line range:

| Function | Upstream lines | Why |
|---|---|---|
| `intel_pipe_is_interlaced()` | 2928–2941 | Decides whether the interlace bit in `PIPECONF` is set; needed to interpret `VTOTAL`. |
| `intel_get_transcoder_timings()` | 2943–2986 | Shows exactly how `HTOTAL`/`HBLANK`/`HSYNC`/`VTOTAL`/`VBLANK`/`VSYNC` pack start/end into 16-bit fields, including the `+1` conventions. |
| `intel_bigjoiner_adjust_pipe_src()` | 2988–3003 | Small static helper called by `intel_get_pipe_src_size()` (kept so that function reads complete). |
| `intel_get_pipe_src_size()` | 3005–3019 | `PIPESRC` width/height field decoding. |
| `i9xx_get_pipe_config()` | 3221–3343 | The complete Gen 3 pipe readout path: `PIPECONF` state, `PIPESRC`, timings, `DPLL`, `FP0`/`FP1`, then the clock calculation. |
| `i9xx_pll_refclk()` | 4383–4397 | Selects 96 MHz / 48 MHz / LVDS SSC reference clock from `DPLL` bits. |
| `i9xx_crtc_clock_get()` | 4400–4490 | Recovers `clock.p1`/`p2` from the programmed `DPLL`/`FP` registers and computes the port clock. |

### `intel_gmbus_state_machine.c` — from `intel_gmbus.c`

Verbatim blocks, also prefixed with upstream line ranges:

- `struct intel_gmbus` (42–50), `struct gmbus_pin` + `gmbus_pins[]` (52–55,
  57–65) — the Gen 3 pin → GPIO table (`GMBUS_PIN_SSC`, `VGADDC`, `PANEL`,
  `DPC`, `DPB`, `DPD`).
- `get_gmbus_pin()`, `intel_gmbus_is_valid_pin()`, `intel_gmbus_reset()`.
- `has_gmbus_irq()`, `gmbus_wait()`, `gmbus_wait_idle()`,
  `gmbus_max_xfer_size()`.
- `gmbus_xfer_read_chunk()`, `gmbus_xfer_read()`,
  `gmbus_xfer_write_chunk()`, `gmbus_xfer_write()`,
  `gmbus_is_index_xfer()`, `gmbus_index_xfer()`.
- `do_gmbus_xfer()` (the retry/NAK/timeout state machine),
  `gmbus_xfer()` (power-domain wrapper + bit-bang fallback).
- `intel_gmbus_setup()` (bus instantiation; sets
  `bus->reg0 = pin | GMBUS_RATE_100KHZ`).

### `i915_regs_gen3.h` — from `i915_reg.h` + `intel_gmbus_regs.h`

A 391-line, hand-trimmed subset. Included blocks:

- pipe A/B timing offsets (`_HTOTAL_A` … `_PIPEBSRC`) and the
  `HTOTAL()`/`HBLANK()`/`HSYNC()`/`VTOTAL()`/`VBLANK()`/`VSYNC()`/`PIPESRC()`
  accessors plus `PIPESRC_WIDTH`/`HEIGHT` masks;
- `PIPECONF`/`PIPESTAT` bases, `ENABLE`, `DOUBLE_WIDE`, frame-start delay,
  gamma-mode and interlace fields, Gen 3 interrupt/status bits;
- DSP plane A registers (`DSPCNTR`, `DSPADDR`, `DSPSTRIDE`, `DSPSIZE`,
  `DSPSURFLIVE`) with `DISP_ENABLE`, `DISP_FORMAT_*`,
  `DISP_LINE_DOUBLE`, `DISP_TILED`, `DISP_WIDTH`/`DISP_HEIGHT`;
- DSP plane B register offsets;
- `DPLL_A`/`DPLL_B`, `DPLL()` and the divider bitfields
  (`DPLLB_MODE_*`, `DPLL_P2_CLOCK_DIV_*`, `DPLL_FPA01_P1_POST_DIV_*`,
  `PLL_REF_INPUT_*`, `PLL_LOAD_PULSE_PHASE_*`, `DISPLAY_RATE_SELECT_FPA1`);
- `FP0()`/`FP1()` and `FP_N`/`FP_M1`/`FP_M2` divider masks/shifts;
- `ADPA` (DAC enable, pipe select, sync polarity/DPMS);
- `LVDS` (port enable, pipe select, sync polarity, border, A0A2/A3/CLKB/B0B3
  power fields);
- `PP_STATUS`/`PP_CONTROL` (`PP_ON`, `PP_READY`, sequence bits,
  `PANEL_UNLOCK_REGS`, `PANEL_POWER_RESET`, `PANEL_POWER_ON`) with the
  `_MMIO_PPS` helper;
- `PFIT_CONTROL` and the pre-965 `PFIT_PGM_RATIOS` scale fields;
- `VGACNTRL` and its three bits;
- `GMBUS0`…`GMBUS5` and `GPIO()` with all bitfields, taken from
  `intel_gmbus_regs.h`.

Only whole lines were removed: later-generation siblings (ILK/HSW/BDW/SKL/
VLV/CHV and Pineview variants), 10/16-bit-per-channel DSP formats, eDP panel
bits, CRT-hotplug timing fields, panel-power sequence-state decoding, the
timing registers Gen 3 never touches (`BCLRPAT`, `VSYNCSHIFT`, `PIPE_MULT`,
`EXITLINE`), and the long multi-line explanatory comments in the LVDS block.
No value, name, tab or expression was edited.

## Extraction and verification

- All excerpts were generated programmatically from the downloaded files
  (Python line extraction), not retyped.
- Each extracted function was brace- and paren-balanced before being written;
  `i915_regs_gen3.h` parses with balanced braces/parens as well.
- A verification pass re-extracted every function from the sourced files and
  confirmed the exact body appears in the excerpt (`verbatim=True` for all 23
  blocks), and confirmed that every non-comment line of
  `i915_regs_gen3.h` occurs verbatim in one of the two upstream headers
  (0 mismatches).
- Nothing outside `docs/reference/` was modified.

## Licensing and clean-room statement

The Linux kernel is distributed under **GPL-2.0**, and the task brief refers to
these as "GPL-2.0 reference materials". Note, however, that each of the
excerpted files carries its **own MIT licence**:

- `i915_reg.h`, `intel_display.c`, `intel_gmbus.c`: MIT "Permission is hereby
  granted, free of charge, …" header text;
- `intel_gmbus_regs.h`, `i915_reg_defs.h`: `SPDX-License-Identifier: MIT`.

So the text reproduced here is MIT-licensed upstream i915 code, not
GPL-2.0-only code; the GPL-2.0 label applies to the kernel as a whole.

**Under either reading (the kernel's GPL-2.0 or the files' own MIT terms),
these are reference materials for research only. They are NOT linked into the
driver, NOT compiled, and NOT included by any driver or test source. The
driver is a clean reimplementation of the hardware behaviour; its
authoritative register/fact set is `core/regs.h`.** This directory is a frozen
snapshot — do not edit the excerpts.

## What could not be found / caveats

- **`i9xx_calc_dpll_params()` does not exist in the downloaded v6.1
  `intel_display.c`.** It is only called there (lines 4452 and 4481). After the
  2020 `intel_dpll.c` refactor it lives in
  `drivers/gpu/drm/i915/display/intel_dpll.c`, which was not among the
  downloaded files, so it could not be extracted. Its callers are included and
  the missing symbol is marked in the header of `intel_display_i9xx.c`.
- **There is no `intel_gmbus_select()` in v6.1.** Pin selection is
  `get_gmbus_pin()` + `bus->reg0 = pin | GMBUS_RATE_100KHZ` in
  `intel_gmbus_setup()`, applied by `do_gmbus_xfer()` writing
  `GMBUS0 = gmbus0_source | bus->reg0`. All of those parts are included.
- Helpers that the included functions call but that live in other upstream
  files are **not** included (they are only named in the header comments):
  `i9xx_get_pipe_color_config`, `intel_color_get_config`,
  `i9xx_get_pfit_config`, `vlv_crtc_clock_get`, `chv_crtc_clock_get`,
  `intel_display_power_get_if_enabled`, `intel_lvds_port_enabled`,
  `pnv_calc_dpll_params`, `bigjoiner_master_pipe`,
  `intel_bigjoiner_num_pipes`, `intel_gpio_setup`, `intel_gmbus_teardown`,
  `i2c_add_adapter`.
- `i915_reg.h` no longer has a separate `_DSPBCNTR` bitfield block; plane B
  shares the DSP* field definitions and is selected with the pipe-offset
  macros, so plane B appears only as its address constants.
- `GMBUS4` is Pineview+ and `GMBUS5` is later still; their definitions and
  bitfields are included because the task asked for `GMBUS0..GMBUS5`, not
  because Gen 3 uses them. Comments from upstream note this where relevant.
- `PFIT_AUTO_RATIOS`, `_PP_ON_DELAYS`, `_PP_OFF_DELAYS` and `_PP_DIVISOR` were
  left out: not requested, and the panel-power delays are separate registers.

## Generated file inventory

| File | Lines | SHA-256 |
|---|---|---|
| `NOTES.md` | this file | — |
| `i915_regs_gen3.h` | 391 | `e443557df63e3dc23a7ad09462de482f286ecf163c126cee8fb4ee9239fe69f4` |
| `intel_display_i9xx.c` | 391 | `2f687900fabd11e07dad702c675027d614c6c0ba5a4382d32f6596be0f3d1ac6` |
| `intel_gmbus_state_machine.c` | 676 | `50fea6df6e848ee5829c4d4b5f352bfdd986c3291a950067eb0c0166e9b712e0` |


## Addendum: Mesa i915_reg.h (Gen3 3D), Stage 6 (preview.122)

| Source file | Upstream path | Version | SHA-256 |
|---|---|---|---|
| `i915_reg_3d.h` | `src/gallium/drivers/i915/i915_reg.h` (Mesa; chromiumos/third_party/mesa mirror, master) | Mesa i915 driver | `cbd20186ef928e026eace5ed348b87f80b5583a4e657576623dc2bb37e63f023` |

Verbatim copy of the whole header (MIT, Copyright 2003 VMware, Inc.;
licence text in `LICENSE-i915-MIT.txt`) for the Gen3 3D state/primitive
commands and pixel-shader instruction fields.  The packet shapes were
verified against the same driver's emit sources: `S`-bit order and length
field of `3DSTATE_LOAD_STATE_IMMEDIATE_1` (`I1_LOAD_S(n) = 1<<(4+n)`,
length = popcount-1), `3DSTATE_PIXEL_SHADER_PROGRAM` length = `3*N - 1`,
`3DSTATE_MAP_STATE` / `3DSTATE_SAMPLER_STATE` length = `3*N` (N enabled
units), `3DPRIMITIVE` length = `(total_dwords - 2)`, and the vertex
layouts (XYZ 3 floats, COLOR 1 dword, then S2-defined 2D texcoords).
