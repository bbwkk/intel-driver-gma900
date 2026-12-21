/*
 * tests/test_ring.c - unit tests for the PRB0 ring / HWS module
 * (sys/gma900_ring.c, compiled with -DGMA900_RING_HOST): wrap-around of the
 * 16 KiB ring, QWORD alignment, free-space accounting, MI_* / XY_* packet
 * encoding, ring start/stop register sequencing, the MI_USER_INTERRUPT
 * self-test and the ISR seqno latch.
 *
 * The "GPU" is simulated by gma900_ring_host_spin(): it copies the published
 * tail into HEAD and writes the emitted seqno into the fake HWS page.
 */
#include "framework.h"

#include "../sys/gma900_ring.h"

#include <string.h>

#define RING_WORDS 0x1000u /* fake ring buffer 16 KiB */
#define MMIO_WORDS (0x020D0u / 4u + 4u)

static uint32_t g_mmio[MMIO_WORDS];
static uint8_t g_ring[RING_WORDS * 4u];
static uint8_t g_hws[GMA900_HWS_SIZE];

static gma900_ring *g_hook_ring;
static int g_hook_mode; /* 0 = stuck, 1 = complete the packet */
static uint32_t g_hook_calls;

/* called from gma900_ring_spin() in the host build */
void gma900_ring_host_spin(uint32_t us)
{
    uint32_t i;

    (void)us;
    g_hook_calls++;
    if (g_hook_ring == NULL || g_hook_mode != 1) {
        return;
    }
    {
        volatile uint32_t *mmio = g_hook_ring->mmio;
        uint32_t tail = mmio[GMA900_PRB0_TAIL >> 2];
        uint32_t head;

        /* the "GPU" executes the packet: fill HWS seqno from the last
         * MI_STORE_DATA_INDEX in the ring, then advance HEAD to TAIL */
        for (i = 0; i + 2 < RING_WORDS; i++) {
            const uint32_t *ring32 = (const uint32_t *)g_hook_ring->ring;
            if (ring32[i] == GMA900_MI_STORE_DATA_INDEX) {
                uint32_t off = ring32[i + 1] & 0xFFCu;
                *(volatile uint32_t *)(g_hook_ring->hws + off) = ring32[i + 2];
            }
        }
        head = tail;
        mmio[GMA900_PRB0_HEAD >> 2] = head;
    }
}

static void test_ring_reset(void)
{
    memset(g_mmio, 0, sizeof(g_mmio));
    memset(g_ring, 0, sizeof(g_ring));
    memset(g_hws, 0, sizeof(g_hws));
    g_hook_ring = NULL;
    g_hook_mode = 0;
    g_hook_calls = 0;
}

static gma900_ring *test_ring_setup(void)
{
    static gma900_ring r;

    test_ring_reset();
    gma900_ring_core_init(&r, (volatile uint32_t *)g_mmio, g_ring, g_hws,
                          0x0FFFC000u, (uint32_t)sizeof(g_ring));
    g_hook_ring = &r;
    return &r;
}

TEST_CASE(test_ring_constants)
{
    CHECK_EQ_U32(GMA900_RING_PAGES, 4u);
    CHECK_EQ_U32(GMA900_RING_SIZE, 16384u);
    CHECK_EQ_U32(gma900_ring_build_ctl(), 0x00003001u); /* (4-1)<<12 | 1 */
    CHECK_EQ_U32(GMA900_HWS_SEQNO_OFFSET, 0x80u);
    CHECK_EQ_U32(GMA900_MI_NOOP, 0x00000000u);
    CHECK_EQ_U32(GMA900_MI_USER_INTERRUPT, 0x01000000u);
    CHECK_EQ_U32(GMA900_MI_FLUSH, 0x02000000u);
    CHECK_EQ_U32(GMA900_MI_STORE_DATA_INDEX, 0x10800001u);
    CHECK_EQ_U32(GMA900_XY_COLOR_BLT_CMD, 0x54000004u);
    CHECK_EQ_U32(GMA900_XY_SRC_COPY_BLT_CMD, 0x54C00006u);
    CHECK_EQ_U32(GMA900_I915_USER_INTERRUPT, 0x2u);
    CHECK_EQ_U32(GMA900_PRB0_TAIL, 0x02030u);
    CHECK_EQ_U32(GMA900_PRB0_HEAD, 0x02034u);
    CHECK_EQ_U32(GMA900_PRB0_START, 0x02038u);
    CHECK_EQ_U32(GMA900_PRB0_CTL, 0x0203Cu);
    CHECK_EQ_U32(GMA900_HWS_PGA, 0x02080u);
}

