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
    head = gma900_ring_head(r);
    if (head >= size) {
        head %= size;
    }
    used = (r->tail - head) & (size - 1u);
    if (used >= size) {
        return 0;
    }
    /* keep one QWORD (8 bytes) of slack so that an odd dword packet can
     * always be padded with MI_NOOP before the tail is published */
    if (size - used <= 8u) {
        return 0;
    }
    return size - used - 8u;
}

int gma900_ring_begin(gma900_ring *r, uint32_t dwords)
{
    uint32_t need = dwords * 4u + 8u; /* + alignment slack */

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
    /* The ring memory may be write-combined; an mfence + a read-back of the
     * tail register (posted PCI write ordering to the same device) makes the
     * command bytes visible before the GPU sees the new tail. */
    __asm__ __volatile__("mfence" ::: "memory");
    r->mmio[GMA900_PRB0_TAIL >> 2] = r->tail;
    (void)r->mmio[GMA900_PRB0_TAIL >> 2];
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
    gma900_ring_put(r, GMA900_MI_STORE_DATA_INDEX);
    gma900_ring_put(r, hws_offset & ~3u);
    gma900_ring_put(r, value);
    return 3;
}

/* XY_COLOR_BLT: 6 DWORDs - header, br13 (pitch/depth/ROP), x1y1, x2y2,
 * destination base, colour. */
void gma900_ring_emit_xy_color_blt(gma900_ring *r, uint32_t dst_pitch,
                                   int32_t x1, int32_t y1, int32_t x2,
                                   int32_t y2, uint32_t dst_base,
                                   uint32_t color)
{
    if (r == NULL) {
        return;
    }
    gma900_ring_put(r, GMA900_XY_COLOR_BLT_CMD | GMA900_BLT_WRITE_ALPHA |
                           GMA900_BLT_WRITE_RGB);
    gma900_ring_put(r, GMA900_BLT_DEPTH_32BPP |
                           ((uint32_t)GMA900_BLT_ROP_COPY << 16) |
                           (dst_pitch & 0xFFFFu));
    gma900_ring_put(r, ((uint32_t)(y1 & 0xFFFF) << 16) |
                           (uint32_t)(x1 & 0xFFFF));
    gma900_ring_put(r, ((uint32_t)(y2 & 0xFFFF) << 16) |
                           (uint32_t)(x2 & 0xFFFF));
    gma900_ring_put(r, dst_base);
    gma900_ring_put(r, color);
}

/* XY_SRC_COPY_BLT: 8 DWORDs - header, dst br13, dst x/y, w/h, dst base,
 * src br13, src x/y, src base. */
void gma900_ring_emit_xy_src_copy_blt(gma900_ring *r, uint32_t dst_pitch,
                                      int32_t dst_x, int32_t dst_y, int32_t w,
                                      int32_t h, uint32_t dst_base,
                                      int32_t src_x, int32_t src_y,
                                      uint32_t src_base, uint32_t src_pitch)
{
    if (r == NULL) {
        return;
    }
    gma900_ring_put(r, GMA900_XY_SRC_COPY_BLT_CMD | GMA900_BLT_WRITE_ALPHA |
                           GMA900_BLT_WRITE_RGB);
    gma900_ring_put(r, GMA900_BLT_DEPTH_32BPP |
                           ((uint32_t)GMA900_BLT_ROP_COPY << 16) |
                           (dst_pitch & 0xFFFFu));
    gma900_ring_put(r, ((uint32_t)(dst_y & 0xFFFF) << 16) |
                           (uint32_t)(dst_x & 0xFFFF));
    gma900_ring_put(r, ((uint32_t)(h & 0xFFFF) << 16) |
                           (uint32_t)(w & 0xFFFF));
    gma900_ring_put(r, dst_base);
    gma900_ring_put(r, GMA900_BLT_DEPTH_32BPP |
                           ((uint32_t)GMA900_BLT_ROP_COPY << 16) |
                           (src_pitch & 0xFFFFu));
    gma900_ring_put(r, ((uint32_t)(src_y & 0xFFFF) << 16) |
                           (uint32_t)(src_x & 0xFFFF));
    gma900_ring_put(r, src_base);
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
    if (!gma900_ring_begin(r, 8)) {
        r->last_status = GMA900_RING_ESCAPE_STATUS_NO_SPACE;
        return r->last_status;
    }
    seqno = ++r->seqno;
    gma900_ring_emit_mi_flush(r);
    gma900_ring_emit_mi_store_data_index(r, GMA900_HWS_SEQNO_OFFSET, seqno);
    gma900_ring_emit_mi_user_interrupt(r);
    gma900_ring_write_tail(r);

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
        GMA900_HWS_SIZE, lowest, highest, boundary, MmCached);
    if (r->hws == NULL) {
        DbgPrint("gma900: ring: HWS allocation failed\n");
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto fail;
    }
    RtlZeroMemory(r->hws, GMA900_HWS_SIZE);
    r->hws_phys = (uint32_t)MmGetPhysicalAddress(r->hws).QuadPart;

    /* PRB0: 4 pages (16 KiB), physically contiguous, write-combined */
    r->ring = (uint8_t *)MmAllocateContiguousMemorySpecifyCache(
        GMA900_RING_SIZE, lowest, highest, boundary, MmWriteCombined);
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
    r->enabled = 1;
    r->size = GMA900_RING_SIZE;
    r->tail = 0;
    r->seqno = 0;
    r->completed_seqno = 0;
    r->user_irq_count = 0;
    r->started = 0;
    r->ready = 0;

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

/* DxgkDdiEscape handler for gma900-diag.exe --test-ring.  Returns the ring
 * state and (op = TEST) runs one self-test at PASSIVE_LEVEL. */
NTSTATUS gma900_ring_escape_io(GMA900_DEVICE *device, PVOID private_data,
                               ULONG size)
{
    gma900_ring_escape *io;
    gma900_ring *r;
    volatile uint32_t *mmio;
    uint32_t before_status;

    if (device == NULL || private_data == NULL ||
        size < sizeof(gma900_ring_escape)) {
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

#endif /* !GMA900_RING_HOST */
