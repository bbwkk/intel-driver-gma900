/*
 * core/hal.h - hardware abstraction layer for the Intel i915GM (GMA 900) core.
 *
 * Every MMIO access and every delay in the platform independent code goes
 * through this interface.  Two implementations exist:
 *   - sys/hw.c  : real kernel-mode implementation (READ_REGISTER_ULONG /
 *                 WRITE_REGISTER_ULONG / KeStallExecutionProcessor).
 *   - tests/mock_mmio.c : in-memory 512 KiB register file with a full
 *                 access log, used by the native unit tests.
 *
 * The core layer is pure C11, has no OS dependency and is built both natively
 * (Linux, ASan/UBSan) and cross compiled for Windows (MinGW-w64).
 */
#ifndef GMA900_CORE_HAL_H
#define GMA900_CORE_HAL_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

/* Log levels, ordered by verbosity. */
enum gma900_log_level {
    GMA900_LOG_ERROR = 0,
    GMA900_LOG_WARN = 1,
    GMA900_LOG_INFO = 2,
    GMA900_LOG_DEBUG = 3
};

/*
 * Log sink.  `message` is a NUL terminated string that is only valid for the
 * duration of the call; implementations must copy it if they need to keep it
 * (the kernel implementation prints it immediately with DbgPrint).
 */
typedef void (*gma900_log_fn)(void *ctx, int level, const char *message);

typedef struct gma900_hal {
    void *ctx;

    /* Read a 32 bit MMIO register. `reg` is a byte offset inside BAR0. */
    uint32_t (*read32)(void *ctx, uint32_t reg);

    /* Write a 32 bit MMIO register. `reg` is a byte offset inside BAR0. */
    void (*write32)(void *ctx, uint32_t reg, uint32_t value);

    /* Busy-wait for at least `microseconds` microseconds. */
    void (*delay_us)(void *ctx, uint32_t microseconds);

    /* Optional log sink; may be NULL. */
    gma900_log_fn log;
} gma900_hal;

static inline uint32_t gma900_read32(const gma900_hal *hal, uint32_t reg)
{
    return hal->read32(hal->ctx, reg);
}

static inline void gma900_write32(const gma900_hal *hal, uint32_t reg,
                                  uint32_t value)
{
    hal->write32(hal->ctx, reg, value);
}

static inline void gma900_delay_us(const gma900_hal *hal, uint32_t microseconds)
{
    if (hal->delay_us != NULL) {
        hal->delay_us(hal->ctx, microseconds);
    }
}

/*
 * Read-modify-write helper: `clear_mask` bits are cleared, `set_mask` bits
 * are set, all other bits keep their previous value.
 */
void gma900_update_bits(const gma900_hal *hal, uint32_t reg,
                        uint32_t clear_mask, uint32_t set_mask);

/* Formatted logging through hal->log (no-op when hal->log is NULL). */
void gma900_logf(const gma900_hal *hal, int level, const char *fmt, ...);

#endif /* GMA900_CORE_HAL_H */
