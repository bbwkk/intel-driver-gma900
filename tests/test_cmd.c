/*
 * tests/test_cmd.c - unit tests for the UMD -> KMD command-buffer protocol
 * (core/gma900_cmd.c) and the UMD command-buffer builder (umd/umd_cmd.c),
 * including the 0x119-free 'G9CM' header generation, allocation-list
 * deduplication, exact patch offsets and auto-flush on buffer overflow.
 */
#include "framework.h"

#include "../core/gma900_cmd.h"
#include "../core/gen3_3d.h"

TEST_CASE(test_cmd_flag_bits_disjoint)
{
    /* preview.124: READY (0x4) must not collide with HAS_BLT/HAS_3D */
    CHECK(GMA900_DMA_FLAG_READY != GMA900_CMD_FLAG_HAS_3D);
    CHECK_EQ_U32(GMA900_DMA_FLAG_READY & (GMA900_CMD_FLAG_HAS_BLT |
                                          GMA900_CMD_FLAG_HAS_3D),
                 0u);
    CHECK_EQ_U32(GMA900_DMA_FLAG_HAS_3D, GMA900_CMD_FLAG_HAS_3D);
}
#include "../umd/umd_cmd.h"

#include <string.h>

/* valid XY_COLOR_BLT (6 DW) at dword offset 0 */
static const uint32_t k_color[6] = {
    0x54300004u, (3u << 24) | (0xF0u << 16) | 1024u, (24u << 16) | 32u,
    (144u << 16) | 192u, 0x1000u, 0xFF112233u,
};
/* valid XY_SRC_COPY_BLT (8 DW) */
static const uint32_t k_copy[8] = {
    0x54F00006u, (3u << 24) | (0xCCu << 16) | 1024u, (40u << 16) | 48u,
    (136u << 16) | 176u, 0x2000u, (16u << 16) | 16u, 1024u, 0x3000u,
};

TEST_CASE(test_cmd_validate_valid_blts)
{
    uint32_t stream[6 + 8 + 1 + 1];
    uint32_t cnt = 0;

    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x00000000u), 1u);
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x02000000u), 1u);
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x54300004u), 6u);
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x54F00006u), 8u);

    memcpy(stream, k_color, sizeof(k_color));
    memcpy(stream + 6, k_copy, sizeof(k_copy));
    stream[14] = 0x02000000u; /* MI_FLUSH */
    stream[15] = 0x00000000u; /* MI_NOOP */
    CHECK(gma900_cmd_validate(stream, 16, &cnt));
    CHECK_EQ_U32(cnt, 4u);
    /* empty stream is valid with 0 commands */
    CHECK(gma900_cmd_validate(stream, 0, &cnt));
    CHECK_EQ_U32(cnt, 0u);
}

TEST_CASE(test_cmd_validate_rejects_bad_opcode)
{
    uint32_t bad[8];
    uint32_t cnt = 0;

    /* unknown opcode */
    memcpy(bad, k_color, sizeof(k_color));
    bad[0] = 0xDEADBEEFu;
    CHECK(!gma900_cmd_validate(bad, 6, &cnt));
    /* MI_USER_INTERRUPT is a privileged opcode: never accepted from user mode */
    bad[0] = 0x01000000u;
    CHECK(!gma900_cmd_validate(bad, 6, &cnt));
    /* MI_STORE_DATA_INDEX is also forbidden */
    bad[0] = 0x10800001u;
    CHECK(!gma900_cmd_validate(bad, 6, &cnt));
    /* truncated packet (6-DW header, only 4 DWORDs present) */
    CHECK(!gma900_cmd_validate(k_color, 4, &cnt));
    CHECK(!gma900_cmd_validate(k_copy, 7, &cnt));
    /* pitch 0 / unaligned / too large */
    memcpy(bad, k_color, sizeof(k_color));
    bad[1] = (3u << 24) | (0xF0u << 16) | 0u;
    CHECK(!gma900_cmd_validate(bad, 6, &cnt));
    bad[1] = (3u << 24) | (0xF0u << 16) | 1026u;
    CHECK(!gma900_cmd_validate(bad, 6, &cnt));
    bad[1] = (3u << 24) | (0xF0u << 16) | 0x20000u;
    CHECK(!gma900_cmd_validate(bad, 6, &cnt));
    /* empty / reversed rectangle */
    memcpy(bad, k_color, sizeof(k_color));
    bad[3] = (144u << 16) | 32u;
    CHECK(!gma900_cmd_validate(bad, 6, &cnt));
    memcpy(bad, k_copy, sizeof(k_copy));
    bad[2] = (24u << 16) | 16u;
    bad[3] = (24u << 16) | 16u;
    CHECK(!gma900_cmd_validate(bad, 8, &cnt));
    /* src pitch must be valid too */
    memcpy(bad, k_copy, sizeof(k_copy));
    bad[6] = 1022u;
    CHECK(!gma900_cmd_validate(bad, 8, &cnt));
}