TEST_CASE(test_ring_emit_and_wrap)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;
    uint32_t i;

    gma900_ring_emit(r, 0x11111111u);
    gma900_ring_emit(r, 0x22222222u);
    CHECK_EQ_U32(r->tail, 8u);
    CHECK_EQ_U32(ring32[0], 0x11111111u);
    CHECK_EQ_U32(ring32[1], 0x22222222u);

    /* jump to the end of the ring: the next DWORD wraps to offset 0 */
    r->tail = GMA900_RING_SIZE - 4u;
    gma900_ring_emit(r, 0xAAAAAAAAu);
    CHECK_EQ_U32(ring32[(GMA900_RING_SIZE / 4u) - 1u], 0xAAAAAAAAu);
    CHECK_EQ_U32(r->tail, 0u);
    gma900_ring_emit(r, 0xBBBBBBBBu);
    CHECK_EQ_U32(ring32[0], 0xBBBBBBBBu);
    CHECK_EQ_U32(r->tail, 4u);

    /* a whole, wrapped burst keeps the order */
    r->tail = GMA900_RING_SIZE - 8u;
    for (i = 0; i < 4u; i++) {
        gma900_ring_emit(r, 0xC0000000u + i);
    }
    CHECK_EQ_U32(r->tail, 8u);
    CHECK_EQ_U32(ring32[(GMA900_RING_SIZE / 4u) - 2u], 0xC0000000u);
    CHECK_EQ_U32(ring32[(GMA900_RING_SIZE / 4u) - 1u], 0xC0000001u);
    CHECK_EQ_U32(ring32[0], 0xC0000002u);
    CHECK_EQ_U32(ring32[1], 0xC0000003u);
}

TEST_CASE(test_ring_qword_align)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;

    /* 1 DWORD written -> odd count, tail must be padded with MI_NOOP */
    gma900_ring_emit(r, 0x02000000u);
    CHECK_EQ_U32(r->tail, 4u);
    CHECK_EQ_U32(gma900_ring_align_qword(r), 8u);
    CHECK_EQ_U32(r->tail, 8u);
    CHECK_EQ_U32(ring32[1], GMA900_MI_NOOP);

    /* already QWORD aligned -> no padding */
    CHECK_EQ_U32(gma900_ring_align_qword(r), 8u);
    CHECK_EQ_U32(r->tail, 8u);
    CHECK_EQ_U32(ring32[2], 0u);

    /* STORE_DATA_INDEX is 3 DWORDs -> padding makes it 4 */
    gma900_ring_emit_mi_store_data_index(r, GMA900_HWS_SEQNO_OFFSET, 7u);
    CHECK_EQ_U32(r->tail, 20u);
    CHECK_EQ_U32(gma900_ring_align_qword(r), 24u);
    CHECK_EQ_U32(ring32[5], GMA900_MI_NOOP);

    /* alignment is also applied by write_tail before publishing */
    test_ring_setup();
    gma900_ring_emit(r, 0x02000000u);
    gma900_ring_write_tail(r);
    CHECK_EQ_U32(g_mmio[GMA900_PRB0_TAIL >> 2], 8u);
}

TEST_CASE(test_ring_free_space)
{
    gma900_ring *r = test_ring_setup();

    /* empty ring: full size minus the 128-byte prefetch guard */
    g_mmio[GMA900_PRB0_HEAD >> 2] = 0;
    r->tail = 0;
    CHECK_EQ_U32(gma900_ring_free_bytes(r),
                 GMA900_RING_SIZE - GMA900_RING_GUARD_BYTES);
    CHECK_EQ_U32(GMA900_RING_GUARD_BYTES, 128u);
    /* begin() reserves (dwords + 12) * 4 bytes (alignment + wrap padding) */
    CHECK(gma900_ring_begin(r, 8u));  /* 80 bytes <= 16256 */
    CHECK(gma900_ring_begin(r, (GMA900_RING_SIZE - 128u) / 4u - 12u));
    CHECK(!gma900_ring_begin(r, (GMA900_RING_SIZE - 128u) / 4u - 11u));
    CHECK(!gma900_ring_begin(r, (GMA900_RING_SIZE / 4u)));

    /* 1 KiB used */
    r->tail = 1024u;
    CHECK_EQ_U32(gma900_ring_free_bytes(r),
                 GMA900_RING_SIZE - 1024u - 128u);

    /* wrapped: head=8192, tail=0 -> 8 KiB used */
    g_mmio[GMA900_PRB0_HEAD >> 2] = 8192u;
    r->tail = 0;
    CHECK_EQ_U32(gma900_ring_free_bytes(r),
                 GMA900_RING_SIZE - 8192u - 128u);

    /* almost full: head=tail+4 -> only 4 bytes free -> 0 usable */
    g_mmio[GMA900_PRB0_HEAD >> 2] = 12u;
    r->tail = 8u;
    CHECK_EQ_U32(gma900_ring_free_bytes(r), 0u);

    /* head register carries garbage above the dword-offset mask */
    g_mmio[GMA900_PRB0_HEAD >> 2] = 0xFFF00000u | 1024u;
    r->tail = 2048u;
    CHECK_EQ_U32(gma900_ring_free_bytes(r),
                 GMA900_RING_SIZE - 1024u - 128u);
}

TEST_CASE(test_ring_mi_commands)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;

    gma900_ring_emit_mi_flush(r);
    CHECK_EQ_U32(gma900_ring_emit_mi_store_data_index(
                     r, GMA900_HWS_SEQNO_OFFSET, 0x12345678u),
                 3);
    gma900_ring_emit_mi_user_interrupt(r);
    CHECK_EQ_U32(r->tail, 20u); /* 1 + 3 + 1 DWORDs */
    CHECK_EQ_U32(ring32[0], 0x02000000u); /* MI_FLUSH */
    CHECK_EQ_U32(ring32[1], 0x10800001u); /* MI_STORE_DATA_INDEX */
    CHECK_EQ_U32(ring32[2], 0x00000080u); /* HWS dword 0x20 * 4 */
    CHECK_EQ_U32(ring32[3], 0x12345678u); /* seqno */
    CHECK_EQ_U32(ring32[4], 0x01000000u); /* MI_USER_INTERRUPT */

    /* unaligned HWS offset is masked down to a DWORD boundary */
    r->tail = 0;
    gma900_ring_emit_mi_store_data_index(r, 0x83u, 1u);
    CHECK_EQ_U32(ring32[1], 0x80u);
}

