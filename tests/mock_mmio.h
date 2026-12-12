/*
 * tests/mock_mmio.h - in-memory model of the i915GM 512 KiB MMIO window.
 *
 * The mock implements the gma900_hal interface, records every register access
 * and every delay, and flags out-of-range or unaligned accesses instead of
 * silently corrupting memory.  Unit tests use it both as a target (drive the
 * core code through it) and as an assertion source (verify the exact order of
 * register writes produced by core/modeset.c later on).
 */
#ifndef GMA900_TESTS_MOCK_MMIO_H
#define GMA900_TESTS_MOCK_MMIO_H

#include "../core/hal.h"
#include "../core/regs.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GMA900_MOCK_LOG_CAP 2048
#define GMA900_MOCK_LOG_TEXT_CAP 512

typedef struct gma900_mock_access {
    uint32_t reg;
    uint32_t value;
    bool is_write;
} gma900_mock_access;

typedef struct gma900_mock_mmio {
    gma900_hal hal; /* public interface handed to the core code */

    uint32_t regs[GMA900_MMIO_SIZE / 4];

    gma900_mock_access log[GMA900_MOCK_LOG_CAP];
    size_t log_count;
    size_t log_dropped;

    uint64_t delay_us_total;
    unsigned delay_calls;

    unsigned out_of_range_reads;
    unsigned out_of_range_writes;
    unsigned unaligned_reads;
    unsigned unaligned_writes;

    /* Last message passed to the log sink (plus a counter of all messages). */
    char last_log[GMA900_MOCK_LOG_TEXT_CAP];
    int last_log_level;
    unsigned log_count_messages;
} gma900_mock_mmio;

/* Initialise (zero) the mock and bind gma900_mock_mmio.hal. */
void mock_mmio_init(gma900_mock_mmio *mock);

/* Zero registers and clear counters/log (simulates a power cycle). */
void mock_mmio_reset(gma900_mock_mmio *mock);

/* Direct register access without touching the access log (fixture setup). */
void mock_mmio_poke(gma900_mock_mmio *mock, uint32_t reg, uint32_t value);
uint32_t mock_mmio_peek(const gma900_mock_mmio *mock, uint32_t reg);

/* Find the n-th access to `reg`; returns false when there is no such access. */
bool mock_mmio_nth_access(const gma900_mock_mmio *mock, uint32_t reg,
                          unsigned nth, gma900_mock_access *out);

/* Number of accesses matching a register / a write to a register. */
unsigned mock_mmio_access_count(const gma900_mock_mmio *mock, uint32_t reg);
unsigned mock_mmio_write_count(const gma900_mock_mmio *mock, uint32_t reg);

/*
 * Program the mock with the state that a GMA 900 laptop BIOS leaves behind:
 * LVDS panel 1280x800 on pipe A, plane enabled, panel powered.  Taken from a
 * register dump of the reference machine (Acer Aspire 1640, 915GM).
 */
void mock_mmio_load_bios_lvds_1280x800(gma900_mock_mmio *mock);

/* Program the mock with a 1024x768 VGA-only state on pipe B. */
void mock_mmio_load_bios_vga_1024x768(gma900_mock_mmio *mock);

#endif /* GMA900_TESTS_MOCK_MMIO_H */
