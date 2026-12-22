/*
 * umd/umd_cmd.c - command-buffer builder (platform independent).
 */
#include <string.h>
#include "umd_cmd.h"

void umd_cmd_reset(umd_cmd_state *s)
{
    if (s == NULL) {
        return;
    }
    s->cmd_used_bytes = 0;
    s->alloc_used = 0;
    s->patch_used = 0;
    s->cmd_has_blt = 0;
    s->cmd_has_3d = 0;
}

int umd_cmd_flush(umd_cmd_state *s)
{
    gma900_cmd_hdr *h;
    int rc;

    if (s == NULL) {
        return -1;
    }
    if (s->cmd_buf == NULL || s->hContext == NULL || s->flush_cb == NULL ||
        s->cmd_used_bytes <= sizeof(gma900_cmd_hdr)) {
        umd_cmd_reset(s);
        return 0;
    }
    h = (gma900_cmd_hdr *)s->cmd_buf;
    h->magic = GMA900_CMD_MAGIC;
    h->version = GMA900_CMD_VERSION;
    h->cmd_bytes = s->cmd_used_bytes - (uint32_t)sizeof(gma900_cmd_hdr);
    h->flags = (s->cmd_has_blt ? GMA900_CMD_FLAG_HAS_BLT : 0u) |
               (s->cmd_has_3d ? GMA900_CMD_FLAG_HAS_3D : 0u);
    rc = s->flush_cb(s->flush_ctx);
    umd_cmd_reset(s);
    return rc;
}

int umd_cmd_add_alloc(umd_cmd_state *s, uint32_t hAlloc, int is_write)
{
    uint32_t i;

    if (s == NULL || s->alloc_list == NULL) {
        return -1;
    }
    for (i = 0; i < s->alloc_used; i++) {
        if (s->alloc_list[i].hAllocation == hAlloc) {
            if (is_write) {
                s->alloc_list[i].Value |= 1u;
            }
            return (int)i;
        }
    }
    if (s->alloc_used >= s->alloc_list_size) {
        return -1;
    }
    s->alloc_list[s->alloc_used].hAllocation = hAlloc;
    s->alloc_list[s->alloc_used].Value = is_write ? 1u : 0u;
    s->alloc_used++;
    return (int)(s->alloc_used - 1u);
}

static uint32_t umd_cmd_rect_dw(int32_t x, int32_t y)
{
    return (((uint32_t)y & 0xFFFFu) << 16) | ((uint32_t)x & 0xFFFFu);
}

int umd_cmd_emit_color_blt(umd_cmd_state *s, uint32_t hDst, uint32_t pitch,
                           int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                           uint32_t color)
{
    int tries;

    if (s == NULL) {
        return -1;
    }
    for (tries = 0; tries < 8; tries++) {
        uint32_t start;
        uint32_t *dw;
        int dst_idx;
        umd_cmd_patch_entry *pl;

        dst_idx = umd_cmd_add_alloc(s, hDst, 1);
        if (dst_idx < 0) {
            if (umd_cmd_flush(s) != 0) {
                return -1;
            }
            continue;
        }
        start = (s->cmd_used_bytes == 0u) ? (uint32_t)sizeof(gma900_cmd_hdr)
                                          : s->cmd_used_bytes;
        if (s->cmd_buf == NULL || start + 24u > s->cmd_size ||
            s->patch_used + 1u > s->patch_list_size) {
            if (umd_cmd_flush(s) != 0) {
                return -1;
            }
            continue;
        }
        dw = (uint32_t *)(s->cmd_buf + start);
        dw[0] = GMA900_CMD_XY_COLOR_BLT;
        dw[1] = (3u << 24) | (0xF0u << 16) | (pitch & 0xFFFFu);
        dw[2] = umd_cmd_rect_dw(x1, y1);
        dw[3] = umd_cmd_rect_dw(x2, y2);
        dw[4] = 0; /* dst GTT address - patched by DxgkDdiPatch */
        dw[5] = color;
        pl = &s->patch_list[s->patch_used];
        pl->AllocationIndex = (uint32_t)dst_idx;
        pl->Value = 0;
        pl->DriverId = 0;
        pl->AllocationOffset = 0;
        pl->PatchOffset = start + 16u; /* DW4 */
        pl->SplitOffset = 0;
        s->patch_used++;
        s->cmd_used_bytes = start + 24u;
        s->cmd_has_blt = 1;
        return 1;
    }
    return -1;
}

int umd_cmd_emit_src_copy_blt(umd_cmd_state *s, uint32_t hDst,
                              uint32_t dst_pitch, int32_t dx1, int32_t dy1,
                              int32_t dx2, int32_t dy2, uint32_t hSrc,
                              uint32_t src_pitch, int32_t sx1, int32_t sy1)
{
    int tries;

    if (s == NULL) {
        return -1;
    }
    for (tries = 0; tries < 8; tries++) {
        uint32_t start;
        uint32_t *dw;
        int dst_idx, src_idx;
        umd_cmd_patch_entry *pl;

        dst_idx = umd_cmd_add_alloc(s, hDst, 1);
        if (dst_idx < 0) {
            if (umd_cmd_flush(s) != 0) {
                return -1;
            }
            continue;
        }
        src_idx = umd_cmd_add_alloc(s, hSrc, 0);
        if (src_idx < 0) {
            if (umd_cmd_flush(s) != 0) {
                return -1;
            }
            continue;
        }
        start = (s->cmd_used_bytes == 0u) ? (uint32_t)sizeof(gma900_cmd_hdr)
                                          : s->cmd_used_bytes;
        if (s->cmd_buf == NULL || start + 32u > s->cmd_size ||
            s->patch_used + 2u > s->patch_list_size) {
            if (umd_cmd_flush(s) != 0) {
                return -1;
            }
            continue;
        }
        dw = (uint32_t *)(s->cmd_buf + start);
        dw[0] = GMA900_CMD_XY_SRC_COPY_BLT;
        dw[1] = (3u << 24) | (0xCCu << 16) | (dst_pitch & 0xFFFFu);
        dw[2] = umd_cmd_rect_dw(dx1, dy1);
        dw[3] = umd_cmd_rect_dw(dx2, dy2);
        dw[4] = 0; /* dst GTT address - patched */
        dw[5] = umd_cmd_rect_dw(sx1, sy1);
        dw[6] = src_pitch & 0xFFFFu;
        dw[7] = 0; /* src GTT address - patched */
        pl = &s->patch_list[s->patch_used];
        pl->AllocationIndex = (uint32_t)dst_idx;
        pl->Value = 0;
        pl->DriverId = 0;
        pl->AllocationOffset = 0;
        pl->PatchOffset = start + 16u; /* DW4 */
        pl->SplitOffset = 0;
        s->patch_used++;
        pl = &s->patch_list[s->patch_used];
        pl->AllocationIndex = (uint32_t)src_idx;
        pl->Value = 0;
        pl->DriverId = 0;
        pl->AllocationOffset = 0;
        pl->PatchOffset = start + 28u; /* DW7 */
        pl->SplitOffset = 0;
        s->patch_used++;
        s->cmd_used_bytes = start + 32u;
        s->cmd_has_blt = 1;
        return 1;
    }
    return -1;
}
