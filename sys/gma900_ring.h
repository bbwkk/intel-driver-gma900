/*
 * sys/gma900_ring.h - Primary Ring Buffer (PRB0) + Hardware Status Page (HWS)
 * and MI_* command encoders for the Intel GMA 900 (Gen3, Windows 7 WDDM 1.1).
 *
 * PORTABILITY
 * -----------
 * The core of this module (ring bookkeeping, QWORD alignment, free-space
 * computation, MI_* / XY_* packet encoding, start/stop/selftest sequences)
 * touches only the ring state, the mapped MMIO window and the ring/HWS memory.
 * It is therefore compiled twice:
 *   - into the Windows kernel driver (sys/gma900_ring.c), and
 *   - into the native Linux unit tests (tests/test_ring.c) with
 *     -DGMA900_RING_HOST, where the MMIO window is a plain array.
 *
 * REGISTER PROVENANCE (i915_reg.h, Linux v6.1)
 * --------------------------------------------
 *   PRB0_TAIL  0x02030   PRB0_HEAD 0x02034   PRB0_START 0x02038
 *   PRB0_CTL   0x0203c   HWS_PGA   0x02080   IPEIR      0x02088
 *   IPEHR      0x0208c   INSTDONE  0x02090   ACTHD      0x020c8
 *   EIR        0x020b0   ESR       0x020b8
 *   IER        0x020a0   IIR       0x020a4   IMR        0x020a8
 *   ISR        0x020ac
 * (the offsets themselves live in core/regs.h, the register-address subset of
 * this driver's map).
 *
 * MI command opcodes: i915_reg.h MI_INSTR(opcode, flags) = (opcode << 23) | flags
 *   MI_NOOP              = MI_INSTR(0x00, 0) = 0x00000000
 *   MI_USER_INTERRUPT    = MI_INSTR(0x02, 0) = 0x01000000
 *   MI_FLUSH             = MI_INSTR(0x04, 0) = 0x02000000
 *   (verified against i915_reg.h v3.11 lines 187-194; the preview.113 task
 *    text listed 0x02000000 / 0x04000000, which is MI_FLUSH / opcode 0x08 -
 *    with those values the GPU executed a flush but no user interrupt was
 *    ever raised, so I915_USER_INTERRUPT (IIR bit 1) stayed 0)
 *   MI_STORE_DATA_INDEX  = (0x21 << 23) | 1 = 0x10800001
 *     DW1 = byte offset inside the HWS page (e.g. dword 0x20 -> 0x80)
 *     DW2 = 32-bit value (the seqno)
 * 2D blitter packets (i915_reg.h / igt intel_reg.h):
 *   XY_COLOR_BLT_CMD      = (2<<29) | (0x50<<22) | 4 = 0x54000004  (6 DWORDs)
 *   XY_SRC_COPY_BLT_CMD   = (2<<29) | (0x53<<22) | 6 = 0x54C00006  (8 DWORDs)
 *   the low 8 bits of the header are the packet length in DWORDs minus 2.
 */
#ifndef GMA900_SYS_GMA900_RING_H
#define GMA900_SYS_GMA900_RING_H

#include <stdint.h>
#include "../core/regs.h"

/* ---- ring geometry -------------------------------------------------- */
#define GMA900_RING_PAGES 4u
#define GMA900_RING_SIZE (GMA900_RING_PAGES * 4096u) /* 16384 bytes */
#define GMA900_RING_CTL_ENABLE 1u
/* i915: the ring head/tail registers carry a dword offset and Gen3 uses a
 * 4 KiB aligned head/tail (mask 0x001FFFFC). */
/* The 915GM ring parser prefetches 64 bytes ahead of HEAD, so TAIL must
 * never come closer than 128 bytes to HEAD (preview.115). */
#define GMA900_RING_GUARD_BYTES 128u
#define GMA900_RING_HEAD_MASK 0x001FFFFCu
#define GMA900_RING_ADDR_MASK 0x001FFFFCu
#define GMA900_HWS_SIZE 4096u
/* Hardware status page: the ring seqno lives at dword 0x20 (byte 0x80) */
#define GMA900_HWS_SEQNO_DWORD 0x20u
#define GMA900_HWS_SEQNO_OFFSET (GMA900_HWS_SEQNO_DWORD * 4u)
/* preview.116: separate HWS DWORD slot for the WDDM DMA fences (SubmissionFenceId
 * stored by MI_STORE_DATA_INDEX); the 0x80 slot stays for the ring self-test. */
