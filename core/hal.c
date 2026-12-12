/*
 * core/hal.c - HAL helpers that are independent of the backing implementation.
 */
#include "hal.h"
#include "format.h"

void gma900_update_bits(const gma900_hal *hal, uint32_t reg, uint32_t clear_mask,
                        uint32_t set_mask)
{
    uint32_t value = gma900_read32(hal, reg);

    value &= ~clear_mask;
    value |= set_mask;
    gma900_write32(hal, reg, value);
}

void gma900_logf(const gma900_hal *hal, int level, const char *fmt, ...)
{
    char buffer[256];
    va_list args;

    if (hal == NULL || hal->log == NULL) {
        return;
    }

    va_start(args, fmt);
    gma900_vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);

    hal->log(hal->ctx, level, buffer);
}