TEST_CASE(test_ring_xy_color_blt)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;

    gma900_ring_emit_xy_color_blt(r, 1024u, 37, 23, 189, 141, 0x0FFBC000u,
                                  0xAABBCCDDu);
    CHECK_EQ_U32(r->tail, 24u); /* 6 DWORDs */
    /* DW0: XY_COLOR_BLT_CMD | WRITE_ALPHA | WRITE_RGB (0x54300004) */
    CHECK_EQ_U32(ring32[0], 0x54300004u);
    CHECK_EQ_U32(ring32[0], GMA900_XY_COLOR_BLT_CMD |
                                GMA900_BLT_WRITE_ALPHA |
                                GMA900_BLT_WRITE_RGB);
    /* DW1 (BR13): 32bpp | ROP PATCOPY (0xF0) | pitch in bytes */
    CHECK_EQ_U32(ring32[1], 0x03F00400u);
    CHECK_EQ_U32(ring32[1], GMA900_BLT_DEPTH_32BPP |
                                (GMA900_BLT_ROP_PATCOPY << 16) | 1024u);
    /* DW2: (y1 << 16) | x1, top-left inclusive */
    CHECK_EQ_U32(ring32[2], (23u << 16) | 37u);
    /* DW3: (y2 << 16) | x2, bottom-right exclusive */
    CHECK_EQ_U32(ring32[3], (141u << 16) | 189u);
    /* DW4: destination GTT address, DW5: colour */
    CHECK_EQ_U32(ring32[4], 0x0FFBC000u);
    CHECK_EQ_U32(ring32[5], 0xAABBCCDDu);

    /* pitch is truncated to 16 bits, coordinates to 16-bit fields */
    r->tail = 0;
    gma900_ring_emit_xy_color_blt(r, 0x12345u, -1, -1, 0x10001, 0x20002,
                                  0x12345678u, 0xFFFFFFFFu);
    CHECK_EQ_U32(ring32[1] & 0xFFFFu, 0x2345u);
    CHECK_EQ_U32(ring32[2], 0xFFFFFFFFu);
    CHECK_EQ_U32(ring32[3], 0x00020001u);
    CHECK_EQ_U32(ring32[4], 0x12345678u);
    CHECK_EQ_U32(ring32[5], 0xFFFFFFFFu);
}

TEST_CASE(test_ring_xy_src_copy_blt)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;

    gma900_ring_emit_xy_src_copy_blt(r, 1024u, 63, 41, 183, 131,
                                     0x0FFBC000u, 17, 29, 1024u, 0x0FF7C000u);
    CHECK_EQ_U32(r->tail, 32u); /* 8 DWORDs */
    /* DW0: XY_SRC_COPY_BLT_CMD | WRITE_ALPHA | WRITE_RGB (0x54F00006) */
    CHECK_EQ_U32(ring32[0], 0x54F00006u);
    /* DW1 (BR13): 32bpp | ROP GXCOPY (0xCC) | dst pitch */
    CHECK_EQ_U32(ring32[1], 0x03CC0400u);
    /* DW2/DW3: destination rectangle (inclusive/exclusive) */
    CHECK_EQ_U32(ring32[2], (41u << 16) | 63u);
    CHECK_EQ_U32(ring32[3], (131u << 16) | 183u);
    /* DW4: destination GTT address */
    CHECK_EQ_U32(ring32[4], 0x0FFBC000u);
    /* DW5: source top-left, DW6: source pitch, DW7: source GTT address */
    CHECK_EQ_U32(ring32[5], (29u << 16) | 17u);
    CHECK_EQ_U32(ring32[6], 1024u);
    CHECK_EQ_U32(ring32[7], 0x0FF7C000u);

    /* dst->dst overlap: source address equals destination address */
    r->tail = 0;
    gma900_ring_emit_xy_src_copy_blt(r, 1024u, 13, 7, 113, 87, 0x0FFBC000u,
                                     0, 0, 1024u, 0x0FFBC000u);
    CHECK_EQ_U32(ring32[4], 0x0FFBC000u);
    CHECK_EQ_U32(ring32[7], 0x0FFBC000u);
}

/* Lock pairing + wrap counter (the host lock is a pair of counters) */
TEST_CASE(test_ring_lock_and_wrap_count)
{
    gma900_ring *r = test_ring_setup();
    uint32_t irql;

    g_hook_mode = 1;
    gma900_ring_start(r);
    CHECK_EQ_U32(gma900_ring_selftest(r), GMA900_RING_ESCAPE_STATUS_OK);
    CHECK_EQ_U32(r->lock_count, 1u);
    CHECK_EQ_U32(r->unlock_count, 1u);

    /* manual lock/unlock balance */
    irql = gma900_ring_lock(r);
    CHECK_EQ_U32(r->lock_count, 2u);
    gma900_ring_unlock(r, irql);
    CHECK_EQ_U32(r->unlock_count, 2u);

    /* the tail crossed the ring end once in test_ring_emit_and_wrap's
     * wrapped burst; fresh ring: count wraps over 2 full turns */
    r->wrap_count = 0;
    g_mmio[GMA900_PRB0_HEAD >> 2] = 0;
    r->tail = 0;
    {
        uint32_t i;
        uint32_t total = 2u * GMA900_RING_SIZE / 4u + 10u; /* > 2 turns */
        for (i = 0; i < total; i++) {
            gma900_ring_emit(r, i);
        }
        CHECK_EQ_U32(r->wrap_count, 2u);
        CHECK_EQ_U32(r->tail, (10u * 4u));
    }
}