#define GMA900_HWS_SEQNO_OFF 0x80u
#define GMA900_HWS_WDDM_FENCE_OFF 0x84u

/* preview.117: wrap-safe monotone fence comparisons.  The WDDM
 * SubmissionFenceId is a 32-bit counter that may wrap; (int32_t)(a - b)
 * gives the signed distance so 0xFFFFFFFF vs 0 compares correctly. */
static __inline int gma900_fence_gt(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) > 0;
}

static __inline int gma900_fence_ge(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) >= 0;
}

/* Pure ISR fence decision (host-testable): may the value read from HWS[0x84]
 * be reported to dxgkrnl as DMA_COMPLETED?
 *  - done_fence == 0: nothing was ever written;
 *  - no HW fence in flight (last_hw <= last_notified): nothing to report;
 *  - done_fence must be strictly newer than the last notified fence - a stale
 *    HWS[0x84] left over from a fence that was completed synchronously must
 *    never be re-reported (the preview.116 0x119 bug: 0x241 <= 0x243);
 *  - done_fence must not be newer than the fence actually written to the
 *    ring (no "fence from the future"). */
static __inline int gma900_wddm_fence_can_notify(uint32_t done_fence,
                                                 uint32_t last_notified,
                                                 uint32_t last_hw)
{
    if (done_fence == 0u) {
        return 0;
    }
    if (!gma900_fence_gt(last_hw, last_notified)) {
        return 0;
    }
    if (!gma900_fence_gt(done_fence, last_notified)) {
        return 0;
    }
    if (!gma900_fence_ge(last_hw, done_fence)) {
        return 0;
    }
    return 1;
}

/* ---- MI commands ---------------------------------------------------- */
#define GMA900_MI_NOOP 0x00000000u
#define GMA900_MI_USER_INTERRUPT 0x01000000u
#define GMA900_MI_FLUSH 0x02000000u
#define GMA900_MI_STORE_DATA_INDEX 0x10800001u

/* ---- 2D blitter packets -------------------------------------------- */
#define GMA900_XY_COLOR_BLT_CMD 0x54000004u
#define GMA900_XY_SRC_COPY_BLT_CMD 0x54C00006u
#define GMA900_BLT_WRITE_RGB (1u << 20)
#define GMA900_BLT_WRITE_ALPHA (1u << 21)
#define GMA900_BLT_DEPTH_32BPP (3u << 24)
#define GMA900_BLT_ROP_COPY 0xCCu      /* GXCOPY (XY_SRC_COPY_BLT) */
#define GMA900_BLT_ROP_PATCOPY 0xF0u   /* PATCOPY (XY_COLOR_BLT) */

/* ---- escape protocol shared with tools/gma900_diag.c ----------------
 * D3DKMTEscape(D3DKMT_ESCAPE_DRIVERPRIVATE) -> DxgkDdiEscape with this
 * structure as pPrivateDriverData. */
#define GMA900_RING_ESCAPE_OP_TEST 1u
#define GMA900_RING_ESCAPE_OP_BLT_TEST 2u
#define GMA900_RING_ESCAPE_OP_BLT_STATS 3u
#define GMA900_RING_ESCAPE_STATUS_OK 0u
#define GMA900_RING_ESCAPE_STATUS_NOT_READY 1u
#define GMA900_RING_ESCAPE_STATUS_TIMEOUT 2u
#define GMA900_RING_ESCAPE_STATUS_NO_SPACE 3u

typedef struct gma900_ring_escape {
    uint32_t size;      /* in: sizeof(gma900_ring_escape) */
    uint32_t op;        /* in: GMA900_RING_ESCAPE_OP_TEST */
    uint32_t status;    /* out: GMA900_RING_ESCAPE_STATUS_* */
    uint32_t ready;
    uint32_t seqno_before, seqno_after;
    uint32_t hws_before, hws_after;
    uint32_t irq_before, irq_after;
    uint32_t head_before, tail_before;
    uint32_t head_after, tail_after;
    uint32_t ctl, start;
    uint32_t ipehr, ipeir, instdone, acthd;
    uint32_t esr, eir, iir, imr, ier;
    uint32_t latency_us;
    uint32_t enabled;
    uint32_t gtt_addr;
    uint32_t ring_phys, hws_phys;
    uint32_t vsync_count;
    uint32_t isr_calls;
    uint32_t isr_user;
} gma900_ring_escape;