TEST_CASE(test_cmd_validate_patch_offsets)
{
    uint32_t stream[6 + 8];
    uint32_t ndw = 14;

    memcpy(stream, k_color, sizeof(k_color));       /* bytes 0..23   */
    memcpy(stream + 6, k_copy, sizeof(k_copy));     /* bytes 24..55  */

    /* allowed: XY_COLOR_BLT DW4 (+16), XY_SRC_COPY_BLT DW4 (+16) and DW7 (+28) */
    CHECK(gma900_cmd_validate_patch_offset(stream, ndw, 16u));
    CHECK(gma900_cmd_validate_patch_offset(stream, ndw, 24u + 16u));
    CHECK(gma900_cmd_validate_patch_offset(stream, ndw, 24u + 28u));
    /* rejected: opcode (DW0), pitch (DW1), coordinates (DW2/DW3), color (DW5),
     * src pitch (DW6), unaligned offsets and out-of-stream offsets */
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 0u));
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 4u));
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 8u));
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 12u));
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 20u));
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 24u + 0u));
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 24u + 4u));
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 24u + 8u));
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 24u + 24u));
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 18u));
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 56u));
    CHECK(!gma900_cmd_validate_patch_offset(stream, ndw, 0xFFFFFFFFu));
}

/* ---- builder test: mock pfnRenderCb ---- */
typedef struct mock_ctx {
    umd_cmd_state s;
    uint8_t buf_a[512], buf_b[512];
    umd_cmd_alloc_entry alloc_a[8], alloc_b[8];
    umd_cmd_patch_entry patch_a[8], patch_b[8];
    int flushes;
    int bad;
    uint8_t last_hdr[16];
    uint32_t last_cmd_used, last_alloc_used, last_patch_used;
} mock_ctx;

static int mock_flush_cb(void *ctx)
{
    mock_ctx *m = (mock_ctx *)ctx;
    const gma900_cmd_hdr *h = (const gma900_cmd_hdr *)m->s.cmd_buf;

    m->flushes++;
    memcpy(m->last_hdr, h, sizeof(m->last_hdr));
    m->last_cmd_used = m->s.cmd_used_bytes;
    m->last_alloc_used = m->s.alloc_used;
    m->last_patch_used = m->s.patch_used;
    if (h->magic != GMA900_CMD_MAGIC || h->version != GMA900_CMD_VERSION ||
        h->cmd_bytes != m->s.cmd_used_bytes - (uint32_t)sizeof(gma900_cmd_hdr) ||
        (h->cmd_bytes & 3u) != 0u) {
        m->bad++;
    }
    if (!gma900_cmd_validate(
            (const uint32_t *)((const uint8_t *)m->s.cmd_buf + sizeof(*h)),
            h->cmd_bytes >> 2, NULL)) {
        m->bad++;
    }
    /* the runtime hands out the next command buffer / lists */
    if (m->s.cmd_buf == m->buf_a) {
        m->s.cmd_buf = m->buf_b;
        m->s.alloc_list = m->alloc_b;
        m->s.patch_list = m->patch_b;
    } else {
        m->s.cmd_buf = m->buf_a;
        m->s.alloc_list = m->alloc_a;
        m->s.patch_list = m->patch_a;
    }
    return 0;
}

static void mock_init(mock_ctx *m, uint32_t buf_size)
{
    memset(m, 0, sizeof(*m));
    m->s.cmd_buf = m->buf_a;
    m->s.cmd_size = buf_size;
    m->s.alloc_list = m->alloc_a;
    m->s.alloc_list_size = 8;
    m->s.patch_list = m->patch_a;
    m->s.patch_list_size = 8;
    m->s.hContext = (void *)0x1234u;
    m->s.flush_cb = mock_flush_cb;
    m->s.flush_ctx = m;
    umd_cmd_reset(&m->s);
}

