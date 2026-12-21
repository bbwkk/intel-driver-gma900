/*
 * core/gma900_cmd.c - UMD -> KMD command stream whitelist validator.
 * Platform independent (kernel driver, UMD and Linux unit tests).
 */
#include <stddef.h>
#include <string.h>
#include "gma900_cmd.h"

uint32_t gma900_cmd_packet_dwords(uint32_t dw0)
{
    switch (dw0) {
    case GMA900_CMD_MI_NOOP:
        return 1u;
    case GMA900_CMD_MI_FLUSH:
        return 1u;
    case GMA900_CMD_XY_COLOR_BLT:
        return 6u;
    case GMA900_CMD_XY_SRC_COPY_BLT:
        return 8u;
    default:
        return 0u; /* forbidden / unknown opcode */
    }
}

static int gma900_cmd_pitch_ok(uint32_t pitch)
{
    return pitch > 0u && (pitch & 3u) == 0u && pitch <= 0xFFFFu;
}

static int gma900_cmd_rect_ok(uint32_t dw2, uint32_t dw3)
{
    uint32_t x1 = dw2 & 0xFFFFu;
    uint32_t y1 = (dw2 >> 16) & 0xFFFFu;
    uint32_t x2 = dw3 & 0xFFFFu;
    uint32_t y2 = (dw3 >> 16) & 0xFFFFu;

    return x2 > x1 && y2 > y1;
}

/* per-packet semantic checks; returns 1 if the packet is acceptable */
static int gma900_cmd_check_packet(const uint32_t *p)
{
    switch (p[0]) {
    case GMA900_CMD_MI_NOOP:
    case GMA900_CMD_MI_FLUSH:
        return 1;
    case GMA900_CMD_XY_COLOR_BLT:
        /* DW1 = (3<<24)|(0xF0<<16)|pitch, DW2/DW3 = rectangle, DW4 = dst GTT */
        if (!gma900_cmd_pitch_ok(p[1] & 0xFFFFu)) {
            return 0;
        }
        return gma900_cmd_rect_ok(p[2], p[3]);
    case GMA900_CMD_XY_SRC_COPY_BLT:
        /* DW1 = (3<<24)|(0xCC<<16)|dst pitch, DW2/DW3 dst rect, DW6 src pitch */
        if (!gma900_cmd_pitch_ok(p[1] & 0xFFFFu)) {
            return 0;
        }
        if (!gma900_cmd_pitch_ok(p[6] & 0xFFFFu)) {
            return 0;
        }
        return gma900_cmd_rect_ok(p[2], p[3]);
    default:
        return 0;
    }
}

int gma900_cmd_validate(const uint32_t *dwords, uint32_t num_dwords,
                        uint32_t *out_cmd_count)
{
    uint32_t pos = 0;
    uint32_t count = 0;

    if (dwords == NULL && num_dwords != 0) {
        return 0;
    }
    while (pos < num_dwords) {
        uint32_t pkt = gma900_cmd_packet_dwords(dwords[pos]);
        if (pkt == 0u || pos + pkt > num_dwords) {
            return 0;
        }
        if (!gma900_cmd_check_packet(dwords + pos)) {
            return 0;
        }
        pos += pkt;
        count++;
    }
    if (out_cmd_count != NULL) {
        *out_cmd_count = count;
    }
    return 1;
}

int gma900_cmd_validate_patch_offset(const uint32_t *cmd_dwords,
                                     uint32_t num_dwords,
                                     uint32_t rel_byte_offset)
{
    uint32_t pos = 0;

    if (cmd_dwords == NULL && num_dwords != 0) {
        return 0;
    }
    if ((rel_byte_offset & 3u) != 0u) {
        return 0;
    }
    while (pos < num_dwords) {
        uint32_t pkt = gma900_cmd_packet_dwords(cmd_dwords[pos]);
        uint32_t pkt_byte = pos * 4u;

        if (pkt == 0u || pos + pkt > num_dwords) {
            return 0;
        }
        if (!gma900_cmd_check_packet(cmd_dwords + pos)) {
            return 0;
        }
        if (cmd_dwords[pos] == GMA900_CMD_XY_COLOR_BLT) {
            /* DW4 = +16 bytes is the destination GTT address */
            if (rel_byte_offset == pkt_byte + 16u) {
                return 1;
            }
        } else if (cmd_dwords[pos] == GMA900_CMD_XY_SRC_COPY_BLT) {
            /* DW4 = +16 (dst GTT), DW7 = +28 (src GTT) */
            if (rel_byte_offset == pkt_byte + 16u ||
                rel_byte_offset == pkt_byte + 28u) {
                return 1;
            }
        }
        pos += pkt;
    }
    return 0;
}


uint32_t gma900_cmd_fill_rows(uint32_t fill_size)
{
    return (fill_size >= 4096u) ? (fill_size / 4096u) : 0u;
}

uint32_t gma900_cmd_fill_chunks(uint32_t fill_size, uint32_t *out_rows,
                                uint32_t max_chunks)
{
    uint32_t rows = gma900_cmd_fill_rows(fill_size);
    uint32_t n = 0;

    while (rows > 0u && n < max_chunks) {
        uint32_t c = (rows > 4096u) ? 4096u : rows;
        if (out_rows != NULL) {
            out_rows[n] = c;
        }
        n++;
        rows -= c;
    }
    return n;
}

int gma900_cmd_priv_next(const void *priv_base, uint32_t priv_len,
                         uint32_t *off, gma900_dma_priv *out_priv)
{
    const uint8_t *base = (const uint8_t *)priv_base;
    gma900_dma_priv tmp;

    if (base == NULL || off == NULL) {
        return 0;
    }
    while (*off + sizeof(gma900_dma_priv) <= priv_len) {
        gma900_dma_priv *p =
            (gma900_dma_priv *)(void *)(base + *off);
        *off += (uint32_t)sizeof(gma900_dma_priv);
        if (p->magic == GMA900_DMA_PRIV_MAGIC && p->total_len != 0u) {
            if (out_priv != NULL) {
                memcpy(&tmp, p, sizeof(tmp));
                *out_priv = tmp;
            }
            return 1;
        }
    }
    return 0;
}


int gma900_cmd_render_fits(uint32_t cmd_len, uint32_t dma_size,
                           uint32_t priv_size, uint32_t pl_in, uint32_t pl_out)
{
    if (cmd_len > 0x10000u) {
        return 1; /* huge command buffers: never bounce the DMA buffer */
    }
    if (dma_size < cmd_len) {
        return 0;
    }
    if (priv_size < sizeof(gma900_dma_priv)) {
        return 0;
    }
    if (pl_in > 0u && pl_out < pl_in) {
        return 0;
    }
    return 1;
}

int gma900_cmd_dma_hdr(const uint8_t *dma, uint32_t start, uint32_t end,
                       gma900_cmd_hdr *out)
{
    gma900_cmd_hdr hdr;

    if (dma == NULL || end < start || end - start < sizeof(gma900_cmd_hdr)) {
        return 0;
    }
    memcpy(&hdr, dma + start, sizeof(hdr));
    if (hdr.magic != GMA900_CMD_MAGIC || hdr.version != GMA900_CMD_VERSION ||
        (hdr.cmd_bytes & 3u) != 0u ||
        (uint64_t)start + sizeof(gma900_cmd_hdr) + hdr.cmd_bytes > (uint64_t)end) {
        return 0;
    }
    if (out != NULL) {
        *out = hdr;
    }
    return 1;
}