/* ---- 2D BLT test surfaces (preview.114) ----------------------------
 * GTT layout at the top of the 256 MiB GPU address space (the WDDM aperture
 * is reduced by GMA900_RING_RESERVE so no WDDM allocation can alias them):
 *   0x0FF7C000 .. 0x0FFBBFFF   src  64 pages (256 KiB, 256x256x32bpp)
 *   0x0FFBC000 .. 0x0FFFBFFF   dst  64 pages (256 KiB)
 *   0x0FFFC000 .. 0x0FFFFFFF   PRB0 4 pages (16 KiB) */
#define GMA900_BLT_TEST_W 256u
#define GMA900_BLT_TEST_H 256u
#define GMA900_BLT_TEST_PITCH (GMA900_BLT_TEST_W * 4u)
#define GMA900_BLT_TEST_SIZE (GMA900_BLT_TEST_PITCH * GMA900_BLT_TEST_H)
#define GMA900_BLT_TEST_PAGES (GMA900_BLT_TEST_SIZE / 4096u)
#define GMA900_SCRATCH_SRC_GTT 0x0FF7C000u
#define GMA900_SCRATCH_DST_GTT 0x0FFBC000u
/* preview.119: GGTT batch pool (8 slots x 32 KiB = 256 KiB) right below the
 * BLT scratch surfaces: 0x0FF3C000 .. 0x0FF7BFFF.  The WDDM aperture and the
 * DxgkDdiPatch bounds are reduced by the whole reserve (ring + 2 scratch +
 * batch pool = 0xC4000 = 784 KiB). */
#define GMA900_BATCH_SLOT_COUNT 8u
#define GMA900_BATCH_SLOT_SIZE 32768u
#define GMA900_BATCH_POOL_SIZE (GMA900_BATCH_SLOT_COUNT * GMA900_BATCH_SLOT_SIZE)
#define GMA900_BATCH_POOL_PAGES (GMA900_BATCH_POOL_SIZE / 4096u)
#define GMA900_BATCH_POOL_GTT 0x0FF3C000u
/* preview.121: the 8 x 32 KiB slots are split into two independent sub-pools
 * so DxgkDdiSubmitCommand (DISPATCH_LEVEL) and DxgkDdiEscape (--test-batch,
 * PASSIVE_LEVEL) can never pick the same GGTT slot at the same time:
 *   0..5 - WDDM submissions, 6..7 - escape/test batches. */
#define GMA900_BATCH_WDDM_SLOTS 6u
#define GMA900_BATCH_ESC_FIRST 6u
#define GMA900_BATCH_ESC_SLOTS (GMA900_BATCH_SLOT_COUNT - GMA900_BATCH_ESC_FIRST)

static __inline void gma900_batch_slot_range(int is_wddm, uint32_t *first,
                                             uint32_t *count)
{
    if (is_wddm) {
        *first = 0u;
        *count = GMA900_BATCH_WDDM_SLOTS;
    } else {
        *first = GMA900_BATCH_ESC_FIRST;
        *count = GMA900_BATCH_ESC_SLOTS;
    }
}
#define GMA900_RING_RESERVE \
    (GMA900_RING_SIZE + 2u * GMA900_BLT_TEST_SIZE + GMA900_BATCH_POOL_SIZE)

typedef struct gma900_blt_escape {
    uint32_t size;       /* in: sizeof(gma900_blt_escape) */
    uint32_t op;         /* in: GMA900_RING_ESCAPE_OP_BLT_TEST */
    uint32_t status;     /* out: 0 = all checks passed */
    /* 1: XY_COLOR_BLT fill + sub-rectangle */
    uint32_t t1_mismatch, t1_pixels;
    /* 2: XY_SRC_COPY_BLT pattern copy */
    uint32_t t2_mismatch, t2_pixels;
    /* 3: overlapping dst -> dst copy, both directions */
    uint32_t t3_down_mismatch, t3_up_mismatch, t3_pixels;
    /* 4: ring wrap-around, 1000 x 32-byte BLT commands */
    uint32_t t4_commands, t4_mismatch, t4_pixels, t4_wraps;
    /* 5: benchmark (200 x 256x256x4 = 50 MiB) */
    uint32_t bench_frames;
    uint32_t bench_bytes;
    uint32_t bench_hw_batch_us, bench_hw_single_us, bench_cpu_us;
    /* final ring state */
    uint32_t head, tail, ctl, start;
    uint32_t seqno, hws, irq, ready;
    uint32_t eir, esr, ipehr, ipeir, instdone, acthd;
    uint32_t max_latency_us;
    uint32_t wraps_total;
} gma900_blt_escape;