TEST_CASE(test_umd_cmd_builder_and_flush)
{
    mock_ctx m;
    uint32_t *dw;
    const gma900_cmd_hdr *h;

    /* ---- normal flow: one ColorFill + one SrcCopy + flush ---- */
    mock_init(&m, 512u);
    CHECK_EQ_U32(umd_cmd_emit_color_blt(&m.s, 0xAA000001u, 1024u, 1, 2, 3, 4,
                                        0xFF010203u), 1);
    /* the header area is reserved from the first emit (16 bytes) */
    CHECK_EQ_U32(m.s.cmd_used_bytes, 16u + 24u);
    CHECK_EQ_U32(m.s.alloc_used, 1u);
    CHECK_EQ_U32(m.s.patch_used, 1u);
    CHECK_EQ_U32(m.s.cmd_has_blt, 1u);
    /* second emit reuses the same destination allocation: no duplicate entry */
    CHECK_EQ_U32(umd_cmd_emit_src_copy_blt(&m.s, 0xAA000001u, 1024u, 48, 40,
                                           176, 136, 0xBB000002u, 1024u, 16,
                                           16), 1);
    CHECK_EQ_U32(m.s.alloc_used, 2u); /* dst + src */
    CHECK_EQ_U32(m.s.patch_used, 3u); /* +2 patches */
    CHECK_EQ_U32(m.s.cmd_used_bytes, 16u + 24u + 32u);
    /* patch entries: ColourFill DW4 (start+16), SrcCopy DW4 (start+16) and
     * DW7 (start+28) */
    CHECK_EQ_U32(m.s.patch_list[0].AllocationIndex, 0u);
    CHECK_EQ_U32(m.s.patch_list[0].PatchOffset, 16u + 16u);
    CHECK_EQ_U32(m.s.patch_list[1].AllocationIndex, 0u);
    CHECK_EQ_U32(m.s.patch_list[1].PatchOffset, 16u + 24u + 16u);
    CHECK_EQ_U32(m.s.patch_list[2].AllocationIndex, 1u);
    CHECK_EQ_U32(m.s.patch_list[2].PatchOffset, 16u + 24u + 28u);
    /* the emitted DWORDs match the expected Gen3 packets */
    dw = (uint32_t *)m.buf_a;
    CHECK_EQ_U32(dw[4], 0x54300004u);
    CHECK_EQ_U32(dw[5], (3u << 24) | (0xF0u << 16) | 1024u);
    CHECK_EQ_U32(dw[10], 0x54F00006u);
    CHECK_EQ_U32(dw[14], 0u); /* dst GTT: patched by the KMD */
    CHECK_EQ_U32(dw[15], (16u << 16) | 16u); /* src x1/y1 */
    CHECK_EQ_U32(dw[16], 1024u); /* src pitch */
    /* flush: header validated, counters reset, buffers replaced by the mock */
    CHECK_EQ_U32(umd_cmd_flush(&m.s), 0);
    CHECK_EQ_U32(m.flushes, 1);
    CHECK_EQ_U32(m.bad, 0);
    h = (const gma900_cmd_hdr *)m.last_hdr;
    CHECK_EQ_U32(h->magic, GMA900_CMD_MAGIC);
    CHECK_EQ_U32(h->version, GMA900_CMD_VERSION);
    CHECK_EQ_U32(h->cmd_bytes, 56u);
    CHECK_EQ_U32(h->flags, 1u);
    CHECK_EQ_U32(m.s.cmd_used_bytes, 0u);
    CHECK_EQ_U32(m.s.alloc_used, 0u);
    CHECK_EQ_U32(m.s.patch_used, 0u);
    /* empty flush is a no-op (no callback) */
    CHECK_EQ_U32(umd_cmd_flush(&m.s), 0);
    CHECK_EQ_U32(m.flushes, 1);

    /* ---- auto-flush on overflow: 24-byte buffer fits exactly one packet ---- */
    mock_init(&m, 16u + 24u);
    CHECK_EQ_U32(umd_cmd_emit_color_blt(&m.s, 0xAA000001u, 1024u, 0, 0, 10, 10,
                                        0xFF000001u), 1);
    CHECK_EQ_U32(m.flushes, 0); /* still fits */
    CHECK_EQ_U32(umd_cmd_emit_color_blt(&m.s, 0xAA000001u, 1024u, 1, 1, 11, 11,
                                        0xFF000002u), 1);
    CHECK_EQ_U32(m.flushes, 1); /* overflow -> flushed automatically */
    CHECK_EQ_U32(m.bad, 0);
    CHECK_EQ_U32(m.s.cmd_used_bytes, 16u + 24u);
    CHECK_EQ_U32(m.s.alloc_used, 1u);
    /* the second packet landed in the new buffer with a fresh patch offset */
    CHECK_EQ_U32(m.s.patch_list[0].PatchOffset, 16u + 16u);
    CHECK_EQ_U32(umd_cmd_flush(&m.s), 0);
    CHECK_EQ_U32(m.flushes, 2);
    CHECK_EQ_U32(m.bad, 0);

    /* ---- dedup: same allocation added twice is a single entry ---- */
    mock_init(&m, 512u);
    {
        int a = umd_cmd_add_alloc(&m.s, 0xCC000003u, 0);
        int b = umd_cmd_add_alloc(&m.s, 0xCC000003u, 1);
        CHECK_EQ_U32(a, 0);
        CHECK_EQ_U32(b, 0);
        CHECK_EQ_U32(m.s.alloc_used, 1u);
        CHECK_EQ_U32(m.s.alloc_list[0].Value, 1u); /* upgraded to write */
    }
}