/* A multi-DWORD packet must never straddle the ring wrap: the remainder is
 * padded with MI_NOOP and the packet starts at offset 0. */
TEST_CASE(test_ring_no_split_at_wrap)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;
    uint32_t i;

    /* color blt is 6 DWORDs (24 bytes): start it 16 bytes before the end */
    r->tail = GMA900_RING_SIZE - 16u;
    gma900_ring_emit_xy_color_blt(r, 1024u, 1, 2, 3, 4, 0x1000u, 0xFF00FF00u);
    /* the 4 leftover DWORDs were padded with MI_NOOP, the packet is at 0 */
    for (i = 0; i < 4u; i++) {
        CHECK_EQ_U32(ring32[(GMA900_RING_SIZE / 4u) - 4u + i], GMA900_MI_NOOP);
    }
    CHECK_EQ_U32(ring32[0], 0x54300004u);
    CHECK_EQ_U32(r->tail, 24u);
    CHECK_EQ_U32(r->wrap_count, 1u);

    /* the 3-DWORD STORE_DATA_INDEX packet is padded the same way */
    r->tail = GMA900_RING_SIZE - 8u;
    gma900_ring_emit_mi_store_data_index(r, 0x80u, 7u);
    CHECK_EQ_U32(ring32[(GMA900_RING_SIZE / 4u) - 2u], GMA900_MI_NOOP);
    CHECK_EQ_U32(ring32[(GMA900_RING_SIZE / 4u) - 1u], GMA900_MI_NOOP);
    CHECK_EQ_U32(ring32[0], GMA900_MI_STORE_DATA_INDEX);
    CHECK_EQ_U32(ring32[1], 0x80u);
    CHECK_EQ_U32(ring32[2], 7u);
    CHECK_EQ_U32(r->tail, 12u);

    /* a packet that fits before the wrap is NOT moved */
    r->tail = GMA900_RING_SIZE - 32u;
    gma900_ring_emit_xy_src_copy_blt(r, 1024u, 0, 0, 4, 4, 0x1000u, 0, 0,
                                     1024u, 0x2000u);
    CHECK_EQ_U32(((uint32_t *)g_ring)[(GMA900_RING_SIZE / 4u) - 8u],
                 0x54F00006u);
    CHECK_EQ_U32(r->tail, 0u);
}

/* A 20 x XY_SRC_COPY_BLT chunk (160 DWORDs) + commit packet that crosses the
 * 0x4000 boundary: no packet may be split by the wrap, the tail is always
 * QWORD aligned and wraps increments exactly once. */
TEST_CASE(test_ring_chunk20_wrap)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;
    uint32_t j, wraps0, i;

    r->started = 1;
    /* start 200 bytes before the end: 20 copies = 640 bytes -> one wrap */
    r->tail = GMA900_RING_SIZE - 200u;
    g_mmio[GMA900_PRB0_HEAD >> 2] = 0;
    wraps0 = r->wrap_count;

    for (j = 0; j < 20u; j++) {
        gma900_ring_emit_xy_src_copy_blt(r, 1024u, (int32_t)j, 0,
                                         (int32_t)j + 4, 4, 0x0FFBC000u, 0, 0,
                                         1024u, 0x0FF7C000u);
        CHECK_EQ_U32(r->tail & 7u, 0u);
    }
    gma900_ring_emit_mi_flush(r);
    gma900_ring_emit_mi_store_data_index(r, GMA900_HWS_SEQNO_OFFSET, 1u);
    gma900_ring_emit_mi_user_interrupt(r);
    gma900_ring_write_tail(r);

    CHECK_EQ_U32(r->wrap_count - wraps0, 1u);
    CHECK_EQ_U32(r->tail & 7u, 0u);
    CHECK_EQ_U32(g_mmio[GMA900_PRB0_TAIL >> 2], r->tail);

    /* every command header must be intact: walk 32-byte packets from the
     * start of the ring to the wrap boundary and check the opcode */
    for (i = 0; i < (GMA900_RING_SIZE / 4u) - 8u; i++) {
        uint32_t v = ring32[i];
        if ((v & 0xFF000000u) == 0x54000000u) {
            /* XY_SRC_COPY header: the next 7 DWORDs are the packet */
            CHECK((v & 0x00FFFFFFu) == 0x00F00006u ||
                  (v & 0x00FFFFFFu) == 0x00C00006u);
        }
    }
    /* the 20 copies never straddled: their headers sit at 8-dword steps */
    {
        uint32_t start = (GMA900_RING_SIZE - 200u) / 4u;
        uint32_t pos = start;
        uint32_t seen = 0;
        for (j = 0; j < 20u; j++) {
            if (pos + 8u > (GMA900_RING_SIZE / 4u)) {
                /* padded to the boundary then continued at offset 0 */
                while (pos < (GMA900_RING_SIZE / 4u)) {
                    CHECK_EQ_U32(ring32[pos], GMA900_MI_NOOP);
                    pos++;
                }
                pos = 0;
            }
            CHECK_EQ_U32(ring32[pos] & 0x00FFFFFFu, 0x00F00006u);
            seen++;
            pos += 8u;
        }
        CHECK_EQ_U32(seen, 20u);
    }
}

