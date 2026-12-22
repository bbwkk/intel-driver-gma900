/*
 * sys/gma900_ring.c - Primary Ring Buffer (PRB0) + Hardware Status Page (HWS)
 * for the Intel GMA 900 (Gen3).  See sys/gma900_ring.h for the register and
 * command provenance.
 *
 * preview.113 (Stage 4, step 1): the ring is brought up, a MI_USER_INTERRUPT
 * self-test proves that the GPU executes commands and that the interrupt
 * reaches the miniport ISR.  The display path is NOT switched to the ring:
 * rendering/Aero still runs through the proven v0.2.0 software 2D path, so a
 * ring failure can only end in "ring_ready = 0" and never in a BSOD.
 */
#if !defined(GMA900_RING_HOST)
#include "driver.h"

#include "../core/gen3_3d.h"
#else
#include <string.h>
#endif
#include "gma900_ring.h"

/* ------------------------------------------------------------------ */
/* Portable core                                                       */
/* ------------------------------------------------------------------ */

void gma900_ring_core_init(gma900_ring *r, volatile uint32_t *mmio,
                           uint8_t *ring, uint8_t *hws, uint32_t gtt_addr,
                           uint32_t size)
{
    if (r == NULL) {
        return;
    }
#if defined(GMA900_RING_HOST)
    memset(r, 0, sizeof(*r));
#else
    RtlZeroMemory(r, sizeof(*r));
#endif
    r->mmio = mmio;
    r->ring = ring;
    r->hws = hws;
    r->gtt_addr = gtt_addr;
    r->size = size;
}

uint32_t gma900_ring_head(const gma900_ring *r)
{
    if (r == NULL || r->mmio == NULL) {
        return 0;
    }
    return r->mmio[GMA900_PRB0_HEAD >> 2] & GMA900_RING_HEAD_MASK;
}

uint32_t gma900_ring_free_bytes(const gma900_ring *r)
{
    uint32_t head, used, size;

    if (r == NULL || r->mmio == NULL || r->size == 0) {
        return 0;
    }
    size = r->size;
    head = gma900_ring_head(r) & (size - 1u);
    used = (r->tail - head) & (size - 1u);
    if (used >= size) {
        return 0;
    }
    /* keep GMA900_RING_GUARD_BYTES (128) of slack: the 915GM parser
     * prefetches 64 bytes ahead of HEAD, so TAIL must never get closer than
     * 128 bytes to HEAD */
    if (size - used <= GMA900_RING_GUARD_BYTES) {
        return 0;
    }
    return size - used - GMA900_RING_GUARD_BYTES;
}

int gma900_ring_begin(gma900_ring *r, uint32_t dwords)
{
    /* + 12 DWORDs of slack: QWORD alignment and the MI_NOOP padding up to the
     * ring wrap boundary (gma900_ring_pad_for_packet) */
    uint32_t need = (dwords + 12u) * 4u;

    if (r == NULL) {
        return 0;
    }
    return gma900_ring_free_bytes(r) >= need;
}

/* Append one DWORD to the ring in shadow memory (wrap at the end). */
void gma900_ring_put(gma900_ring *r, uint32_t dw)
{
    uint32_t t;

    if (r == NULL || r->ring == NULL || r->size == 0) {
        return;
    }
    t = r->tail;
    if (t + 4u > r->size) {
        t = 0;
    }
    *(uint32_t *)(r->ring + t) = dw;
    t += 4u;
    if (t >= r->size) {
        t = 0;
        r->wrap_count++;
    }
    r->tail = t;
}

void gma900_ring_emit(gma900_ring *r, uint32_t dw)
{
    gma900_ring_put(r, dw);
}

/* i915: the tail must be QWORD (8-byte) aligned before it is published. */
uint32_t gma900_ring_align_qword(gma900_ring *r)
{
    if (r != NULL && (r->tail & 7u) != 0u) {
        gma900_ring_put(r, GMA900_MI_NOOP);
    }
    return r != NULL ? r->tail : 0;
}

uint32_t gma900_ring_build_ctl(void)
{
    return ((GMA900_RING_PAGES - 1u) << 12) | GMA900_RING_CTL_ENABLE;
}

/* Publish the shadow tail: QWORD align, memory barrier, write PRB0_TAIL. */
void gma900_ring_write_tail(gma900_ring *r)
{
    if (r == NULL || r->mmio == NULL) {
        return;
    }
    gma900_ring_align_qword(r);
    /* posting read of the last DWORD written into the ring buffer: forces the
     * command bytes into memory before the tail is published, then a full
     * fence, then PRB0_TAIL and a read-back of the tail register (posted PCI
     * write ordering to the same device). */
    if (r->ring != NULL && r->size != 0) {
        (void)*(volatile uint32_t *)(r->ring +
                ((r->tail - 4u) & (r->size - 1u)));
    }
    __asm__ __volatile__("mfence" ::: "memory");
    r->mmio[GMA900_PRB0_TAIL >> 2] = r->tail;
    (void)r->mmio[GMA900_PRB0_TAIL >> 2];
}

/* The Gen3 ring instruction parser does not accept a command split across
 * the ring wrap: before a multi-DWORD packet that would straddle the end of
 * the buffer, pad the remainder with MI_NOOP up to the boundary. */
/* preview.119: start a batch buffer in the GTT (docs/reference/i915_reg_dma_blt.h:
 * i915_reg.h v3.11 lines 255-256 MI_BATCH_BUFFER_START = MI_INSTR(0x31, 0),
 * MI_BATCH_GTT = (2 << 6)).  2 DWORDs; padded at the ring wrap boundary. */
void gma900_ring_emit_batch_start(gma900_ring *r, uint32_t batch_gtt_addr)
{
    if (r == NULL) {
        return;
    }
    gma900_ring_pad_for_packet(r, 2);
    gma900_ring_put(r, GMA900_MI_BATCH_BUFFER_START | GMA900_MI_BATCH_GTT);
    gma900_ring_put(r, batch_gtt_addr & ~3u);
}

void gma900_ring_pad_for_packet(gma900_ring *r, uint32_t dwords)
{
    uint32_t need;

    if (r == NULL || r->size == 0) {
        return;
    }
    need = dwords * 4u;
    if (r->tail != 0 && r->size - r->tail < need) {
        while (r->tail != 0) {
            gma900_ring_put(r, GMA900_MI_NOOP);
        }
    }
}

void gma900_ring_emit_mi_flush(gma900_ring *r)
{
    gma900_ring_put(r, GMA900_MI_FLUSH);
}

void gma900_ring_emit_mi_user_interrupt(gma900_ring *r)
{
    gma900_ring_put(r, GMA900_MI_USER_INTERRUPT);
}

/* MI_STORE_DATA_INDEX: opcode, HWS byte offset, value (3 DWORDs). */
int gma900_ring_emit_mi_store_data_index(gma900_ring *r, uint32_t hws_offset,
                                         uint32_t value)
{
    if (r == NULL) {
        return 0;
    }
    gma900_ring_pad_for_packet(r, 3);
    gma900_ring_put(r, GMA900_MI_STORE_DATA_INDEX);
    gma900_ring_put(r, hws_offset & ~3u);
    gma900_ring_put(r, value);
    return 3;
}

/* XY_COLOR_BLT (6 DWORDs, even):
 *   DW0 = XY_COLOR_BLT_CMD | WRITE_ALPHA | WRITE_RGB      (0x54300004)
 *   DW1 = BR13: 32bpp (3<<24) | ROP PATCOPY (0xF0<<16) | pitch
 *   DW2 = (y1 << 16) | x1   (top-left, inclusive)
 *   DW3 = (y2 << 16) | x2   (bottom-right, exclusive)
 *   DW4 = destination GTT address
 *   DW5 = colour (0xAARRGGBB)                                   */
void gma900_ring_emit_xy_color_blt(gma900_ring *r, uint32_t dst_pitch,
                                   int32_t x1, int32_t y1, int32_t x2,
                                   int32_t y2, uint32_t dst_addr,
                                   uint32_t color)
{
    if (r == NULL) {
        return;
    }
    gma900_ring_pad_for_packet(r, 6);
    gma900_ring_put(r, GMA900_XY_COLOR_BLT_CMD | GMA900_BLT_WRITE_ALPHA |
                           GMA900_BLT_WRITE_RGB);
    gma900_ring_put(r, GMA900_BLT_DEPTH_32BPP |
                           ((uint32_t)GMA900_BLT_ROP_PATCOPY << 16) |
                           (dst_pitch & 0xFFFFu));
    gma900_ring_put(r, ((uint32_t)(y1 & 0xFFFF) << 16) |
                           (uint32_t)(x1 & 0xFFFF));
    gma900_ring_put(r, ((uint32_t)(y2 & 0xFFFF) << 16) |
                           (uint32_t)(x2 & 0xFFFF));
    gma900_ring_put(r, dst_addr);
    gma900_ring_put(r, color);
}

/* XY_SRC_COPY_BLT (8 DWORDs, even):
 *   DW0 = XY_SRC_COPY_BLT_CMD | WRITE_ALPHA | WRITE_RGB    (0x54F00006)
 *   DW1 = BR13: 32bpp (3<<24) | ROP GXCOPY (0xCC<<16) | dst pitch
 *   DW2 = (dst_y1 << 16) | dst_x1   (inclusive)
 *   DW3 = (dst_y2 << 16) | dst_x2   (exclusive)
 *   DW4 = destination GTT address
 *   DW5 = (src_y1 << 16) | src_x1
 *   DW6 = source pitch (bytes)
 *   DW7 = source GTT address                                    */
void gma900_ring_emit_xy_src_copy_blt(gma900_ring *r, uint32_t dst_pitch,
                                      int32_t dst_x1, int32_t dst_y1,
                                      int32_t dst_x2, int32_t dst_y2,
                                      uint32_t dst_addr, int32_t src_x1,
                                      int32_t src_y1, uint32_t src_pitch,
                                      uint32_t src_addr)
{
    if (r == NULL) {
        return;
    }
    gma900_ring_pad_for_packet(r, 8);
    gma900_ring_put(r, GMA900_XY_SRC_COPY_BLT_CMD | GMA900_BLT_WRITE_ALPHA |
                           GMA900_BLT_WRITE_RGB);
    gma900_ring_put(r, GMA900_BLT_DEPTH_32BPP |
                           ((uint32_t)GMA900_BLT_ROP_COPY << 16) |
                           (dst_pitch & 0xFFFFu));
    gma900_ring_put(r, ((uint32_t)(dst_y1 & 0xFFFF) << 16) |
                           (uint32_t)(dst_x1 & 0xFFFF));
    gma900_ring_put(r, ((uint32_t)(dst_y2 & 0xFFFF) << 16) |
                           (uint32_t)(dst_x2 & 0xFFFF));
    gma900_ring_put(r, dst_addr);
    gma900_ring_put(r, ((uint32_t)(src_y1 & 0xFFFF) << 16) |
                           (uint32_t)(src_x1 & 0xFFFF));
    gma900_ring_put(r, src_pitch & 0xFFFFu);
    gma900_ring_put(r, src_addr);
}

/* ------------------------------------------------------------------ */
/* Ring lock: serialises ring_begin..write_tail in the kernel.          */
/* Polling for the seqno happens OUTSIDE the lock.  In the host build   */
/* the lock is a pair of counters (the tests assert pairing).           */
/* ------------------------------------------------------------------ */
uint32_t gma900_ring_lock(gma900_ring *r)
{
#if defined(GMA900_RING_HOST)
    if (r != NULL) {
        r->lock_count++;
    }
    return 0;
#else
    KIRQL irql = PASSIVE_LEVEL;

    if (r == NULL) {
        return 0;
    }
    KeAcquireSpinLock(&r->spinlock, &irql);
    r->lock_count++;
    return (uint32_t)irql;
#endif
}