/* preview.119: three Render records packed back to back in one DMA buffer:
 * the private data pointer advances by sizeof(gma900_dma_priv) per record and
 * the slice walk yields every record with the chained cmd_offset. */
TEST_CASE(test_cmd_multi_render_priv_slice)
{
    uint8_t privbuf[3 * sizeof(gma900_dma_priv) + 8];
    uint8_t dmabuf[4096];
    uint32_t off = 0;
    uint32_t cur_dma_off = 0;
    uint32_t k;
    gma900_dma_priv got;
    const uint32_t rec_len[3] = { 16u + 24u, 16u + 32u, 16u + 56u };
    const uint32_t cmd_bytes[3] = { 24u, 32u, 56u };

    memset(privbuf, 0xAA, sizeof(privbuf));
    memset(dmabuf, 0, sizeof(dmabuf));
    /* simulate DxgkDdiRender writing its 'G9DM' record and advancing the
     * private data pointer (the kernel does the same with a[4] += size) */
    {
        uint32_t wr = 0;
        for (k = 0; k < 3u; k++) {
            gma900_dma_priv *p =
                (gma900_dma_priv *)(void *)(privbuf + wr);
            memset(p, 0, sizeof(*p));
            p->magic = GMA900_DMA_PRIV_MAGIC;
            p->cmd_offset = (uint32_t)sizeof(gma900_cmd_hdr);
            p->cmd_bytes = cmd_bytes[k];
            p->flags = 1u;
            p->total_len = rec_len[k];
            wr += (uint32_t)sizeof(gma900_dma_priv);
        }
        CHECK_EQ_U32(wr, 3u * sizeof(gma900_dma_priv));
    }
    /* slice walk: exactly 3 valid records, chained cmd_offset, exact sizes */
    {
        uint32_t n = 0;
        off = 0;
        while (gma900_cmd_priv_next(privbuf, 3u * sizeof(gma900_dma_priv),
                                    &off, &got)) {
            CHECK_EQ_U32(got.magic, GMA900_DMA_PRIV_MAGIC);
            CHECK_EQ_U32(got.cmd_bytes, cmd_bytes[n]);
            CHECK_EQ_U32(got.total_len, rec_len[n]);
            CHECK_EQ_U32(cur_dma_off + sizeof(gma900_cmd_hdr), 16u +
                         (n == 0u ? 0u : (n == 1u ? rec_len[0] : rec_len[0] + rec_len[1])));
            cur_dma_off += got.total_len;
            n++;
        }
        CHECK_EQ_U32(n, 3u);
    }
    /* a slice of only 2 records sees 2; garbage records are skipped */
    {
        uint32_t n = 0;
        off = 0;
        while (gma900_cmd_priv_next(privbuf, 2u * sizeof(gma900_dma_priv),
                                    &off, &got)) {
            n++;
        }
        CHECK_EQ_U32(n, 2u);
        /* corrupt the first record: skipped, the other two remain */
        ((gma900_dma_priv *)(void *)privbuf)->magic = 0;
        n = 0;
        off = 0;
        while (gma900_cmd_priv_next(privbuf, 3u * sizeof(gma900_dma_priv),
                                    &off, &got)) {
            n++;
        }
        CHECK_EQ_U32(n, 2u);
    }
}