/* preview.116: 100 rectangles emitted in chunks of 24 (XY_COLOR_BLT and
 * XY_SRC_COPY_BLT) pass through the 16 KiB ring wrap without overflow and
 * without a single packet split by the boundary. */
TEST_CASE(test_ring_chunked_subrects)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;
    uint32_t total = 100u, pos = 0u, i, headers;
    uint32_t wraps0;

    r->started = 1;
    wraps0 = r->wrap_count;
    /* start close to the end so the first chunks cross the 0x4000 boundary */
    r->tail = GMA900_RING_SIZE - 104u;
    g_mmio[GMA900_PRB0_HEAD >> 2] = 16000u;
    g_mmio[GMA900_PRB0_TAIL >> 2] = r->tail;
    while (pos < total) {
        uint32_t chunk = (total - pos > 24u) ? 24u : (total - pos);
        uint32_t k;
        /* the "GPU" consumed the previous chunk */
        if (r->tail != (GMA900_RING_SIZE - 104u)) {
            g_mmio[GMA900_PRB0_HEAD >> 2] = g_mmio[GMA900_PRB0_TAIL >> 2];
        }
        CHECK(gma900_ring_begin(r, chunk * 6u + 16u));
        for (k = 0; k < chunk; k++) {
            gma900_ring_emit_xy_color_blt(r, 1024u, (int32_t)(k * 4u),
                                          (int32_t)(pos + k), (int32_t)(k * 4u + 2),
                                          (int32_t)(pos + k) + 2, 0x0FFBC000u,
                                          0x11223344u);
        }
        if (pos + chunk >= total) {
            gma900_ring_emit_mi_flush(r);
        }
        gma900_ring_write_tail(r);
        pos += chunk;
    }
    CHECK_EQ_U32(r->tail & 7u, 0u);
    CHECK(r->wrap_count > wraps0);
    headers = 0;
    for (i = 0; i < GMA900_RING_SIZE / 4u; i++) {
        if (ring32[i] == (GMA900_XY_COLOR_BLT_CMD | GMA900_BLT_WRITE_ALPHA |
                          GMA900_BLT_WRITE_RGB)) {
            headers++;
            /* a packet may never straddle the end of the ring */
            CHECK(i + 6u <= GMA900_RING_SIZE / 4u);
        }
    }
    CHECK_EQ_U32(headers, total);

    /* same with XY_SRC_COPY_BLT (8 DWORDs each = 3200 bytes) */
    r = test_ring_setup();
    r->started = 1;
    pos = 0;
    wraps0 = r->wrap_count;
    r->tail = GMA900_RING_SIZE - 104u;
    g_mmio[GMA900_PRB0_HEAD >> 2] = 16000u;
    g_mmio[GMA900_PRB0_TAIL >> 2] = r->tail;
    while (pos < total) {
        uint32_t chunk = (total - pos > 24u) ? 24u : (total - pos);
        uint32_t k;
        if (r->tail != (GMA900_RING_SIZE - 104u)) {
            g_mmio[GMA900_PRB0_HEAD >> 2] = g_mmio[GMA900_PRB0_TAIL >> 2];
        }
        CHECK(gma900_ring_begin(r, chunk * 8u + 16u));
        for (k = 0; k < chunk; k++) {
            gma900_ring_emit_xy_src_copy_blt(r, 1024u, (int32_t)(k * 4u),
                                             (int32_t)(pos + k),
                                             (int32_t)(k * 4u + 2),
                                             (int32_t)(pos + k) + 2,
                                             0x0FFBC000u, 0, 0, 1024u,
                                             0x0FF7C000u);
        }
        if (pos + chunk >= total) {
            gma900_ring_emit_mi_flush(r);
        }
        gma900_ring_write_tail(r);
        pos += chunk;
    }
    headers = 0;
    for (i = 0; i < GMA900_RING_SIZE / 4u; i++) {
        if (ring32[i] == (GMA900_XY_SRC_COPY_BLT_CMD | GMA900_BLT_WRITE_ALPHA |
                          GMA900_BLT_WRITE_RGB)) {
            headers++;
            CHECK(i + 8u <= GMA900_RING_SIZE / 4u);
        }
    }
    CHECK_EQ_U32(headers, total);
    CHECK(r->wrap_count > wraps0);
}

/* preview.116: the WDDM fence slot (0x84) and the ring selftest seqno slot
 * (0x80) are independent HWS DWORDs. */
