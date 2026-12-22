/*
 * umd/umd_cmd.h - user-mode command-buffer builder (UMD -> KMD DMA pipe).
 *
 * The builder is platform independent: it only touches the command buffer,
 * the allocation list and the patch-location list and calls the supplied
 * flush callback (which performs pfnRenderCb in the real UMD and is a mock
 * in the Linux unit tests).  Struct layouts mirror the WDDM user-mode
 * structures (D3DDI_ALLOCATIONLIST = 8 bytes, D3DDDI_PATCHLOCATIONLIST =
 * 24 bytes, string of Gen3 DWORDs after the 16-byte gma900_cmd_hdr).
 */
#ifndef GMA900_UMD_UMD_CMD_H
#define GMA900_UMD_UMD_CMD_H

#include <stdint.h>
#include "../core/gma900_cmd.h"

typedef struct umd_cmd_alloc_entry {
    uint32_t hAllocation;
    uint32_t Value; /* bit 0: WriteOperation */
} umd_cmd_alloc_entry;

typedef struct umd_cmd_patch_entry {
    uint32_t AllocationIndex;
    uint32_t Value; /* SlotId (low 24 bits), Reserved */
    uint32_t DriverId;
    uint32_t AllocationOffset;
    uint32_t PatchOffset;
    uint32_t SplitOffset;
} umd_cmd_patch_entry;

typedef struct umd_cmd_state {
    uint8_t *cmd_buf; /* gma900_cmd_hdr + Gen3 DWORD stream */
    uint32_t cmd_size;
    umd_cmd_alloc_entry *alloc_list;
    uint32_t alloc_list_size;
    umd_cmd_patch_entry *patch_list;
    uint32_t patch_list_size;
    uint32_t cmd_used_bytes;
    uint32_t alloc_used;
    uint32_t patch_used;
    uint32_t cmd_has_blt;
    uint32_t cmd_has_3d;
    void *hContext;
    void *hRTDevice;
    int (*flush_cb)(void *ctx); /* performs pfnRenderCb, returns 0 on success */
    void *flush_ctx;            /* opaque ctx passed to flush_cb (the UMD_DEVICE) */
} umd_cmd_state;

/* Reset the per-buffer counters (must be called after the buffers were
 * (re)initialised from CreateContextCb / a successful flush). */
void umd_cmd_reset(umd_cmd_state *s);

/* Submit the current command buffer through flush_cb (no-op when empty).
 * Fills the 'G9CM' header, then resets the counters.  Returns 0 on success,
 * -1 on failure / missing render callback. */
int umd_cmd_flush(umd_cmd_state *s);

/* Deduplicated allocation-list insertion (returns the list index or -1). */
int umd_cmd_add_alloc(umd_cmd_state *s, uint32_t hAlloc, int is_write);

/* Emit XY_COLOR_BLT (6 DW) + 1 patch; auto-flushes on overflow.  Returns 1
 * on success, -1 on failure. */
int umd_cmd_emit_color_blt(umd_cmd_state *s, uint32_t hDst, uint32_t pitch,
                           int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                           uint32_t color);

/* Emit XY_SRC_COPY_BLT (8 DW) + 2 patches; auto-flushes on overflow. */
int umd_cmd_emit_src_copy_blt(umd_cmd_state *s, uint32_t hDst,
                              uint32_t dst_pitch, int32_t dx1, int32_t dy1,
                              int32_t dx2, int32_t dy2, uint32_t hSrc,
                              uint32_t src_pitch, int32_t sx1, int32_t sy1);

#endif /* GMA900_UMD_UMD_CMD_H */