/* preview.119: hardware DXGK_OPERATION_FILL stripes (1024 px wide, pitch
 * 4096, at most 4096 rows per XY_COLOR_BLT command) */
TEST_CASE(test_paging_fill_split)
{
    uint32_t rows[8];
    uint32_t n;

    /* 4 KiB -> 1 row, 1 command */
    CHECK_EQ_U32(gma900_cmd_fill_rows(4096u), 1u);
    n = gma900_cmd_fill_chunks(4096u, rows, 8);
    CHECK_EQ_U32(n, 1u);
    CHECK_EQ_U32(rows[0], 1u);
    /* 256 KiB -> 64 rows, 1 command */
    CHECK_EQ_U32(gma900_cmd_fill_rows(256u * 1024u), 64u);
    n = gma900_cmd_fill_chunks(256u * 1024u, rows, 8);
    CHECK_EQ_U32(n, 1u);
    CHECK_EQ_U32(rows[0], 64u);
    /* 20 MiB -> 5120 rows -> 2 commands (4096 + 1024) */
    CHECK_EQ_U32(gma900_cmd_fill_rows(20u * 1024u * 1024u), 5120u);
    n = gma900_cmd_fill_chunks(20u * 1024u * 1024u, rows, 8);
    CHECK_EQ_U32(n, 2u);
    CHECK_EQ_U32(rows[0], 4096u);
    CHECK_EQ_U32(rows[1], 1024u);
    /* below one page: no rows (the KMD falls back to the CPU path) */
    CHECK_EQ_U32(gma900_cmd_fill_rows(4095u), 0u);
    n = gma900_cmd_fill_chunks(4095u, rows, 8);
    CHECK_EQ_U32(n, 0u);
    /* 4096 stripes exactly -> one full command */
    n = gma900_cmd_fill_chunks(4096u * 4096u, rows, 8);
    CHECK_EQ_U32(n, 1u);
    CHECK_EQ_U32(rows[0], 4096u);
}


/* preview.120: STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER capacity decision
 * (DmaSize, private-data size, patch-list out capacity) and the 'G9CM'
 * header fallback detection inside the DMA buffer. */