TEST_CASE(test_ring_wddm_fence_slot)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;

    g_hook_ring = r;
    g_hook_mode = 1;
    gma900_ring_emit_mi_store_data_index(r, GMA900_HWS_SEQNO_OFF, 0x1111u);
    gma900_ring_emit_mi_store_data_index(r, GMA900_HWS_WDDM_FENCE_OFF, 0x2222u);
    gma900_ring_write_tail(r);
    CHECK_EQ_U32(GMA900_HWS_SEQNO_OFF, 0x80u);
    CHECK_EQ_U32(GMA900_HWS_WDDM_FENCE_OFF, 0x84u);
    /* both STORE packets carry their own HWS byte offset */
    CHECK_EQ_U32(ring32[0], GMA900_MI_STORE_DATA_INDEX);
    CHECK_EQ_U32(ring32[1], 0x80u);
    CHECK_EQ_U32(ring32[2], 0x1111u);
    CHECK_EQ_U32(ring32[3], GMA900_MI_STORE_DATA_INDEX);
    CHECK_EQ_U32(ring32[4], 0x84u);
    CHECK_EQ_U32(ring32[5], 0x2222u);
    /* simulate the GPU writing both slots */
    gma900_ring_host_spin(1);
    CHECK_EQ_U32(*(uint32_t *)(g_hws + GMA900_HWS_SEQNO_OFF), 0x1111u);
    CHECK_EQ_U32(*(uint32_t *)(g_hws + GMA900_HWS_WDDM_FENCE_OFF), 0x2222u);
}

/* preview.116: TDR recovery resets tail/CTL, clears the ring buffer and
 * increments reset_count */
TEST_CASE(test_ring_reset_recovery)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;

    /* simulate a hung ring: stale commands, tail != head, stopped CTL */
    memset(g_ring, 0xAA, sizeof(g_ring));
    g_mmio[GMA900_PRB0_HEAD >> 2] = 0x100u;
    g_mmio[GMA900_PRB0_TAIL >> 2] = 0x200u;
    g_mmio[GMA900_PRB0_CTL >> 2] = 0x3001u;
    r->tail = 0x200u;
    r->started = 1;
    g_hook_mode = 1;

    CHECK_EQ_U32(gma900_ring_recover(r), GMA900_RING_ESCAPE_STATUS_OK);
    CHECK_EQ_U32(r->reset_count, 1u);
    CHECK_EQ_U32(g_mmio[GMA900_PRB0_CTL >> 2], 0x3001u);
    /* the selftest ran: HEAD advanced to the selftest tail */
    CHECK(g_mmio[GMA900_PRB0_HEAD >> 2] == r->tail);
    CHECK_EQ_U32(r->ready, 1u);
    CHECK_EQ_U32(r->tail & 7u, 0u);
    /* the ring buffer was wiped; the selftest packet starts at offset 0 */
    CHECK_EQ_U32(ring32[0], GMA900_MI_FLUSH);
    CHECK_EQ_U32(ring32[(GMA900_RING_SIZE / 4u) - 2u], 0u);
    CHECK_EQ_U32(ring32[0x100 / 4u], 0u);
    /* IER/IMR user interrupt bit re-enabled by the restart */
    CHECK_EQ_U32(g_mmio[GMA900_IER >> 2] & 0x2u, 0x2u);
    CHECK_EQ_U32(g_mmio[GMA900_IMR >> 2] & 0x2u, 0u);
}

/* preview.117: wrap-safe monotone fence decision - reproduces the exact
 * preview.116 BugCheck 0x119 (0x1, reported=0x241, submitted=0x244,
 * completed=0x243) sequence. */
TEST_CASE(test_wddm_fence_monotonic_no_0x119)
{
    /* stale HWS[0x84] (0x241) after fences 0x242/0x243 were completed
     * synchronously: must NOT be reported */
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(0x241u, 0x243u, 0x244u), 0u);
    /* equal to the last notified fence: must NOT be re-reported */
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(0x243u, 0x243u, 0x244u), 0u);
    /* newer than the fence written to the ring ("from the future"): no */
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(0x245u, 0x243u, 0x244u), 0u);
    /* the genuinely completed fence: yes */
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(0x244u, 0x243u, 0x244u), 1u);
    /* after last_notified = 0x244 a repeated 0x244 must NOT be re-reported */
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(0x244u, 0x244u, 0x244u), 0u);
    /* nothing in flight (last_hw <= last_notified): never notify */
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(0x250u, 0x250u, 0x250u), 0u);
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(0x260u, 0x250u, 0x250u), 0u);
    /* done_fence == 0: nothing was written */
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(0u, 0x243u, 0x244u), 0u);

    /* 32-bit wrap-around 0xFFFFFFFF -> 0x00000001 */
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(0xFFFFFFFEu, 0xFFFFFFFFu, 2u), 0u);
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(0xFFFFFFFFu, 0xFFFFFFFFu, 2u), 0u);
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(1u, 0xFFFFFFFFu, 2u), 1u);
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(2u, 0xFFFFFFFFu, 2u), 1u);
    CHECK_EQ_U32(gma900_wddm_fence_can_notify(3u, 0xFFFFFFFFu, 2u), 0u);
    /* wrap-safe comparisons */
    CHECK(!gma900_fence_gt(0x241u, 0x243u));
    CHECK(gma900_fence_gt(0x243u, 0x241u));
    CHECK(gma900_fence_gt(0xFFFFFFFFu, 0xFFFFFFFEu));
    CHECK(gma900_fence_gt(0x00000001u, 0xFFFFFFFFu));
    CHECK(gma900_fence_ge(5u, 5u));
    CHECK(!gma900_fence_ge(4u, 5u));
}