/* --blt-stats: HW BLT + WDDM fence statistics (preview.116) */
typedef struct gma900_blt_stats_escape {
    uint32_t size;       /* in: sizeof(gma900_blt_stats_escape) */
    uint32_t op;         /* in: GMA900_RING_ESCAPE_OP_BLT_STATS */
    uint32_t status;
    uint32_t hw_blt_fill_rects;
    uint32_t hw_blt_copy_rects;
    uint32_t hw_blt_fallbacks;
    uint32_t hw_blt_clflush_calls;
    uint32_t wddm_async_submitted;
    uint32_t wddm_async_completed_irq;
    uint32_t wddm_sync_completed;
    uint32_t ring_reset_count;
    uint32_t enable_hw_blt;
    uint32_t async_fence;
    uint32_t has_clflush;
    uint32_t clflush_line_size;
    uint32_t ring_ready;
    uint32_t wddm_last_submitted_fence;
    uint32_t wddm_last_notified_fence;
    uint32_t wddm_last_hw_fence;
    uint32_t wddm_hw_in_flight;
    uint32_t hws_wddm_fence;
    uint32_t head;
    uint32_t tail;
    uint32_t eir;
    uint32_t esr;
    uint32_t ring_seqno;
    uint32_t user_irq_count;
    /* preview.118: UMD -> KMD DMA pipeline counters (appended, ABI compatible) */
    uint32_t umd_dma_rendered;
    uint32_t umd_dma_patched;
    uint32_t umd_dma_submitted;
    uint32_t umd_dma_cmds;
    /* preview.119: MI_BATCH_BUFFER_START + hardware paging FILL counters */
    uint32_t use_batch_buffer;
    uint32_t batch_submitted;
    uint32_t batch_fallbacks;
    uint32_t umd_3d_submitted;
    uint32_t umd_3d_prims;
    uint32_t paging_hw_fills;
    uint32_t paging_fill_bytes;
    /* preview.120: Render -> Patch -> Submit diagnostics */
    uint32_t render_insuff_dma;
    uint32_t patch_calls_total;
    uint32_t patch_priv_small;
    uint32_t patch_no_magic;
    uint32_t patch_zero_pl;
    uint32_t submit_priv_no_va;
    uint32_t diag_last_render_pl_in;
    uint32_t diag_last_render_priv_sz;
    uint32_t diag_last_patch_priv_start;
    uint32_t diag_last_patch_priv_end;
    uint32_t diag_last_patch_dma_start;
    uint32_t diag_last_patch_dma_end;
} gma900_blt_stats_escape;

/* preview.119: --test-batch escape (op = 4) */
#define GMA900_RING_ESCAPE_OP_BATCH_TEST 4u
typedef struct gma900_batch_escape {
    uint32_t size;
    uint32_t op;
    uint32_t status;
    /* B1: 3 commands in one batch buffer */
    uint32_t b1_mismatch, b1_pixels;
    /* B2: 200 batches x 16 XY_SRC_COPY_BLT through the 8-slot pool */
    uint32_t b2_mismatch, b2_pixels;
    uint32_t b2_batches, b2_cmds;
    uint32_t b2_us, b2_mbytes_per_s;
    /* diagnostics */
    uint32_t batch_gtt, dw0, dw1;
    uint32_t head, tail, ipehr, ipeir, acthd, instdone, eir, esr;
    uint32_t seqno, hws, irq;
    uint32_t batch_submitted, batch_fallbacks;
} gma900_batch_escape;

/* preview.122: --test-3d escape (op = 5) - isolated Gen3 3D engine tests on
 * the scratch surfaces (T1 solid quad, T2 shaded triangle, T3 textured quad)
 * submitted through the escape sub-pool of the MI_BATCH_BUFFER_START pool. */