TEST_CASE(test_cmd_render_insufficient_dma_buffer)
{
    /* G9CM command buffer: 16-byte header + 24-byte XY_COLOR_BLT = 40 bytes */
    CHECK_EQ_U32(gma900_cmd_render_fits(40u, 4096u,
                                        (uint32_t)sizeof(gma900_dma_priv), 1u, 1u),
                 1u);
    /* DmaSize smaller than CommandLength */
    CHECK_EQ_U32(gma900_cmd_render_fits(40u, 39u,
                                        (uint32_t)sizeof(gma900_dma_priv), 1u, 1u),
                 0u);
    /* private data too small (or NULL: priv_size == 0) */
    CHECK_EQ_U32(gma900_cmd_render_fits(40u, 4096u, 0u, 1u, 1u), 0u);
    CHECK_EQ_U32(gma900_cmd_render_fits(40u, 4096u,
                                        (uint32_t)sizeof(gma900_dma_priv) - 1u,
                                        1u, 1u),
                 0u);
    /* patch-list out smaller than the input list */
    CHECK_EQ_U32(gma900_cmd_render_fits(40u, 4096u,
                                        (uint32_t)sizeof(gma900_dma_priv), 2u, 1u),
                 0u);
    CHECK_EQ_U32(gma900_cmd_render_fits(40u, 4096u,
                                        (uint32_t)sizeof(gma900_dma_priv), 0u, 0u),
                 1u);
    /* command buffers larger than 64 KiB never bounce */
    CHECK_EQ_U32(gma900_cmd_render_fits(0x10001u, 0x10001u, 0u, 0u, 0u), 1u);
    CHECK_EQ_U32(gma900_cmd_render_fits(0x10000u, 0x10000u,
                                        (uint32_t)sizeof(gma900_dma_priv), 0u, 0u),
                 1u);

    /* 'G9CM' header directly in the DMA buffer at the submission start */
    {
        uint8_t dma[96];
        gma900_cmd_hdr hdr;
        uint8_t *cmd = dma + 16;
        uint32_t ndw = 6;
        int i;

        memset(dma, 0, sizeof(dma));
        memset(&hdr, 0, sizeof(hdr));
        hdr.magic = GMA900_CMD_MAGIC;
        hdr.version = GMA900_CMD_VERSION;
        hdr.cmd_bytes = 24u;
        hdr.flags = 1u;
        memcpy(dma, &hdr, sizeof(hdr));
        for (i = 0; i < (int)ndw; i++) {
            ((uint32_t *)cmd)[i] = 0;
        }
        memcpy(cmd, k_color, sizeof(k_color));
        CHECK(gma900_cmd_dma_hdr(dma, 0, 40u, &hdr));
        CHECK_EQ_U32(hdr.cmd_bytes, 24u);
        CHECK_EQ_U32(hdr.flags, 1u);
        /* not enough space reported */
        CHECK(!gma900_cmd_dma_hdr(dma, 0, 16u, &hdr));
        CHECK(!gma900_cmd_dma_hdr(dma, 0, 39u, &hdr));
        /* wrong magic */
        dma[0] = 0;
        CHECK(!gma900_cmd_dma_hdr(dma, 0, 40u, &hdr));
        /* header at a non-zero submission start */
        memset(&hdr, 0, sizeof(hdr));
        hdr.magic = GMA900_CMD_MAGIC;
        hdr.version = GMA900_CMD_VERSION;
        hdr.cmd_bytes = 24u;
        memcpy(dma + 32, &hdr, sizeof(hdr));
        memcpy(dma + 48, k_color, sizeof(k_color));
        CHECK(gma900_cmd_dma_hdr(dma, 32, 72u, &hdr));
        CHECK(!gma900_cmd_dma_hdr(dma, 0, 72u, &hdr));
    }
}


/* preview.121: Render pre-patches the GTT addresses and stores dma_va +
 * READY in the 'G9DM' record, so a DxgkDdiSubmitCommand that skips
 * DxgkDdiPatch (WDDM 1.1 does that when no allocation moved) can execute
 * the buffer directly.  The test emulates Render -> direct Submit. */
TEST_CASE(test_cmd_render_prepatch_direct_submit)
{
    uint8_t dmabuf[128];
    gma900_cmd_hdr hdr;
    gma900_dma_priv priv;
    uint8_t cmds[64];
    uint32_t ndw;
    uint32_t final_gtt = 0x0FFBC000u;
    uint32_t cmd_cnt = 0;

    memset(dmabuf, 0, sizeof(dmabuf));
    /* the UMD command buffer: 16-byte header + XY_COLOR_BLT (DW4 = 0) */
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = GMA900_CMD_MAGIC;
    hdr.version = GMA900_CMD_VERSION;
    hdr.cmd_bytes = 24u;
    hdr.flags = GMA900_DMA_FLAG_HAS_BLT;
    memcpy(cmds, &hdr, sizeof(hdr));
    memcpy(cmds + 16, k_color, sizeof(k_color));
    /* --- Render: copy into the DMA buffer + pre-patch DW4 --- */
    memcpy(dmabuf, cmds, 16u + 24u);
    *(uint32_t *)(dmabuf + 16 + 16) = final_gtt; /* DW4 of XY_COLOR_BLT */
    memset(&priv, 0, sizeof(priv));
    priv.magic = GMA900_DMA_PRIV_MAGIC;
    priv.cmd_offset = (uint32_t)sizeof(gma900_cmd_hdr);
    priv.cmd_bytes = 24u;
    priv.patched_cnt = 1u;
    priv.total_len = 40u;
    priv.dma_va = dmabuf;
    priv.flags = hdr.flags | GMA900_DMA_FLAG_READY;
    /* --- SubmitCommand (no Patch in between): single pass over the record */
    {
        gma900_cmd_hdr h2;
        int executed = 0;
        int skipped = 0;
        if (priv.magic == GMA900_DMA_PRIV_MAGIC &&
            priv.dma_va != NULL &&
            (priv.flags & GMA900_DMA_FLAG_READY) != 0u &&
            priv.cmd_bytes > 0u &&
            gma900_cmd_dma_hdr((const uint8_t *)priv.dma_va, 0u, priv.total_len,
                               &h2)) {
            ndw = priv.cmd_bytes >> 2;
            if (gma900_cmd_validate(
                    (const uint32_t *)((const uint8_t *)priv.dma_va +
                                       priv.cmd_offset),
                    ndw, &cmd_cnt)) {
                executed = 1;
            }
        } else {
            skipped = 1;
        }
        CHECK_EQ_U32(executed, 1);
        CHECK_EQ_U32(skipped, 0);
        CHECK_EQ_U32(cmd_cnt, 1); /* one XY_COLOR_BLT executed */
        CHECK_EQ_U32(*(uint32_t *)(dmabuf + 32), final_gtt);
        CHECK_EQ_U32(h2.magic, GMA900_CMD_MAGIC);
    }
    /* a non-READY record (Patch not yet run) is counted and retired */
    priv.flags = GMA900_DMA_FLAG_HAS_BLT;
    CHECK(((priv.flags & GMA900_DMA_FLAG_READY) == 0u));
    /* and a stale dma_va (wrong magic at dma_va) is rejected */
    priv.flags |= GMA900_DMA_FLAG_READY;
    dmabuf[0] = 0;
    CHECK(!gma900_cmd_dma_hdr(dmabuf, 0u, priv.total_len, &hdr));
}