/* preview.119: MI_BATCH_BUFFER_START encoding (i915_reg.h v3.11 lines 255-256:
 * MI_INSTR(0x31,0) | MI_BATCH_GTT(2<<6) = 0x18800080, DW1 = GTT address) and
 * wrap-boundary padding for the 2-DWORD packet. */
TEST_CASE(test_ring_emit_batch_start_wrap)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;

    CHECK_EQ_U32(GMA900_MI_BATCH_BUFFER_START, 0x18800000u);
    CHECK_EQ_U32(GMA900_MI_BATCH_GTT, 0x00000080u);
    CHECK_EQ_U32(GMA900_MI_BATCH_BUFFER_END, 0x05000000u);

    r->started = 1;
    r->tail = 0;
    g_mmio[GMA900_PRB0_HEAD >> 2] = 0;
    gma900_ring_emit_batch_start(r, 0x0FF3C000u);
    CHECK_EQ_U32(ring32[0], GMA900_MI_BATCH_BUFFER_START | GMA900_MI_BATCH_GTT);
    CHECK_EQ_U32(ring32[1], 0x0FF3C000u);
    CHECK_EQ_U32(r->tail, 8u);

    /* 4 bytes left before the wrap: the 2-DWORD packet must be moved to 0 and
     * the tail padded with MI_NOOP (no split at the 0x4000 boundary) */
    r->tail = GMA900_RING_SIZE - 4u;
    gma900_ring_emit_batch_start(r, 0x0FF3C100u);
    CHECK_EQ_U32(ring32[(GMA900_RING_SIZE / 4u) - 1u], GMA900_MI_NOOP);
    CHECK_EQ_U32(ring32[0], GMA900_MI_BATCH_BUFFER_START | GMA900_MI_BATCH_GTT);
    CHECK_EQ_U32(ring32[1], 0x0FF3C100u);
    CHECK_EQ_U32(r->tail & 7u, 0u);
    CHECK(r->wrap_count > 0u);

    /* MI_BATCH_BUFFER_END opcode value is what the batch pool appends */
    CHECK_EQ_U32(GMA900_MI_BATCH_BUFFER_END, 0x05000000u);
}

/* preview.121: the 8 batch slots are partitioned - WDDM submissions use
 * slots 0..5, escape/test batches 6..7; the two sub-pools never overlap. */
TEST_CASE(test_batch_slot_partitioning)
{
    uint32_t first = 0, count = 0;
    uint32_t i, j;

    CHECK_EQ_U32(GMA900_BATCH_SLOT_COUNT, 8u);
    CHECK_EQ_U32(GMA900_BATCH_WDDM_SLOTS, 6u);
    CHECK_EQ_U32(GMA900_BATCH_ESC_FIRST, 6u);
    CHECK_EQ_U32(GMA900_BATCH_ESC_SLOTS, 2u);
    CHECK_EQ_U32(GMA900_BATCH_WDDM_SLOTS + GMA900_BATCH_ESC_SLOTS,
                 GMA900_BATCH_SLOT_COUNT);

    gma900_batch_slot_range(1, &first, &count);
    CHECK_EQ_U32(first, 0u);
    CHECK_EQ_U32(count, 6u);
    for (i = first; i < first + count; i++) {
        CHECK(i < GMA900_BATCH_ESC_FIRST);
    }
    gma900_batch_slot_range(0, &first, &count);
    CHECK_EQ_U32(first, 6u);
    CHECK_EQ_U32(count, 2u);
    for (i = first; i < first + count; i++) {
        CHECK(i >= GMA900_BATCH_ESC_FIRST);
        CHECK(i < GMA900_BATCH_SLOT_COUNT);
    }
    /* disjointness: no WDDM slot equals an escape slot */
    {
        uint32_t w_first = 0, w_count = 0;
        uint32_t e_first = 0, e_count = 0;
        gma900_batch_slot_range(1, &w_first, &w_count);
        gma900_batch_slot_range(0, &e_first, &e_count);
        for (i = w_first; i < w_first + w_count; i++) {
            for (j = e_first; j < e_first + e_count; j++) {
                CHECK(i != j);
            }
        }
    }
}

TEST_CASE(test_ring_start_stop)
{
    gma900_ring *r = test_ring_setup();

    /* stale state from a previous owner must be cleaned first */
    g_mmio[GMA900_PRB0_CTL >> 2] = 0xDEADBEEFu;
    gma900_ring_start(r);
    CHECK_EQ_U32(r->started, 1u);
    CHECK_EQ_U32(g_mmio[GMA900_PRB0_CTL >> 2], 0x00003001u);
    CHECK_EQ_U32(g_mmio[GMA900_PRB0_START >> 2], 0x0FFFC000u);
    CHECK_EQ_U32(g_mmio[GMA900_PRB0_HEAD >> 2], 0u);
    CHECK_EQ_U32(g_mmio[GMA900_PRB0_TAIL >> 2], 0u);

    /* only the user interrupt bit is enabled; VSync bits are left alone */
    CHECK_EQ_U32(g_mmio[GMA900_IER >> 2], 0x2u);
    CHECK_EQ_U32(g_mmio[GMA900_IMR >> 2] & 0x2u, 0u);

    /* stop waits for HEAD == TAIL and disables the ring */
    g_mmio[GMA900_PRB0_TAIL >> 2] = 0u;
    g_mmio[GMA900_PRB0_HEAD >> 2] = 0u;
    gma900_ring_stop(r, 1000u);
    CHECK_EQ_U32(r->started, 0u);
    CHECK_EQ_U32(g_mmio[GMA900_PRB0_CTL >> 2], 0u);
    CHECK_EQ_U32(g_mmio[GMA900_IER >> 2] & 0x2u, 0u);
    CHECK_EQ_U32(g_mmio[GMA900_IMR >> 2] & 0x2u, 0x2u);

    /* start refuses to report a running ring when the CTL readback is 0 */
    memset(g_mmio, 0, sizeof(g_mmio));
    gma900_ring_start(r);
    CHECK_EQ_U32(r->started, 1u); /* model: writes stick, see below */

    /* VSync bits already enabled are preserved across start */
    memset(g_mmio, 0, sizeof(g_mmio));
    g_mmio[GMA900_IER >> 2] = 0x20u; /* pipe B event */
    g_mmio[GMA900_IMR >> 2] = 0xFFFFFFDFu;
    gma900_ring_start(r);
    CHECK_EQ_U32(g_mmio[GMA900_IER >> 2], 0x22u);
    CHECK_EQ_U32(g_mmio[GMA900_IMR >> 2], 0xFFFFFFDDu);
}