#define GMA900_RING_ESCAPE_OP_TEST_3D 5u
typedef struct gma900_3d_escape {
    uint32_t size;
    uint32_t op;
    uint32_t status;      /* 0 ok, 1 not ready, 2 timeout (ring reset done) */
    /* T1: solid quad [32..224, 32..224), 0xFFFF4080 on 0xFF102030 */
    uint32_t t1_mismatch, t1_pixels, t1_us;
    /* T2: Gouraud triangle - centre RGB, channel checks, pixel count */
    uint32_t t2_pixel_10_10;   /* outside the triangle (expect 0xFF000000) */
    uint32_t t2_center;        /* pixel at (128,160), 0x00RRGGBB or raw */
    uint32_t t2_center_r, t2_center_g, t2_center_b;
    uint32_t t2_red_ok, t2_green_ok, t2_blue_ok; /* 1 = channel dominates */
    uint32_t t2_pixels;        /* non-black pixels inside the triangle */
    uint32_t t2_us;
    /* T3: textured quad [40..200, 40..200) from the 256x256 src pattern */
    uint32_t t3_mismatch, t3_pixels, t3_us;
    uint32_t t3_probe[16]; /* raw dst pixels at fixed sample points */
    /* failure diagnostics */
    uint32_t failed_stage;     /* 0 none, 1 T1, 2 T2, 3 T3, 4 clear, 5 batch,
                                  6 marker */
    uint32_t first_bad_x, first_bad_y;
    uint32_t first_bad_got, first_bad_exp;
    /* engine/ring state at the end */
    uint32_t head, tail, ipehr, ipeir, instdone, acthd, esr, eir;
    uint32_t seqno, hws, irq;
    uint32_t batch_submitted, batch_fallbacks;
    uint32_t ring_reset_count;
} gma900_3d_escape;

typedef struct gma900_ring {
    volatile uint32_t *mmio; /* BAR0 MMIO window */
    uint8_t *ring;           /* CPU view of the PRB0 buffer */
    uint8_t *hws;            /* CPU view of the HWS page */
    uint32_t ring_phys;
    uint32_t hws_phys;
    uint32_t gtt_addr;       /* PRB0_START: GPU address of the ring */
    uint32_t size;           /* GMA900_RING_SIZE */
    uint32_t tail;           /* shadow: next ring offset (bytes) */
    uint32_t seqno;
    uint32_t completed_seqno; /* last seqno observed via MI_USER_INTERRUPT */
    uint32_t user_irq_count;
    uint32_t started;
    uint32_t ready;
    uint32_t isr_calls;      /* ISR entries since AddDevice (diag) */
    uint32_t isr_user;       /* ISR entries that saw MI_USER_INTERRUPT */
    uint32_t enabled;        /* Gma900EnableRing -> 0 disables the ring */
    uint32_t last_status;    /* GMA900_RING_ESCAPE_STATUS_* */
    uint32_t last_latency_us;
    uint32_t snap_head, snap_tail, snap_ctl, snap_start, snap_hws;
    uint32_t wrap_count;     /* times the shadow tail wrapped around */
    uint32_t reset_count;    /* gma900_ring_recover() calls (TDR reset) */
    /* preview.119: GGTT batch pool (8 x 32 KiB slots) */
    uint8_t *batch_buf;
    uint32_t batch_phys;
    uint32_t batch_gtt;
    uint32_t batch_cursor;
    uint32_t batch_wddm_cursor;
    uint32_t batch_esc_cursor;
    uint8_t slot_in_use[GMA900_BATCH_SLOT_COUNT];
    uint32_t slot_fence[GMA900_BATCH_SLOT_COUNT];
    uint32_t slot_wddm[GMA900_BATCH_SLOT_COUNT];
#if !defined(GMA900_RING_HOST)
    KSPIN_LOCK batch_lock;   /* protects slot_in_use / slot selection */
#endif
    uint32_t lock_count, unlock_count; /* spinlock pairing (host: counters) */
    /* preview.114: scratch surfaces for the hardware BLT self-test
     * (2 x 256 KiB, 256x256x32bpp, pitch 1024) */
    uint8_t *src_buf;
    uint8_t *dst_buf;
    uint32_t src_phys, dst_phys;
    uint32_t src_gtt, dst_gtt;
#if !defined(GMA900_RING_HOST)
    KSPIN_LOCK spinlock;     /* protects ring_begin..write_tail (PRB0) */
#endif
} gma900_ring;