/* preview.123: the Gen3 3D whitelist and patch-offset rules */
TEST_CASE(test_cmd_validate_3d_batches)
{
    uint32_t batch[128];
    uint32_t n;
    uint32_t cnt = 0;
    uint32_t i, buf_info_at = 0, map_at = 0, ps_at = 0;

    /* T1 solid quad, T2 Gouraud triangle, T3 textured quad must validate */
    n = gma900_3d_build_solid_quad(batch, 0x0FFBC000u, 1024u, 32u, 32u, 224u,
                                   224u, 0xFFFF4080u, GMA900_3D_F32_HALF);
    CHECK(gma900_cmd_validate(batch, n, &cnt));
    CHECK(cnt > 0u);
    n = gma900_3d_build_shaded_triangle(batch, 0x0FFBC000u, 1024u);
    CHECK(gma900_cmd_validate(batch, n, &cnt));
    n = gma900_3d_build_textured_quad(batch, 0x0FFBC000u, 1024u, 0x0FF7C000u,
                                      1024u, 40u, 40u, 200u, 200u);
    CHECK(gma900_cmd_validate(batch, n, &cnt));

    /* locate the 3D packets of the T3 batch */
    for (i = 0; i < n; i++) {
        if (batch[i] == 0x7D8E0001u) {
            buf_info_at = i;
        }
        if (batch[i] == 0x7D000003u) {
            map_at = i;
        }
        if ((batch[i] & 0xFFFF0000u) == 0x7D050000u) {
            ps_at = i;
        }
    }
    CHECK(buf_info_at != 0u);
    CHECK(map_at != 0u);
    CHECK(ps_at != 0u);
    /* 3DSTATE_BUF_INFO_CMD: only DW2 (+8) is patchable */
    CHECK(gma900_cmd_validate_patch_offset(batch, n, buf_info_at * 4u + 8u));
    CHECK(!gma900_cmd_validate_patch_offset(batch, n, buf_info_at * 4u + 4u));
    CHECK(!gma900_cmd_validate_patch_offset(batch, n, buf_info_at * 4u));
    CHECK(!gma900_cmd_validate_patch_offset(batch, n, buf_info_at * 4u + 12u));
    /* 3DSTATE_MAP_STATE: MS2 (+8) of the (single) map */
    CHECK(gma900_cmd_validate_patch_offset(batch, n, map_at * 4u + 8u));
    CHECK(!gma900_cmd_validate_patch_offset(batch, n, map_at * 4u + 12u));
    /* pixel shader instructions are not patchable */
    CHECK(!gma900_cmd_validate_patch_offset(batch, n, ps_at * 4u + 4u));
    CHECK(!gma900_cmd_validate_patch_offset(batch, n, ps_at * 4u + 8u));

    /* two-map 3DSTATE_MAP_STATE: +8 and +20 are patchable */
    {
        uint32_t stream[16];

        memset(stream, 0, sizeof(stream));
        stream[0] = 0x7D000006u; /* 8 DW: header | (2*3) */
        stream[1] = 0x3u;        /* maps 0 and 1 enabled */
        stream[2] = 0x1000u;
        stream[3] = 0x1000u;
        stream[4] = 0x1000u;
        stream[5] = 0x2000u;
        stream[6] = 0x1000u;
        stream[7] = 0x1000u;
        CHECK_EQ_U32(gma900_cmd_packet_dwords(stream[0]), 8u);
        CHECK(gma900_cmd_validate(stream, 8u, &cnt));
        CHECK(gma900_cmd_validate_patch_offset(stream, 8u, 8u));
        CHECK(gma900_cmd_validate_patch_offset(stream, 8u, 20u));
        CHECK(!gma900_cmd_validate_patch_offset(stream, 8u, 12u));
        CHECK(!gma900_cmd_validate_patch_offset(stream, 8u, 16u));
    }
}

