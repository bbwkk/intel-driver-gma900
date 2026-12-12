/*
 * core/display.h - read-only snapshot of the display state left by the BIOS.
 *
 * Stage 1 of the project does not program the video chip: it inherits the
 * mode that the VESA/BIOS code already set up and re-uses its framebuffer.
 * This module is the part that observes that state, in a form that is fully
 * unit testable against tests/mock_mmio.c.
 *
 * All field extraction mirrors the Linux i915 helpers:
 *   - intel_get_transcoder_timings()  -> HTOTAL/HBLANK/HSYNC/VTOTAL/...
 *   - intel_get_pipe_src_size()       -> PIPESRC (width-1 / height-1)
 * (see docs/reference/intel_display.c).
 */
#ifndef GMA900_CORE_DISPLAY_H
#define GMA900_CORE_DISPLAY_H

#include "hal.h"

#include <stdbool.h>
#include <stdint.h>

#define GMA900_MAX_PIPES 2
#define GMA900_PIPE_A 0
#define GMA900_PIPE_B 1
#define GMA900_PIPE_NONE (-1)

/* Sanity limit used to reject uninitialised register values. */
#define GMA900_MAX_DIMENSION 4096u

typedef struct gma900_mode {
    uint16_t width;
    uint16_t height;
    /* 0 means "not computed yet": Stage 1 inherits the BIOS mode and does not
     * touch the DPLL, so the exact pixel clock is reported in Stage 2. */
    uint16_t refresh_hz;
} gma900_mode;

typedef struct gma900_pipe_state {
    bool enabled;      /* PIPECONF_ENABLE */
    bool double_wide;  /* PIPECONF_DOUBLE_WIDE (pre-i965) */

    uint16_t hdisplay, htotal;
    uint16_t hblank_start, hblank_end;
    uint16_t hsync_start, hsync_end;
    uint16_t vdisplay, vtotal;
    uint16_t vblank_start, vblank_end;
    uint16_t vsync_start, vsync_end;

    bool src_valid; /* PIPESRC contained plausible values */
    uint16_t src_width, src_height;

    bool plane_enabled;
    uint16_t plane_width, plane_height;
    uint32_t plane_addr;
    uint32_t plane_stride;

    /* Raw values, kept for diagnostics and for the Stage 2 clock decoder. */
    uint32_t pipeconf;
    uint32_t dpll;
    uint32_t fp0;
    uint32_t fp1;
    uint32_t pipestat;
} gma900_pipe_state;

typedef struct gma900_display_state {
    gma900_pipe_state pipes[GMA900_MAX_PIPES];
    int active_pipe; /* GMA900_PIPE_A/B or GMA900_PIPE_NONE */

    uint32_t lvds;
    uint32_t adpa;
    uint32_t pp_status;
    uint32_t pp_control;
    uint32_t pfit_control;
    uint32_t vgacntrl;
    bool lvds_enabled;
    bool adpa_enabled;
    int lvds_pipe; /* pipe selected by the LVDS register, or PIPE_NONE */
} gma900_display_state;

/* Read the whole display state through the HAL (no writes, no delays). */
void gma900_display_read(const gma900_hal *hal, gma900_display_state *state);

/* Mode of one pipe: PIPESRC when valid, otherwise the timing registers. */
bool gma900_pipe_mode(const gma900_pipe_state *pipe, gma900_mode *mode);

/*
 * Mode that should be exposed to the OS in Stage 1: the active pipe's mode.
 * Returns false when no pipe is enabled (the driver must then refuse to start
 * instead of programming unknown hardware).
 */
bool gma900_display_bios_mode(const gma900_display_state *state,
                              gma900_mode *mode);

/* Plausibility check of the inherited timings (used for DbgPrint warnings). */
bool gma900_pipe_timing_sane(const gma900_pipe_state *pipe);

/* Render a one-line summary of a pipe into `buffer` (for DbgPrint/logs). */
void gma900_pipe_describe(const gma900_pipe_state *pipe, char *buffer,
                          uint32_t cap);

#endif /* GMA900_CORE_DISPLAY_H */
