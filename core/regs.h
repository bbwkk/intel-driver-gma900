/*
 * core/regs.h - Intel i915GM / GMA 900 (Gen 3.0, Alviso) register map.
 *
 * PROVENANCE
 * ----------
 * Every offset and bit mask below is taken from the Linux i915 driver, which is
 * the reference implementation for this hardware.  The kernel source used as
 * the source of truth is vendored under docs/reference/:
 *
 *   - drivers/gpu/drm/i915/i915_reg.h                 (v6.1)
 *   - drivers/gpu/drm/i915/display/intel_gmbus_regs.h (v6.1)
 *   - drivers/gpu/drm/i915/display/intel_display.c    (v6.1, i9xx paths)
 *
 * i915_reg.h stores plain byte offsets inside the MMIO BAR (its _MMIO() helper
 * returns the offset unchanged); the values below are therefore *byte offsets
 * into BAR0*, identical to the numbers in i915_reg.h.  Do not "round" them.
 *
 * Layout of the device (function 0, PCI device 0x2592):
 *   BAR0 : MMIO register window, 512 KiB   (this file addresses this window)
 *   BAR1 : legacy I/O ports, 8 bytes
 *   BAR2 : GMADR graphics memory aperture, 256 MiB on 915GM
 *   BAR3 : GTT (graphics translation table), 256 KiB for the 915 family
 *          (1 KiB per MiB of GMADR aperture: 256 MiB -> 256 KiB; real 915G
 *          lspci shows "Region 3: Memory ... [size=256K]").
 *
 * This header is shared by the unit tests (native Linux) and by the Windows
 * kernel driver (MinGW-w64), so it must stay free of OS specific constructs.
 */
#ifndef GMA900_CORE_REGS_H
#define GMA900_CORE_REGS_H

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* Sizes of the PCI BAR windows (i915GM, function 0)                   */
/* ------------------------------------------------------------------ */
#define GMA900_MMIO_SIZE (512u * 1024u)      /* BAR0 */
#define GMA900_IO_SIZE (8u)                  /* BAR1 */
#define GMA900_GMADR_SIZE (256u * 1024u * 1024u) /* BAR2, GTT aperture */
#define GMA900_GTT_SIZE (256u * 1024u)       /* BAR3 */

/* PCI configuration space offsets (type 0 header) for the BARs. */
#define GMA900_PCI_BAR0_OFFSET 0x10u
#define GMA900_PCI_BAR1_OFFSET 0x14u
#define GMA900_PCI_BAR2_OFFSET 0x18u
#define GMA900_PCI_BAR3_OFFSET 0x1Cu
#define GMA900_PCI_BAR_COUNT 4u

/*
 * PCI identity (vendor/device IDs of the GMA 900 family, including the legacy
 * function 1 that must not be bound) lives in core/pci.h - it is the single
 * source of truth shared by the driver, the INF linter tests and the docs.
 */

/* ------------------------------------------------------------------ */
/* Pipe timing registers                                              */
/*                                                                    */
/* i915_reg.h: _HTOTAL_A 0x60000, _HTOTAL_B 0x61000                   */
/*             _HBLANK_A 0x60004 / +0x1000 per pipe                    */
/*             _HSYNC_A  0x60008 / ...                                 */
/*             _VTOTAL_A 0x6000c / ...                                 */
/*             _VBLANK_A 0x60010 / ...                                 */
/*             _VSYNC_A  0x60014 / ...                                 */
/*             _PIPEASRC 0x6001c (PIPESRC(trans))                      */
/*                                                                    */
/* Field layout (intel_get_transcoder_timings()):                      */
/*   HTOTAL  = (htotal  - 1) << 16 | (hdisplay - 1)                    */
/*   HBLANK  = (hblank_end - 1) << 16 | (hblank_start - 1)             */
/*   HSYNC   = (hsync_end  - 1) << 16 | (hsync_start  - 1)             */
/*   VTOTAL  = (vtotal  - 1) << 16 | (vdisplay - 1)                    */
/*   VBLANK  = (vblank_end - 1) << 16 | (vblank_start - 1)             */
/*   VSYNC   = (vsync_end  - 1) << 16 | (vsync_start  - 1)             */
/* PIPESRC (intel_get_pipe_src_size()): width - 1 in bits 31:16,        */
/*          height - 1 in bits 15:0 (GENMASK(31,16) / GENMASK(15,0)).  */
/* ------------------------------------------------------------------ */
#define GMA900_PIPE_REGS_BASE_A 0x60000u
#define GMA900_PIPE_REGS_BASE_B 0x61000u