TEST_CASE(test_cmd_3d_whitelist_rejects)
{
    uint32_t cnt = 0;
    uint32_t dw;

    /* LOAD_STATE_IMMEDIATE_1 with S0 (vertex buffer GTT address) */
    {
        uint32_t stream[3] = { 0x7D040010u, 0x1000u, 0x0u };

        CHECK_EQ_U32(gma900_cmd_packet_dwords(0x7D040010u), 0u);
        CHECK(!gma900_cmd_validate(stream, 3u, &cnt));
    }
    /* S1 also forbidden */
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x7D040020u), 0u);
    /* S2..S7 (mask 0xFC) allowed: header 0x7D040FC5, 7 dwords */
    {
        uint32_t stream[8];

        memset(stream, 0, sizeof(stream));
        stream[0] = 0x7D040FC5u;
        CHECK_EQ_U32(gma900_cmd_packet_dwords(stream[0]), 7u);
        CHECK(gma900_cmd_validate(stream, 7u, &cnt));
    }
    /* popcount(s_mask) must equal (dw0 & 0xF) + 1 */
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x7D040F44u), 6u); /* 5 bits set */
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x7D040FC4u), 0u); /* 6 bits, len 5 */
    /* PRIM3D_INDIRECT (bit 23) forbidden, only inline */
    dw = 0x7F800000u | (0x0u << 18) | 0xBu; /* indirect sequential trist */
    CHECK_EQ_U32(gma900_cmd_packet_dwords(dw), 0u);
    /* PRIM3D_INLINE ok: 0x7F00000B = 13 DW */
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x7F00000Bu), 13u);
    /* MI_LOAD_REGISTER_IMM, MI_BATCH_BUFFER_START, MI_STORE_DATA_INDEX,
     * MI_USER_INTERRUPT are forbidden from user-mode */
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x11000001u), 0u);
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x18800080u), 0u);
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x10800001u), 0u);
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x01000000u), 0u);
    /* MI_FLUSH: only the two allowed flag sets */
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x02000000u), 1u);
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x02000001u), 1u);
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x02000004u), 0u);
    /* PS program must be 3-DW aligned and <= 123 instructions */
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x7D050005u), 7u);  /* 2 insns */
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x7D050006u), 0u);  /* not 3-DW */
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x7D050000u | (3u * 123u - 1u)),
                 1u + 3u * 123u);
    CHECK_EQ_U32(gma900_cmd_packet_dwords(0x7D050000u | (3u * 124u - 1u)), 0u);
    /* BUF_INFO semantic check: id must be COLOR_BACK or DEPTH, pitch != 0 */
    {
        uint32_t stream[3];

        memset(stream, 0, sizeof(stream));
        stream[0] = 0x7D8E0001u;
        stream[1] = 0x03000400u; /* COLOR_BACK, pitch 1024 */
        stream[2] = 0x0FFBC000u;
        CHECK(gma900_cmd_validate(stream, 3u, &cnt));
        stream[1] = 0x07000400u; /* DEPTH */
        CHECK(gma900_cmd_validate(stream, 3u, &cnt));
        stream[1] = 0x01000400u; /* bad id */
        CHECK(!gma900_cmd_validate(stream, 3u, &cnt));
        stream[1] = 0x03000000u; /* zero pitch */
        CHECK(!gma900_cmd_validate(stream, 3u, &cnt));
        stream[1] = 0x03000400u;
        stream[2] = 0x0FFBC001u; /* unaligned address */
        CHECK(!gma900_cmd_validate(stream, 3u, &cnt));
    }
}
