/*
 * core/display.c - display state snapshot, see core/display.h.
 */
#include "display.h"

#include "format.h"
#include "regs.h"

static const uint32_t k_pipe_base[GMA900_MAX_PIPES] = {
    /* Byte offsets of HTOTAL for pipe A / pipe B (i915_reg.h _HTOTAL_A/_B). */
    GMA900_HTOTAL_A,
    GMA900_HTOTAL_B,
};

static const uint32_t k_pipeconf[GMA900_MAX_PIPES] = {
    GMA900_PIPECONF_A,
    GMA900_PIPECONF_B,
};

static const uint32_t k_pipestat[GMA900_MAX_PIPES] = {
    GMA900_PIPEASTAT,
    GMA900_PIPEBSTAT,
};

static const uint32_t k_dspcntr[GMA900_MAX_PIPES] = {
    GMA900_DSPACNTR,
    GMA900_DSPBCNTR,
};

static uint16_t field_low(uint32_t value)
{
    return (uint16_t)((value & GMA900_TIMING_FIELD_MASK) + 1u);
}

static uint16_t field_high(uint32_t value)
{
    return (uint16_t)(((value >> GMA900_TIMING_FIELD_SHIFT) &
                       GMA900_TIMING_FIELD_MASK) +
                      1u);
}

static uint16_t plane_dimension_low(uint32_t value)
{
    return (uint16_t)((value & 0xFFFFu) + 1u);
}

static uint16_t plane_dimension_high(uint32_t value)
{
    return (uint16_t)(((value >> 16) & 0xFFFFu) + 1u);
}

static void read_pipe(const gma900_hal *hal, unsigned index,
                      gma900_pipe_state *pipe)
{
    uint32_t base = k_pipe_base[index];
    uint32_t dspcntr_addr = k_dspcntr[index];
    uint32_t src;

    pipe->pipeconf = gma900_read32(hal, k_pipeconf[index]);
    pipe->enabled = (pipe->pipeconf & GMA900_PIPECONF_ENABLE) != 0;
    pipe->double_wide = (pipe->pipeconf & GMA900_PIPECONF_DOUBLE_WIDE) != 0;
    pipe->pipestat = gma900_read32(hal, k_pipestat[index]);

    {
        uint32_t htotal = gma900_read32(hal, base + 0x00);
        uint32_t hblank = gma900_read32(hal, base + 0x04);
        uint32_t hsync = gma900_read32(hal, base + 0x08);
        uint32_t vtotal = gma900_read32(hal, base + 0x0C);
        uint32_t vblank = gma900_read32(hal, base + 0x10);
        uint32_t vsync = gma900_read32(hal, base + 0x14);

        pipe->hdisplay = field_low(htotal);
        pipe->htotal = field_high(htotal);
        pipe->hblank_start = field_low(hblank);
        pipe->hblank_end = field_high(hblank);
        pipe->hsync_start = field_low(hsync);
        pipe->hsync_end = field_high(hsync);

        pipe->vdisplay = field_low(vtotal);
        pipe->vtotal = field_high(vtotal);
        pipe->vblank_start = field_low(vblank);
        pipe->vblank_end = field_high(vblank);
        pipe->vsync_start = field_low(vsync);
        pipe->vsync_end = field_high(vsync);
    }

    src = gma900_read32(hal, base + 0x1C);
    pipe->src_width = plane_dimension_high(src); /* PIPESRC: width-1 bits 31:16 */
    pipe->src_height = plane_dimension_low(src); /* height-1 bits 15:0 */
    pipe->src_valid = pipe->src_width <= GMA900_MAX_DIMENSION &&
                      pipe->src_height <= GMA900_MAX_DIMENSION &&
                      pipe->src_width > 0 && pipe->src_height > 0;

    {
        uint32_t cntr = gma900_read32(hal, dspcntr_addr);
        uint32_t size = gma900_read32(hal, dspcntr_addr + 0x10);

        pipe->plane_enabled = (cntr & GMA900_DISP_ENABLE) != 0;
        pipe->plane_addr = gma900_read32(hal, dspcntr_addr + 0x04);
        pipe->plane_stride = gma900_read32(hal, dspcntr_addr + 0x08);
        pipe->plane_width = plane_dimension_low(size);
        pipe->plane_height = plane_dimension_high(size);
    }

    pipe->dpll = gma900_read32(hal, index == 0 ? GMA900_DPLL_A : GMA900_DPLL_B);
    pipe->fp0 = gma900_read32(hal, index == 0 ? GMA900_FP0_A : GMA900_FP0_B);
    pipe->fp1 = gma900_read32(hal, index == 0 ? GMA900_FP1_A : GMA900_FP1_B);
}