TEST_CASE(test_ring_selftest_ok)
{
    gma900_ring *r = test_ring_setup();

    gma900_ring_start(r);
    g_hook_mode = 1; /* the simulated GPU consumes the packet */
    CHECK_EQ_U32(gma900_ring_selftest(r), GMA900_RING_ESCAPE_STATUS_OK);
    CHECK_EQ_U32(r->ready, 1u);
    CHECK_EQ_U32(r->seqno, 1u);
    CHECK_EQ_U32(r->last_latency_us, 1u); /* one poll cornered it */
    CHECK_EQ_U32(*(uint32_t *)(g_hws + GMA900_HWS_SEQNO_OFFSET), 1u);
    CHECK_EQ_U32(g_mmio[GMA900_PRB0_HEAD >> 2],
                 g_mmio[GMA900_PRB0_TAIL >> 2]);

    /* the packet: FLUSH, STORE_DATA_INDEX(0x80, seqno), USER_INTERRUPT */
    {
        uint32_t *ring32 = (uint32_t *)g_ring;
        CHECK_EQ_U32(ring32[0], GMA900_MI_FLUSH);
        CHECK_EQ_U32(ring32[1], GMA900_MI_STORE_DATA_INDEX);
        CHECK_EQ_U32(ring32[2], 0x80u);
        CHECK_EQ_U32(ring32[3], 1u);
        CHECK_EQ_U32(ring32[4], GMA900_MI_USER_INTERRUPT);
        CHECK_EQ_U32(g_mmio[GMA900_PRB0_TAIL >> 2], 24u);
    }

    /* a second self-test increments the seqno */
    CHECK_EQ_U32(gma900_ring_selftest(r), GMA900_RING_ESCAPE_STATUS_OK);
    CHECK_EQ_U32(r->seqno, 2u);
    CHECK_EQ_U32(*(uint32_t *)(g_hws + GMA900_HWS_SEQNO_OFFSET), 2u);
}

TEST_CASE(test_ring_selftest_timeout)
{
    gma900_ring *r = test_ring_setup();

    gma900_ring_start(r);
    g_hook_mode = 0; /* the GPU never advances HEAD / HWS */
    CHECK_EQ_U32(gma900_ring_selftest(r), GMA900_RING_ESCAPE_STATUS_TIMEOUT);
    CHECK_EQ_U32(r->ready, 0u);
    CHECK_EQ_U32(r->last_status, GMA900_RING_ESCAPE_STATUS_TIMEOUT);
    /* the ring is switched off after a timeout - never left running */
    CHECK_EQ_U32(g_mmio[GMA900_PRB0_CTL >> 2], 0u);
    CHECK_EQ_U32(r->snap_ctl != 0u, 1u); /* snapshot taken before stop */
    CHECK_EQ_U32(r->snap_head, 0u);
}

TEST_CASE(test_ring_selftest_not_started)
{
    gma900_ring *r = test_ring_setup();

    CHECK_EQ_U32(gma900_ring_selftest(r), GMA900_RING_ESCAPE_STATUS_NOT_READY);
    CHECK_EQ_U32(r->ready, 0u);
}

TEST_CASE(test_ring_isr)
{
    gma900_ring *r = test_ring_setup();

    /* unrelated interrupt: not handled */
    CHECK_EQ_U32(gma900_ring_isr(r, 0x20u), 0u);
    CHECK_EQ_U32(r->user_irq_count, 0u);

    *(uint32_t *)(g_hws + GMA900_HWS_SEQNO_OFFSET) = 42u;
    CHECK_EQ_U32(gma900_ring_isr(r, 0x2u), 0x2u);
    CHECK_EQ_U32(g_mmio[GMA900_IIR >> 2], 0x2u); /* W1C acknowledgement */
    CHECK_EQ_U32(r->user_irq_count, 1u);
    CHECK_EQ_U32(r->completed_seqno, 42u);

    /* vsync bit alone is not a user interrupt */
    CHECK_EQ_U32(gma900_ring_isr(r, 0x20u), 0u);
    CHECK_EQ_U32(r->user_irq_count, 1u);
}