/* ---- portable core (compiled on Linux as well) ---------------------- */
void gma900_ring_core_init(gma900_ring *r, volatile uint32_t *mmio,
                           uint8_t *ring, uint8_t *hws, uint32_t gtt_addr,
                           uint32_t size);
uint32_t gma900_ring_head(const gma900_ring *r);
uint32_t gma900_ring_free_bytes(const gma900_ring *r);
int gma900_ring_begin(gma900_ring *r, uint32_t dwords);
void gma900_ring_emit(gma900_ring *r, uint32_t dw);
void gma900_ring_put(gma900_ring *r, uint32_t dw);
uint32_t gma900_ring_align_qword(gma900_ring *r);
void gma900_ring_write_tail(gma900_ring *r);
void gma900_ring_pad_for_packet(gma900_ring *r, uint32_t dwords);
void gma900_ring_emit_batch_start(gma900_ring *r, uint32_t batch_gtt_addr);
void gma900_ring_emit_mi_flush(gma900_ring *r);
void gma900_ring_emit_mi_user_interrupt(gma900_ring *r);
int gma900_ring_emit_mi_store_data_index(gma900_ring *r, uint32_t hws_offset,
                                         uint32_t value);
void gma900_ring_emit_xy_color_blt(gma900_ring *r, uint32_t dst_pitch,
                                   int32_t x1, int32_t y1, int32_t x2,
                                   int32_t y2, uint32_t dst_addr,
                                   uint32_t color);
void gma900_ring_emit_xy_src_copy_blt(gma900_ring *r, uint32_t dst_pitch,
                                      int32_t dst_x1, int32_t dst_y1,
                                      int32_t dst_x2, int32_t dst_y2,
                                      uint32_t dst_addr, int32_t src_x1,
                                      int32_t src_y1, uint32_t src_pitch,
                                      uint32_t src_addr);
void gma900_ring_start(gma900_ring *r);
void gma900_ring_stop(gma900_ring *r, uint32_t timeout_us);
uint32_t gma900_ring_selftest(gma900_ring *r);
uint32_t gma900_ring_isr(gma900_ring *r, uint32_t iir);
void gma900_ring_snapshot(gma900_ring *r);
uint32_t gma900_ring_selftest_latency_us(const gma900_ring *r);
uint32_t gma900_ring_build_ctl(void);

uint32_t gma900_ring_lock(gma900_ring *r);
void gma900_ring_unlock(gma900_ring *r, uint32_t irql);
uint32_t gma900_ring_recover(gma900_ring *r);

#if defined(GMA900_RING_HOST)
/* Provided by the host test: simulates the GPU consuming the ring. */
void gma900_ring_host_spin(uint32_t us);
#endif

#ifndef GMA900_RING_HOST
/* ---- Windows kernel glue (sys/gma900_ring.c) ------------------------ */
/* GMA900_DEVICE is defined in sys/driver.h (which includes this header
 * before the device structure, so only a forward declaration here). */
typedef struct _GMA900_DEVICE GMA900_DEVICE;

NTSTATUS gma900_ring_init_device(GMA900_DEVICE *device);
void gma900_ring_free_device(GMA900_DEVICE *device);
NTSTATUS gma900_ring_escape_io(GMA900_DEVICE *device, PVOID private_data,
                               ULONG size);
NTSTATUS gma900_ring_blt_test_io(GMA900_DEVICE *device, PVOID private_data,
                                 ULONG size);
NTSTATUS gma900_ring_reset(GMA900_DEVICE *device);
int gma900_ring_submit_batch(GMA900_DEVICE *device, const uint32_t *cmds,
                             uint32_t num_dwords, uint32_t fence_tag,
                             int is_wddm_fence);
NTSTATUS gma900_ring_test3d_io(GMA900_DEVICE *device, PVOID private_data,
                               ULONG size);
NTSTATUS gma900_ring_batch_test_io(GMA900_DEVICE *device, PVOID private_data,
                                   ULONG size);
#endif /* !GMA900_RING_HOST */

#endif /* GMA900_SYS_GMA900_RING_H */
