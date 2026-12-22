/*
 * core/gma900_cmd.c - UMD -> KMD command stream whitelist validator.
 * Platform independent (kernel driver, UMD and Linux unit tests).
 */
#include <stddef.h>
#include <string.h>
#include "gma900_cmd.h"

uint32_t gma900_cmd_packet_dwords(uint32_t dw0)
{
    /* Gen3 3D state commands (preview.123; docs/reference/i915_reg_3d.h) */
    if ((dw0 & 0xFF000000u) == 0x66000000u) {
        return 1u; /* _3DSTATE_AA_CMD */
    }
    if ((dw0 & 0xFF000000u) == 0x67000000u) {
        return 1u; /* _3DSTATE_RASTER_RULES_CMD */
    }
    if ((dw0 & 0xFF000000u) == 0x6B000000u) {
        return 1u; /* _3DSTATE_INDEPENDENT_ALPHA_BLEND_CMD */
    }
    if ((dw0 & 0xFF000000u) == 0x6D000000u) {
        return 1u; /* _3DSTATE_MODES_4_CMD */
    }
    if ((dw0 & 0xFF000000u) == 0x76000000u) {
        return 1u; /* _3DSTATE_COORD_SET_BINDINGS */
    }
    if ((dw0 & 0xFFFF0000u) == 0x7C800000u) {
        return 1u; /* _3DSTATE_SCISSOR_ENABLE_CMD */
    }
    if ((dw0 & 0xFFFF0000u) == 0x7C880000u) {
        return 1u; /* _3DSTATE_DEPTH_SUBRECT_DISABLE (MODES_5 slot) */
    }
    if ((dw0 & 0xFFFF0000u) == 0x7D000000u) {
        uint32_t len = (dw0 & 0x3Fu) + 2u;

        return (len >= 5u && len <= 26u) ? len : 0u; /* MAP_STATE */
    }
    if ((dw0 & 0xFFFF0000u) == 0x7D010000u) {
        uint32_t len = (dw0 & 0x3Fu) + 2u;

        return (len >= 5u && len <= 26u) ? len : 0u; /* SAMPLER_STATE */
    }
    if ((dw0 & 0xFFFF0000u) == 0x7D040000u) {
        uint32_t s_mask = (dw0 >> 4) & 0xFFu;
        uint32_t n = (dw0 & 0xFu) + 1u;
        uint32_t bc = 0;
        uint32_t m = s_mask;

        if ((s_mask & 0x03u) != 0u) {
            return 0u; /* S0/S1 (vertex buffer/GTT address) forbidden */
        }
        while (m != 0u) {
            bc += m & 1u;
            m >>= 1;
        }
        return (bc == n) ? 1u + n : 0u; /* LOAD_STATE_IMMEDIATE_1 */
    }
    if ((dw0 & 0xFFFF0000u) == 0x7D050000u) {
        uint32_t len = (dw0 & 0x1FFu) + 2u;

        if ((len - 1u) % 3u != 0u || len > 1u + 123u * 3u) {
            return 0u;
        }
        return len; /* PIXEL_SHADER_PROGRAM */
    }
    if ((dw0 & 0xFFFF0000u) == 0x7D060000u) {
        uint32_t len = (dw0 & 0xFFu) + 2u;

        if ((len - 2u) % 4u != 0u || (len - 2u) / 4u > 32u) {
            return 0u;
        }
        return len; /* PIXEL_SHADER_CONSTANTS */
    }
    if ((dw0 & 0xFFFF0000u) == 0x02000000u) {
        /* MI_FLUSH with the two allowed flag sets */
        return (dw0 == 0x02000000u || dw0 == 0x02000001u) ? 1u : 0u;
    }
    if ((dw0 & 0xFF800000u) == 0x7F000000u) {
        uint32_t len = (dw0 & 0x3FFFFu) + 2u;

        return (len <= 4096u) ? len : 0u; /* PRIM3D_INLINE only */
    }
    switch (dw0) {
    case GMA900_CMD_MI_NOOP:
        return 1u;
    case GMA900_CMD_MI_FLUSH:
        return 1u;
    case 0x7D800003u: /* _3DSTATE_DRAW_RECT_CMD */
        return 5u;
    case 0x7D810001u: /* _3DSTATE_SCISSOR_RECT_0_CMD */
        return 3u;
    case 0x7D850000u: /* _3DSTATE_DST_BUF_VARS_CMD */
        return 2u;
    case 0x7D880000u: /* _3DSTATE_CONST_BLEND_COLOR_CMD */
        return 2u;
    case 0x7D8E0001u: /* _3DSTATE_BUF_INFO_CMD */
        return 3u;
    case 0x7D980000u: /* _3DSTATE_DFLT_Z_CMD */
    case 0x7D990000u: /* _3DSTATE_DFLT_DIFFUSE_CMD */
    case 0x7D9A0000u: /* _3DSTATE_DFLT_SPEC_CMD */
        return 2u;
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
    case 0x7D8E0001u: {
        /* 3DSTATE_BUF_INFO_CMD: only COLOR_BACK (3<<24) or DEPTH (7<<24),
         * non-zero 4-byte aligned pitch (BUF_3D_PITCH(x) = (x/4)<<2) */
        uint32_t id = p[1] & 0x07000000u;

        if (id != 0x03000000u && id != 0x07000000u) {
            return 0;
        }
        if ((p[1] & 0x00000FFCu) == 0u) {
            return 0;
        }
        return (p[2] & 3u) == 0u; /* BUF_3D_ADDR: 4-byte aligned GTT address */
    }
    default:
        if ((p[0] & 0xFFFF0000u) == 0x7D060000u) {
            /* 3DSTATE_PIXEL_SHADER_CONSTANTS: DW1 = const_mask, popcount(DW1)
             * must equal (DW0 & 0xFF) / 4 (4 floats per constant) */
            uint32_t m = p[1], bc = 0;

            while (m != 0u) {
                bc += m & 1u;
                m >>= 1;
            }
            if ((p[0] & 0xFFu) != 4u * bc) {
                return 0;
            }
            return 1;
        }
        /* other whitelisted 3D state commands: no extra semantic checks */
        if ((p[0] & 0xFF000000u) == 0x66000000u ||
            (p[0] & 0xFF000000u) == 0x67000000u ||
            (p[0] & 0xFF000000u) == 0x6B000000u ||
            (p[0] & 0xFF000000u) == 0x6D000000u ||
            (p[0] & 0xFF000000u) == 0x76000000u ||
            (p[0] & 0xFFFF0000u) == 0x7C800000u ||
            (p[0] & 0xFFFF0000u) == 0x7C880000u ||
            (p[0] & 0xFFFF0000u) == 0x7D000000u ||
            (p[0] & 0xFFFF0000u) == 0x7D010000u ||
            (p[0] & 0xFFFF0000u) == 0x7D040000u ||
            (p[0] & 0xFFFF0000u) == 0x7D050000u ||
            (p[0] & 0xFFFF0000u) == 0x7D060000u ||
            (p[0] & 0xFFFF0000u) == 0x02000000u ||
            (p[0] & 0xFF800000u) == 0x7F000000u ||
            p[0] == 0x7D800003u || p[0] == 0x7D810001u || p[0] == 0x7D850000u ||
            p[0] == 0x7D880000u || p[0] == 0x7D980000u ||
            p[0] == 0x7D990000u || p[0] == 0x7D9A0000u) {
            return 1;
        }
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
        } else if (cmd_dwords[pos] == 0x7D8E0001u) {
            /* 3DSTATE_BUF_INFO_CMD: only DW2 (+8) - the color/depth address */
            if (rel_byte_offset == pkt_byte + 8u) {
                return 1;
            }
        } else if ((cmd_dwords[pos] & 0xFFFF0000u) == 0x7D000000u) {
            /* 3DSTATE_MAP_STATE: only MS2 of each map (DW2 = +8, then every
             * 3 DW: +20, +32, ... ) */
            uint32_t num_maps = (pkt - 2u) / 3u;
            uint32_t k;

            for (k = 0; k < num_maps; k++) {
                if (rel_byte_offset == pkt_byte + 8u + 12u * k) {
                    return 1;
                }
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
