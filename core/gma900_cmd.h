/*
 * core/gma900_cmd.h - shared UMD -> KMD command-buffer protocol (v0.4.0).
 *
 * The user-mode driver (gma900umd.dll) builds a Gen3 command stream into a
 * WDDM command buffer: a 16-byte gma900_cmd_hdr ('G9CM') followed by Gen3
 * DWORDS (MI_NOOP / MI_FLUSH / XY_COLOR_BLT / XY_SRC_COPY_BLT only).
 * A small gma900_dma_priv descriptor ('G9DM') is written into the DMA
 * buffer's private data area by DxgkDdiRender and patched by DxgkDdiPatch.
 * The same validator is compiled into the kernel driver, the UMD and the
 * native Linux unit tests.
 */
#ifndef GMA900_CORE_GMA900_CMD_H
#define GMA900_CORE_GMA900_CMD_H

#include <stdint.h>

#define GMA900_CMD_MAGIC      0x4D433947u /* 'G9CM' - UMD command buffer header */
#define GMA900_DMA_PRIV_MAGIC 0x4D443947u /* 'G9DM' - DMA buffer private data */
#define GMA900_CMD_VERSION    1u

/* preview.123: command-buffer header flags (gma900_cmd_hdr.flags) */
#define GMA900_CMD_FLAG_HAS_BLT  0x00000001u
#define GMA900_CMD_FLAG_HAS_3D   0x00000002u

/* preview.121: gma900_dma_priv.flags bits (preview.124: READY moved to 0x4
 * because 0x2 collided with GMA900_CMD_FLAG_HAS_3D) */
#define GMA900_DMA_FLAG_HAS_BLT  0x00000001u /* packet contains at least one BLT */
#define GMA900_DMA_FLAG_HAS_3D   0x00000002u /* packet contains 3D commands */
#define GMA900_DMA_FLAG_READY    0x00000004u /* all GTT addresses already patched */

/* 16-byte command-buffer header (native endian, x86) */
typedef struct gma900_cmd_hdr {
    uint32_t magic;     /* GMA900_CMD_MAGIC */
    uint32_t version;   /* GMA900_CMD_VERSION */
    uint32_t cmd_bytes; /* length of the Gen3 command stream after the header, DWORD aligned */
    uint32_t flags;     /* bit 0: has_blt */
} gma900_cmd_hdr;

_Static_assert(sizeof(gma900_cmd_hdr) == 16, "gma900_cmd_hdr must be 16 bytes");

/* <= 32 bytes, lives in the DMA buffer private data (DmaBufferPrivateDataSize=256) */
typedef struct gma900_dma_priv {
    uint32_t magic;       /* GMA900_DMA_PRIV_MAGIC */
    uint32_t cmd_offset;  /* offset of the Gen3 command stream from pDmaBuffer (normally 16) */
    uint32_t cmd_bytes;   /* validated Gen3 command length in bytes */
    uint32_t patched_cnt; /* number of addresses patched in DxgkDdiPatch */
    uint32_t flags;       /* copy of hdr->flags */
    uint32_t total_len;   /* preview.119: pRender->CommandLength of this record
                           * (the DMA buffer may pack several Render records) */
    void    *dma_va;      /* kernel VA of pDmaBuffer, set by DxgkDdiPatch */
} gma900_dma_priv;

_Static_assert(sizeof(gma900_dma_priv) <= 32, "gma900_dma_priv must fit in 32 bytes");

/* Allowed Gen3 packet DW0 values */
#define GMA900_CMD_MI_NOOP          0x00000000u
#define GMA900_CMD_MI_FLUSH         0x02000000u
#define GMA900_CMD_XY_COLOR_BLT     0x54300004u /* XY_COLOR_BLT, 32bpp, alpha+rgb, PATCOPY */
#define GMA900_CMD_XY_SRC_COPY_BLT  0x54F00006u /* XY_SRC_COPY_BLT, 32bpp, alpha+rgb, GXCOPY */

/* Length in DWORDs of the allowed packet starting with dw0, or 0 if the
 * opcode is not on the user-mode whitelist.
 * preview.123: the whitelist covers the Gen3 3D state commands (1-DW
 * 0x66/0x67/0x6B/0x6D/0x76/0x7C8x, multi-DW 0x7D00..0x7D9A, MI_FLUSH with
 * flags, PRIM3D_INLINE) in addition to MI_NOOP / MI_FLUSH / XY_*_BLT.
 * Everything else (MI_BATCH_BUFFER_START, MI_LOAD_REGISTER_IMM, MI_STORE_DATA_*,
 * MI_USER_INTERRUPT, PRIM3D_INDIRECT, LOAD_STATE S0/S1, ...) is forbidden. */
uint32_t gma900_cmd_packet_dwords(uint32_t dw0);

/* Validate the whole stream.  Returns 1 if valid (and *out_cmd_count = number
 * of packets), 0 on an unknown opcode / truncated packet / bad coordinates
 * or pitch. */
int gma900_cmd_validate(const uint32_t *dwords, uint32_t num_dwords,
                        uint32_t *out_cmd_count);

/* Validate that rel_byte_offset is a 4-byte aligned offset that falls
 * strictly inside the GTT-address field of an allowed packet (DW4 = +16 for
 * XY_COLOR_BLT; DW4 = +16 or DW7 = +28 for XY_SRC_COPY_BLT).  Returns 1 if
 * valid, 0 otherwise. */
int gma900_cmd_validate_patch_offset(const uint32_t *cmd_dwords,
                                     uint32_t num_dwords,
                                     uint32_t rel_byte_offset);

/* preview.119: hardware paging FILL geometry (1024-px wide stripes, pitch
 * 4096 bytes, at most 4096 rows per XY_COLOR_BLT command). */
uint32_t gma900_cmd_fill_rows(uint32_t fill_size);
uint32_t gma900_cmd_fill_chunks(uint32_t fill_size, uint32_t *out_rows,
                                uint32_t max_chunks);

/* preview.119: walk the 'G9DM' records of a DMA private-data slice: returns
 * the next valid record at *off (advancing *off past it) or 0 at the end. */
int gma900_cmd_priv_next(const void *priv_base, uint32_t priv_len,
                         uint32_t *off, gma900_dma_priv *out_priv);

/* preview.120: WDDM DMA-buffer capacity decision for DxgkDdiRender and the
 * 'G9CM'-in-DMA-buffer fallback detection. */
#define GMA900_CMD_STATUS_INSUFFICIENT_DMA_BUFFER 0xC01E0501u

/* Returns 1 if the Render can proceed in the current DMA buffer, 0 if
 * DxgkDdiRender must return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER (only
 * applied to command buffers up to 64 KiB). */
int gma900_cmd_render_fits(uint32_t cmd_len, uint32_t dma_size,
                           uint32_t priv_size, uint32_t pl_in, uint32_t pl_out);

/* Returns 1 and fills *out if a valid 'G9CM' header sits at dma[start]
 * (start + 16 + cmd_bytes <= end, version/alignment ok). */
int gma900_cmd_dma_hdr(const uint8_t *dma, uint32_t start, uint32_t end,
                       gma900_cmd_hdr *out);

#endif /* GMA900_CORE_GMA900_CMD_H */