#define GMA900_HTOTAL_A 0x60000u
#define GMA900_HBLANK_A 0x60004u
#define GMA900_HSYNC_A 0x60008u
#define GMA900_VTOTAL_A 0x6000Cu
#define GMA900_VBLANK_A 0x60010u
#define GMA900_VSYNC_A 0x60014u
#define GMA900_PIPESRC_A 0x6001Cu

#define GMA900_HTOTAL_B 0x61000u
#define GMA900_HBLANK_B 0x61004u
#define GMA900_HSYNC_B 0x61008u
#define GMA900_VTOTAL_B 0x6100Cu
#define GMA900_VBLANK_B 0x61010u
#define GMA900_VSYNC_B 0x61014u
#define GMA900_PIPESRC_B 0x6101Cu

#define GMA900_TIMING_FIELD_MASK 0xFFFFu
#define GMA900_TIMING_FIELD_SHIFT 16u

/* ------------------------------------------------------------------ */
/* Pipe configuration and status                                      */
/*   i915_reg.h: _PIPEACONF 0x70008, _PIPEBSTAT 0x71024 (+0x1000)      */
/*   PIPECONF_ENABLE     = REG_BIT(31)                                */
/*   PIPECONF_DOUBLE_WIDE= REG_BIT(30)   (pre-i965 only, i915 is one) */
/* ------------------------------------------------------------------ */
#define GMA900_PIPECONF_A 0x70008u
#define GMA900_PIPECONF_B 0x71008u
#define GMA900_PIPECONF_ENABLE (1u << 31)
#define GMA900_PIPECONF_DOUBLE_WIDE (1u << 30)
#define GMA900_PIPECONF_FRAME_START_DELAY_MASK 0x00001C00u /* bits 12:10 */

#define GMA900_PIPEASTAT 0x70024u
#define GMA900_PIPEBSTAT 0x71024u
#define GMA900_PIPESTAT_INT_STATUS_MASK 0x0000FFFFu
#define GMA900_PIPESTAT_INT_ENABLE_MASK 0x7FFF0000u

/* ------------------------------------------------------------------ */
/* Display planes (DSP)                                               */
/*   i915_reg.h: _DSPACNTR 0x70180, _DSPAADDR 0x70184,                */
/*               _DSPASTRIDE 0x70188, _DSPAPOS 0x7018C,               */
/*               _DSPASIZE 0x70190, pipe B = +0x1000                  */
/*   DISP_ENABLE        = REG_BIT(31)                                 */
/*   DISP_FORMAT_MASK   = REG_GENMASK(29, 26)                         */
/*   DISP_TILED         = REG_BIT(10)                                 */
/*   DSPASIZE: width-1 bits 15:0, height-1 bits 31:16                 */
/* ------------------------------------------------------------------ */
#define GMA900_DSPACNTR 0x70180u
#define GMA900_DSPAADDR 0x70184u
#define GMA900_DSPASTRIDE 0x70188u
#define GMA900_DSPAPOS 0x7018Cu
#define GMA900_DSPASIZE 0x70190u

#define GMA900_DSPBCNTR 0x71180u
#define GMA900_DSPBADDR 0x71184u
#define GMA900_DSPBSTRIDE 0x71188u
#define GMA900_DSPBPOS 0x7118Cu
#define GMA900_DSPBSIZE 0x71190u

#define GMA900_DISP_ENABLE (1u << 31)
#define GMA900_DISP_FORMAT_MASK 0x3C000000u /* bits 29:26 */
#define GMA900_DISP_FORMAT_SHIFT 26u
#define GMA900_DISP_FORMAT_BGRX888 6u
#define GMA900_DISP_TILED (1u << 10)

/* ------------------------------------------------------------------ */
/* DPLL / FP dividers                                                 */
/*   i915_reg.h: _DPLL_A 0x6014, _DPLL_B (DISPLAY_MMIO_BASE + 0x6018),*/
/*               _FPA0 0x6040, _FPA1 0x6044, _FPB0 0x6048, _FPB1 0x604c */
/*   Used by the Stage 2 clock math; Stage 1 only reports the raw value.*/
/* ------------------------------------------------------------------ */
#define GMA900_DPLL_A 0x6014u
#define GMA900_DPLL_B 0x6018u
#define GMA900_FP0_A 0x6040u
#define GMA900_FP1_A 0x6044u
#define GMA900_FP0_B 0x6048u
#define GMA900_FP1_B 0x604Cu

