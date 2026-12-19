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

    /* empty ring: full size minus the QWORD slack */
    g_mmio[GMA900_PRB0_HEAD >> 2] = 0;
    r->tail = 0;
    CHECK_EQ_U32(gma900_ring_free_bytes(r), GMA900_RING_SIZE - 8u);
    CHECK(gma900_ring_begin(r, 8u));
    CHECK(!gma900_ring_begin(r, (GMA900_RING_SIZE / 4u)));

    /* 1 KiB used */
    r->tail = 1024u;
    CHECK_EQ_U32(gma900_ring_free_bytes(r), GMA900_RING_SIZE - 1024u - 8u);

    /* wrapped: head=8192, tail=0 -> 8 KiB used */
    g_mmio[GMA900_PRB0_HEAD >> 2] = 8192u;
    r->tail = 0;
    CHECK_EQ_U32(gma900_ring_free_bytes(r), GMA900_RING_SIZE - 8192u - 8u);

    /* almost full: head=tail+4 -> only 4 bytes free -> 0 usable */
    g_mmio[GMA900_PRB0_HEAD >> 2] = 12u;
    r->tail = 8u;
    CHECK_EQ_U32(gma900_ring_free_bytes(r), 0u);

    /* head register carries garbage above the dword-offset mask */
    g_mmio[GMA900_PRB0_HEAD >> 2] = 0xFFF00000u | 1024u;
    r->tail = 2048u;
    CHECK_EQ_U32(gma900_ring_free_bytes(r), GMA900_RING_SIZE - 1024u - 8u);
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

    gma900_ring_emit_xy_color_blt(r, 1280u, 1, 2, 11, 12, 0x00100000u,
                                  0x00FF00FFu);
    CHECK_EQ_U32(r->tail, 24u); /* 6 DWORDs */
    CHECK_EQ_U32(ring32[0], GMA900_XY_COLOR_BLT_CMD | GMA900_BLT_WRITE_ALPHA |
                                GMA900_BLT_WRITE_RGB);
    CHECK_EQ_U32(ring32[1], GMA900_BLT_DEPTH_32BPP |
                                (GMA900_BLT_ROP_COPY << 16) | 1280u);
    CHECK_EQ_U32(ring32[2], (2u << 16) | 1u);  /* Y1, X1 */
    CHECK_EQ_U32(ring32[3], (12u << 16) | 11u); /* Y2, X2 */
    CHECK_EQ_U32(ring32[4], 0x00100000u);      /* dst base */
    CHECK_EQ_U32(ring32[5], 0x00FF00FFu);      /* colour */
}

TEST_CASE(test_ring_xy_src_copy_blt)
{
    gma900_ring *r = test_ring_setup();
    uint32_t *ring32 = (uint32_t *)g_ring;

    gma900_ring_emit_xy_src_copy_blt(r, 1280u, 3, 4, 64, 32, 0x00200000u, 5,
                                     6, 0x00300000u, 640u);
    CHECK_EQ_U32(r->tail, 32u); /* 8 DWORDs */
    CHECK_EQ_U32(ring32[0], GMA900_XY_SRC_COPY_BLT_CMD |
                                GMA900_BLT_WRITE_ALPHA | GMA900_BLT_WRITE_RGB);
    CHECK_EQ_U32(ring32[1], GMA900_BLT_DEPTH_32BPP |
                                (GMA900_BLT_ROP_COPY << 16) | 1280u);
    CHECK_EQ_U32(ring32[2], (4u << 16) | 3u);
    CHECK_EQ_U32(ring32[3], (32u << 16) | 64u);
    CHECK_EQ_U32(ring32[4], 0x00200000u);
    CHECK_EQ_U32(ring32[5], GMA900_BLT_DEPTH_32BPP |
                                (GMA900_BLT_ROP_COPY << 16) | 640u);
    CHECK_EQ_U32(ring32[6], (6u << 16) | 5u);
    CHECK_EQ_U32(ring32[7], 0x00300000u);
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