void gma900_ring_unlock(gma900_ring *r, uint32_t irql)
{
#if defined(GMA900_RING_HOST)
    (void)irql;
    if (r != NULL) {
        r->unlock_count++;
    }
#else
    if (r == NULL) {
        return;
    }
    r->unlock_count++;
    KeReleaseSpinLock(&r->spinlock, (KIRQL)irql);
#endif
}

/* ------------------------------------------------------------------ */
/* Ring recovery after a TDR timeout (preview.116)                     */
/* ------------------------------------------------------------------ */
uint32_t gma900_ring_recover(gma900_ring *r)
{
    uint32_t irql, status;

    if (r == NULL || r->mmio == NULL || r->ring == NULL || r->hws == NULL) {
        return GMA900_RING_ESCAPE_STATUS_NOT_READY;
    }
    irql = gma900_ring_lock(r);
    /* stop the command processor, wipe the ring, reset head/tail */
    r->mmio[GMA900_PRB0_CTL >> 2] = 0;
    (void)r->mmio[GMA900_PRB0_CTL >> 2];
#if defined(GMA900_RING_HOST)
    memset(r->ring, 0, r->size);
#else
    RtlZeroMemory(r->ring, r->size);
#endif
    r->mmio[GMA900_PRB0_HEAD >> 2] = 0;
    r->mmio[GMA900_PRB0_TAIL >> 2] = 0;
    (void)r->mmio[GMA900_PRB0_HEAD >> 2];
    r->tail = 0;
    {
        uint32_t si;
        for (si = 0; si < GMA900_BATCH_SLOT_COUNT; si++) {
            r->slot_in_use[si] = 0;
            r->slot_fence[si] = 0;
        }
    }
    r->mmio[GMA900_IIR >> 2] = GMA900_I915_USER_INTERRUPT;
    gma900_ring_start(r); /* PRB0_START, PRB0_CTL = 0x3001, IER/IMR bit 1 */
    r->reset_count++;
    gma900_ring_unlock(r, irql);

    if (!r->started) {
        r->ready = 0;
        return GMA900_RING_ESCAPE_STATUS_NOT_READY;
    }
    status = gma900_ring_selftest(r); /* sets ready = 1/0, stops on timeout */
    return status;
}

/* ------------------------------------------------------------------ */
/* Hardware sequences (pure MMIO writes, no OS calls -> testable)      */
/* ------------------------------------------------------------------ */

static void gma900_ring_spin(uint32_t us)
{
#if defined(GMA900_RING_HOST)
    gma900_ring_host_spin(us);
#else
    if (us == 0) {
        us = 1;
    }
    KeStallExecutionProcessor(us);
#endif
}

void gma900_ring_start(gma900_ring *r)
{
    volatile uint32_t *mmio;

    if (r == NULL || r->mmio == NULL) {
        return;
    }
    mmio = r->mmio;
    /* stop any previous ring state first */
    mmio[GMA900_PRB0_CTL >> 2] = 0;
    mmio[GMA900_PRB0_HEAD >> 2] = 0;
    mmio[GMA900_PRB0_TAIL >> 2] = 0;
    (void)mmio[GMA900_PRB0_CTL >> 2];
    (void)mmio[GMA900_PRB0_HEAD >> 2];
    r->tail = 0;
    r->ready = 0;
    r->last_status = GMA900_RING_ESCAPE_STATUS_NOT_READY;

    mmio[GMA900_PRB0_START >> 2] = r->gtt_addr;
    (void)mmio[GMA900_PRB0_START >> 2];
    mmio[GMA900_PRB0_CTL >> 2] = gma900_ring_build_ctl();
    (void)mmio[GMA900_PRB0_CTL >> 2];

    if ((mmio[GMA900_PRB0_CTL >> 2] & 0xFFFFu) != 0u &&
        (mmio[GMA900_PRB0_HEAD >> 2] & GMA900_RING_HEAD_MASK) == 0u) {
        r->started = 1;
    } else {
        r->started = 0;
        r->ready = 0;
        return;
    }

    /* i915 i915_irq_preinstall(): HWSTAM = 0xeffe (HWS write mask) */
    mmio[GMA900_HWSTAM >> 2] = 0x0000EFFEu;
    /* enable only the user interrupt bit; the pipe (VSync) bits untouched */
    mmio[GMA900_IIR >> 2] = GMA900_I915_USER_INTERRUPT;
    mmio[GMA900_IMR >> 2] &= ~GMA900_I915_USER_INTERRUPT;
    mmio[GMA900_IER >> 2] |= GMA900_I915_USER_INTERRUPT;
}

void gma900_ring_stop(gma900_ring *r, uint32_t timeout_us)
{
    volatile uint32_t *mmio;
    uint32_t spins;

    if (r == NULL || r->mmio == NULL) {
        return;
    }
    mmio = r->mmio;
    /* wait for the ring to drain: HEAD == TAIL */
    for (spins = 0; spins < timeout_us; spins++) {
        if ((mmio[GMA900_PRB0_HEAD >> 2] & GMA900_RING_HEAD_MASK) ==
            r->tail) {
            break;
        }
        gma900_ring_spin(1);
    }
    mmio[GMA900_PRB0_CTL >> 2] = 0;
    (void)mmio[GMA900_PRB0_CTL >> 2];
    mmio[GMA900_IER >> 2] &= ~GMA900_I915_USER_INTERRUPT;
    mmio[GMA900_IMR >> 2] |= GMA900_I915_USER_INTERRUPT;
    mmio[GMA900_IIR >> 2] = GMA900_I915_USER_INTERRUPT;
    r->started = 0;
    r->ready = 0;
}

uint32_t gma900_ring_selftest(gma900_ring *r)
{
    uint32_t seqno, spins, ok = 0;

    if (r == NULL || r->mmio == NULL || r->hws == NULL || r->ring == NULL) {
        return GMA900_RING_ESCAPE_STATUS_NOT_READY;
    }
    if (!r->started) {
        r->last_status = GMA900_RING_ESCAPE_STATUS_NOT_READY;
        return r->last_status;
    }
    {
        uint32_t irql = gma900_ring_lock(r);
        if (!gma900_ring_begin(r, 8)) {
            gma900_ring_unlock(r, irql);
            r->last_status = GMA900_RING_ESCAPE_STATUS_NO_SPACE;
            return r->last_status;
        }
        seqno = ++r->seqno;
        gma900_ring_emit_mi_flush(r);
        gma900_ring_emit_mi_store_data_index(r, GMA900_HWS_SEQNO_OFFSET, seqno);
        gma900_ring_emit_mi_user_interrupt(r);
        gma900_ring_write_tail(r);
        gma900_ring_unlock(r, irql);
    }

    for (spins = 0; spins < 100000u; spins++) {
        uint32_t head = r->mmio[GMA900_PRB0_HEAD >> 2] & GMA900_RING_HEAD_MASK;
        uint32_t hws = *(volatile uint32_t *)(r->hws +
                                              GMA900_HWS_SEQNO_OFFSET);
        if (head == r->tail && hws == seqno) {
            ok = 1;
            break;
        }
        gma900_ring_spin(1);
    }
    r->last_latency_us = spins;
    if (ok) {
        r->ready = 1;
        r->last_status = GMA900_RING_ESCAPE_STATUS_OK;
    } else {
        r->ready = 0;
        r->last_status = GMA900_RING_ESCAPE_STATUS_TIMEOUT;
        gma900_ring_snapshot(r);
        gma900_ring_stop(r, 10000u);
    }
    return r->last_status;
}

/* Called from the ISR (DIRQL): ack MI_USER_INTERRUPT, latch the HWS seqno. */
uint32_t gma900_ring_isr(gma900_ring *r, uint32_t iir)
{
    if (r == NULL || r->mmio == NULL ||
        (iir & GMA900_I915_USER_INTERRUPT) == 0u) {
        return 0;
    }
    r->mmio[GMA900_IIR >> 2] = GMA900_I915_USER_INTERRUPT; /* IIR W1C */
    (void)r->mmio[GMA900_IIR >> 2];
    r->user_irq_count++;
    r->isr_user++;
    if (r->hws != NULL) {
        r->completed_seqno = *(volatile uint32_t *)(r->hws +
                                                   GMA900_HWS_SEQNO_OFFSET);
    }
    return GMA900_I915_USER_INTERRUPT;
}

void gma900_ring_snapshot(gma900_ring *r)
{
    if (r == NULL || r->mmio == NULL) {
        return;
    }
    r->snap_head = r->mmio[GMA900_PRB0_HEAD >> 2];
    r->snap_tail = r->mmio[GMA900_PRB0_TAIL >> 2];
    r->snap_ctl = r->mmio[GMA900_PRB0_CTL >> 2];
    r->snap_start = r->mmio[GMA900_PRB0_START >> 2];
    r->snap_hws = r->hws != NULL
                      ? *(volatile uint32_t *)(r->hws + GMA900_HWS_SEQNO_OFFSET)
                      : 0;
}

uint32_t gma900_ring_selftest_latency_us(const gma900_ring *r)
{
    return r != NULL ? r->last_latency_us : 0;
}

/* ------------------------------------------------------------------ */
/* Windows kernel glue                                                 */
/* ------------------------------------------------------------------ */
#if !defined(GMA900_RING_HOST)

/* GTT slot reserved at the very top of the aperture for the KMD ring.  The
 * WDDM aperture segment is reduced by the same amount (see
 * gma900_aperture_size in sys/ddi_stubs.c), so the WDDM allocations can never
 * alias the ring pages. */
uint32_t gma900_ring_gtt_addr(ULONG gtt_size_bytes)
{
    ULONG gtt_entries = gtt_size_bytes >> 2;
    ULONG gtt_pages = gtt_entries; /* 1 entry = 1 page of GPU address space */
    uint64_t top = (uint64_t)gtt_pages * 4096u;

    if (top < GMA900_RING_SIZE) {
        return 0;
    }
    return (uint32_t)(top - GMA900_RING_SIZE);
}