#define GMA900_DPLL_ENABLE (1u << 31)
#define GMA900_DPLL_REF_CLK_96MHZ (0u << 13) /* DPLL_REF_CLK_SEL */
#define GMA900_DPLL_N_DIV_MASK 0x001F0000u    /* bits 20:16 */
#define GMA900_DPLL_N_DIV_SHIFT 16u
#define GMA900_DPLL_P1_DIV_MASK 0x000E0000u   /* bits 19:17, p1 = value + 2 */
#define GMA900_DPLL_P1_DIV_SHIFT 17u
#define GMA900_FP_M1_DIV_MASK 0x00003F00u     /* bits 13:8 */
#define GMA900_FP_M1_DIV_SHIFT 8u
#define GMA900_FP_M2_DIV_MASK 0x0000003Fu     /* bits 5:0 */
#define GMA900_FP_M2_DIV_SHIFT 0u

/* ------------------------------------------------------------------ */
/* Output ports and panel power                                       */
/*   i915_reg.h: ADPA 0x61100, LVDS 0x61180, _PP_STATUS 0x61200,      */
/*               _PP_CONTROL 0x61204, PFIT_CONTROL 0x61230,           */
/*               VGACNTRL (DISPLAY_MMIO_BASE + 0x71400)               */
/* ------------------------------------------------------------------ */
#define GMA900_ADPA 0x61100u
#define GMA900_LVDS 0x61180u
#define GMA900_PP_STATUS 0x61200u
#define GMA900_PP_CONTROL 0x61204u
#define GMA900_PFIT_CONTROL 0x61230u
#define GMA900_VGACNTRL 0x71400u

#define GMA900_ADPA_PORT_EN (1u << 31) /* i915 name: ADPA_DAC_ENABLE */
#define GMA900_ADPA_PIPE_SEL_MASK (1u << 30)
#define GMA900_LVDS_PORT_EN (1u << 31)
#define GMA900_LVDS_PIPE_SEL_SHIFT 30u
#define GMA900_LVDS_PIPE_SEL_MASK (1u << 30)
#define GMA900_PP_STATUS_ON (1u << 31)
#define GMA900_PP_STATUS_READY (1u << 30)
#define GMA900_PP_CONTROL_POWER_TARGET_ON (1u << 0)
#define GMA900_PP_CONTROL_PANEL_POWER_DOWN (1u << 1)

/* ------------------------------------------------------------------ */
/* GMBUS (I2C for EDID/DDC), Stage 2                                  */
/*   intel_gmbus_regs.h: GMBUS0 0x5100, GMBUS1 0x5104, GMBUS2 0x5108, */
/*   GMBUS3 0x510c, GMBUS4 0x5110, GMBUS5 0x5120, GPIO 0x5010+4*n     */
/*   (GMBUS_MMIO_BASE is 0 for i9xx generation hardware.)             */
/* ------------------------------------------------------------------ */
#define GMA900_GMBUS0 0x5100u
#define GMA900_GMBUS1 0x5104u
#define GMA900_GMBUS2 0x5108u
#define GMA900_GMBUS3 0x510Cu
#define GMA900_GMBUS4 0x5110u
#define GMA900_GMBUS5 0x5120u

#define GMA900_GMBUS_RATE_100KHZ (0u << 8)
#define GMA900_GMBUS_RATE_50KHZ (1u << 8)
#define GMA900_GMBUS_RATE_400KHZ (2u << 8)
#define GMA900_GMBUS_RATE_MASK (3u << 8)
#define GMA900_GMBUS_PIN_MASK 0x00000007u
/*
 * The pin selector values written into GMBUS0 are the enum gmbus_pin_id from
 * intel_gmbus.h (SSC, VGADDC, PANEL, DPC, DPB, DPD) mapped to GPIOA..GPIOF by
 * gmbus_pins[] in intel_gmbus.c.  On Alviso the VGA DDC pair is GPIOA and the
 * panel DDC pair is GPIOC; the exact selector constants are introduced together
 * with core/gmbus.c in Stage 2 (see docs/reference/intel_gmbus.c).
 */