void gma900_display_read(const gma900_hal *hal, gma900_display_state *state)
{
    state->active_pipe = GMA900_PIPE_NONE;

    for (unsigned i = 0; i < GMA900_MAX_PIPES; i++) {
        read_pipe(hal, i, &state->pipes[i]);
    }

    /* Pipe A wins when both are enabled: that is what the BIOS uses for the
     * internal panel on this platform, and VidPN starts from a single path. */
    if (state->pipes[GMA900_PIPE_A].enabled) {
        state->active_pipe = GMA900_PIPE_A;
    } else if (state->pipes[GMA900_PIPE_B].enabled) {
        state->active_pipe = GMA900_PIPE_B;
    }

    state->lvds = gma900_read32(hal, GMA900_LVDS);
    state->adpa = gma900_read32(hal, GMA900_ADPA);
    state->pp_status = gma900_read32(hal, GMA900_PP_STATUS);
    state->pp_control = gma900_read32(hal, GMA900_PP_CONTROL);
    state->pfit_control = gma900_read32(hal, GMA900_PFIT_CONTROL);
    state->vgacntrl = gma900_read32(hal, GMA900_VGACNTRL);

    state->lvds_enabled = (state->lvds & GMA900_LVDS_PORT_EN) != 0;
    state->adpa_enabled = (state->adpa & GMA900_ADPA_PORT_EN) != 0;
    if (state->lvds_enabled) {
        state->lvds_pipe = (state->lvds & GMA900_LVDS_PIPE_SEL_MASK) != 0
                               ? GMA900_PIPE_B
                               : GMA900_PIPE_A;
    } else {
        state->lvds_pipe = GMA900_PIPE_NONE;
    }
}

bool gma900_pipe_mode(const gma900_pipe_state *pipe, gma900_mode *mode)
{
    if (pipe == NULL || mode == NULL) {
        return false;
    }

    mode->refresh_hz = 0;

    if (pipe->src_valid) {
        mode->width = pipe->src_width;
        mode->height = pipe->src_height;
        return true;
    }

    /* Fall back to the timing registers: HTOTAL/VTOTAL low fields are
     * (display size - 1) as well, see intel_get_transcoder_timings(). */
    if (pipe->hdisplay > 0 && pipe->hdisplay <= GMA900_MAX_DIMENSION &&
        pipe->vdisplay > 0 && pipe->vdisplay <= GMA900_MAX_DIMENSION) {
        mode->width = pipe->hdisplay;
        mode->height = pipe->vdisplay;
        return true;
    }

    mode->width = 0;
    mode->height = 0;
    return false;
}

bool gma900_display_bios_mode(const gma900_display_state *state,
                              gma900_mode *mode)
{
    if (state == NULL || mode == NULL || state->active_pipe == GMA900_PIPE_NONE) {
        return false;
    }
    return gma900_pipe_mode(&state->pipes[state->active_pipe], mode);
}

bool gma900_pipe_timing_sane(const gma900_pipe_state *pipe)
{
    if (pipe == NULL) {
        return false;
    }
    /* Smallest mode any VGA/LVDS BIOS would program; anything below that is
     * an uninitialised register file rather than a real mode. */
    if (pipe->hdisplay < 320 || pipe->vdisplay < 200) {
        return false;
    }
    if (pipe->htotal < pipe->hdisplay || pipe->vtotal < pipe->vdisplay) {
        return false;
    }
    if (pipe->hblank_start > pipe->hblank_end ||
        pipe->vblank_start > pipe->vblank_end) {
        return false;
    }
    if (pipe->hsync_start > pipe->hsync_end ||
        pipe->vsync_start > pipe->vsync_end) {
        return false;
    }
    return pipe->htotal <= GMA900_MAX_DIMENSION &&
           pipe->vtotal <= GMA900_MAX_DIMENSION;
}

void gma900_pipe_describe(const gma900_pipe_state *pipe, char *buffer,
                          uint32_t cap)
{
    gma900_mode mode;

    if (buffer == NULL || cap == 0) {
        return;
    }
    if (pipe == NULL) {
        gma900_snprintf(buffer, cap, "(null pipe)");
        return;
    }
    if (!gma900_pipe_mode(pipe, &mode)) {
        gma900_snprintf(buffer, cap,
                        "enabled=%u plane=%u mode=<unknown> pipeconf=%08x",
                        pipe->enabled ? 1u : 0u, pipe->plane_enabled ? 1u : 0u,
                        pipe->pipeconf);
        return;
    }
    gma900_snprintf(
        buffer, cap,
        "enabled=%u plane=%u %ux%u timings=%ux%u src=%ux%u fb=%08x stride=%u",
        pipe->enabled ? 1u : 0u, pipe->plane_enabled ? 1u : 0u, mode.width,
        mode.height, pipe->htotal, pipe->vtotal, pipe->src_width,
        pipe->src_height, pipe->plane_addr, pipe->plane_stride);
}