NTSTATUS gma900_ring_init_device(GMA900_DEVICE *device)
{
    gma900_ring *r;
    PHYSICAL_ADDRESS lowest, highest, boundary;
    uint32_t gtt_page, i;
    NTSTATUS status;

    if (device == NULL || device->MmioBase == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    r = &device->ring;
    if (r->enabled == 0u) {
        return STATUS_SUCCESS; /* Gma900EnableRing = 0: never touch the ring */
    }
    if (r->ring != NULL || r->hws != NULL) {
        return STATUS_SUCCESS; /* already allocated */
    }

    lowest.QuadPart = 0;
    highest.QuadPart = 0xFFFFFFFFLL; /* below 4 GiB */
    boundary.QuadPart = 0;

    /* HWS: 1 page, physically contiguous, zeroed, cached (Gen3 snoops the
     * GPU writes into the HWS page) */
    r->hws = (uint8_t *)MmAllocateContiguousMemorySpecifyCache(
        GMA900_HWS_SIZE, lowest, highest, boundary, MmNonCached);
    if (r->hws == NULL) {
        DbgPrint("gma900: ring: HWS allocation failed\n");
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto fail;
    }
    RtlZeroMemory(r->hws, GMA900_HWS_SIZE);
    r->hws_phys = (uint32_t)MmGetPhysicalAddress(r->hws).QuadPart;

    /* PRB0: 4 pages (16 KiB), physically contiguous, write-combined */
    r->ring = (uint8_t *)MmAllocateContiguousMemorySpecifyCache(
        GMA900_RING_SIZE, lowest, highest, boundary, MmNonCached);
    if (r->ring == NULL) {
        DbgPrint("gma900: ring: PRB0 allocation failed\n");
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto fail;
    }
    RtlZeroMemory(r->ring, GMA900_RING_SIZE);
    r->ring_phys = (uint32_t)MmGetPhysicalAddress(r->ring).QuadPart;

    if (device->GttBase == NULL || device->GttSize < 4u * GMA900_RING_PAGES) {
        DbgPrint("gma900: ring: GTT window too small (%lu bytes)\n",
                 (unsigned long)device->GttSize);
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto fail;
    }
    r->gtt_addr = gma900_ring_gtt_addr(device->GttSize);
    gtt_page = r->gtt_addr >> 12;
    for (i = 0; i < GMA900_RING_PAGES; i++) {
        uint32_t phys = r->ring_phys + i * 4096u;
        ((volatile ULONG *)device->GttBase)[gtt_page + i] =
            (phys & 0xFFFFF000u) | 0x1u;
    }
    (void)((volatile ULONG *)device->GttBase)[gtt_page + GMA900_RING_PAGES - 1];

    {
        /* core_init clears the whole ring struct: preserve the physical
         * addresses computed above (HWS_PGA / PRB0_START / diagnostics). */
        uint32_t keep_ring_phys = r->ring_phys;
        uint32_t keep_hws_phys = r->hws_phys;
        uint32_t keep_gtt = r->gtt_addr;
        gma900_ring_core_init(r, (volatile uint32_t *)device->MmioBase, r->ring,
                              r->hws, keep_gtt, GMA900_RING_SIZE);
        r->ring_phys = keep_ring_phys;
        r->hws_phys = keep_hws_phys;
        r->gtt_addr = keep_gtt;
    }
    KeInitializeSpinLock(&r->spinlock);
    KeInitializeSpinLock(&r->batch_lock);
    r->enabled = 1;
    r->size = GMA900_RING_SIZE;
    r->tail = 0;
    r->seqno = 0;
    r->completed_seqno = 0;
    r->user_irq_count = 0;
    r->started = 0;
    r->ready = 0;

    /* preview.114: two 256 KiB scratch surfaces (256x256x32bpp, pitch 1024)
     * for the hardware BLT self-test, mapped into the GTT right below the
     * ring (0x0FF7C000 src / 0x0FFBC000 dst).  Write-combined. */
    if ((uint64_t)(device->GttSize >> 2) * 4096u < 0x10000000ull) {
        DbgPrint("gma900: ring: GTT too small for the BLT scratch (%lu)\n",
                 (unsigned long)device->GttSize);
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto fail;
    }
    r->src_buf = (uint8_t *)MmAllocateContiguousMemorySpecifyCache(
        GMA900_BLT_TEST_SIZE, lowest, highest, boundary, MmWriteCombined);
    r->dst_buf = (uint8_t *)MmAllocateContiguousMemorySpecifyCache(
        GMA900_BLT_TEST_SIZE, lowest, highest, boundary, MmWriteCombined);
    if (r->src_buf == NULL || r->dst_buf == NULL) {
        DbgPrint("gma900: ring: BLT scratch allocation failed\n");
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto fail;
    }
    RtlZeroMemory(r->src_buf, GMA900_BLT_TEST_SIZE);
    RtlZeroMemory(r->dst_buf, GMA900_BLT_TEST_SIZE);
    r->src_phys = (uint32_t)MmGetPhysicalAddress(r->src_buf).QuadPart;
    r->dst_phys = (uint32_t)MmGetPhysicalAddress(r->dst_buf).QuadPart;
    r->src_gtt = GMA900_SCRATCH_SRC_GTT;
    r->dst_gtt = GMA900_SCRATCH_DST_GTT;
    {
        uint32_t p;
        for (p = 0; p < GMA900_BLT_TEST_PAGES; p++) {
            ((volatile ULONG *)device->GttBase)[(r->src_gtt >> 12) + p] =
                ((r->src_phys + p * 4096u) & 0xFFFFF000u) | 0x1u;
            ((volatile ULONG *)device->GttBase)[(r->dst_gtt >> 12) + p] =
                ((r->dst_phys + p * 4096u) & 0xFFFFF000u) | 0x1u;
        }
        /* posting read-back: the GTT writes must land before any BLT */
        (void)((volatile ULONG *)device->GttBase)[(r->dst_gtt >> 12) +
                                                  GMA900_BLT_TEST_PAGES - 1];
    }
    DbgPrint("gma900: blt scratch: src=%08lx dst=%08lx (gtt %08lx/%08lx)\n",
             (unsigned long)r->src_phys, (unsigned long)r->dst_phys,
             (unsigned long)r->src_gtt, (unsigned long)r->dst_gtt);
    gma900_mark_value("Gma900BltSrcGtt", r->src_gtt);
    gma900_mark_value("Gma900BltDstGtt", r->dst_gtt);

    /* preview.119: GGTT batch pool - 8 x 32 KiB MmNonCached slots for
     * MI_BATCH_BUFFER_START (0x0FF3C000 .. 0x0FF7BFFF) */
    r->batch_buf = (uint8_t *)MmAllocateContiguousMemorySpecifyCache(
        GMA900_BATCH_POOL_SIZE, lowest, highest, boundary, MmNonCached);
    if (r->batch_buf == NULL) {
        DbgPrint("gma900: ring: batch pool allocation failed\n");
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto fail;
    }
    RtlZeroMemory(r->batch_buf, GMA900_BATCH_POOL_SIZE);
    r->batch_phys = (uint32_t)MmGetPhysicalAddress(r->batch_buf).QuadPart;
    r->batch_gtt = GMA900_BATCH_POOL_GTT;
    {
        uint32_t p;
        for (p = 0; p < GMA900_BATCH_POOL_PAGES; p++) {
            ((volatile ULONG *)device->GttBase)[(r->batch_gtt >> 12) + p] =
                ((r->batch_phys + p * 4096u) & 0xFFFFF000u) | 0x1u;
        }
        /* posting read-back: the GTT writes must land before any batch start */
        (void)((volatile ULONG *)device->GttBase)[(r->batch_gtt >> 12) +
                                                  GMA900_BATCH_POOL_PAGES - 1];
    }
    DbgPrint("gma900: batch pool: phys=%08lx gtt=%08lx (%u slots x %u B)\n",
             (unsigned long)r->batch_phys, (unsigned long)r->batch_gtt,
             (unsigned)GMA900_BATCH_SLOT_COUNT,
             (unsigned)GMA900_BATCH_SLOT_SIZE);
    gma900_mark_value("Gma900BatchGtt", r->batch_gtt);

    /* HWS_PGA: physical, page aligned address of the status page */
    ((volatile ULONG *)device->MmioBase)[GMA900_HWS_PGA >> 2] =
        r->hws_phys & 0xFFFFF000u;
    (void)((volatile ULONG *)device->MmioBase)[GMA900_HWS_PGA >> 2];

    DbgPrint("gma900: ring: HWS=%08lx PRB0=%08lx gtt=%08lx (%u KiB)\n",
             (unsigned long)r->hws_phys, (unsigned long)r->ring_phys,
             (unsigned long)r->gtt_addr, (unsigned)GMA900_RING_PAGES);
    gma900_mark_value("Gma900RingGtt", r->gtt_addr);
    gma900_mark_value("Gma900RingHws", r->hws_phys);
    gma900_mark_value("Gma900RingPhys", r->ring_phys);
    return STATUS_SUCCESS;

fail:
    if (r->batch_buf != NULL) {
        MmFreeContiguousMemory(r->batch_buf);
        r->batch_buf = NULL;
    }
    if (r->src_buf != NULL) {
        MmFreeContiguousMemory(r->src_buf);
        r->src_buf = NULL;
    }
    if (r->dst_buf != NULL) {
        MmFreeContiguousMemory(r->dst_buf);
        r->dst_buf = NULL;
    }
    if (r->hws != NULL) {
        MmFreeContiguousMemory(r->hws);
        r->hws = NULL;
    }
    if (r->ring != NULL) {
        MmFreeContiguousMemory(r->ring);
        r->ring = NULL;
    }
    return status;
}

void gma900_ring_free_device(GMA900_DEVICE *device)
{
    gma900_ring *r;

    if (device == NULL || device->MmioBase == NULL) {
        return;
    }
    r = &device->ring;
    if (r->ring == NULL && r->hws == NULL) {
        return;
    }
    /* drain + stop the ring (50 ms timeout), disable the user interrupt */
    gma900_ring_stop(r, 50000u);
    if (device->GttBase != NULL && r->gtt_addr != 0u) {
        uint32_t gtt_page = r->gtt_addr >> 12;
        uint32_t i;
        for (i = 0; i < GMA900_RING_PAGES; i++) {
            ((volatile ULONG *)device->GttBase)[gtt_page + i] = 0;
        }
    }
    if (device->GttBase != NULL && r->src_gtt != 0u) {
        uint32_t p;
        for (p = 0; p < GMA900_BLT_TEST_PAGES; p++) {
            ((volatile ULONG *)device->GttBase)[(r->src_gtt >> 12) + p] = 0;
            ((volatile ULONG *)device->GttBase)[(r->dst_gtt >> 12) + p] = 0;
        }
    }
    if (device->GttBase != NULL && r->batch_gtt != 0u) {
        uint32_t p;
        for (p = 0; p < GMA900_BATCH_POOL_PAGES; p++) {
            ((volatile ULONG *)device->GttBase)[(r->batch_gtt >> 12) + p] = 0;
        }
    }
    if (r->batch_buf != NULL) {
        MmFreeContiguousMemory(r->batch_buf);
        r->batch_buf = NULL;
    }
    if (r->src_buf != NULL) {
        MmFreeContiguousMemory(r->src_buf);
        r->src_buf = NULL;
    }
    if (r->dst_buf != NULL) {
        MmFreeContiguousMemory(r->dst_buf);
        r->dst_buf = NULL;
    }
    if (r->hws != NULL) {
        MmFreeContiguousMemory(r->hws);
        r->hws = NULL;
    }
    if (r->ring != NULL) {
        MmFreeContiguousMemory(r->ring);
        r->ring = NULL;
    }
    r->started = 0;
    r->ready = 0;
}

/* preview.116: TDR recovery - reset the ring and re-run the self-test.
 * Always succeeds: on a dead ring ready stays 0 and the caller falls back to
 * a synchronous fence path (never a bugcheck). */
NTSTATUS gma900_ring_reset(GMA900_DEVICE *device)
{
    if (device == NULL || device->MmioBase == NULL || device->ring.ring == NULL ||
        device->ring.hws == NULL) {
        return STATUS_SUCCESS;
    }
    /* preview.117: after the reset there is no HW fence in flight -
     * last_hw_fence = last_notified_fence and HWS[0x84] is resynchronised */
    device->wddm_last_hw_fence = device->wddm_last_notified_fence;
    if (device->ring.hws != NULL) {
        *(volatile uint32_t *)(device->ring.hws + GMA900_HWS_WDDM_FENCE_OFF) =
            (uint32_t)device->wddm_last_notified_fence;
    }
    (void)gma900_ring_recover(&device->ring);
    gma900_mark_value("Gma900RingResetCount", device->ring.reset_count);
    gma900_mark_value("Gma900RingReady", device->ring.ready ? 1u : 0u);
    return STATUS_SUCCESS;
}

/* DxgkDdiEscape handler for gma900-diag.exe --test-ring.  Returns the ring
 * state and (op = TEST) runs one self-test at PASSIVE_LEVEL. */
NTSTATUS gma900_ring_escape_io(GMA900_DEVICE *device, PVOID private_data,
                               ULONG size)
{
    gma900_ring_escape *io;
    gma900_ring *r;
    volatile uint32_t *mmio;
    uint32_t before_status;

    if (device == NULL || private_data == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    if (size >= sizeof(gma900_blt_escape) &&
        ((uint32_t *)private_data)[1] == GMA900_RING_ESCAPE_OP_BLT_TEST) {
        return gma900_ring_blt_test_io(device, private_data, size);
    }
    if (size >= sizeof(gma900_batch_escape) &&
        ((uint32_t *)private_data)[1] == GMA900_RING_ESCAPE_OP_BATCH_TEST) {
        return gma900_ring_batch_test_io(device, private_data, size);
    }
    if (size >= sizeof(gma900_3d_escape) &&
        ((uint32_t *)private_data)[1] == GMA900_RING_ESCAPE_OP_TEST_3D) {
        return gma900_ring_test3d_io(device, private_data, size);
    }
    if (size >= sizeof(gma900_blt_stats_escape) &&
        ((uint32_t *)private_data)[1] == GMA900_RING_ESCAPE_OP_BLT_STATS) {
        gma900_blt_stats_escape *st = (gma900_blt_stats_escape *)private_data;
        gma900_ring *rg = &device->ring;
        RtlZeroMemory(st, sizeof(*st));
        st->size = (uint32_t)sizeof(*st);
        st->op = GMA900_RING_ESCAPE_OP_BLT_STATS;
        st->status = 0;
        st->hw_blt_fill_rects = device->hw_blt_fill_rects;
        st->hw_blt_copy_rects = device->hw_blt_copy_rects;
        st->hw_blt_fallbacks = device->hw_blt_fallbacks;
        st->hw_blt_clflush_calls = device->hw_blt_clflush_calls;
        st->wddm_async_submitted = device->wddm_async_submitted;
        st->wddm_async_completed_irq = device->wddm_async_completed_irq;
        st->wddm_sync_completed = device->wddm_sync_completed;
        st->ring_reset_count = rg->reset_count;
        st->enable_hw_blt = gma900_enable_hw_blt;
        st->async_fence = gma900_async_fence;
        st->has_clflush = device->has_clflush;
        st->clflush_line_size = device->clflush_line_size;
        st->ring_ready = rg->ready;
        st->wddm_last_submitted_fence = device->wddm_last_submitted_fence;
        st->wddm_last_notified_fence = device->wddm_last_notified_fence;
        st->wddm_last_hw_fence = device->wddm_last_hw_fence;
        st->wddm_hw_in_flight =
            gma900_fence_gt(device->wddm_last_hw_fence,
                            device->wddm_last_notified_fence) ? 1u : 0u;
        st->hws_wddm_fence = rg->hws != NULL
                                 ? *(volatile uint32_t *)(rg->hws +
                                                          GMA900_HWS_WDDM_FENCE_OFF)
                                 : 0u;
        if (device->MmioBase != NULL) {
            volatile uint32_t *mmio = (volatile uint32_t *)device->MmioBase;
            st->head = mmio[GMA900_PRB0_HEAD >> 2];
            st->tail = mmio[GMA900_PRB0_TAIL >> 2];
            st->eir = mmio[GMA900_EIR >> 2];
            st->esr = mmio[GMA900_ESR >> 2];
        }
        st->ring_seqno = rg->seqno;
        st->user_irq_count = rg->user_irq_count;
        st->umd_dma_rendered = device->umd_dma_rendered;
        st->umd_dma_patched = device->umd_dma_patched;
        st->umd_dma_submitted = device->umd_dma_submitted;
        st->umd_dma_cmds = device->umd_dma_cmds;
        st->use_batch_buffer = gma900_use_batch_buffer;
        st->batch_submitted = device->batch_submitted;
        st->batch_fallbacks = device->batch_fallbacks;
        st->umd_3d_submitted = device->umd_3d_submitted;
        st->umd_3d_prims = device->umd_3d_prims;
        st->paging_hw_fills = device->paging_hw_fills;
        st->paging_fill_bytes = device->paging_fill_bytes;
        st->render_insuff_dma = device->render_insuff_dma;
        st->patch_calls_total = device->patch_calls_total;
        st->patch_priv_small = device->patch_priv_small;
        st->patch_no_magic = device->patch_no_magic;
        st->patch_zero_pl = device->patch_zero_pl;
        st->submit_priv_no_va = device->submit_priv_no_va;
        st->diag_last_render_pl_in = device->diag_last_render_pl_in;
        st->diag_last_render_priv_sz = device->diag_last_render_priv_sz;
        st->diag_last_patch_priv_start = device->diag_last_patch_priv_start;
        st->diag_last_patch_priv_end = device->diag_last_patch_priv_end;
        st->diag_last_patch_dma_start = device->diag_last_patch_dma_start;
        st->diag_last_patch_dma_end = device->diag_last_patch_dma_end;
        return STATUS_SUCCESS;
    }
    if (size < sizeof(gma900_ring_escape)) {
        return STATUS_INVALID_PARAMETER;
    }
    io = (gma900_ring_escape *)private_data;
    if (io->size != sizeof(gma900_ring_escape)) {
        return STATUS_INVALID_PARAMETER;
    }
    r = &device->ring;
    mmio = (volatile uint32_t *)device->MmioBase;

    io->enabled = r->enabled;
    io->ready = r->ready;
    io->gtt_addr = r->gtt_addr;
    io->ring_phys = r->ring_phys;
    io->hws_phys = r->hws_phys;
    io->seqno_before = r->seqno;
    io->seqno_after = r->seqno;
    io->hws_before = r->hws != NULL
                         ? *(volatile uint32_t *)(r->hws + GMA900_HWS_SEQNO_OFFSET)
                         : 0;
    io->hws_after = io->hws_before;
    io->irq_before = r->user_irq_count;
    io->irq_after = r->user_irq_count;
    io->head_before = mmio[GMA900_PRB0_HEAD >> 2];
    io->tail_before = mmio[GMA900_PRB0_TAIL >> 2];
    io->head_after = io->head_before;
    io->tail_after = io->tail_before;
    io->ctl = mmio[GMA900_PRB0_CTL >> 2];
    io->start = mmio[GMA900_PRB0_START >> 2];
    io->ipehr = mmio[GMA900_IPEHR >> 2];
    io->ipeir = mmio[GMA900_IPEIR >> 2];
    io->instdone = mmio[GMA900_INSTDONE >> 2];
    io->acthd = mmio[GMA900_ACTHD >> 2];
    io->esr = mmio[GMA900_ESR >> 2];
    io->eir = mmio[GMA900_EIR >> 2];
    io->iir = mmio[GMA900_IIR >> 2];
    io->imr = mmio[GMA900_IMR >> 2];
    io->ier = mmio[GMA900_IER >> 2];
    io->latency_us = 0;
    io->vsync_count = device->VsyncCount;
    io->isr_calls = r->isr_calls;
    io->isr_user = r->isr_user;

    if (io->op != GMA900_RING_ESCAPE_OP_TEST) {
        io->status = r->ready ? GMA900_RING_ESCAPE_STATUS_OK
                              : GMA900_RING_ESCAPE_STATUS_NOT_READY;
        return STATUS_SUCCESS;
    }
    before_status = r->last_status;
    UNREFERENCED_PARAMETER(before_status);
    if (r->enabled == 0u || r->started == 0u) {
        io->status = GMA900_RING_ESCAPE_STATUS_NOT_READY;
        return STATUS_SUCCESS;
    }
    io->status = gma900_ring_selftest(r);
    /* give the MI_USER_INTERRUPT time to reach the ISR before reporting */
    if (io->status == GMA900_RING_ESCAPE_STATUS_OK) {
        LARGE_INTEGER interval;
        interval.QuadPart = -10000LL; /* 1 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &interval);
    }
    io->ready = r->ready;
    io->seqno_after = r->seqno;
    io->hws_after = r->hws != NULL
                        ? *(volatile uint32_t *)(r->hws + GMA900_HWS_SEQNO_OFFSET)
                        : 0;
    io->irq_after = r->user_irq_count;
    io->head_after = mmio[GMA900_PRB0_HEAD >> 2];
    io->tail_after = mmio[GMA900_PRB0_TAIL >> 2];
    io->ctl = mmio[GMA900_PRB0_CTL >> 2];
    io->start = mmio[GMA900_PRB0_START >> 2];
    io->ipehr = mmio[GMA900_IPEHR >> 2];
    io->ipeir = mmio[GMA900_IPEIR >> 2];
    io->instdone = mmio[GMA900_INSTDONE >> 2];
    io->acthd = mmio[GMA900_ACTHD >> 2];
    io->esr = mmio[GMA900_ESR >> 2];
    io->eir = mmio[GMA900_EIR >> 2];
    io->iir = mmio[GMA900_IIR >> 2];
    io->imr = mmio[GMA900_IMR >> 2];
    io->ier = mmio[GMA900_IER >> 2];
    io->latency_us = gma900_ring_selftest_latency_us(r);
    io->vsync_count = device->VsyncCount;
    io->isr_calls = r->isr_calls;
    io->isr_user = r->isr_user;
    return STATUS_SUCCESS;
}


/* ------------------------------------------------------------------ */
/* preview.114: hardware 2D BLT self-test (XY_COLOR_BLT / XY_SRC_     */
/* COPY_BLT) + ring wrap-around + throughput benchmark.               */
/* ------------------------------------------------------------------ */

static void blt_barrier(void)
{
    /* mfence: compile- and runtime barrier for both x86 and x64 builds
     * (the WDK KeMemoryBarrier inline is not available on the x64 ddk
     * headers used by this project). */
    __asm__ __volatile__("mfence" ::: "memory");
}

static uint64_t blt_qpc(void)
{
    LARGE_INTEGER freq;

    return (uint64_t)KeQueryPerformanceCounter(&freq).QuadPart;
}

static uint64_t blt_qpc_freq(void)
{
    LARGE_INTEGER freq;

    (void)KeQueryPerformanceCounter(&freq);
    return (uint64_t)freq.QuadPart;
}

/* 64-bit / 64-bit division without libgcc (the KMD does not link it):
 * binary long division, 64 iterations.  Only used for the benchmark. */
static uint32_t blt_div64(uint64_t num, uint64_t den)
{
    uint64_t q = 0, r = 0;
    int i;

    if (den == 0) {
        return 0;
    }
    for (i = 63; i >= 0; i--) {
        r = (r << 1) | ((num >> i) & 1u);
        if (r >= den) {
            r -= den;
            q |= (1ull << i);
        }
    }
    return (uint32_t)q;
}

static uint32_t blt_us(uint64_t counts, uint64_t freq)
{
    if (freq == 0) {
        return 0;
    }
    return blt_div64(counts * 1000000ull, freq);
}

/* wait for the seqno at HWS and HEAD == shadow tail, bounded by wall time
 * (QPC), not by an unbounded spin count.  Returns 0 on success. */
static uint32_t blt_wait_seqno(gma900_ring *r, uint32_t seqno, uint32_t timeout_ms,
                               uint32_t *latency_us)
{
    uint32_t freq32 = (uint32_t)blt_qpc_freq();
    uint64_t t0 = blt_qpc();
    uint64_t limit = (uint64_t)(freq32 / 1000u) * (uint64_t)timeout_ms;
    uint32_t spins = 0;

    for (;;) {
        uint32_t head = r->mmio[GMA900_PRB0_HEAD >> 2] & GMA900_RING_HEAD_MASK;
        uint32_t hws = *(volatile uint32_t *)(r->hws + GMA900_HWS_SEQNO_OFFSET);
        if (head == r->tail && hws == seqno) {
            break;
        }
        if ((uint64_t)(blt_qpc() - t0) >= limit) {
            if (latency_us != NULL) {
                *latency_us = spins;
            }
            return 1u;
        }
        KeStallExecutionProcessor(1);
        spins++;
    }
    if (latency_us != NULL) {
        *latency_us = spins;
    }
    return 0u;
}

/* reserve ring space under the spinlock; returns 1 with the lock held */
static int blt_ring_reserve(GMA900_DEVICE *device, uint32_t dwords,
                            uint32_t *irql)
{
    gma900_ring *r = &device->ring;
    uint32_t tries;

    for (tries = 0; tries < 2000000u; tries++) {
        *irql = gma900_ring_lock(r);
        gma900_ring_pad_for_packet(r, dwords);
        if (gma900_ring_begin(r, dwords)) {
            return 1;
        }
        gma900_ring_unlock(r, *irql);
        KeStallExecutionProcessor(1);
    }
    return 0;
}

/* emit MI_FLUSH + STORE_DATA_INDEX(seqno) + MI_USER_INTERRUPT, publish the
 * tail, release the lock, then wait (outside the lock) for the seqno. */
static uint32_t blt_commit(GMA900_DEVICE *device, uint32_t irql,
                           uint32_t *latency)
{
    gma900_ring *r = &device->ring;
    uint32_t seqno = ++r->seqno;
    uint32_t spins = 0;

    gma900_ring_emit_mi_flush(r);
    gma900_ring_emit_mi_store_data_index(r, GMA900_HWS_SEQNO_OFFSET, seqno);
    gma900_ring_emit_mi_user_interrupt(r);
    gma900_ring_write_tail(r);
    gma900_ring_unlock(r, irql);

    (void)spins;
    return blt_wait_seqno(r, seqno, 10000u, latency);
}

static uint32_t blt_color(GMA900_DEVICE *device, int32_t x1, int32_t y1,
                          int32_t x2, int32_t y2, uint32_t color)
{
    gma900_ring *r = &device->ring;
    uint32_t irql, latency = 0;
    uint32_t rc;

    if (!blt_ring_reserve(device, 12, &irql)) {
        return 1;
    }
    gma900_ring_emit_xy_color_blt(r, GMA900_BLT_TEST_PITCH, x1, y1, x2, y2,
                                  r->dst_gtt, color);
    rc = blt_commit(device, irql, &latency);
    return rc;
}

static uint32_t blt_copy(GMA900_DEVICE *device, uint32_t dst_addr, int32_t dx1,
                         int32_t dy1, int32_t dx2, int32_t dy2,
                         uint32_t src_addr, int32_t sx1, int32_t sy1)
{
    gma900_ring *r = &device->ring;
    uint32_t irql, latency = 0;
    uint32_t rc;

    if (!blt_ring_reserve(device, 16, &irql)) {
        return 1;
    }
    gma900_ring_emit_xy_src_copy_blt(r, GMA900_BLT_TEST_PITCH, dx1, dy1, dx2,
                                     dy2, dst_addr, sx1, sy1,
                                     GMA900_BLT_TEST_PITCH, src_addr);
    rc = blt_commit(device, irql, &latency);
    return rc;
}

/* the 256x256 unique pattern of test 2 */
/* preview.121: bounded ring reservation (lock -> pad -> begin; the lock is
 * NOT held while waiting).  tries_max * KeStallExecutionProcessor(1) bounds
 * the wait (5 ms for WDDM/DISPATCH_LEVEL, 50 ms for the escape/test path). */
static int ring_reserve_tries(GMA900_DEVICE *device, uint32_t dwords,
                              uint32_t *irql, uint32_t tries_max)
{
    gma900_ring *r = &device->ring;
    uint32_t tries;

    for (tries = 0; tries < tries_max; tries++) {
        *irql = gma900_ring_lock(r);
        gma900_ring_pad_for_packet(r, dwords);
        if (gma900_ring_begin(r, dwords)) {
            return 1;
        }
        gma900_ring_unlock(r, *irql);
        KeStallExecutionProcessor(1);
    }
    return 0;
}

/* preview.119/121: submit a validated Gen3 command stream through
 * MI_BATCH_BUFFER_START from the GGTT batch pool.
 * The 8 slots are split: 0..5 WDDM (DISPATCH_LEVEL), 6..7 escape/test
 * (PASSIVE_LEVEL) - the two paths can never share a slot.  Slot claiming is
 * serialised by batch_lock; a busy sub-pool is polled outside the lock for a
 * bounded time (5 ms WDDM / 20 ms escape) and then gives up (return 0 ->
 * inline PRB0 fallback, batch_fallbacks++). */
int gma900_ring_submit_batch(GMA900_DEVICE *device, const uint32_t *cmds,
                             uint32_t num_dwords, uint32_t fence_tag,
                             int is_wddm_fence)
{
    gma900_ring *r;
    uint32_t off = 0;
    int any = 0;
    uint32_t first, count, tries_max;
    KIRQL old_irql;

    if (device == NULL || cmds == NULL || num_dwords == 0u) {
        return 0;
    }
    r = &device->ring;
    if (r->batch_buf == NULL || r->batch_gtt == 0u || r->ready == 0u ||
        r->hws == NULL) {
        return 0;
    }
    gma900_batch_slot_range(is_wddm_fence != 0, &first, &count);
    tries_max = (is_wddm_fence != 0) ? 5000u : 20000u;
    while (off < num_dwords) {
        uint32_t chunk = num_dwords - off;
        uint32_t max_cmds = (GMA900_BATCH_SLOT_SIZE / 4u) - 4u;
        uint32_t idx = 0xFFFFFFFFu, tries, end_dw, irql, k, i;
        uint8_t *slot;
        uint32_t *dw;
        uint32_t *cursor = (is_wddm_fence != 0) ? &r->batch_wddm_cursor
                                                 : &r->batch_esc_cursor;

        if (chunk > max_cmds) {
            chunk = max_cmds;
        }
        /* claim a free slot of our own sub-pool (bounded wait) */
        for (tries = 0; tries < tries_max && idx == 0xFFFFFFFFu; tries++) {
            KeAcquireSpinLock(&r->batch_lock, &old_irql);
            for (i = 0; i < count; i++) {
                uint32_t cand = first + ((*cursor + i) % count);
                int free = 1;
                if (r->slot_in_use[cand] != 0u) {
                    free = 0;
                }
                if (free && r->slot_fence[cand] != 0u) {
                    uint32_t done;
                    if (r->slot_wddm[cand] != 0u) {
                        done = *(volatile uint32_t *)(
                            r->hws + GMA900_HWS_WDDM_FENCE_OFF);
                    } else {
                        done = *(volatile uint32_t *)(
                            r->hws + GMA900_HWS_SEQNO_OFF);
                    }
                    if (!gma900_fence_ge(done, r->slot_fence[cand])) {
                        free = 0;
                    }
                }
                if (free) {
                    r->slot_in_use[cand] = 1;
                    r->slot_wddm[cand] = is_wddm_fence ? 1u : 0u;
                    *cursor = (cand + 1u) % count;
                    idx = cand;
                    break;
                }
            }
            KeReleaseSpinLock(&r->batch_lock, old_irql);
            if (idx == 0xFFFFFFFFu) {
                KeStallExecutionProcessor(1);
            }
        }
        if (idx == 0xFFFFFFFFu) {
            return any; /* timeout: caller falls back to the inline path */
        }
        r->batch_cursor++;
        slot = r->batch_buf + (size_t)idx * GMA900_BATCH_SLOT_SIZE;
        dw = (uint32_t *)slot;
        for (k = 0; k < chunk; k++) {
            dw[k] = cmds[off + k];
        }
        end_dw = chunk;
        dw[end_dw++] = GMA900_MI_FLUSH;
        dw[end_dw++] = GMA900_MI_BATCH_BUFFER_END;
        if ((end_dw & 1u) != 0u) {
            dw[end_dw++] = GMA900_MI_NOOP;
        }
        /* posting read of the slot + mfence: the batch must be in RAM before
         * PRB0_TAIL is published */
        (void)*(volatile uint32_t *)(slot + (size_t)(end_dw - 1u) * 4u);
        __asm__ __volatile__("mfence" ::: "memory");

        if (!ring_reserve_tries(device, 16u, &irql,
                                (is_wddm_fence != 0) ? 5000u : 50000u)) {
            KeAcquireSpinLock(&r->batch_lock, &old_irql);
            r->slot_in_use[idx] = 0;
            KeReleaseSpinLock(&r->batch_lock, old_irql);
            return any;
        }
        gma900_ring_emit_batch_start(r, r->batch_gtt +
                                        idx * GMA900_BATCH_SLOT_SIZE);
        gma900_ring_write_tail(r);
        gma900_ring_unlock(r, irql);
        KeAcquireSpinLock(&r->batch_lock, &old_irql);
        r->slot_fence[idx] = fence_tag;
        r->slot_in_use[idx] = 0;
        KeReleaseSpinLock(&r->batch_lock, old_irql);
        any = 1;
        off += chunk;
    }
    if (any) {
        device->batch_submitted++;
    }
    return any;
}

/* run one batch + HWS[0x80] seqno fence and wait for it (test helper) */
static uint32_t batch_run(GMA900_DEVICE *device, const uint32_t *cmds,
                          uint32_t ndw, uint32_t seqno)
{
    gma900_ring *r = &device->ring;
    uint32_t tries, irql;

    if (!gma900_ring_submit_batch(device, cmds, ndw, seqno, 0)) {
        return 1u;
    }
    if (!blt_ring_reserve(device, 16u, &irql)) {
        return 2u;
    }
    gma900_ring_emit_mi_flush(r);
    gma900_ring_emit_mi_store_data_index(r, GMA900_HWS_SEQNO_OFF, seqno);
    gma900_ring_emit_mi_user_interrupt(r);
    gma900_ring_write_tail(r);
    gma900_ring_unlock(r, irql);
    for (tries = 0; tries < 20000u; tries++) {
        if (*(volatile uint32_t *)(r->hws + GMA900_HWS_SEQNO_OFF) == seqno) {
            return 0u;
        }
        KeStallExecutionProcessor(1);
    }
    return 3u;
}

NTSTATUS gma900_ring_batch_test_io(GMA900_DEVICE *device, PVOID private_data,
                                   ULONG size)
{
    gma900_batch_escape *io = (gma900_batch_escape *)private_data;
    gma900_ring *r = &device->ring;
    volatile uint32_t *mmio = (volatile uint32_t *)device->MmioBase;
    uint32_t *dst;
    uint32_t x, y, mism, i;
    uint32_t cmds[256];
    uint64_t freq, t0, t1;
    uint32_t rc = 0;
    const uint32_t pitch = GMA900_BLT_TEST_PITCH;
    const uint32_t br13 = (3u << 24) | (GMA900_BLT_ROP_PATCOPY << 16) | pitch;
    const uint32_t copy_br13 = (3u << 24) | (GMA900_BLT_ROP_COPY << 16) | pitch;
    const uint32_t xy_color = GMA900_XY_COLOR_BLT_CMD |
                              GMA900_BLT_WRITE_ALPHA | GMA900_BLT_WRITE_RGB;
    const uint32_t xy_copy = GMA900_XY_SRC_COPY_BLT_CMD |
                             GMA900_BLT_WRITE_ALPHA | GMA900_BLT_WRITE_RGB;

    if (device == NULL || io == NULL || size < sizeof(gma900_batch_escape) ||
        io->size != sizeof(gma900_batch_escape)) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlZeroMemory(io, sizeof(*io));
    io->size = (uint32_t)sizeof(*io);
    io->op = GMA900_RING_ESCAPE_OP_BATCH_TEST;
    io->status = GMA900_RING_ESCAPE_STATUS_NOT_READY;
    io->dw0 = GMA900_MI_BATCH_BUFFER_START | GMA900_MI_BATCH_GTT;
    io->batch_gtt = r->batch_gtt;
    io->dw1 = r->batch_gtt;
    if (device->MmioBase != NULL) {
        io->head = mmio[GMA900_PRB0_HEAD >> 2];
        io->tail = mmio[GMA900_PRB0_TAIL >> 2];
        io->ipehr = mmio[GMA900_IPEHR >> 2];
        io->ipeir = mmio[GMA900_IPEIR >> 2];
        io->instdone = mmio[GMA900_INSTDONE >> 2];
        io->acthd = mmio[GMA900_ACTHD >> 2];
        io->eir = mmio[GMA900_EIR >> 2];
        io->esr = mmio[GMA900_ESR >> 2];
    }
    if (r->enabled == 0u || r->started == 0u || r->src_buf == NULL ||
        r->dst_buf == NULL || r->batch_buf == NULL || r->hws == NULL ||
        r->ring == NULL) {
        return STATUS_SUCCESS;
    }
    dst = (uint32_t *)r->dst_buf;

    /* prepare src: solid 0x55667788 (one-command batch) */
    {
        uint32_t n = 0;
        cmds[n++] = xy_color;
        cmds[n++] = br13;
        cmds[n++] = 0;
        cmds[n++] = ((uint32_t)GMA900_BLT_TEST_H << 16) | GMA900_BLT_TEST_W;
        cmds[n++] = r->src_gtt;
        cmds[n++] = 0x55667788u;
        if (batch_run(device, cmds, n, ++r->seqno) != 0u) {
            rc = 1;
            goto out;
        }
    }
    /* B1: 3 commands in one batch (fill dst, sub-rect dst, copy src -> dst) */
    {
        uint32_t n = 0;
        cmds[n++] = xy_color;
        cmds[n++] = br13;
        cmds[n++] = 0;
        cmds[n++] = ((uint32_t)GMA900_BLT_TEST_H << 16) | GMA900_BLT_TEST_W;
        cmds[n++] = r->dst_gtt;
        cmds[n++] = 0x11223344u;
        cmds[n++] = xy_color;
        cmds[n++] = br13;
        cmds[n++] = (30u << 16) | 40u;
        cmds[n++] = (150u << 16) | 200u;
        cmds[n++] = r->dst_gtt;
        cmds[n++] = 0xCAFEBABEu;
        cmds[n++] = xy_copy;
        cmds[n++] = copy_br13;
        cmds[n++] = (10u << 16) | 10u;
        cmds[n++] = (90u << 16) | 110u;
        cmds[n++] = r->dst_gtt;
        cmds[n++] = 0;
        cmds[n++] = pitch;
        cmds[n++] = r->src_gtt;
        if (batch_run(device, cmds, n, ++r->seqno) != 0u) {
            rc = 1;
            goto out;
        }
    }
    mism = 0;
    for (y = 0; y < GMA900_BLT_TEST_H; y++) {
        for (x = 0; x < GMA900_BLT_TEST_W; x++) {
            uint32_t e = 0x11223344u;
            if (x >= 40u && x < 200u && y >= 30u && y < 150u) {
                e = 0xCAFEBABEu;
            }
            if (x >= 10u && x < 110u && y >= 10u && y < 90u) {
                e = 0x55667788u;
            }
            if (dst[y * GMA900_BLT_TEST_W + x] != e) {
                mism++;
            }
        }
    }
    io->b1_pixels = GMA900_BLT_TEST_W * GMA900_BLT_TEST_H;
    io->b1_mismatch = mism;
    if (mism != 0u) {
        rc = 1;
    }

    /* B2: 200 batches x 16 full XY_SRC_COPY_BLT (3200 BLT commands) */
    {
        uint32_t n = 0, b;
        for (i = 0; i < 16u; i++) {
            cmds[n++] = xy_copy;
            cmds[n++] = copy_br13;
            cmds[n++] = 0;
            cmds[n++] = ((uint32_t)GMA900_BLT_TEST_H << 16) |
                        GMA900_BLT_TEST_W;
            cmds[n++] = r->dst_gtt;
            cmds[n++] = 0;
            cmds[n++] = pitch;
            cmds[n++] = r->src_gtt;
        }
        freq = blt_qpc_freq();
        t0 = blt_qpc();
        for (b = 0; b < 200u; b++) {
            if (batch_run(device, cmds, n, ++r->seqno) != 0u) {
                rc = 1;
                goto out;
            }
            io->b2_batches++;
        }
        t1 = blt_qpc();
        io->b2_us = blt_us(t1 - t0, freq);
        io->b2_cmds = 200u * 16u;
        io->b2_mbytes_per_s = blt_div64(
            200ull * 16ull * (uint64_t)GMA900_BLT_TEST_SIZE,
            (uint64_t)(io->b2_us != 0u ? io->b2_us : 1u));
    }
    /* control batch: repaint all + sub-rect, verify all 65536 pixels */
    {
        uint32_t n = 0;
        cmds[n++] = xy_color;
        cmds[n++] = br13;
        cmds[n++] = 0;
        cmds[n++] = ((uint32_t)GMA900_BLT_TEST_H << 16) | GMA900_BLT_TEST_W;
        cmds[n++] = r->dst_gtt;
        cmds[n++] = 0x55AA55AAu;
        cmds[n++] = xy_color;
        cmds[n++] = br13;
        cmds[n++] = (30u << 16) | 20u;
        cmds[n++] = (120u << 16) | 100u;
        cmds[n++] = r->dst_gtt;
        cmds[n++] = 0xDEADBEEFu;
        if (batch_run(device, cmds, n, ++r->seqno) != 0u) {
            rc = 1;
            goto out;
        }
    }
    mism = 0;
    for (y = 0; y < GMA900_BLT_TEST_H; y++) {
        for (x = 0; x < GMA900_BLT_TEST_W; x++) {
            uint32_t e = 0x55AA55AAu;
            if (x >= 20u && x < 100u && y >= 30u && y < 120u) {
                e = 0xDEADBEEFu;
            }
            if (dst[y * GMA900_BLT_TEST_W + x] != e) {
                mism++;
            }
        }
    }
    io->b2_pixels = GMA900_BLT_TEST_W * GMA900_BLT_TEST_H;
    io->b2_mismatch = mism;
    if (mism != 0u) {
        rc = 1;
    }

out:
    if (device->MmioBase != NULL) {
        io->head = mmio[GMA900_PRB0_HEAD >> 2];
        io->tail = mmio[GMA900_PRB0_TAIL >> 2];
        io->ipehr = mmio[GMA900_IPEHR >> 2];
        io->ipeir = mmio[GMA900_IPEIR >> 2];
        io->instdone = mmio[GMA900_INSTDONE >> 2];
        io->acthd = mmio[GMA900_ACTHD >> 2];
        io->eir = mmio[GMA900_EIR >> 2];
        io->esr = mmio[GMA900_ESR >> 2];
    }
    io->seqno = r->seqno;
    io->hws = r->hws != NULL
                  ? *(volatile uint32_t *)(r->hws + GMA900_HWS_SEQNO_OFFSET)
                  : 0;
    io->irq = r->user_irq_count;
    io->batch_submitted = device->batch_submitted;
    io->batch_fallbacks = device->batch_fallbacks;
    io->status = rc;
    return STATUS_SUCCESS;
}

static uint32_t blt_pattern(uint32_t x, uint32_t y)
{
    return 0xFF000000u | ((y & 0xFFu) << 8) | (x & 0xFFu) |
           (((x ^ y) & 0xFFu) << 16);
}

/* preview.122: wait for the HWS[0x80] seqno (QPC-bounded, 100 ms) */
static uint32_t test3d_wait(gma900_ring *r, uint32_t seqno, uint32_t timeout_ms)
{
    uint32_t freq32 = (uint32_t)blt_qpc_freq();
    uint64_t t0 = blt_qpc();
    uint64_t limit = (uint64_t)(freq32 / 1000u) * (uint64_t)timeout_ms;

    for (;;) {
        if (*(volatile uint32_t *)(r->hws + GMA900_HWS_SEQNO_OFF) == seqno) {
            return 0u;
        }
        if ((uint64_t)(blt_qpc() - t0) >= limit) {
            return 1u;
        }
        KeStallExecutionProcessor(1);
    }
}

/* preview.122: clear dst (XY_COLOR_BLT), submit one 3D batch through the
 * escape sub-pool of the MI_BATCH_BUFFER_START pool, append the HWS[0x80]
 * completion fence and wait at most 100 ms.
 * Returns 0 ok, 2 timeout, 4/5/6 = setup failure at that stage. */
static uint32_t test3d_submit(GMA900_DEVICE *device, const uint32_t *cmds,
                              uint32_t ndw, uint32_t clear_color)
{
    gma900_ring *r = &device->ring;
    uint32_t irql, seqno;

    if (!blt_ring_reserve(device, 16u, &irql)) {
        return 4u;
    }
    gma900_ring_emit_xy_color_blt(r, GMA900_BLT_TEST_PITCH, 0, 0,
                                  (int32_t)GMA900_BLT_TEST_W,
                                  (int32_t)GMA900_BLT_TEST_H, r->dst_gtt,
                                  clear_color);
    gma900_ring_emit_mi_flush(r);
    gma900_ring_write_tail(r);
    gma900_ring_unlock(r, irql);

    seqno = ++r->seqno;
    if (!gma900_ring_submit_batch(device, cmds, ndw, seqno, 0)) {
        return 5u;
    }
    if (!blt_ring_reserve(device, 16u, &irql)) {
        return 6u;
    }
    gma900_ring_emit_mi_flush(r);
    gma900_ring_emit_mi_store_data_index(r, GMA900_HWS_SEQNO_OFF, seqno);
    gma900_ring_emit_mi_user_interrupt(r);
    gma900_ring_write_tail(r);
    gma900_ring_unlock(r, irql);

    if (test3d_wait(r, seqno, 100u) != 0u) {
        return 2u;
    }
    return 0u;
}

NTSTATUS gma900_ring_test3d_io(GMA900_DEVICE *device, PVOID private_data,
                               ULONG size)
{
    gma900_3d_escape *io = (gma900_3d_escape *)private_data;
    gma900_ring *r;
    volatile uint32_t *mmio = (volatile uint32_t *)device->MmioBase;
    uint32_t *dst;
    uint32_t *src;
    uint32_t cmds[128];
    uint32_t ndw, rc = 0, x, y, i, mism, cnt;
    uint64_t freq, t0, t1;

    if (device == NULL || io == NULL || size < sizeof(gma900_3d_escape) ||
        io->size != sizeof(gma900_3d_escape)) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlZeroMemory(io, sizeof(*io));
    io->size = (uint32_t)sizeof(*io);
    io->op = GMA900_RING_ESCAPE_OP_TEST_3D;
    io->status = GMA900_RING_ESCAPE_STATUS_NOT_READY;
    io->t1_pixels = GMA900_BLT_TEST_W * GMA900_BLT_TEST_H;
    io->t3_pixels = GMA900_BLT_TEST_W * GMA900_BLT_TEST_H;
    if (device->MmioBase != NULL) {
        io->head = mmio[GMA900_PRB0_HEAD >> 2];
        io->tail = mmio[GMA900_PRB0_TAIL >> 2];
        io->ipehr = mmio[GMA900_IPEHR >> 2];
        io->ipeir = mmio[GMA900_IPEIR >> 2];
        io->instdone = mmio[GMA900_INSTDONE >> 2];
        io->acthd = mmio[GMA900_ACTHD >> 2];
        io->esr = mmio[GMA900_ESR >> 2];
        io->eir = mmio[GMA900_EIR >> 2];
    }
    r = &device->ring;
    if (r->enabled == 0u || r->started == 0u || r->src_buf == NULL ||
        r->dst_buf == NULL || r->batch_buf == NULL || r->hws == NULL ||
        r->ring == NULL) {
        return STATUS_SUCCESS;
    }
    dst = (uint32_t *)r->dst_buf;
    src = (uint32_t *)r->src_buf;
    freq = blt_qpc_freq();
    io->status = GMA900_RING_ESCAPE_STATUS_OK;
    io->first_bad_x = 0xFFFFFFFFu;
    io->first_bad_y = 0xFFFFFFFFu;

    /* ---- T1: solid 3D quad [32..224, 32..224) ---- */
    t0 = blt_qpc();
    ndw = gma900_3d_build_solid_quad(cmds, r->dst_gtt,
                                     GMA900_BLT_TEST_PITCH, 32u, 32u, 224u,
                                     224u, 0xFFFF4080u, 0x3F000000u);
    rc = test3d_submit(device, cmds, ndw, 0xFF102030u);
    if (rc != 0u) {
        io->failed_stage = (rc == 2u) ? 1u : rc;
        io->status = (rc == 2u) ? GMA900_RING_ESCAPE_STATUS_TIMEOUT
                                : GMA900_RING_ESCAPE_STATUS_NO_SPACE;
        goto done;
    }
    blt_barrier();
    mism = 0;
    for (y = 0; y < GMA900_BLT_TEST_H; y++) {
        for (x = 0; x < GMA900_BLT_TEST_W; x++) {
            uint32_t in = (x >= 32u && x < 224u && y >= 32u && y < 224u);
            uint32_t want = in ? 0xFFFF4080u : 0xFF102030u;
            uint32_t got = dst[y * GMA900_BLT_TEST_W + x];
            if (got != want) {
                if (mism == 0u) {
                    io->first_bad_x = x;
                    io->first_bad_y = y;
                    io->first_bad_got = got;
                    io->first_bad_exp = want;
                }
                mism++;
            }
        }
    }
    io->t1_mismatch = mism;
    t1 = blt_qpc();
    io->t1_us = blt_us(t1 - t0, freq);

    /* ---- T2: Gouraud-shaded triangle ---- */
    t0 = blt_qpc();
    ndw = gma900_3d_build_shaded_triangle(cmds, r->dst_gtt,
                                          GMA900_BLT_TEST_PITCH);
    rc = test3d_submit(device, cmds, ndw, 0xFF000000u);
    if (rc != 0u) {
        io->failed_stage = (rc == 2u) ? 2u : rc;
        io->status = (rc == 2u) ? GMA900_RING_ESCAPE_STATUS_TIMEOUT
                                : GMA900_RING_ESCAPE_STATUS_NO_SPACE;
        goto done;
    }
    blt_barrier();
    io->t2_pixel_10_10 = dst[10u * GMA900_BLT_TEST_W + 10u];
    {
        uint32_t c = dst[160u * GMA900_BLT_TEST_W + 128u];

        io->t2_center = c;
        io->t2_center_r = (c >> 16) & 0xFFu;
        io->t2_center_g = (c >> 8) & 0xFFu;
        io->t2_center_b = c & 0xFFu;
    }
    {
        uint32_t p = dst[216u * GMA900_BLT_TEST_W + 48u];
        uint32_t rr = (p >> 16) & 0xFFu, gg = (p >> 8) & 0xFFu, bb = p & 0xFFu;
        io->t2_red_ok = (rr > gg && rr > bb) ? 1u : 0u;
        p = dst[216u * GMA900_BLT_TEST_W + 208u];
        rr = (p >> 16) & 0xFFu;
        gg = (p >> 8) & 0xFFu;
        bb = p & 0xFFu;
        io->t2_green_ok = (gg > rr && gg > bb) ? 1u : 0u;
        p = dst[64u * GMA900_BLT_TEST_W + 128u];
        rr = (p >> 16) & 0xFFu;
        gg = (p >> 8) & 0xFFu;
        bb = p & 0xFFu;
        io->t2_blue_ok = (bb > rr && bb > gg) ? 1u : 0u;
    }
    cnt = 0;
    for (i = 0; i < GMA900_BLT_TEST_W * GMA900_BLT_TEST_H; i++) {
        if ((dst[i] & 0x00FFFFFFu) != 0u) {
            cnt++;
        }
    }
    io->t2_pixels = cnt;
    t1 = blt_qpc();
    io->t2_us = blt_us(t1 - t0, freq);

    /* ---- T3: textured 3D quad [40..200, 40..200) ---- */
    for (y = 0; y < GMA900_BLT_TEST_H; y++) {
        for (x = 0; x < GMA900_BLT_TEST_W; x++) {
            src[y * GMA900_BLT_TEST_W + x] = blt_pattern(x, y);
        }
    }
    blt_barrier(); /* flush WC writes before the sampler reads src */
    t0 = blt_qpc();
    ndw = gma900_3d_build_textured_quad(cmds, r->dst_gtt,
                                        GMA900_BLT_TEST_PITCH, r->src_gtt,
                                        GMA900_BLT_TEST_PITCH, 40u, 40u, 200u,
                                        200u);
    rc = test3d_submit(device, cmds, ndw, 0xFF112233u);
    if (rc != 0u) {
        io->failed_stage = (rc == 2u) ? 3u : rc;
        io->status = (rc == 2u) ? GMA900_RING_ESCAPE_STATUS_TIMEOUT
                                : GMA900_RING_ESCAPE_STATUS_NO_SPACE;
        goto done;
    }
    blt_barrier();
    mism = 0;
    for (y = 0; y < GMA900_BLT_TEST_H; y++) {
        for (x = 0; x < GMA900_BLT_TEST_W; x++) {
            uint32_t in = (x >= 40u && x < 200u && y >= 40u && y < 200u);
            uint32_t want = in ? blt_pattern(x, y) : 0xFF112233u;
            uint32_t got = dst[y * GMA900_BLT_TEST_W + x];
            if (got != want) {
                if (mism == 0u) {
                    io->first_bad_x = x;
                    io->first_bad_y = y;
                    io->first_bad_got = got;
                    io->first_bad_exp = want;
                    io->failed_stage = 3u;
                }
                mism++;
            }
        }
    }
    io->t3_mismatch = mism;
    {
        static const uint16_t pts[16][2] = {
            { 40u, 40u },  { 41u, 40u },  { 42u, 40u },  { 43u, 40u },
            { 80u, 40u },  { 120u, 40u }, { 160u, 40u }, { 199u, 40u },
            { 40u, 41u },  { 40u, 42u },  { 40u, 80u },  { 40u, 120u },
            { 40u, 199u }, { 80u, 80u },  { 120u, 120u }, { 160u, 160u },
        };
        uint32_t pi;

        for (pi = 0; pi < 16u; pi++) {
            io->t3_probe[pi] =
                dst[(uint32_t)pts[pi][1] * GMA900_BLT_TEST_W + pts[pi][0]];
        }
    }
    t1 = blt_qpc();
    io->t3_us = blt_us(t1 - t0, freq);

done:
    if (r->hws != NULL) {
        io->seqno = r->seqno;
        io->hws = *(volatile uint32_t *)(r->hws + GMA900_HWS_SEQNO_OFF);
    }
    io->irq = r->user_irq_count;
    if (device->MmioBase != NULL) {
        io->head = mmio[GMA900_PRB0_HEAD >> 2];
        io->tail = mmio[GMA900_PRB0_TAIL >> 2];
        io->ipehr = mmio[GMA900_IPEHR >> 2];
        io->ipeir = mmio[GMA900_IPEIR >> 2];
        io->instdone = mmio[GMA900_INSTDONE >> 2];
        io->acthd = mmio[GMA900_ACTHD >> 2];
        io->esr = mmio[GMA900_ESR >> 2];
        io->eir = mmio[GMA900_EIR >> 2];
    }
    io->batch_submitted = device->batch_submitted;
    io->batch_fallbacks = device->batch_fallbacks;
    if (io->status == GMA900_RING_ESCAPE_STATUS_TIMEOUT) {
        /* a wrong 3DSTATE_* bit can hang the 3D engine: recover the ring
         * immediately so Aero and the desktop never stall */
        gma900_ring_reset(device);
        io->ring_reset_count = r->reset_count;
        io->hws = *(volatile uint32_t *)(r->hws + GMA900_HWS_SEQNO_OFF);
    }
    return STATUS_SUCCESS;
}

NTSTATUS gma900_ring_blt_test_io(GMA900_DEVICE *device, PVOID private_data,
                                 ULONG size)
{
    gma900_blt_escape *io = (gma900_blt_escape *)private_data;
    gma900_ring *r = &device->ring;
    volatile uint32_t *mmio = (volatile uint32_t *)device->MmioBase;
    uint32_t *dst;
    uint32_t *src;
    uint32_t *exp = NULL;
    uint32_t *tmp = NULL;
    uint32_t x, y, i, mism, latency = 0, maxlat = 0;
    uint64_t freq, t0, t1;
    uint32_t rc = 0;
    uint32_t wraps_start;

    if (device == NULL || io == NULL || size < sizeof(gma900_blt_escape) ||
        io->size != sizeof(gma900_blt_escape)) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlZeroMemory(io, sizeof(*io));
    io->size = (uint32_t)sizeof(*io);
    io->op = GMA900_RING_ESCAPE_OP_BLT_TEST;
    io->status = GMA900_RING_ESCAPE_STATUS_NOT_READY;
    io->bench_frames = 200u;
    io->bench_bytes = GMA900_BLT_TEST_SIZE;

    if (device->MmioBase != NULL) {
        io->head = mmio[GMA900_PRB0_HEAD >> 2];
        io->tail = mmio[GMA900_PRB0_TAIL >> 2];
        io->ctl = mmio[GMA900_PRB0_CTL >> 2];
        io->start = mmio[GMA900_PRB0_START >> 2];
        io->ipehr = mmio[GMA900_IPEHR >> 2];
        io->ipeir = mmio[GMA900_IPEIR >> 2];
        io->instdone = mmio[GMA900_INSTDONE >> 2];
        io->acthd = mmio[GMA900_ACTHD >> 2];
        io->esr = mmio[GMA900_ESR >> 2];
        io->eir = mmio[GMA900_EIR >> 2];
    }
    if (r->enabled == 0u || r->started == 0u || r->src_buf == NULL ||
        r->dst_buf == NULL || r->hws == NULL || r->ring == NULL) {
        return STATUS_SUCCESS;
    }

    dst = (uint32_t *)r->dst_buf;
    src = (uint32_t *)r->src_buf;
    exp = (uint32_t *)ExAllocatePoolWithTag(NonPagedPool, GMA900_BLT_TEST_SIZE,
                                            GMA900_POOL_TAG);
    tmp = (uint32_t *)ExAllocatePoolWithTag(NonPagedPool, 100u * 80u * 4u,
                                            GMA900_POOL_TAG);
    if (exp == NULL || tmp == NULL) {
        rc = 1;
        goto out;
    }

    /* ---- test 1: XY_COLOR_BLT fill + sub-rectangle ---- */
    rc = blt_color(device, 0, 0, (int32_t)GMA900_BLT_TEST_W,
                   (int32_t)GMA900_BLT_TEST_H, 0x11223344u);
    if (rc == 0) {
        rc = blt_color(device, 37, 23, 189, 141, 0xAABBCCDDu);
    }
    if (rc != 0) {
        goto out;
    }
    blt_barrier();
    mism = 0;
    for (y = 0; y < GMA900_BLT_TEST_H; y++) {
        for (x = 0; x < GMA900_BLT_TEST_W; x++) {
            uint32_t v = dst[y * GMA900_BLT_TEST_W + x];
            uint32_t in = (x >= 37u && x < 189u && y >= 23u && y < 141u);
            uint32_t want = in ? 0xAABBCCDDu : 0x11223344u;
            if (v != want) {
                mism++;
            }
        }
    }
    io->t1_mismatch = mism;
    io->t1_pixels = GMA900_BLT_TEST_W * GMA900_BLT_TEST_H;

    /* ---- test 2: XY_SRC_COPY_BLT with a unique pattern ---- */
    for (y = 0; y < GMA900_BLT_TEST_H; y++) {
        for (x = 0; x < GMA900_BLT_TEST_W; x++) {
            src[y * GMA900_BLT_TEST_W + x] = blt_pattern(x, y);
        }
    }
    blt_barrier(); /* flush WC writes before the GPU reads src */
    rc = blt_copy(device, r->dst_gtt, 63, 41, 183, 131, r->src_gtt, 17, 29);
    if (rc != 0) {
        goto out;
    }
    blt_barrier();
    RtlCopyMemory(exp, dst, GMA900_BLT_TEST_SIZE);
    for (y = 41; y < 131u; y++) {
        for (x = 63; x < 183u; x++) {
            exp[y * GMA900_BLT_TEST_W + x] =
                blt_pattern(x - 63u + 17u, y - 41u + 29u);
        }
    }
    mism = 0;
    for (i = 0; i < GMA900_BLT_TEST_W * GMA900_BLT_TEST_H; i++) {
        if (dst[i] != exp[i]) {
            mism++;
        }
    }
    io->t2_mismatch = mism;
    io->t2_pixels = GMA900_BLT_TEST_W * GMA900_BLT_TEST_H;

    /* ---- test 3: overlapping dst -> dst copies, both directions ---- */
    /* right-down: (0,0) 100x80 -> (13,7) */
    rc = blt_copy(device, r->dst_gtt, 13, 7, 113, 87, r->dst_gtt, 0, 0);
    if (rc != 0) {
        goto out;
    }
    blt_barrier();
    {
        uint32_t ty, tx;
        for (ty = 0; ty < 80u; ty++) {
            for (tx = 0; tx < 100u; tx++) {
                tmp[ty * 100u + tx] = exp[ty * GMA900_BLT_TEST_W + tx];
            }
        }
        for (ty = 0; ty < 80u; ty++) {
            for (tx = 0; tx < 100u; tx++) {
                exp[(ty + 7u) * GMA900_BLT_TEST_W + (tx + 13u)] =
                    tmp[ty * 100u + tx];
            }
        }
    }
    mism = 0;
    for (i = 0; i < GMA900_BLT_TEST_W * GMA900_BLT_TEST_H; i++) {
        if (dst[i] != exp[i]) {
            mism++;
        }
    }
    io->t3_down_mismatch = mism;

    /* left-up: (20,20) 100x80 -> (5,9) */
    rc = blt_copy(device, r->dst_gtt, 5, 9, 105, 89, r->dst_gtt, 20, 20);
    if (rc != 0) {
        goto out;
    }
    blt_barrier();
    {
        uint32_t ty, tx;
        for (ty = 0; ty < 80u; ty++) {
            for (tx = 0; tx < 100u; tx++) {
                tmp[ty * 100u + tx] =
                    exp[(ty + 20u) * GMA900_BLT_TEST_W + (tx + 20u)];
            }
        }
        for (ty = 0; ty < 80u; ty++) {
            for (tx = 0; tx < 100u; tx++) {
                exp[(ty + 9u) * GMA900_BLT_TEST_W + (tx + 5u)] =
                    tmp[ty * 100u + tx];
            }
        }
    }
    mism = 0;
    for (i = 0; i < GMA900_BLT_TEST_W * GMA900_BLT_TEST_H; i++) {
        if (dst[i] != exp[i]) {
            mism++;
        }
    }
    io->t3_up_mismatch = mism;
    io->t3_pixels = GMA900_BLT_TEST_W * GMA900_BLT_TEST_H;

    /* ---- test 4: 1000 sequential BLT commands -> ring wrap-around ---- */
    wraps_start = r->wrap_count;
    io->t4_commands = 1000u;
    for (i = 0; i < 1000u; i++) {
        uint32_t irql;
        if (!blt_ring_reserve(device, 16, &irql)) {
            io->t4_commands = i;
            rc = 1;
            goto out;
        }
        /* small 4x4 dst <- src copy (32 bytes per command, 1000 commands =
         * 32000 bytes -> two ring revolutions through the 0x4000 boundary) */
        gma900_ring_emit_xy_src_copy_blt(r, GMA900_BLT_TEST_PITCH,
                                         (int32_t)(i & 0x3Fu),
                                         (int32_t)((i >> 6) & 0x3Fu),
                                         (int32_t)((i & 0x3Fu) + 4u),
                                         (int32_t)(((i >> 6) & 0x3Fu) + 4u),
                                         r->dst_gtt, (int32_t)(i & 0x3Fu),
                                         (int32_t)((i >> 6) & 0x3Fu),
                                         GMA900_BLT_TEST_PITCH, r->src_gtt);
        gma900_ring_write_tail(r);
        gma900_ring_unlock(r, irql);
    }
    io->t4_wraps = r->wrap_count - wraps_start;
    {
        uint32_t irql;
        if (!blt_ring_reserve(device, 12, &irql)) {
            rc = 1;
            goto out;
        }
        gma900_ring_emit_mi_flush(r);
        gma900_ring_emit_mi_store_data_index(r, GMA900_HWS_SEQNO_OFFSET,
                                             ++r->seqno);
        gma900_ring_emit_mi_user_interrupt(r);
        gma900_ring_write_tail(r);
        /* wait outside the lock */
        {
            uint32_t seqno = r->seqno;
            gma900_ring_unlock(r, irql);
            if (blt_wait_seqno(r, seqno, 10000u, &latency) != 0u) {
                rc = 1;
                goto out;
            }
        }
    }
    /* final control BLT: repaint the whole surface and verify it pixel by
     * pixel (the BLT engine must still be alive after the wrap-around) */
    rc = blt_color(device, 0, 0, (int32_t)GMA900_BLT_TEST_W,
                   (int32_t)GMA900_BLT_TEST_H, 0x55AA55AAu);
    if (rc == 0) {
        rc = blt_color(device, 10, 20, 100, 120, 0xDEADBEEFu);
    }
    if (rc != 0) {
        goto out;
    }
    blt_barrier();
    mism = 0;
    for (y = 0; y < GMA900_BLT_TEST_H; y++) {
        for (x = 0; x < GMA900_BLT_TEST_W; x++) {
            uint32_t want = 0x55AA55AAu;
            if (x >= 10u && x < 100u && y >= 20u && y < 120u) {
                want = 0xDEADBEEFu;
            }
            if (dst[y * GMA900_BLT_TEST_W + x] != want) {
                mism++;
            }
        }
    }
    io->t4_mismatch = mism;
    io->t4_pixels = GMA900_BLT_TEST_W * GMA900_BLT_TEST_H;

    /* ---- test 5: benchmark (200 x 256x256x4 = 50 MiB) ---- */
    freq = blt_qpc_freq();
    io->bench_frames = 200u;
    io->bench_bytes = GMA900_BLT_TEST_SIZE;

    /* HW batch: 10 chunks x 20 copies.  Each chunk reserves the whole chunk
     * (20 x XY_SRC_COPY_BLT = 160 DW) + commit + wrap padding under ONE
     * spinlock, emits the copies, writes PRB0_TAIL once via the commit. */
    t0 = blt_qpc();
    for (i = 0; i < 10u; i++) {
        uint32_t irql, commit_us = 0;
        uint32_t j;
        if (!blt_ring_reserve(device, 20u * 8u + 16u, &irql)) {
            rc = 1;
            goto out;
        }
        for (j = 0; j < 20u; j++) {
            gma900_ring_emit_xy_src_copy_blt(
                r, GMA900_BLT_TEST_PITCH, 0, 0,
                (int32_t)GMA900_BLT_TEST_W, (int32_t)GMA900_BLT_TEST_H,
                r->dst_gtt, 0, 0, GMA900_BLT_TEST_PITCH, r->src_gtt);
        }
        rc = blt_commit(device, irql, &commit_us);
        if (rc != 0) {
            goto out;
        }
        if (commit_us > maxlat) {
            maxlat = commit_us;
        }
    }
    t1 = blt_qpc();
    io->bench_hw_batch_us = blt_us(t1 - t0, freq);

    /* HW single: 200 copies, each with its own flush + seqno + wait */
    t0 = blt_qpc();
    for (i = 0; i < 200u; i++) {
        uint32_t irql;
        if (!blt_ring_reserve(device, 24u, &irql)) {
            rc = 1;
            goto out;
        }
        gma900_ring_emit_xy_src_copy_blt(r, GMA900_BLT_TEST_PITCH, 0, 0,
                                         (int32_t)GMA900_BLT_TEST_W,
                                         (int32_t)GMA900_BLT_TEST_H, r->dst_gtt,
                                         0, 0, GMA900_BLT_TEST_PITCH,
                                         r->src_gtt);
        rc = blt_commit(device, irql, &latency);
        if (rc != 0) {
            goto out;
        }
        if (latency > maxlat) {
            maxlat = latency;
        }
    }
    t1 = blt_qpc();
    io->bench_hw_single_us = blt_us(t1 - t0, freq);

    /* CPU memcpy of the same volume: 200 x 256 KiB from src to dst */
    blt_barrier();
    t0 = blt_qpc();
    for (i = 0; i < 200u; i++) {
        RtlCopyMemory(r->dst_buf, r->src_buf, GMA900_BLT_TEST_SIZE);
    }
    blt_barrier();
    t1 = blt_qpc();
    io->bench_cpu_us = blt_us(t1 - t0, freq);
    io->max_latency_us = maxlat;

out:
    if (exp != NULL) {
        ExFreePoolWithTag(exp, GMA900_POOL_TAG);
    }
    if (tmp != NULL) {
        ExFreePoolWithTag(tmp, GMA900_POOL_TAG);
    }

    if (device->MmioBase != NULL) {
        io->head = mmio[GMA900_PRB0_HEAD >> 2];
        io->tail = mmio[GMA900_PRB0_TAIL >> 2];
        io->ctl = mmio[GMA900_PRB0_CTL >> 2];
        io->start = mmio[GMA900_PRB0_START >> 2];
        io->ipehr = mmio[GMA900_IPEHR >> 2];
        io->ipeir = mmio[GMA900_IPEIR >> 2];
        io->instdone = mmio[GMA900_INSTDONE >> 2];
        io->acthd = mmio[GMA900_ACTHD >> 2];
        io->esr = mmio[GMA900_ESR >> 2];
        io->eir = mmio[GMA900_EIR >> 2];
    }
    io->seqno = r->seqno;
    io->hws = r->hws != NULL
                  ? *(volatile uint32_t *)(r->hws + GMA900_HWS_SEQNO_OFFSET)
                  : 0;
    io->irq = r->user_irq_count;
    io->ready = r->ready;
    io->wraps_total = r->wrap_count;
    io->status = rc;
    return STATUS_SUCCESS;
}

#endif /* !GMA900_RING_HOST */