#define GMA900_GMBUS_SW_RDY (1u << 30)
#define GMA900_GMBUS_ACTIVE (1u << 9)
#define GMA900_GMBUS_HW_RDY (1u << 11)
#define GMA900_GMBUS_NAK (1u << 10)
#define GMA900_GMBUS_HW_WAIT_PHASE (1u << 14)
#define GMA900_GMBUS_INUSE (1u << 15)
#define GMA900_GMBUS_CYCLE_WAIT (1u << 25)
#define GMA900_GMBUS_CYCLE_INDEX (2u << 25)
#define GMA900_GMBUS_CYCLE_STOP (4u << 25)
#define GMA900_GMBUS_CYCLE_MASK (7u << 25)
#define GMA900_GMBUS_BYTE_COUNT_SHIFT 16u
#define GMA900_GMBUS_SLAVE_INDEX_SHIFT 8u
#define GMA900_GMBUS_SLAVE_READ 1u
#define GMA900_GMBUS_SLAVE_ADDR_SHIFT 1u

/* EDID/DDC addresses and timings. */
#define GMA900_DDC_EDID_ADDR 0x50u
#define GMA900_EDID_BLOCK_SIZE 128u
#define GMA900_EDID_MAX_BLOCKS 4u


/* ------------------------------------------------------------------ */
/* Instruction ring (PRB0) + hardware status page + GPU interrupts    */
/* (Stage 4, preview.113)                                              */
/*                                                                    */
/* i915_reg.h (v6.1) "Instruction and interrupt control regs":         */
/*   PRB0_TAIL 0x02030, PRB0_HEAD 0x02034, PRB0_START 0x02038,        */
/*   PRB0_CTL 0x0203c, HWS_PGA 0x02080, IPEIR 0x02088, IPEHR 0x0208c, */
/*   INSTDONE 0x02090, ACTHD 0x020c8, EIR 0x020b0, ESR 0x020b8,       */
/*   IER 0x020a0, IIR 0x020a4 (W1C), IMR 0x020a8 (1 = masked),        */
/*   ISR 0x020ac; interrupt bits: I915_USER_INTERRUPT (1 << 1).       */
/* The driver's own ring registers live in sys/gma900_ring.h next to   */
/* the MI_* command encoders; this is the register-address subset.     */
/* ------------------------------------------------------------------ */
#define GMA900_PRB0_TAIL 0x02030u
#define GMA900_PRB0_HEAD 0x02034u
#define GMA900_PRB0_START 0x02038u
#define GMA900_PRB0_CTL 0x0203Cu
#define GMA900_HWS_PGA 0x02080u
#define GMA900_HWSTAM 0x02098u /* hardware status mask (i915 preinstall: 0xeffe) */
#define GMA900_IPEIR 0x02088u
#define GMA900_IPEHR 0x0208Cu
#define GMA900_INSTDONE 0x02090u
#define GMA900_ACTHD 0x020C8u
#define GMA900_EIR 0x020B0u
#define GMA900_ESR 0x020B8u
#define GMA900_IER 0x020A0u
#define GMA900_IIR 0x020A4u
#define GMA900_IMR 0x020A8u
#define GMA900_ISR 0x020ACu
/* i915_reg.h: #define I915_USER_INTERRUPT (1<<1) - user interrupt (MI) */
#define GMA900_I915_USER_INTERRUPT (1u << 1)

#endif /* GMA900_CORE_REGS_H */


/* ---- MI_BATCH_BUFFER_START / END (Gen3) -----------------------------
 * i915_reg.h v3.11 lines 201, 250-256 (excerpt in
 * docs/reference/i915_reg_dma_blt.h):
 *   MI_BATCH_BUFFER_END   = MI_INSTR(0x0a, 0) = 0x05000000
 *   MI_BATCH_BUFFER_START = MI_INSTR(0x31, 0) = 0x18800000
 *   MI_BATCH_GTT          = (2 << 6)          = 0x00000080
 * A Gen3 batch buffer is started with DW0 = START | GTT and DW1 = the GTT
 * address (4-byte aligned); the batch ends with MI_BATCH_BUFFER_END. */
#define GMA900_MI_BATCH_BUFFER_START 0x18800000u
#define GMA900_MI_BATCH_GTT          0x00000080u
#define GMA900_MI_BATCH_BUFFER_END   0x05000000u
