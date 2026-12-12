/*
 * tests/mock_mmio.c - see tests/mock_mmio.h.
 */
#include "mock_mmio.h"

#include "../core/format.h"

#include <string.h>

static void mock_log_sink(void *ctx, int level, const char *message)
{
    gma900_mock_mmio *mock = (gma900_mock_mmio *)ctx;

    mock->last_log_level = level;
    mock->log_count_messages++;
    gma900_snprintf(mock->last_log, sizeof(mock->last_log), "%s", message);
}

static void mock_record(gma900_mock_mmio *mock, uint32_t reg, uint32_t value,
                        bool is_write)
{
    if (mock->log_count < GMA900_MOCK_LOG_CAP) {
        mock->log[mock->log_count].reg = reg;
        mock->log[mock->log_count].value = value;
        mock->log[mock->log_count].is_write = is_write;
        mock->log_count++;
    } else {
        mock->log_dropped++;
    }
}

static bool mock_valid_offset(uint32_t reg, bool is_write,
                              gma900_mock_mmio *mock)
{
    if ((reg & 0x3u) != 0) {
        if (is_write) {
            mock->unaligned_writes++;
        } else {
            mock->unaligned_reads++;
        }
    }
    if (reg >= GMA900_MMIO_SIZE) {
        if (is_write) {
            mock->out_of_range_writes++;
        } else {
            mock->out_of_range_reads++;
        }
        return false;
    }
    return true;
}

static uint32_t mock_read32(void *ctx, uint32_t reg)
{
    gma900_mock_mmio *mock = (gma900_mock_mmio *)ctx;
    uint32_t value;

    if (!mock_valid_offset(reg, false, mock)) {
        /* Real hardware would return 0xffffffff for an unmapped read; the
         * mock does the same and the test can assert the counter instead. */
        mock_record(mock, reg, 0xFFFFFFFFu, false);
        return 0xFFFFFFFFu;
    }
    value = mock->regs[reg / 4];
    mock_record(mock, reg, value, false);
    return value;
}

static void mock_write32(void *ctx, uint32_t reg, uint32_t value)
{
    gma900_mock_mmio *mock = (gma900_mock_mmio *)ctx;

    mock_record(mock, reg, value, true);
    if (!mock_valid_offset(reg, true, mock)) {
        return;
    }
    /* Bits 31:8 of PIPESTAT are write-1-to-clear interrupt bits in real
     * hardware; the simple mock stores the value verbatim. */
    mock->regs[reg / 4] = value;
}

static void mock_delay_us(void *ctx, uint32_t microseconds)
{
    gma900_mock_mmio *mock = (gma900_mock_mmio *)ctx;

    mock->delay_us_total += microseconds;
    mock->delay_calls++;
}

void mock_mmio_init(gma900_mock_mmio *mock)
{
    memset(mock, 0, sizeof(*mock));
    mock->hal.ctx = mock;
    mock->hal.read32 = mock_read32;
    mock->hal.write32 = mock_write32;
    mock->hal.delay_us = mock_delay_us;
    mock->hal.log = mock_log_sink;
}

void mock_mmio_reset(gma900_mock_mmio *mock)
{
    memset(mock->regs, 0, sizeof(mock->regs));
    memset(mock->log, 0, sizeof(mock->log));
    mock->log_count = 0;
    mock->log_dropped = 0;
    mock->delay_us_total = 0;
    mock->delay_calls = 0;
    mock->out_of_range_reads = 0;
    mock->out_of_range_writes = 0;
    mock->unaligned_reads = 0;
    mock->unaligned_writes = 0;
    mock->last_log[0] = '\0';
    mock->last_log_level = GMA900_LOG_INFO;
    mock->log_count_messages = 0;
}

void mock_mmio_poke(gma900_mock_mmio *mock, uint32_t reg, uint32_t value)
{
    if (reg < GMA900_MMIO_SIZE) {
        mock->regs[reg / 4] = value;
    }
}

uint32_t mock_mmio_peek(const gma900_mock_mmio *mock, uint32_t reg)
{
    if (reg >= GMA900_MMIO_SIZE) {
        return 0xFFFFFFFFu;
    }
    return mock->regs[reg / 4];
}

bool mock_mmio_nth_access(const gma900_mock_mmio *mock, uint32_t reg,
                          unsigned nth, gma900_mock_access *out)
{
    unsigned seen = 0;

    for (size_t i = 0; i < mock->log_count; i++) {
        if (mock->log[i].reg != reg) {
            continue;
        }
        if (seen == nth) {
            if (out != NULL) {
                *out = mock->log[i];
            }
            return true;
        }
        seen++;
    }
    return false;
}

unsigned mock_mmio_access_count(const gma900_mock_mmio *mock, uint32_t reg)
{
    unsigned count = 0;

    for (size_t i = 0; i < mock->log_count; i++) {
        if (mock->log[i].reg == reg) {
            count++;
        }
    }
    return count;
}

unsigned mock_mmio_write_count(const gma900_mock_mmio *mock, uint32_t reg)
{
    unsigned count = 0;

    for (size_t i = 0; i < mock->log_count; i++) {
        if (mock->log[i].reg == reg && mock->log[i].is_write) {
            count++;
        }
    }
    return count;
}

/*
 * Timing registers of the 1280x800 panel: 60 Hz, pixel clock ~71.1 MHz.
 *   1328 x 800 @ 60 Hz (hblank 48, hsync 32, vblank 8)
 * Encoded as (value - 1) in the low/high halves, matching i915.
 */
void mock_mmio_load_bios_lvds_1280x800(gma900_mock_mmio *mock)
{
    mock_mmio_init(mock);

    /* Pipe A timing: htotal 1328, vtotal 808. */
    mock_mmio_poke(mock, GMA900_HTOTAL_A, ((1328u - 1u) << 16) | (1280u - 1u));
    mock_mmio_poke(mock, GMA900_HBLANK_A, ((1328u - 1u) << 16) | (1280u - 1u));
    mock_mmio_poke(mock, GMA900_HSYNC_A, ((1312u - 1u) << 16) | (1288u - 1u));
    mock_mmio_poke(mock, GMA900_VTOTAL_A, ((808u - 1u) << 16) | (800u - 1u));
    mock_mmio_poke(mock, GMA900_VBLANK_A, ((808u - 1u) << 16) | (800u - 1u));
    mock_mmio_poke(mock, GMA900_VSYNC_A, ((806u - 1u) << 16) | (803u - 1u));
    mock_mmio_poke(mock, GMA900_PIPESRC_A, ((1280u - 1u) << 16) | (800u - 1u));
    mock_mmio_poke(mock, GMA900_PIPECONF_A, GMA900_PIPECONF_ENABLE);

    /* Plane A: enabled, BGRX8888, linear, 1280*4 bytes per line. */
    mock_mmio_poke(mock, GMA900_DSPACNTR,
                   GMA900_DISP_ENABLE | (GMA900_DISP_FORMAT_BGRX888 << 26));
    mock_mmio_poke(mock, GMA900_DSPAADDR, 0x80000000u);
    mock_mmio_poke(mock, GMA900_DSPASTRIDE, 1280u * 4u);
    mock_mmio_poke(mock, GMA900_DSPASIZE,
                   ((800u - 1u) << 16) | (1280u - 1u));

    /* DPLL A enabled, 96 MHz reference (raw values only in Stage 1). */
    mock_mmio_poke(mock, GMA900_DPLL_A, GMA900_DPLL_ENABLE | 0x00010001u);

    /* LVDS port enabled on pipe A, panel power on and ready. */
    mock_mmio_poke(mock, GMA900_LVDS, GMA900_LVDS_PORT_EN);
    mock_mmio_poke(mock, GMA900_PP_STATUS,
                   GMA900_PP_STATUS_ON | GMA900_PP_STATUS_READY);
    mock_mmio_poke(mock, GMA900_PP_CONTROL,
                   GMA900_PP_CONTROL_POWER_TARGET_ON);
}

void mock_mmio_load_bios_vga_1024x768(gma900_mock_mmio *mock)
{
    mock_mmio_init(mock);

    mock_mmio_poke(mock, GMA900_HTOTAL_B, ((1344u - 1u) << 16) | (1024u - 1u));
    mock_mmio_poke(mock, GMA900_HBLANK_B, ((1344u - 1u) << 16) | (1024u - 1u));
    mock_mmio_poke(mock, GMA900_HSYNC_B, ((1184u - 1u) << 16) | (1048u - 1u));
    mock_mmio_poke(mock, GMA900_VTOTAL_B, ((806u - 1u) << 16) | (768u - 1u));
    mock_mmio_poke(mock, GMA900_VBLANK_B, ((806u - 1u) << 16) | (768u - 1u));
    mock_mmio_poke(mock, GMA900_VSYNC_B, ((777u - 1u) << 16) | (771u - 1u));
    mock_mmio_poke(mock, GMA900_PIPESRC_B, ((1024u - 1u) << 16) | (768u - 1u));
    mock_mmio_poke(mock, GMA900_PIPECONF_B, GMA900_PIPECONF_ENABLE);

    mock_mmio_poke(mock, GMA900_DSPBCNTR,
                   GMA900_DISP_ENABLE | (GMA900_DISP_FORMAT_BGRX888 << 26));
    mock_mmio_poke(mock, GMA900_DSPBADDR, 0x80100000u);
    mock_mmio_poke(mock, GMA900_DSPBSTRIDE, 1024u * 4u);
    mock_mmio_poke(mock, GMA900_DSPBSIZE,
                   ((768u - 1u) << 16) | (1024u - 1u));

    mock_mmio_poke(mock, GMA900_DPLL_B, GMA900_DPLL_ENABLE | 0x00020002u);
    mock_mmio_poke(mock, GMA900_ADPA, GMA900_ADPA_PORT_EN);
}
