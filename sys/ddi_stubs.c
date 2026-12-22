/*
 * sys/ddi_stubs.c - the DDIs dxgkrnl requires to be non-NULL, plus the first
 * VidPN entry points.
 *
 * Windows 7's dxgkrnl!DxgkInitialize (dxgkrnl.sys 6.1.7601, checked in the
 * binary) validates:
 *
 *   Version >= 0x104E, and these table slots non-NULL:
 *     AddDevice(0x04) StartDevice(0x08) StopDevice(0x0C) RemoveDevice(0x10)
 *     DispatchIoRequest(0x14) InterruptRoutine(0x18) DpcRoutine(0x1C)
 *     QueryChildRelations(0x20) QueryChildStatus(0x24)
 *     QueryDeviceDescriptor(0x28) SetPowerState(0x2C)
 *     ResetDevice(0x34) Unload(0x38)
 *
 * A NULL in any of them makes it return STATUS_REVISION_MISMATCH (0xC0000059)
 * regardless of the version - which is exactly what we observed with 0x2005,
 * 0x1053 and 0x1052.
 *
 * The five missing slots are filled here with stubs.  The remaining stubs
 * (QueryAdapterInfo, VidPN) return failure instead of being NULL so that
 * dxgkrnl fails the mode enumeration gracefully rather than calling a NULL
 * pointer.
 */
#include "driver.h"
#include "../core/format.h"
#include "../core/gma900_cmd.h"
#include "../core/regs.h"
#include <stddef.h>

static ULONG gma900_present_flip_cnt;
static ULONG gma900_setaddr_flip_cnt;

/* ------------------------------------------------------------------ */
/* WDDM 1.1 x86 ABI mirrors + compile-time checks (preview.63)        */
/* ------------------------------------------------------------------ */
/*
 * DXGKARGCB_NOTIFY_INTERRUPT_DATA contains CrtcVsync.PhysicalAddress
 * (PHYSICAL_ADDRESS = LARGE_INTEGER, 8-byte aligned) in its union, so on
 * x86 the union is 8-byte aligned: after InterruptType (+0x00) there are
 * 4 bytes of padding and the union starts at +0x08.  preview.62 wrote
 * SubmissionFenceId to +0x04; dxgkrnl then read fence 0 from +0x08 and
 * timed out anyway (0x116).  dmp62.dmp trace: submitCommand fence=1 then
 * dpc, then TDR.
 */
typedef struct _GMA900_ABI_NOTIFY_DATA {
    ULONG InterruptType; /* 0x00 */
    ULONG Pad0;          /* 0x04 */
    union {
        struct {
            ULONG SubmissionFenceId; /* 0x08 */
            ULONG NodeOrdinal;       /* 0x0C */
            ULONG EngineOrdinal;     /* 0x10 */
        } DmaCompleted;
        struct {
            ULONG PreemptionFenceId;    /* 0x08 */
            ULONG LastCompletedFenceId; /* 0x0C */
            ULONG NodeOrdinal;          /* 0x10 */
            ULONG EngineOrdinal;        /* 0x14 */
        } DmaPreempted;
        struct {
            ULONG FaultedFenceId; /* 0x08 */
            ULONG Status;         /* 0x0C */
            ULONG NodeOrdinal;    /* 0x10 */
            ULONG EngineOrdinal;  /* 0x14 */
        } DmaFaulted;
        struct {
            ULONG VidPnTargetId;               /* 0x08 */
            ULONG Pad;                         /* 0x0C */
            unsigned long long PhysicalAddress; /* 0x10 */
            ULONG PhysicalAdapterMask;         /* 0x18 */
        } CrtcVsync;
        struct {
            ULONG Reserved[16];
        } Reserved;
    } u;          /* 0x08 */
    ULONG Flags;  /* 0x48 */
} GMA900_ABI_NOTIFY_DATA;

typedef struct _GMA900_ABI_SUBMITCOMMAND {
    ULONG hDevice;                               /* 0x00 */
    ULONG DmaBufferSegmentId;                    /* 0x04 */
    unsigned long long DmaBufferPhysicalAddress; /* 0x08 */
    ULONG DmaBufferSize;                         /* 0x10 */
    ULONG SubmissionStartOffset;                 /* 0x14 */
    ULONG EndOffset;                             /* 0x18 */
    ULONG pDmaBufferPrivateData;                 /* 0x1C */
    ULONG DmaBufferPrivateDataSize;              /* 0x20 */
    ULONG PrivDataSubStart;                      /* 0x24 */
    ULONG PrivDataSubEnd;                        /* 0x28 */
    ULONG SubmissionFenceId;                     /* 0x2C */
    ULONG VidPnSourceId;                         /* 0x30 */
    ULONG FlipInterval;                          /* 0x34 */
    ULONG Flags;                                 /* 0x38 */
    ULONG EngineOrdinal;                         /* 0x3C */
    ULONG DmaBufferVirtualAddress;               /* 0x40 */
} GMA900_ABI_SUBMITCOMMAND;

typedef struct _GMA900_ABI_SEGMENTDESCRIPTOR {
    unsigned long long BaseAddress;          /* 0x00 */
    unsigned long long CpuTranslatedAddress; /* 0x08 */
    ULONG Size;                              /* 0x10 */
    ULONG NbOfBanks;                         /* 0x14 */
    void *pBankRangeTable;                   /* 0x18 */
    ULONG CommitLimit;                       /* 0x1C */
    ULONG Flags;                             /* 0x20 */
} GMA900_ABI_SEGMENTDESCRIPTOR;

typedef struct _GMA900_ABI_DRIVERCAPS {
    unsigned long long HighestAcceptableAddress; /* 0x00 */
    ULONG MaxAllocationListSlotId;               /* 0x08 */
    ULONG ApertureSegmentCommitLimit;            /* 0x0C */
    ULONG MaxPointerWidth;                       /* 0x10 */
    ULONG MaxPointerHeight;                      /* 0x14 */
    ULONG PointerCaps;                           /* 0x18 */
    ULONG InterruptMessageNumber;                /* 0x1C */
    ULONG NumberOfSwizzlingRanges;               /* 0x20 */
    ULONG MaxOverlays;                           /* 0x24 */
    ULONG GammaRampCaps;                         /* 0x28 */
    ULONG PresentationCaps;                      /* 0x2C */
    ULONG MaxQueuedFlipOnVSync;                  /* 0x30 */
    ULONG FlipCaps;                              /* 0x34 */
    ULONG SchedulingCaps;                        /* 0x38 */
    ULONG MemoryManagementCaps;                  /* 0x3C */
    ULONG GpuEngineTopology;                     /* 0x40 */
    ULONG WDDMVersionHeader;                     /* 0x44 (WDK 7.1 header) */
    ULONG VirtualAddressCaps[7];                 /* 0x48..0x63 */
    ULONG DmaBufferCaps[40];                     /* 0x64..0x103 */
} GMA900_ABI_DRIVERCAPS;

/* preview.65: aperture segment = BAR2 window minus the reserved stolen area */
static ULONG gma900_aperture_stolen(GMA900_DEVICE *device)
{
    if (device != NULL && device->StolenSize != 0) {
        return device->StolenSize;
    }
    return GMA900_STOLEN_SIZE;
}

static ULONG gma900_aperture_size(GMA900_DEVICE *device)
{
    unsigned long long bar2 = 0;
    ULONG stolen = gma900_aperture_stolen(device);
    /* preview.113/114: the top of the GTT is reserved for the KMD ring
     * (16 KiB at 0x0FFFC000) and the two BLT scratch surfaces (2 x 256 KiB
     * at 0x0FF7C000 / 0x0FFBC000); the WDDM segment stops short of them so
     * a WDDM allocation can never alias those pages. */
    ULONG reserve = GMA900_RING_RESERVE;

    if (device != NULL) {
        bar2 = device->bars.bar[2].size;
    }
    if (bar2 == 0) {
        bar2 = 0x10000000ULL; /* fallback: 256 MiB */
    }
    if (bar2 <= (unsigned long long)stolen + reserve) {
        return 0;
    }
    return (ULONG)(bar2 - stolen - reserve);
}

typedef struct _GMA900_ALLOC {
    ULONG Magic;
    ULONG Width;
    ULONG Height;
    ULONG Format;
    ULONG Pitch;
    ULONG Size;
    ULONG Type;          /* 1 primary, 2 shadow, 3 staging, 4 GDI */
    /* preview.65: aperture/GTT state from BuildPagingBuffer MAP/UNMAP */
    ULONG Mapped;
    ULONG SegmentId;
    ULONG OffsetInPages;
    ULONG NumberOfPages;
    ULONG MdlOffset;
    ULONG pMdl;
    ULONG GttPage;       /* stolen_pages + OffsetInPages */
    ULONG Va;            /* system VA of the MDL (mapped at MAP, PASSIVE) */
    ULONG VaValid;
} GMA900_ALLOC;

#define GMA900_ALLOC_MAGIC 0x434F4C41u /* 'ALOC' */
#define GMA900_ALLOC_TRACK_MAX 512
static GMA900_ALLOC *gma900_allocs[GMA900_ALLOC_TRACK_MAX];

#if defined(__i386__)
_Static_assert(offsetof(GMA900_ABI_NOTIFY_DATA, u.DmaCompleted.SubmissionFenceId) == 0x08,
               "DmaCompleted.SubmissionFenceId must be at +0x08");
_Static_assert(offsetof(GMA900_ABI_NOTIFY_DATA, u.DmaCompleted.NodeOrdinal) == 0x0C,
               "DmaCompleted.NodeOrdinal must be at +0x0C");
_Static_assert(offsetof(GMA900_ABI_NOTIFY_DATA, u.DmaCompleted.EngineOrdinal) == 0x10,
               "DmaCompleted.EngineOrdinal must be at +0x10");
_Static_assert(offsetof(GMA900_ABI_NOTIFY_DATA, u.DmaPreempted.PreemptionFenceId) == 0x08,
               "DmaPreempted.PreemptionFenceId must be at +0x08");
_Static_assert(offsetof(GMA900_ABI_NOTIFY_DATA, u.DmaPreempted.LastCompletedFenceId) == 0x0C,
               "DmaPreempted.LastCompletedFenceId must be at +0x0C");
_Static_assert(offsetof(GMA900_ABI_NOTIFY_DATA, u.CrtcVsync.VidPnTargetId) == 0x08,
               "CrtcVsync.VidPnTargetId must be at +0x08");
_Static_assert(offsetof(GMA900_ABI_NOTIFY_DATA, u.CrtcVsync.PhysicalAddress) == 0x10,
               "CrtcVsync.PhysicalAddress must be at +0x10");
_Static_assert(offsetof(GMA900_ABI_NOTIFY_DATA, u.CrtcVsync.PhysicalAdapterMask) == 0x18,
               "CrtcVsync.PhysicalAdapterMask must be at +0x18");
_Static_assert(offsetof(GMA900_ABI_NOTIFY_DATA, u.DmaPreempted.NodeOrdinal) == 0x10,
               "DmaPreempted.NodeOrdinal must be at +0x10");
_Static_assert(offsetof(GMA900_ABI_NOTIFY_DATA, u.DmaPreempted.EngineOrdinal) == 0x14,
               "DmaPreempted.EngineOrdinal must be at +0x14");
_Static_assert(offsetof(GMA900_ABI_SUBMITCOMMAND, DmaBufferPhysicalAddress) == 0x08,
               "SubmitCommand.DmaBufferPhysicalAddress must be at +0x08");
_Static_assert(offsetof(GMA900_ABI_SUBMITCOMMAND, SubmissionFenceId) == 0x2C,
               "SubmitCommand.SubmissionFenceId must be at +0x2C");
_Static_assert(offsetof(GMA900_ABI_SEGMENTDESCRIPTOR, CpuTranslatedAddress) == 0x08,
               "SegmentDescriptor.CpuTranslatedAddress must be at +0x08");
_Static_assert(offsetof(GMA900_ABI_SEGMENTDESCRIPTOR, Size) == 0x10,
               "SegmentDescriptor.Size must be at +0x10");
_Static_assert(offsetof(GMA900_ABI_SEGMENTDESCRIPTOR, CommitLimit) == 0x1C,
               "SegmentDescriptor.CommitLimit must be at +0x1C");
_Static_assert(offsetof(GMA900_ABI_SEGMENTDESCRIPTOR, Flags) == 0x20,
               "SegmentDescriptor.Flags must be at +0x20");
_Static_assert(offsetof(GMA900_ABI_DRIVERCAPS, MaxAllocationListSlotId) == 0x08,
               "DriverCaps.MaxAllocationListSlotId must be at +0x08");
_Static_assert(offsetof(GMA900_ABI_DRIVERCAPS, ApertureSegmentCommitLimit) == 0x0C,
               "DriverCaps.ApertureSegmentCommitLimit must be at +0x0C");
_Static_assert(offsetof(GMA900_ABI_DRIVERCAPS, MaxOverlays) == 0x24,
               "DriverCaps.MaxOverlays must be at +0x24");
_Static_assert(offsetof(GMA900_ABI_DRIVERCAPS, MaxPointerWidth) == 0x10,
               "DriverCaps.MaxPointerWidth must be at +0x10");
_Static_assert(offsetof(GMA900_ABI_DRIVERCAPS, MaxPointerHeight) == 0x14,
               "DriverCaps.MaxPointerHeight must be at +0x14");
_Static_assert(offsetof(GMA900_ABI_DRIVERCAPS, PointerCaps) == 0x18,
               "DriverCaps.PointerCaps must be at +0x18");
_Static_assert(offsetof(GMA900_ABI_DRIVERCAPS, FlipCaps) == 0x34,
               "DriverCaps.FlipCaps must be at +0x34");
#endif /* __i386__ (the offsets above are x86-specific) */

/* --- required at DxgkInitialize time ----------------------------------- */

NTSTATUS NTAPI DxgkDdiDispatchIoRequest(PVOID hAdapter, ULONG VidPnSourceId,
                                        PVOID pVideoRequestPacket)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(VidPnSourceId);
    UNREFERENCED_PARAMETER(pVideoRequestPacket);
    gma900_mark_stage("dispatch-io", VidPnSourceId);
    return STATUS_NOT_SUPPORTED;
}

BOOLEAN NTAPI DxgkDdiInterruptRoutine(PVOID hAdapter, ULONG MessageNumber)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG iir, ps, event_bit, pipestat_reg;
    GMA900_ABI_NOTIFY_DATA notify;

    UNREFERENCED_PARAMETER(MessageNumber);
    if (device == NULL || device->MmioBase == NULL) {
        return FALSE;
    }
    /* DIRQL: no DbgPrint / registry here.  Pipe B (LVDS) VBlank event:
     * I915_DISPLAY_PIPE_B_EVENT_INTERRUPT = bit 5 (0x20); pipe A = bit 4. */
    event_bit = (device->PipeIndex == 1u) ? 0x20u : 0x10u;
    pipestat_reg = (device->PipeIndex == 1u) ? 0x71024u : 0x70024u;
    device->ring.isr_calls++;
    {
        volatile ULONG *mmio = (volatile ULONG *)device->MmioBase;
        iir = mmio[0x020A4u / 4];
        if ((iir & (event_bit | GMA900_I915_USER_INTERRUPT)) == 0u) {
            return FALSE; /* not ours: shared IRQ line */
        }
        /* preview.113: MI_USER_INTERRUPT from the PRB0 ring (Stage 4).
         * Ack it (IIR W1C), latch the HWS seqno and let the DPC run. */
        if ((iir & GMA900_I915_USER_INTERRUPT) != 0u) {
            gma900_ring_isr(&device->ring, iir);
            /* preview.117 (DIRQL): report the WDDM fence from HWS[0x84] only
             * when it is genuinely newer than the last notified fence and
             * not newer than the fence written to the ring */
            if (device->ring.hws != NULL) {
                ULONG done_fence = *(volatile ULONG *)((PUCHAR)device->ring.hws +
                                                       GMA900_HWS_WDDM_FENCE_OFF);
                ULONG last_notified = device->wddm_last_notified_fence;
                ULONG last_hw = device->wddm_last_hw_fence;
                if (gma900_wddm_fence_can_notify(done_fence, last_notified,
                                                 last_hw)) {
                    device->wddm_last_notified_fence = done_fence;
                    device->wddm_async_completed_irq++;
                    RtlZeroMemory(&notify, sizeof(notify));
                    notify.InterruptType = 1; /* DXGK_INTERRUPT_DMA_COMPLETED */
                    notify.u.DmaCompleted.SubmissionFenceId = done_fence;
                    notify.u.DmaCompleted.NodeOrdinal = 0;
                    notify.u.DmaCompleted.EngineOrdinal = 0;
                    if (device->Interface.DxgkCbNotifyInterrupt != NULL) {
                        ((VOID (NTAPI *)(HANDLE, PVOID))
                             device->Interface.DxgkCbNotifyInterrupt)(
                            device->DxgkDeviceHandle, &notify);
                    }
                    if (device->Interface.DxgkCbQueueDpc != NULL) {
                        ((VOID (NTAPI *)(HANDLE))device->Interface.DxgkCbQueueDpc)(
                            device->DxgkDeviceHandle);
                    }
                }
            }
            if ((iir & event_bit) == 0u) {
                return TRUE; /* user interrupt only */
            }
        }
        if ((iir & event_bit) == 0u) {
            return TRUE;
        }
        ps = mmio[pipestat_reg / 4];
        /* preview.77: even if the VBlank bit is not the one that fired (FIFO
         * underrun or another pipe status), clear ALL status bits and the
         * IIR bit - a level-triggered PCI line would otherwise re-enter the
         * ISR forever.  Writing the value back is W1C for [15:0]; the enable
         * bits in [31:16] are preserved. */
        mmio[pipestat_reg / 4] = ps;
        mmio[0x020A4u / 4] = event_bit; /* IIR W1C */
        (void)mmio[0x020A4u / 4];       /* posting readback */
        if ((ps & 0x2u) == 0u) {
            return TRUE; /* acknowledged, no vblank event */
        }
    }
    device->VsyncCount++;
    RtlZeroMemory(&notify, sizeof(notify));
    notify.InterruptType = 3; /* DXGK_INTERRUPT_CRTC_VSYNC */
    notify.u.CrtcVsync.VidPnTargetId = 0; /* LVDS uid 0 */
    notify.u.CrtcVsync.PhysicalAddress = device->PrimaryOffset;
    notify.u.CrtcVsync.PhysicalAdapterMask = 0;
    if (device->Interface.DxgkCbNotifyInterrupt != NULL) {
        ((VOID (NTAPI *)(HANDLE, PVOID))device->Interface.DxgkCbNotifyInterrupt)(
            device->DxgkDeviceHandle, &notify);
    }
    if (device->Interface.DxgkCbQueueDpc != NULL) {
        ((VOID (NTAPI *)(HANDLE))device->Interface.DxgkCbQueueDpc)(
            device->DxgkDeviceHandle);
    }
    return TRUE;
}

typedef VOID (NTAPI *GMA900_CB_NOTIFY_DPC)(HANDLE hAdapter);

VOID NTAPI DxgkDdiDpcRoutine(PVOID hAdapter)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;

    gma900_milestone(GMA900_MS_DPC);
    gma900_trace_push(0, "dpc", 0);
    /* preview.62: WDDM 1.x closes the fence only after DxgkCbNotifyDpc is
     * called from the miniport DPC routine.  An empty DPC was the root cause
     * of the 0x116 TDR (audit 2026-12-17, confirmed against VirtualBox). */
    if (device != NULL && device->Interface.DxgkCbNotifyDpc != NULL) {
        ((GMA900_CB_NOTIFY_DPC)device->Interface.DxgkCbNotifyDpc)(
            device->DxgkDeviceHandle);
    }
}

NTSTATUS NTAPI DxgkDdiSetPowerState(PVOID hAdapter, ULONG DeviceUid,
                                    ULONG DevicePowerState, ULONG ActionType)
{
    gma900_milestone(GMA900_MS_SET_POWER);
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(DeviceUid);
    UNREFERENCED_PARAMETER(DevicePowerState);
    UNREFERENCED_PARAMETER(ActionType);
    gma900_mark_stage("set-power",
                      ((ULONG)DeviceUid << 8) | (ULONG)DevicePowerState);
    /* cold path (PASSIVE): dump the trace ring into the service key */
    gma900_trace_dump_registry();
    return STATUS_SUCCESS;
}

VOID NTAPI DxgkDdiResetDevice(PVOID hAdapter)
{
    UNREFERENCED_PARAMETER(hAdapter);
}

/* --- reached after StartDevice; not implemented yet -------------------- */

NTSTATUS NTAPI DxgkDdiQueryAdapterInfo(PVOID hAdapter, PVOID pQueryAdapterInfo)
{
    /*
     * WDK 7.1 DXGKARG_QUERYADAPTERINFO (d3dkmddi.h):
     *   Type (0), pInputData (4), InputDataSize (8), pOutputData (0xC),
     *   OutputDataSize (0x10).
     * dxgkrnl calls this with DXGKQAITYPE_DRIVERCAPS (1) right after
     * QueryChildRelations (dxgkrnl.sys FUN_00080d36) and fails the adapter
     * when it returns an error.
     */
    ULONG type;
    VOID *output;
    ULONG output_size;

    UNREFERENCED_PARAMETER(hAdapter);
    if (pQueryAdapterInfo == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    type = *(const ULONG *)((const char *)pQueryAdapterInfo + 0);
    output = *(VOID *const *)((const char *)pQueryAdapterInfo + 12);
    output_size = *(const ULONG *)((const char *)pQueryAdapterInfo + 16);
    gma900_milestone(GMA900_MS_QUERY_ADAPTER);
    gma900_mark_stage("query-adapter", type);

    if (type == 2 /* DXGKQAITYPE_QUERYSEGMENT */) {
        /*
         * Documented protocol (WDK "Initializing Use of Memory Segments"):
         * dxgkrnl calls DxgkDdiQueryAdapterInfo twice.
         *   1st call: DXGK_QUERYSEGMENTOUT.pSegmentDescriptor == NULL; the
         *             driver fills ONLY NbSegment with the number of
         *             DXGK_SEGMENT_DESCRIPTOR entries it needs.
         *   2nd call: pSegmentDescriptor points to an array of NbSegment
         *             descriptors allocated by dxgkrnl; the driver fills all
         *             of them plus PagingBufferSegmentId / PagingBufferSize /
         *             PagingBufferPrivateDataSize.
         * The driver must NOT allocate the descriptor array itself: a bogus
         * pointer there makes the video memory manager proceed with garbage
         * and the machine hangs at boot.
         *
         * WDK 7.1 structures (x86):
         *   DXGK_QUERYSEGMENTOUT: NbSegment(0), pSegmentDescriptor(4),
         *     PagingBufferSegmentId(8), PagingBufferSize(C),
         *     PagingBufferPrivateDataSize(0x10).
         *   DXGK_SEGMENTDESCRIPTOR (36 bytes): BaseAddress(0, 8),
         *     CpuTranslatedAddress(8, 8), Size(0x10), NbOfBanks(0x14),
         *     pBankRangeTable(0x18), CommitLimit(0x1C), Flags(0x20).
         * DXGK_SEGMENTFLAGS: Aperture 0x1, Agp 0x2, CpuVisible 0x4,
         *   UseBanking 0x8, CacheCoherent 0x10, PitchAlignment 0x20,
         *   PopulatedFromSystemMemory 0x40.
         */
        typedef struct _GMA900_QUERYSEGMENTOUT {
            ULONG NbSegment;
            VOID *pSegmentDescriptor;
            ULONG PagingBufferSegmentId;
            ULONG PagingBufferSize;
            ULONG PagingBufferPrivateDataSize;
        } GMA900_QUERYSEGMENTOUT;
        typedef struct _GMA900_SEGMENTDESCRIPTOR {
            unsigned long long BaseAddress;
            unsigned long long CpuTranslatedAddress;
            ULONG Size;
            ULONG NbOfBanks;
            VOID *pBankRangeTable;
            ULONG CommitLimit;
            ULONG Flags;
        } GMA900_SEGMENTDESCRIPTOR;
        GMA900_QUERYSEGMENTOUT *qs;
        GMA900_SEGMENTDESCRIPTOR *seg;

        if (output == NULL || output_size < sizeof(GMA900_QUERYSEGMENTOUT)) {
            return STATUS_INVALID_PARAMETER;
        }
        qs = (GMA900_QUERYSEGMENTOUT *)output;
        if (qs->pSegmentDescriptor == NULL) {
            /* First call: only the count. */
            qs->NbSegment = 1;
            return STATUS_SUCCESS;
        }
        /* Second call: dxgkrnl-provided descriptor array. */
        if (qs->NbSegment < 1) {
            qs->NbSegment = 1;
        }
        {
            GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
            unsigned long long bar2_base = 0;
            ULONG stolen = gma900_aperture_stolen(device);
            ULONG segsize = gma900_aperture_size(device);
            if (device != NULL) {
                bar2_base = device->bars.bar[2].base;
            }
            seg = (GMA900_SEGMENTDESCRIPTOR *)qs->pSegmentDescriptor;
            RtlZeroMemory(seg, sizeof(*seg));
            /* The framebuffer aperture (BAR2 / GMADR), aperture with a
             * CPU-visible mapping, no AGP, no banking.  Segment ids are
             * 1-based: this descriptor is segment 1.
             * preview.65: the first 8 MiB of the aperture are reserved for
             * BIOS stolen memory (the boot framebuffer) - dxgmms1 only sees
             * the rest; CpuTranslatedAddress points past the stolen area and
             * MAP/UNMAP/SetVidPnSourceAddress add stolen_pages back. */
            seg->BaseAddress = 0;
            seg->CpuTranslatedAddress = bar2_base + stolen;
            seg->Size = segsize;
            seg->CommitLimit = segsize;
            seg->Flags = 0x00000005UL; /* Aperture | CpuVisible */
            gma900_mark_value("Gma900SegBaseHi", (ULONG)(bar2_base >> 32));
            gma900_mark_value("Gma900SegBaseLo", (ULONG)(bar2_base + stolen));
            gma900_mark_value("Gma900SegCommit", seg->CommitLimit);
        }
        qs->PagingBufferSegmentId = 0;
        qs->PagingBufferSize = 0x10000;
        qs->PagingBufferPrivateDataSize = 0;
        return STATUS_SUCCESS;
    }

    if (type == 1 /* DXGKQAITYPE_DRIVERCAPS */) {
        if (output == NULL || output_size < 8) {
            return STATUS_INVALID_PARAMETER;
        }
        RtlZeroMemory(output, output_size);
        /* HighestAcceptableAddress: GMA 900/GTT is 32-bit only (Gen4 added
         * bits [35:32] in PGTBL_ADDRESS_HI_MASK): LowPart 0xFFFFFFFF,
         * HighPart 0.  preview.62 (audit). */
        *(unsigned long *)output = 0xFFFFFFFFUL;
        *((unsigned long *)output + 1) = 0;
        /* MaxAllocationListSlotId must not be 0 for Present/Render lists.
         * Offsets from DXGK_DRIVERCAPS (WDK 7.1 x86): 0x08. */
        if (output_size >= 0x0C) {
            *(unsigned long *)((char *)output + 0x08) = 0xFFFFUL;
        }
        /* pointer caps: hardware cursor 64x64 (preview.73) - offsets from
         * DXGK_DRIVERCAPS: MaxPointerWidth 0x10, MaxPointerHeight 0x14,
         * PointerCaps 0x18 (Monochrome 1, Color 2). */
        if (output_size >= 0x1C) {
            *(unsigned long *)((char *)output + 0x10) = 64UL;
            *(unsigned long *)((char *)output + 0x14) = 64UL;
            *(unsigned long *)((char *)output + 0x18) = 3UL;
        }
        /* preview.94: DWM flip present needs MaxQueuedFlipOnVSync >= 1
         * (+0x30) and FlipCaps (+0x34) = FlipOnVSyncWithNoWait (0x1) |
         * FlipOnVSyncMmIo (0x2) | FlipImmediateMmIo (0x8). */
        if (output_size >= 0x38) {
            *(unsigned long *)((char *)output + 0x30) = 2UL;
            *(unsigned long *)((char *)output + 0x34) = 0x0BUL;
        }
        /* ApertureSegmentCommitLimit (+0x0C): must be non-zero when an
         * aperture segment is reported - the size of that segment. */
        if (output_size >= 0x10) {
            GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
            *(unsigned long *)((char *)output + 0x0C) =
                gma900_aperture_size(device);
        }
        /*
         * WDDMVersion.  dxgkrnl (FUN_0006bcde) reads the dword at offset
         * 0x148 of the DXGK_DRIVERCAPS buffer (this+0x4c0) and requires it
         * to be 0x1000 (DXGKDDI_WDDMv1) or 0x2000 (DXGKDDI_WDDMv2); a zero
         * value fails the adapter start with STATUS_REVISION_MISMATCH right
         * after QueryAdapterInfo.  0x2000 makes dxgkrnl look up the WDDMv2
         * adapter interfaces (FUN_00012bb1/12b93), which Windows 7's
         * dxgkrnl does not expose: both return NULL and the start fails with
         * 0xC0000182.  A Windows 7 driver therefore reports 0x1000.
         */
        if (output_size >= 0x14C) {
            *(unsigned long *)((char *)output + 0x148) = 0x1000UL;
        }
        return STATUS_SUCCESS;
    }
    if (type == 0 /* DXGKQAITYPE_UMDRIVERPRIVATE */) {
        /* preview.80: D3D9Ex runtime queries this; zero the buffer */
        if (output != NULL && output_size > 0) {
            RtlZeroMemory(output, output_size);
        }
        return STATUS_SUCCESS;
    }
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS NTAPI DxgkDdiIsSupportedVidPn(PVOID hAdapter,
                                       PVOID pIsSupportedVidPn)
{
    gma900_milestone(GMA900_MS_IS_SUPPORTED);
    /*
     * WDK 7.1 DXGKARG_ISSUPPORTEDVIDPN: hDesiredVidPn (0), then
     * BOOLEAN IsVidPnSupported (4).  The DDI must return STATUS_SUCCESS and
     * report through the BOOLEAN; returning STATUS_NOT_SUPPORTED makes
     * dxgkrnl retry with another candidate VidPN forever (the boot hang
     * seen with preview.37).  Stage 1 accepts every VidPN: the committed
     * mode is not reprogrammed yet (DxgkDdiCommitVidPn ignores it).
     */
    UNREFERENCED_PARAMETER(hAdapter);
    if (pIsSupportedVidPn != NULL) {
        *(unsigned char *)((char *)pIsSupportedVidPn + 4) = 1;
    }
    gma900_mark_stage("is-supported-vidpn", 1);
    {
        static ULONG is_calls;
        is_calls++;
        gma900_mark_value("Gma900IsCalls", is_calls);
        gma900_mark_value("Gma900IsCaller",
                          (ULONG)(ULONG_PTR)__builtin_return_address(0));
        gma900_mark_value("Gma900IsDesired",
                          pIsSupportedVidPn != NULL
                              ? *(ULONG *)pIsSupportedVidPn
                              : 0);
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiRecommendFunctionalVidPn(PVOID hAdapter,
                                               PVOID pRecommendFunctionalVidPn)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pRecommendFunctionalVidPn);
    gma900_mark_stage("recommend-vidpn", 0);
    return STATUS_NOT_SUPPORTED;
}

static ULONG gma900_mmio_read(GMA900_DEVICE *device, ULONG reg)
{
    return *(volatile ULONG *)((PUCHAR)device->MmioBase + reg);
}

static void gma900_mmio_write(GMA900_DEVICE *device, ULONG reg, ULONG value)
{
    *(volatile ULONG *)((PUCHAR)device->MmioBase + reg) = value;
}

static const ULONG gma900_plane_regs[2][4] = {
    { GMA900_DSPACNTR, GMA900_DSPAADDR, GMA900_DSPASTRIDE, GMA900_DSPASIZE },
    { GMA900_DSPBCNTR, GMA900_DSPBADDR, GMA900_DSPBSTRIDE, GMA900_DSPBSIZE }
};

/* Which plane does the BIOS drive?  On 915GM LVDS is on pipe B; DSPxCNTR
 * bit 24 selects the pipe.  Prefer an enabled plane whose pipe select is B. */
static ULONG gma900_pick_plane(GMA900_DEVICE *device)
{
    ULONG ca = gma900_mmio_read(device, GMA900_DSPACNTR);
    ULONG cb = gma900_mmio_read(device, GMA900_DSPBCNTR);
    const ULONG en = 0x80000000u, selB = 0x01000000u;

    if ((cb & en) && ((cb & selB) || !(ca & en))) return 1;
    if (ca & en) return 0;
    if (cb & en) return 1;
    if (ca & selB) return 0;
    if (cb & selB) return 1;
    return 0;
}

NTSTATUS NTAPI DxgkDdiSetVidPnSourceAddress(PVOID hAdapter,
                                            PVOID pSetVidPnSourceAddress)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pSetVidPnSourceAddress;

    gma900_milestone(GMA900_MS_SET_ADDRESS);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_SETVIDPNSOURCEADDRESS x86: VidPnSourceId(0), PrimarySegment(4),
     * PrimaryAddress(8, 8 bytes), hAllocation(0x10), ContextCount(0x14),
     * Context[1+8](0x18..0x3B), Flags(0x3C). */
    gma900_mark_stage("set-source-address", a[2]);
    {
        ULONG sflags = a[0x11C / 4];
        gma900_sticky("src-arg-flags", sflags);
        if (sflags & (2u /* FlipImmediate */ | 4u /* FlipOnNextVSync */)) {
            gma900_setaddr_flip_cnt++;
            gma900_sticky("setaddr-flip-cnt", gma900_setaddr_flip_cnt);
        }
    }
    if (device == NULL || device->MmioBase == NULL) {
        return STATUS_SUCCESS;
    }
    {
        ULONG plane = gma900_pick_plane(device);
        const ULONG *r = gma900_plane_regs[plane];
        ULONG cntr = gma900_mmio_read(device, r[0]);
        ULONG vga = gma900_mmio_read(device, GMA900_VGACNTRL);
        ULONG gttaddr = device->StolenSize + a[2];
        GMA900_ALLOC *al = (GMA900_ALLOC *)(ULONG_PTR)a[4];
        ULONG pitch = 0x1000; /* 1024 * 4 default */
        ULONG w = 1024, h = 768;

        if (al != NULL && al->Magic == GMA900_ALLOC_MAGIC) {
            if (al->Pitch != 0) pitch = al->Pitch;
            if (al->Width != 0) w = al->Width;
            if (al->Height != 0) h = al->Height;
        }
        gma900_sticky("src-cntr-before", cntr);
        /* Disable the legacy VGA plane (VGACNTRL bit 31). */
        if ((vga & 0x80000000u) == 0) {
            gma900_mmio_write(device, GMA900_VGACNTRL, vga | 0x80000000u);
        }
        /* Gen3: write stride/position/size, then CNTR, then BASE last
         * (the arming write latches the new config on the next VBlank). */
        gma900_mmio_write(device, r[2], pitch);
        gma900_mmio_write(device, r[3], ((h - 1) << 16) | ((w - 1) & 0xFFFFu));
        cntr &= ~0x3C000000u;               /* clear pixel format bits [29:26] */
        cntr |= 0x80000000u;                /* DISPLAY_PLANE_ENABLE */
        cntr |= (6u << 26);                 /* 32bpp no alpha (A8R8G8B8) */
        gma900_mmio_write(device, r[0], cntr);
        gma900_mmio_write(device, r[1], gttaddr);

        device->PlaneIndex = plane;
        device->PipeIndex = (cntr & 0x01000000u) ? 1u : 0u;
        device->PrimaryOffset = a[2];
        device->PlaneGttAddr = gttaddr;
        device->PlanePitch = pitch;
        gma900_sticky("disp-plane", plane);
        gma900_sticky("disp-base", gttaddr);
        gma900_sticky("disp-cntr", cntr);
        gma900_sticky("disp-stride", pitch);
        gma900_sticky("disp-size", ((h - 1) << 16) | ((w - 1) & 0xFFFFu));
        gma900_sticky("src-arg-addr", a[2]);
        gma900_sticky("src-arg-seg", a[1]);
        gma900_sticky("src-arg-alloc", a[4]);
        gma900_sticky("src-arg-flags", a[0x11C / 4]); /* after Context[65] */
        gma900_sticky("src-arg-vga", vga);
        if (KeGetCurrentIrql() <= DISPATCH_LEVEL) {
            /* formatting is only safe below DIRQL (MMIO flip path calls
             * this DDI at DIRQL) */
            char t[40];
            gma900_snprintf(t, sizeof(t), "%ux%u", (unsigned)w, (unsigned)h);
            gma900_sticky_text("last-disp-size", t);
            gma900_snprintf(t, sizeof(t), "%x", (unsigned long)pitch);
            gma900_sticky_text("last-disp-stride", t);
        }
        gma900_trace_push(1, "disp-plane", plane);
        gma900_trace_push(1, "disp-base", gttaddr);
        gma900_trace_push(1, "disp-cntr", cntr);
        gma900_trace_push(1, "disp-stride", pitch);
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiSetVidPnSourceVisibility(PVOID hAdapter,
                                               PVOID pSetVidPnSourceVisibility)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pSetVidPnSourceVisibility;
    ULONG visible;

    gma900_milestone(GMA900_MS_SET_VISIBILITY);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_SETVIDPNSOURCEVISIBILITY: VidPnSourceId(0), BOOLEAN Visible(4) -
     * a 1-byte field; read the byte, not the dword. */
    visible = *(UCHAR *)((PUCHAR)a + 4);
    gma900_sticky("vis-first", visible);
    gma900_mark_stage("set-source-visibility", visible);
    if (device == NULL || device->MmioBase == NULL) {
        return STATUS_SUCCESS;
    }
    {
        ULONG plane = device->PlaneIndex;
        const ULONG *r = gma900_plane_regs[plane];
        ULONG cntr = gma900_mmio_read(device, r[0]);
        if (visible != 0) {
            cntr |= 0x80000000u;
        } else {
            cntr &= ~0x80000000u;
        }
        gma900_mmio_write(device, r[0], cntr);
        if (device->PlaneGttAddr != 0) {
            gma900_mmio_write(device, r[1], device->PlaneGttAddr);
        }
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiUpdateActiveVidPnPresentPath(
    PVOID hAdapter, PVOID pUpdateActiveVidPnPresentPath)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pUpdateActiveVidPnPresentPath);
    gma900_mark_stage("update-present-path", 0);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS NTAPI DxgkDdiRecommendMonitorModes(PVOID hAdapter,
                                            PVOID pRecommendMonitorModes)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pRecommendMonitorModes);
    gma900_mark_stage("recommend-monitor-modes", 0);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS NTAPI DxgkDdiRecommendVidPnTopology(PVOID hAdapter,
                                             PVOID pRecommendVidPnTopology)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pRecommendVidPnTopology);
    gma900_mark_stage("recommend-topology", 0);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS NTAPI DxgkDdiGetScanLine(PVOID hAdapter, PVOID pGetScanLine)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pGetScanLine;
    ULONG dsl = 0;
    ULONG h;

    gma900_milestone(GMA900_MS_GET_SCANLINE);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_GETSCANLINE x86: VidPnTargetId(0), BOOLEAN InVerticalBlank(4),
     * UINT ScanLine(8). */
    h = (device != NULL && device->CurHeight != 0) ? device->CurHeight : 768u;
    if (device != NULL && device->MmioBase != NULL) {
        volatile ULONG *mmio = (volatile ULONG *)device->MmioBase;
        ULONG reg = (device->PipeIndex == 1u) ? 0x71000u : 0x70000u;
        dsl = mmio[reg / 4] & 0xFFFu;
    }
    *(UCHAR *)((PUCHAR)a + 4) = (dsl >= h) ? 1 : 0;
    *(ULONG *)((PUCHAR)a + 8) = dsl;
    return STATUS_SUCCESS;
}

/*
 * ------------------------------------------------------------------------
 * DDIs dxgkrnl requires to be non-NULL during adapter initialisation
 * ------------------------------------------------------------------------
 *
 * After DxgkDdiStartDevice and DxgkDdiQueryChildRelations, dxgkrnl.sys 6.1
 * (FUN_0006bcde, reached via FUN_0006cd38) checks the KMD DDI table copy for
 * these slots; a NULL in any of them fails the start with
 * STATUS_REVISION_MISMATCH and the unwind path calls only DxgkDdiStopDevice.
 * None of these DDIs is called for display-only operation yet, so each is an
 * honest "not supported" stub; the pointer-shape/position/palette ones
 * succeed so the display path can use them later.
 *
 * Argument counts follow the WDK 7.1 (d3dkmddi.h) prototypes exactly: the
 * x86 __stdcall callee pops its arguments, so the count matters even when
 * the stub ignores them.
 */
#define GMA900_STUB_2(name)                                                  \
    NTSTATUS NTAPI name(PVOID a, PVOID b)                                    \
    {                                                                        \
        UNREFERENCED_PARAMETER(a);                                           \
        UNREFERENCED_PARAMETER(b);                                           \
        gma900_mark_stage("stub-" #name, 0);                                 \
        return STATUS_NOT_SUPPORTED;                                         \
    }

#define GMA900_STUB_2_OK(name)                                               \
    NTSTATUS NTAPI name(PVOID a, PVOID b)                                    \
    {                                                                        \
        UNREFERENCED_PARAMETER(a);                                           \
        UNREFERENCED_PARAMETER(b);                                           \
        gma900_mark_stage("stub-" #name, 0);                                 \
        return STATUS_SUCCESS;                                               \
    }

#define GMA900_STUB_1_OK(name)                                               \
    NTSTATUS NTAPI name(PVOID a)                                             \
    {                                                                        \
        UNREFERENCED_PARAMETER(a);                                           \
        gma900_mark_stage("stub-" #name, 0);                                 \
        return STATUS_SUCCESS;                                               \
    }

NTSTATUS NTAPI DxgkDdiCreateDevice(PVOID hAdapter, PVOID pCreateDevice)
{
    gma900_milestone(GMA900_MS_CREATE_DEVICE);
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pCreateDevice);
    /*
     * The OS hands us the runtime device handle in pCreateDevice->hDevice and
     * expects the driver to put its own device context there.  We do not
     * track per-device state in stage 1, so the handle is left untouched and
     * the call succeeds.  Returning NOT_SUPPORTED here made dxgkrnl retry the
     * whole cofunctional-mode-set walk after the target-mode frequencies were
     * fixed (preview.49 history: stub-DxgkDdiCreateDevice right after the
     * pinned modes).  hDevice stays the runtime handle, which is all later
     * DDIs need.
     */
    {
        ULONG info = 0;
        ULONG hdev = 0;
        if (pCreateDevice != NULL) {
            hdev = (ULONG)(ULONG_PTR)((PVOID *)pCreateDevice)[0];
            info = ((ULONG *)pCreateDevice)[1];
        }
        gma900_mark_value("Gma900CreateFlags", info);
        gma900_mark_value("Gma900CreateHdev", hdev);
        /* Return our adapter context as the driver device handle (VirtualBox
         * does the same): later device-scoped DDIs (OpenAllocation, ...) get
         * it as their first argument, and DxgkCbGetHandleData needs our
         * interface copy to translate allocation handles. */
        if (pCreateDevice != NULL) {
            ((PVOID *)pCreateDevice)[0] = hAdapter;
        }
        /*
         * WDDM 1.0/1.1 dxgkrnl passes a DXGK_DEVICEINFO pointer in the union
         * (the Flags variant arrived with WDDM 1.2): the value seen in the
         * preview.51 run was a kernel pool pointer (0x8f0de130), not 1/2.
         * dxgkrnl then destroyed the freshly created device without calling
         * another DDI, so the zeroed DEVICEINFO is the likely reason.
         * Sizes are the classic WDDM minimums for a display-only device.
         */
        if (info >= 0x80000000UL) {
            ULONG fill[6];
            fill[0] = 0x10000; /* DmaBufferSize */
            fill[1] = 0;       /* DmaBufferSegmentSet */
            fill[2] = 0x100;   /* DmaBufferPrivateDataSize */
            fill[3] = 0x400;   /* AllocationListSize */
            fill[4] = 0x400;   /* PatchLocationListSize */
            fill[5] = 0;       /* Flags */
            RtlCopyMemory((PVOID)(ULONG_PTR)info, fill, sizeof(fill));
            gma900_mark_value("Gma900CreateFill", 1);
        }
        gma900_mark_stage("create-device", info);
    }
    return STATUS_SUCCESS;
}

typedef struct _GMA900_STD_ALLOC_INFO {
    ULONG Type;
    ULONG Width;
    ULONG Height;
    ULONG Format;
    ULONG Pitch;
} GMA900_STD_ALLOC_INFO;

/* preview.77: allocation private data produced by our D3D9Ex UMD
 * (gma900umd.dll).  Usage: 1 render target, 2 texture, 3 vertex buffer,
 * 4 shared surface. */
typedef struct _GMA900_UMD_ALLOC_PRIV {
    ULONG Magic;   /* 'UMLA' */
    ULONG Width;
    ULONG Height;
    ULONG Pitch;
    ULONG Format;
    ULONG Usage;
} GMA900_UMD_ALLOC_PRIV;
#define GMA900_UMD_ALLOC_MAGIC 0x414C4D55u /* 'UMLA' */


/*
 * DxgkDdiCreateAllocation - WDDM 1.0/1.1 layout of DXGKARG_CREATEALLOCATION:
 *   +0x00 pPrivateDriverData (resource), +0x04 its size, +0x08 NumAllocations,
 *   +0x0C pAllocationInfo, +0x10 hResource, +0x14 Flags.
 * DXGK_ALLOCATIONINFO is 0x3C bytes on x86:
 *   +0x00 pPrivateDriverData, +0x04 size, +0x08 Alignment, +0x0C Size(out),
 *   +0x10 PitchAlignedSize(out), +0x14 HintedBank, +0x18 PreferredSegment,
 *   +0x1C SupportedReadSegmentSet, +0x20 SupportedWriteSegmentSet,
 *   +0x24 EvictionSegmentSet, +0x28 MaximumRenamingListLength,
 *   +0x2C hAllocation(out), +0x30 Flags(out), +0x34 UsageHint, +0x38 Priority.
 * dxgkrnl hands us the GMA900_STD_ALLOC_INFO from GetStandardAllocationDriverData
 * as the per-allocation private data (preview.54 showed it for the 1024x768
 * shadow surface).  We describe a CPU-visible allocation in our single
 * segment (segment 0) and return our own handle; the OS still has to call
 * CreateContext and start presenting before anything is on screen.
 */
NTSTATUS NTAPI DxgkDdiCreateAllocation(PVOID hAdapter, PVOID pArg)
{
    gma900_milestone(GMA900_MS_CREATE_ALLOC);
    ULONG *a = (ULONG *)pArg;
    ULONG num, i;
    ULONG *infos;

    UNREFERENCED_PARAMETER(hAdapter);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    num = a[2];
    infos = (ULONG *)(ULONG_PTR)a[3];
    gma900_mark_stage("create-alloc", num);
    gma900_mark_value("Gma900AllocNum", num);
    if (infos == NULL || num == 0) {
        return STATUS_INVALID_PARAMETER;
    }
    if (num > 8) {
        num = 8;
    }
    for (i = 0; i < num; i++) {
        ULONG *info = infos + i * (0x3C / 4);
        ULONG psize = info[1];
        ULONG *ppriv = (ULONG *)(ULONG_PTR)info[0];
        ULONG width = 0, height = 0, format = 0, pitch = 0, size, type = 0;
        GMA900_ALLOC *al;

        if (ppriv != NULL && psize >= sizeof(GMA900_UMD_ALLOC_PRIV) &&
            ppriv[0] == GMA900_UMD_ALLOC_MAGIC) {
            GMA900_UMD_ALLOC_PRIV *up = (GMA900_UMD_ALLOC_PRIV *)ppriv;
            width = up->Width;
            height = up->Height;
            format = up->Format;
            pitch = up->Pitch;
            type = 5; /* UMD allocation */
            gma900_sticky("umd-alloc-usage", up->Usage);
        } else if (ppriv != NULL && psize >= sizeof(GMA900_STD_ALLOC_INFO)) {
            GMA900_STD_ALLOC_INFO *si = (GMA900_STD_ALLOC_INFO *)ppriv;
            width = si->Width;
            height = si->Height;
            format = si->Format;
            pitch = si->Pitch;
            type = si->Type;
        }
        if (pitch == 0 && width != 0) {
            pitch = width * 4;
        }
        size = pitch * height;
        gma900_mark_value("Gma900AllocW", width);
        gma900_mark_value("Gma900AllocH", height);
        gma900_mark_value("Gma900AllocSize", size);

        al = (GMA900_ALLOC *)ExAllocatePoolWithTag(
            NonPagedPoolNx, sizeof(*al), GMA900_POOL_TAG);
        if (al == NULL) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        RtlZeroMemory(al, sizeof(*al));
        al->Magic = GMA900_ALLOC_MAGIC;
        al->Width = width;
        al->Height = height;
        al->Format = format;
        al->Pitch = pitch;
        al->Size = size;
        al->Type = type;
        {
            ULONG ti;
            int placed = 0;
            for (ti = 0; ti < GMA900_ALLOC_TRACK_MAX; ti++) {
                if (gma900_allocs[ti] == NULL) {
                    gma900_allocs[ti] = al;
                    placed = 1;
                    break;
                }
            }
            if (!placed) {
                for (ti = 0; ti < GMA900_ALLOC_TRACK_MAX; ti++) {
                    if (gma900_allocs[ti] != NULL &&
                        gma900_allocs[ti]->Magic != GMA900_ALLOC_MAGIC) {
                        gma900_allocs[ti] = al;
                        break;
                    }
                }
            }
        }

        info[0x08 / 4] = 4096; /* Alignment (preview.93: was 0) */
        info[0x0C / 4] = size; /* Size */
        info[0x10 / 4] = size; /* PitchAlignedSize */
        if (width == 1280 && height == 800) {
            gma900_sticky("alloc1280x800-size", size);
            gma900_sticky("alloc1280x800-fmt", format);
            gma900_sticky("alloc1280x800-usage", type);
            gma900_trace_push(1, "alloc1280x800", size);
        }
        gma900_sticky("alloc-last-w", width);
        gma900_sticky("alloc-last-h", height);
        gma900_sticky("alloc-last-size", size);
        gma900_sticky("alloc-last-type", type);
        /* Segment ids are 1-based: our only segment is segment 1, so
         * PreferredSegment.SegmentId0 = 1 and bit 0 of the segment-set
         * masks is set (1 << (1 - 1)). */
        info[0x18 / 4] = 1;    /* PreferredSegment.SegmentId0 = 1 */
        info[0x1C / 4] = 1;    /* SupportedReadSegmentSet: segment 1 */
        info[0x20 / 4] = 1;    /* SupportedWriteSegmentSet: segment 1 */
        info[0x24 / 4] = 0;    /* EvictionSegmentSet: none (single aperture) */
        info[0x2C / 4] = (ULONG)(ULONG_PTR)al; /* hAllocation */
        info[0x30 / 4] = 1;    /* Flags.CpuVisible */
        info[0x38 / 4] = 0x78000000UL; /* D3DDDI_ALLOCATIONPRIORITY_NORMAL */
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiDestroyAllocation(PVOID hAdapter, PVOID pArg)
{
    gma900_milestone(GMA900_MS_DESTROY_ALLOC);
    ULONG *a = (ULONG *)pArg;
    ULONG num, i;
    ULONG *list;

    UNREFERENCED_PARAMETER(hAdapter);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    num = a[0];
    list = (ULONG *)(ULONG_PTR)a[1];
    gma900_mark_stage("destroy-alloc", num);
    if (list != NULL) {
        for (i = 0; i < num; i++) {
            GMA900_ALLOC *al = (GMA900_ALLOC *)(ULONG_PTR)list[i];
            if (al != NULL && al->Magic == GMA900_ALLOC_MAGIC) {
                ULONG ti;
                /* preview.75: unlink from the tracker BEFORE freeing - a
                 * stale pointer here was a use-after-free in run_pending */
                for (ti = 0; ti < GMA900_ALLOC_TRACK_MAX; ti++) {
                    if (gma900_allocs[ti] == al) {
                        gma900_allocs[ti] = NULL;
                    }
                }
                al->Magic = 0;
                ExFreePoolWithTag(al, GMA900_POOL_TAG);
            }
        }
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiDescribeAllocation(PVOID hAdapter, PVOID pArg)
{
    ULONG *a = (ULONG *)pArg;
    GMA900_ALLOC *al;

    UNREFERENCED_PARAMETER(hAdapter);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    al = (GMA900_ALLOC *)(ULONG_PTR)a[0];
    gma900_mark_stage("describe-alloc", 0);
    /* DXGKARG_DESCRIBEALLOCATION: hAllocation(0), Width(4), Height(8),
     * Format(0xC), MultisampleMethod(0x10, 8 bytes), RefreshRate(0x18),
     * PrivateDriverFormatAttribute(0x20). */
    a[1] = 0;
    a[2] = 0;
    a[3] = 0;
    a[4] = 0;
    a[5] = 0;
    a[6] = 60;   /* RefreshRate.Numerator (preview.93: was 0/0) */
    a[7] = 1;    /* RefreshRate.Denominator */
    a[8] = 0;
    if (al == NULL || al->Magic != GMA900_ALLOC_MAGIC) {
        return STATUS_INVALID_PARAMETER;
    }
    a[1] = al->Width;
    a[2] = al->Height;
    a[3] = al->Format;
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI DxgkDdiGetStandardAllocationDriverData(PVOID hAdapter,
                                                       PVOID pArg)
{
    gma900_milestone(GMA900_MS_STD_ALLOC);
    ULONG *a = (ULONG *)pArg;
    ULONG type;
    UNREFERENCED_PARAMETER(hAdapter);

    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /*
     * DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA (WDK 7.1):
     *   +0x00 StandardAllocationType, +0x04 pCreate*Data,
     *   +0x08 pAllocationPrivateDriverData, +0x0C AllocationPrivateDriverDataSize,
     *   +0x10 pResourcePrivateDriverData, +0x14 ResourcePrivateDriverDataSize.
     * The OS calls this right after DxgkDdiCreateDevice (preview.52
     * history) to size/pitch the standard surfaces (primary/shadow/staging/
     * GDI surface) it wants to allocate.  Return a plain 32-bit pitch and no
     * private data: the allocation DDIs (Create/Describe/Destroy) still have
     * to be implemented, and zero-size private data keeps them simple.
     */
    type = a[0];
    gma900_mark_stage("std-alloc", type);
    {
        ULONG *p = (ULONG *)(ULONG_PTR)a[1];
        ULONG width = 0, height = 0, format = 0, pitch = 0;
        if (p != NULL) {
            switch (type) {
            case 1: /* SHAREDPRIMARYSURFACE: Width, Height, Format, RefreshRate{2}, VidPnSourceId */
                width = p[0];
                height = p[1];
                format = p[2];
                gma900_mark_value("Gma900StdFmt", format);
                break;
            case 2: /* SHADOWSURFACE: Width, Height, Format, Pitch(out) */
                width = p[0];
                height = p[1];
                format = p[2];
                pitch = p[0] * 4;
                p[3] = pitch;
                break;
            case 3: /* STAGINGSURFACE: Width, Height, Pitch(out) */
                width = p[0];
                height = p[1];
                pitch = p[0] * 4;
                p[2] = pitch;
                break;
            case 4: /* GDISURFACEDATA: Width, Height, Format, Type, Flags, Pitch(out) */
                width = p[0];
                height = p[1];
                format = p[2];
                pitch = p[0] * 4;
                p[5] = pitch;
                gma900_mark_value("Gma900StdFmt", format);
                break;
            default:
                break;
            }
            gma900_mark_value("Gma900StdW", width);
            gma900_mark_value("Gma900StdH", height);
        }
        /*
         * dxgkrnl (FUN_00039888) requires at least one of the private-data
         * sizes to be non-zero: it allocates the buffer, calls this DDI a
         * second time with pAllocationPrivateDriverData set, then calls
         * DxgkDdiCreateAllocation with that private data.  Returning both
         * sizes as zero makes it fail with STATUS_INVALID_PARAMETER
         * (0xC000000D) and destroy the device - seen in preview.53.
         */
        a[3] = sizeof(GMA900_STD_ALLOC_INFO);
        a[5] = 0;
        if (a[2] != 0 && a[3] >= sizeof(GMA900_STD_ALLOC_INFO)) {
            GMA900_STD_ALLOC_INFO *info = (GMA900_STD_ALLOC_INFO *)(ULONG_PTR)a[2];
            RtlZeroMemory(info, sizeof(*info));
            info->Type = type;
            info->Width = width;
            info->Height = height;
            info->Format = format;
            info->Pitch = pitch;
        }
    }
    return STATUS_SUCCESS;
}

GMA900_STUB_2(DxgkDdiAcquireSwizzlingRange)
GMA900_STUB_2(DxgkDdiReleaseSwizzlingRange)
/* ------------------------------------------------------------------ */
/* preview.65: software Present (packet built in Present, executed in  */
/* Patch where dxgmms1 has finalised the allocation addresses)         */
/* ------------------------------------------------------------------ */
#define GMA900_PRESENT_MAGIC 0x53455250u /* 'PRES' */
#define GMA900_PRESENT_MAX_SUBRECTS 512u

/*
 * preview.72: variable-length PRES packet in the DMA buffer:
 *   header (0x44) + RECT SubRects[SubRectCnt] (16 bytes each).
 * SrcAlloc/DstAlloc carry the hDeviceSpecificAllocation pointers taken from
 * pPresent->pAllocationList (needed for screen-to-screen blits where the
 * source and destination are the same primary allocation).
 */
typedef struct _GMA900_PRESENT_PACKET {
    ULONG Magic;         /* 0x00 */
    ULONG PacketBytes;   /* 0x04: 0x44 + SubRectCnt * 16 */
    ULONG Flags;         /* 0x08 */
    ULONG Color;         /* 0x0C */
    ULONG DstLeft, DstTop, DstRight, DstBottom; /* 0x10 */
    ULONG SrcLeft, SrcTop, SrcRight, SrcBottom; /* 0x20 */
    ULONG SrcAlloc;      /* 0x30: GMA900_ALLOC* of the source */
    ULONG DstAlloc;      /* 0x34: GMA900_ALLOC* of the destination */
    ULONG SubRectCnt;    /* 0x38 */
    ULONG SrcPatchSlot;  /* 0x3C: patched with the source address */
    ULONG DstPatchSlot;  /* 0x40: patched with the destination address */
} GMA900_PRESENT_PACKET;
_Static_assert(sizeof(GMA900_PRESENT_PACKET) == 0x44, "PRES packet header size");
_Static_assert(offsetof(GMA900_PRESENT_PACKET, SrcPatchSlot) == 0x3C, "SrcPatchSlot offset");
_Static_assert(offsetof(GMA900_PRESENT_PACKET, DstPatchSlot) == 0x40, "DstPatchSlot offset");

#define GMA900_PRESENT_MAX_PENDING 128u
static ULONG gma900_present_seen;
/*
 * preview.74: single-producer / single-consumer ring.  Present (PASSIVE)
 * only advances tail; run_pending (SubmitCommand at DISPATCH_LEVEL, or Patch)
 * only advances head - the old count=0 reset could drop a packet that Present
 * had just appended.
 */
static GMA900_PRESENT_PACKET *gma900_pending_pkts[GMA900_PRESENT_MAX_PENDING];
static volatile ULONG gma900_pending_head;
static volatile ULONG gma900_pending_tail;
static ULONG gma900_parg_dumped;

static void gma900_fast_copy32(void *dst, const void *src, ULONG dwords)
{
#if defined(__i386__)
    ULONG *d = (ULONG *)dst;
    const ULONG *s = (const ULONG *)src;
    ULONG c = dwords;
    __asm__ __volatile__("cld\n\t"
                         "rep movsl"
                         : "+S"(s), "+D"(d), "+c"(c)
                         :
                         : "memory");
#else
    ULONG *d = (ULONG *)dst;
    const ULONG *s = (const ULONG *)src;
    while (dwords-- != 0u) {
        *d++ = *s++;
    }
#endif
}

static void gma900_fast_fill32(ULONG *dst, ULONG dwords, ULONG value)
{
#if defined(__i386__)
    ULONG *d = dst;
    ULONG c = dwords;
    ULONG v = value;
    __asm__ __volatile__("cld\n\t"
                         "rep stosl"
                         : "+D"(d), "+c"(c)
                         : "a"(v)
                         : "memory");
#else
    while (dwords-- != 0u) {
        *dst++ = value;
    }
#endif
}

static void gma900_copy_rect(PUCHAR dst, ULONG dw, ULONG dh, ULONG dpitch,
                             PUCHAR src, ULONG sw, ULONG sh, ULONG spitch,
                             int dx, int dy, int sx, int sy, int w, int h)
{
    int y;
    if (dx < 0) { w += dx; sx -= dx; dx = 0; }
    if (dy < 0) { h += dy; sy -= dy; dy = 0; }
    if (sx < 0) { w += sx; dx -= sx; sx = 0; }
    if (sy < 0) { h += sy; dy -= sy; sy = 0; }
    if (dx + w > (int)dw) w = (int)dw - dx;
    if (dy + h > (int)dh) h = (int)dh - dy;
    if (sx + w > (int)sw) w = (int)sw - sx;
    if (sy + h > (int)sh) h = (int)sh - sy;
    if (w <= 0 || h <= 0) return;
    for (y = 0; y < h; y++) {
        RtlCopyMemory(dst + (ULONG)(dy + y) * dpitch + (ULONG)dx * 4,
                      src + (ULONG)(sy + y) * spitch + (ULONG)sx * 4,
                      (SIZE_T)w * 4);
    }
}

/* Screen-to-screen (src == dst): both sides are the same buffer in the
 * aperture; rows may overlap.  Read a row into a .bss line buffer first and
 * walk bottom-up when the destination is below the source. */
static void gma900_copy_rect_same(PUCHAR pix, ULONG w, ULONG h, ULONG pitch,
                                  int dx, int dy, int sx, int sy, int cw, int ch)
{
    static ULONG line[2048];
    int y, yy, step;

    if (dx < 0) { cw += dx; sx -= dx; dx = 0; }
    if (dy < 0) { ch += dy; sy -= dy; dy = 0; }
    if (sx < 0) { cw += sx; dx -= sx; sx = 0; }
    if (sy < 0) { ch += sy; dy -= sy; sy = 0; }
    if (dx + cw > (int)w) cw = (int)w - dx;
    if (dy + ch > (int)h) ch = (int)h - dy;
    if (sx + cw > (int)w) cw = (int)w - sx;
    if (sy + ch > (int)h) ch = (int)h - sy;
    if (cw <= 0 || ch <= 0) return;
    step = (dy > sy) ? -1 : 1;
    for (y = 0; y < ch; y++) {
        ULONG off = 0;
        ULONG bytes = (ULONG)cw * 4;
        volatile ULONG *sline;
        volatile ULONG *dline;
        yy = (step < 0) ? (ch - 1 - y) : y;
        sline = (volatile ULONG *)(pix + (ULONG)(sy + yy) * pitch + (ULONG)sx * 4);
        dline = (volatile ULONG *)(pix + (ULONG)(dy + yy) * pitch + (ULONG)dx * 4);
        while (off < bytes) {
            ULONG chunk = bytes - off;
            ULONG n;
            if (chunk > sizeof(line)) chunk = (ULONG)sizeof(line);
            n = chunk / 4;
            gma900_fast_copy32(line, (const void *)&sline[off / 4], n);
            gma900_fast_copy32((void *)&dline[off / 4], line, n);
            off += chunk;
        }
    }
}

static void gma900_fill_rect(PUCHAR dst, ULONG dw, ULONG dh, ULONG dpitch,
                             int x0, int y0, int x1, int y1, ULONG color)
{
    int y, x;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)dw) x1 = (int)dw;
    if (y1 > (int)dh) y1 = (int)dh;
    if (x0 >= x1 || y0 >= y1) return;
    (void)x;
    for (y = y0; y < y1; y++) {
        gma900_fast_fill32((ULONG *)(dst + (ULONG)y * dpitch + (ULONG)x0 * 4),
                           (ULONG)(x1 - x0), color);
    }
}

static GMA900_ALLOC *gma900_as_alloc(ULONG h)
{
    GMA900_ALLOC *al = (GMA900_ALLOC *)(ULONG_PTR)h;
    if (al != NULL && al->Magic == GMA900_ALLOC_MAGIC) {
        return al;
    }
    return NULL;
}

static int gma900_exec_present(GMA900_DEVICE *device, GMA900_PRESENT_PACKET *pk);

/* ------------------------------------------------------------------ */
/* preview.116: hardware 2D BLT (XY_COLOR_BLT / XY_SRC_COPY_BLT) +     */
/* WDDM DMA fences (HWS[0x84], MI_USER_INTERRUPT -> DMA_COMPLETED)     */
/* ------------------------------------------------------------------ */

/* cache-line flush of a rectangular source region (GDI / shadow surface
 * that the CPU wrote and the GPU BLT will read through the GTT) */
static void gma900_clflush_rect(const void *base, ULONG pitch, LONG x, LONG y,
                                LONG w, LONG h, ULONG line_size)
{
    LONG row;

    if (base == NULL || w <= 0 || h <= 0 || line_size == 0) {
        return;
    }
    for (row = 0; row < h; row++) {
        const UCHAR *p = (const UCHAR *)base + (ULONG)(y + row) * pitch +
                         (ULONG)x * 4u;
        const UCHAR *end = p + (ULONG)w * 4u;
        ULONG_PTR addr = (ULONG_PTR)p & ~(ULONG_PTR)(line_size - 1u);
        for (; addr < (ULONG_PTR)end; addr += line_size) {
            __asm__ __volatile__("clflush (%0)" :: "r"(addr) : "memory");
        }
    }
    __asm__ __volatile__("mfence" ::: "memory");
}

/* reserve ring space at DISPATCH_LEVEL: spin up to 5 ms WITHOUT holding the
 * ring spinlock during the stall.  Returns 1 with the lock held. */
static int gma900_ring_reserve_dpc(GMA900_DEVICE *device, uint32_t dwords,
                                   uint32_t *irql)
{
    gma900_ring *r = &device->ring;
    uint32_t tries;

    for (tries = 0; tries < 5000u; tries++) {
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

/* order the subrects for a same-surface (Primary -> Primary) blit: Y-band
 * sort (top asc if moving up, desc if moving down), then X inside a band */
static void gma900_order_subrects(GMA900_PRESENT_PACKET *pk, ULONG *subrects,
                                  ULONG n, ULONG *order)
{
    int ddy = (int)pk->DstTop - (int)pk->SrcTop;
    int ddx = (int)pk->DstLeft - (int)pk->SrcLeft;
    ULONG i;

    for (i = 0; i < n; i++) {
        ULONG cur = i;
        ULONG *rc = subrects + i * 4;
        while (cur > 0) {
            ULONG *rp = subrects + order[cur - 1] * 4;
            int before;
            if (ddy <= 0) {
                before = (int)rp[1] < (int)rc[1];
                if (rp[1] == rc[1]) {
                    before = (ddx <= 0) ? (rp[0] < rc[0]) : (rp[0] > rc[0]);
                }
            } else {
                before = (int)rp[1] > (int)rc[1];
                if (rp[1] == rc[1]) {
                    before = (ddx <= 0) ? (rp[0] < rc[0]) : (rp[0] > rc[0]);
                }
            }
            if (before) {
                break;
            }
            order[cur] = order[cur - 1];
            cur--;
        }
        order[cur] = i;
    }
}

/* clip a subrect (or the packet rect when r == NULL) to the packet rectangle
 * and the surface: returns 1 if non-empty */
static int gma900_clip_rect(GMA900_PRESENT_PACKET *pk, ULONG *r, ULONG w,
                            ULONG h, int *x0, int *y0, int *x1, int *y1)
{
    int a0 = r != NULL ? (int)r[0] : (int)pk->DstLeft;
    int b0 = r != NULL ? (int)r[1] : (int)pk->DstTop;
    int a1 = r != NULL ? (int)r[2] : (int)pk->DstRight;
    int b1 = r != NULL ? (int)r[3] : (int)pk->DstBottom;

    if (a0 < (int)pk->DstLeft) {
        a0 = (int)pk->DstLeft;
    }
    if (b0 < (int)pk->DstTop) {
        b0 = (int)pk->DstTop;
    }
    if (a1 > (int)pk->DstRight) {
        a1 = (int)pk->DstRight;
    }
    if (b1 > (int)pk->DstBottom) {
        b1 = (int)pk->DstBottom;
    }
    if (a0 < 0) {
        a0 = 0;
    }
    if (b0 < 0) {
        b0 = 0;
    }
    if (a1 > (int)w) {
        a1 = (int)w;
    }
    if (b1 > (int)h) {
        b1 = (int)h;
    }
    if (a1 <= a0 || b1 <= b0) {
        return 0;
    }
    *x0 = a0;
    *y0 = b0;
    *x1 = a1;
    *y1 = b1;
    return 1;
}

/* Try the HW path for a ColorFill packet.  Returns 1 when the whole packet
 * was emitted to the ring (hw_blt_fill_rects updated), 0 when the caller
 * must run the CPU path. */
static int gma900_hw_color_fill(GMA900_DEVICE *device, GMA900_PRESENT_PACKET *pk,
                                ULONG dst_gtt, ULONG pitch, ULONG *subrects,
                                ULONG n, ULONG dst_w, ULONG dst_h)
{
    gma900_ring *r = &device->ring;
    ULONG total = (n != 0) ? n : 1u;
    ULONG pos = 0;

    while (pos < total) {
        int cx[24], cy[24], cw[24], ch[24];
        ULONG chunk = (total - pos > 24u) ? 24u : (total - pos);
        ULONG cnt = 0, k;
        uint32_t irql;

        for (k = 0; k < chunk; k++) {
            int x0, y0, x1, y1;
            ULONG *rr = (n != 0) ? (subrects + (pos + k) * 4) : NULL;
            if (!gma900_clip_rect(pk, rr, dst_w, dst_h, &x0, &y0, &x1, &y1)) {
                continue;
            }
            cx[cnt] = x0;
            cy[cnt] = y0;
            cw[cnt] = x1 - x0;
            ch[cnt] = y1 - y0;
            cnt++;
        }
        if (cnt != 0) {
            if (!gma900_ring_reserve_dpc(device, cnt * 6u + 16u, &irql)) {
                return 0;
            }
            for (k = 0; k < cnt; k++) {
                gma900_ring_emit_xy_color_blt(
                    r, pitch, cx[k], cy[k], cx[k] + cw[k], cy[k] + ch[k],
                    dst_gtt, pk->Color);
            }
            if (pos + chunk >= total) {
                gma900_ring_emit_mi_flush(r);
            }
            gma900_ring_write_tail(r);
            gma900_ring_unlock(r, irql);
            device->hw_blt_fill_rects += cnt;
        }
        pos += chunk;
    }
    return 1;
}

/* Try the HW path for a 1:1 Blt packet (XY_SRC_COPY_BLT).  Returns 1 when
 * the whole packet went to the ring, 0 for the CPU fallback. */
static int gma900_hw_copy(GMA900_DEVICE *device, GMA900_PRESENT_PACKET *pk,
                          ULONG dst_gtt, ULONG dst_pitch, ULONG src_gtt,
                          ULONG src_pitch, const UCHAR *src_base, int same,
                          ULONG *subrects, ULONG n, ULONG dst_w, ULONG dst_h,
                          ULONG src_w, ULONG src_h)
{
    gma900_ring *r = &device->ring;
    static ULONG order[GMA900_PRESENT_MAX_SUBRECTS];
    ULONG total = (n != 0) ? n : 1u;
    ULONG pos = 0;
    int ddx = (int)pk->DstLeft - (int)pk->SrcLeft;
    int ddy = (int)pk->DstTop - (int)pk->SrcTop;

    if (n != 0) {
        if (same) {
            gma900_order_subrects(pk, subrects, n, order);
        } else {
            ULONG i;
            for (i = 0; i < n; i++) {
                order[i] = i;
            }
        }
    }

    while (pos < total) {
        int dx[24], dy[24], sx[24], sy[24], cw[24], ch[24];
        ULONG chunk = (total - pos > 24u) ? 24u : (total - pos);
        ULONG cnt = 0, k;
        uint32_t irql;

        for (k = 0; k < chunk; k++) {
            int x0, y0, x1, y1, x, y, w, h, sxx, syy;
            ULONG *rr;
            if (n != 0) {
                rr = subrects + order[pos + k] * 4;
                if (!gma900_clip_rect(pk, rr, dst_w, dst_h, &x0, &y0, &x1,
                                      &y1)) {
                    continue;
                }
            } else {
                if (!gma900_clip_rect(pk, NULL, dst_w, dst_h, &x0, &y0, &x1,
                                      &y1)) {
                    continue;
                }
            }
            x = x0;
            y = y0;
            w = x1 - x0;
            h = y1 - y0;
            sxx = (int)pk->SrcLeft + (x - (int)pk->DstLeft);
            syy = (int)pk->SrcTop + (y - (int)pk->DstTop);
            /* the source rectangle must stay inside the source surface */
            if (sxx < 0 || syy < 0 || sxx + w > (int)src_w ||
                syy + h > (int)src_h) {
                return 0;
            }
            if (src_base != NULL && !same) {
                /* cached source (GDI/shadow): flush the cache lines the GPU
                 * is about to read (hw_blt_clflush_calls counted per rect) */
                gma900_clflush_rect(src_base, src_pitch, sxx, syy, w, h,
                                    device->clflush_line_size);
                device->hw_blt_clflush_calls++;
            }
            dx[cnt] = x;
            dy[cnt] = y;
            sx[cnt] = sxx;
            sy[cnt] = syy;
            cw[cnt] = w;
            ch[cnt] = h;
            cnt++;
        }
        (void)ddx;
        (void)ddy;
        if (cnt != 0) {
            if (!gma900_ring_reserve_dpc(device, cnt * 8u + 16u, &irql)) {
                return 0;
            }
            for (k = 0; k < cnt; k++) {
                gma900_ring_emit_xy_src_copy_blt(
                    r, dst_pitch, dx[k], dy[k], dx[k] + cw[k], dy[k] + ch[k],
                    dst_gtt, sx[k], sy[k], src_pitch, src_gtt);
            }
            if (pos + chunk >= total) {
                gma900_ring_emit_mi_flush(r);
            }
            gma900_ring_write_tail(r);
            gma900_ring_unlock(r, irql);
            device->hw_blt_copy_rects += cnt;
        }
        pos += chunk;
    }
    return 1;
}

static int gma900_run_pending(GMA900_DEVICE *device)
{
    int emitted = 0;

    while (gma900_pending_head != gma900_pending_tail) {
        ULONG idx = gma900_pending_head % GMA900_PRESENT_MAX_PENDING;
        GMA900_PRESENT_PACKET *pk = gma900_pending_pkts[idx];
        gma900_pending_head++;
        if (device != NULL && pk != NULL && pk->Magic == GMA900_PRESENT_MAGIC) {
            if (gma900_exec_present(device, pk)) {
                emitted = 1;
            }
            pk->Magic = 0;
        }
    }
#if defined(__i386__)
    /* make the WC (GMADR) stores visible before the submission completes */
    __asm__ __volatile__("sfence" ::: "memory");
#endif
    return emitted;
}

static int gma900_exec_present(GMA900_DEVICE *device, GMA900_PRESENT_PACKET *pk)
{
    GMA900_ALLOC *src = NULL;
    GMA900_ALLOC *dst = NULL;
    ULONG srcAddr = 0, dstAddr = 0;
    ULONG i;
    ULONG *subrects;
    PUCHAR gmadr;
    int hw_emitted = 0;
    ULONG bar2, gtt_limit, dst_gtt;
    int hw_fill_ok, hw_copy_ok;

    if (device == NULL || device->GmadrBase == NULL) {
        return 0;
    }
    src = gma900_as_alloc(pk->SrcAlloc);
    dst = gma900_as_alloc(pk->DstAlloc);
    if (src != NULL && !src->Mapped) {
        src = NULL;
    }
    if (dst == NULL || !dst->Mapped) {
        /* fallback: latest mapped allocation of each type */
        src = NULL;
        dst = NULL;
        for (i = 0; i < GMA900_ALLOC_TRACK_MAX; i++) {
            GMA900_ALLOC *al = gma900_allocs[i];
            if (al == NULL || al->Magic != GMA900_ALLOC_MAGIC || !al->Mapped) {
                continue;
            }
            if (al->Type == 1 || al->Type == 4) {
                dst = al;
            } else if (al->Type == 2 || al->Type == 3) {
                src = al;
            }
        }
    }
    if (dst == NULL || dst->Pitch == 0 || dst->Width == 0 || dst->Height == 0) {
        gma900_sticky("present-nodst", pk->Flags);
        gma900_trace_push(1, "present-nodst", pk->Flags);
        return 0;
    }
    dstAddr = dst->OffsetInPages << 12;
    gma900_sticky("p-dst-type", dst->Type);
    gma900_sticky("p-dst-addr", dstAddr);
    gma900_sticky("p-dst-mapped", dst->Mapped);
    gma900_sticky("p-dst-pitch", dst->Pitch);
    if (src != NULL) {
        srcAddr = src->OffsetInPages << 12;
        gma900_sticky("p-src-type", src->Type);
        gma900_sticky("p-src-addr", srcAddr);
        gma900_sticky("p-src-mapped", src->Mapped);
        gma900_sticky("p-src-pitch", src->Pitch);
    }
    if ((ULONG64)device->StolenSize + dstAddr + dst->Size > device->GmadrSize) {
        gma900_sticky("exec-oob", dstAddr);
        return 0;
    }
    gma900_sticky("present-exec-flags", pk->Flags);
    subrects = (ULONG *)((PUCHAR)pk + sizeof(GMA900_PRESENT_PACKET));
    gmadr = (PUCHAR)device->GmadrBase;

    /* preview.116: HW 2D BLT eligibility (see docs/AGENT_MEMORY.md) */
    bar2 = (ULONG)device->bars.bar[2].size;
    if (bar2 == 0) {
        bar2 = 0x10000000u; /* 256 MiB fallback */
    }
    gtt_limit = (bar2 > GMA900_RING_RESERVE) ? (bar2 - GMA900_RING_RESERVE) : 0u;
    dst_gtt = device->StolenSize + (dst->OffsetInPages << 12);
    hw_fill_ok = (gma900_enable_hw_blt != 0u && device->ring.ready != 0u &&
                  dst->Mapped != 0u && dst->Pitch > 0u &&
                  dst->Pitch <= 0xFFFFu && (dst->Pitch & 3u) == 0u &&
                  dst->Pitch >= dst->Width * 4u &&
                  (ULONG64)dst_gtt + dst->Size <= (ULONG64)gtt_limit);
    hw_copy_ok = hw_fill_ok && src != NULL && src->Mapped != 0u &&
                 src->Pitch > 0u && src->Pitch <= 0xFFFFu &&
                 (src->Pitch & 3u) == 0u && src->Pitch >= src->Width * 4u &&
                 (ULONG64)(device->StolenSize + (src->OffsetInPages << 12)) +
                         src->Size <=
                     (ULONG64)gtt_limit;
    {
        PUCHAR dstPix = gmadr + device->StolenSize + dstAddr;
        ULONG dstPitch = dst->Pitch;
        ULONG n = pk->SubRectCnt;
        if (n > GMA900_PRESENT_MAX_SUBRECTS) {
            n = GMA900_PRESENT_MAX_SUBRECTS;
        }
        if (pk->Flags & 2 /* ColorFill */) {
            int hw_done = 0;
            if (hw_fill_ok) {
                hw_done = gma900_hw_color_fill(device, pk, dst_gtt, dst->Pitch,
                                               subrects, n, dst->Width,
                                               dst->Height);
                if (hw_done) {
                    hw_emitted = 1;
                }
            }
            if (!hw_done) {
                device->hw_blt_fallbacks++;
            if (n != 0) {
                for (i = 0; i < n; i++) {
                    ULONG *r = subrects + i * 4;
                    int x0 = (int)(r[0] > pk->DstLeft ? r[0] : pk->DstLeft);
                    int y0 = (int)(r[1] > pk->DstTop ? r[1] : pk->DstTop);
                    int x1 = (int)(r[2] < pk->DstRight ? r[2] : pk->DstRight);
                    int y1 = (int)(r[3] < pk->DstBottom ? r[3] : pk->DstBottom);
                    gma900_fill_rect(dstPix, dst->Width, dst->Height, dstPitch,
                                     x0, y0, x1, y1, pk->Color);
                }
            } else {
                gma900_fill_rect(dstPix, dst->Width, dst->Height, dstPitch,
                                 (int)pk->DstLeft, (int)pk->DstTop,
                                 (int)pk->DstRight, (int)pk->DstBottom,
                                 pk->Color);
            }
            }
        } else if ((pk->Flags & 1 /* Blt */) && src != NULL && src->Pitch != 0) {
            ULONG same = (src == dst);
            int hw_done = 0;
            {
                int dw = (int)pk->DstRight - (int)pk->DstLeft;
                int dh = (int)pk->DstBottom - (int)pk->DstTop;
                int sw = (int)pk->SrcRight - (int)pk->SrcLeft;
                int sh = (int)pk->SrcBottom - (int)pk->SrcTop;
                ULONG src_gtt = device->StolenSize + (src->OffsetInPages << 12);
                int src_cached = (!same && src->VaValid && src->Va != 0);
                if (hw_copy_ok && dw > 0 && dh > 0 && dw == sw && dh == sh &&
                    (!src_cached || device->has_clflush != 0)) {
                    const UCHAR *src_base = NULL;
                    if (src_cached) {
                        src_base = (const UCHAR *)(ULONG_PTR)src->Va +
                                   ((ULONG)src->MdlOffset << 12);
                        /* the CPU wrote the shadow: make it visible before
                         * the GPU reads it through the GTT */
                        __asm__ __volatile__("mfence" ::: "memory");
                    } else {
                        __asm__ __volatile__("mfence" ::: "memory");
                    }
                    hw_done = gma900_hw_copy(device, pk, dst_gtt, dst->Pitch,
                                             src_gtt, src->Pitch, src_base,
                                             same, subrects, n, dst->Width,
                                             dst->Height, src->Width,
                                             src->Height);
                    if (hw_done) {
                        hw_emitted = 1;
                    }
                }
            }
            if (!hw_done) {
                device->hw_blt_fallbacks++;
            PUCHAR srcPix = gmadr + device->StolenSize + srcAddr;
            if (!same && src->VaValid && src->Va != 0) {
                /* shadow in normal RAM: read through the CPU-coherent MDL VA */
                srcPix = (PUCHAR)(ULONG_PTR)src->Va +
                         ((ULONG)src->MdlOffset << 12);
                gma900_sticky("src-mdl-ok", 0x10000 | src->MdlOffset);
            }
            if (n != 0) {
                static ULONG order[GMA900_PRESENT_MAX_SUBRECTS];
                int ddy = (int)pk->DstTop - (int)pk->SrcTop;
                int ddx = (int)pk->DstLeft - (int)pk->SrcLeft;
                if (same) {
                    /* sort subrects by Y-band (top asc if moving up, desc if
                     * moving down), then X within a band (left asc if moving
                     * left, desc if moving right) - diagonal window drags no
                     * longer overwrite not-yet-read sources. */
                    for (i = 0; i < n; i++) {
                        ULONG cur = i;
                        ULONG *rc = subrects + i * 4;
                        while (cur > 0) {
                            ULONG *rp = subrects + order[cur - 1] * 4;
                            int before;
                            if (ddy <= 0) {
                                before = (int)rp[1] < (int)rc[1];
                                if (rp[1] == rc[1]) {
                                    before = (ddx <= 0) ? (rp[0] < rc[0])
                                                        : (rp[0] > rc[0]);
                                }
                            } else {
                                before = (int)rp[1] > (int)rc[1];
                                if (rp[1] == rc[1]) {
                                    before = (ddx <= 0) ? (rp[0] < rc[0])
                                                        : (rp[0] > rc[0]);
                                }
                            }
                            if (before) break;
                            order[cur] = order[cur - 1];
                            cur--;
                        }
                        order[cur] = i;
                    }
                } else {
                    for (i = 0; i < n; i++) {
                        order[i] = i;
                    }
                }
                for (i = 0; i < n; i++) {
                    ULONG *r = subrects + order[i] * 4;
                    int x0 = (int)(r[0] > pk->DstLeft ? r[0] : pk->DstLeft);
                    int y0 = (int)(r[1] > pk->DstTop ? r[1] : pk->DstTop);
                    int x1 = (int)(r[2] < pk->DstRight ? r[2] : pk->DstRight);
                    int y1 = (int)(r[3] < pk->DstBottom ? r[3] : pk->DstBottom);
                    int dx = x0, dy = y0;
                    int w = x1 - x0, h = y1 - y0;
                    int sx = (int)pk->SrcLeft + (dx - (int)pk->DstLeft);
                    int sy = (int)pk->SrcTop + (dy - (int)pk->DstTop);
                    if (w <= 0 || h <= 0) {
                        continue;
                    }
                    if (same) {
                        gma900_copy_rect_same(dstPix, dst->Width, dst->Height,
                                              dstPitch, dx, dy, sx, sy, w, h);
                    } else {
                        gma900_copy_rect(dstPix, dst->Width, dst->Height,
                                         dstPitch, srcPix, src->Width,
                                         src->Height, src->Pitch, dx, dy, sx, sy,
                                         w, h);
                    }
                }
            } else {
                if (same) {
                    gma900_copy_rect_same(dstPix, dst->Width, dst->Height,
                                          dstPitch, (int)pk->DstLeft,
                                          (int)pk->DstTop, (int)pk->SrcLeft,
                                          (int)pk->SrcTop,
                                          (int)(pk->DstRight - pk->DstLeft),
                                          (int)(pk->DstBottom - pk->DstTop));
                } else {
                    gma900_copy_rect(dstPix, dst->Width, dst->Height, dstPitch,
                                     srcPix, src->Width, src->Height, src->Pitch,
                                     (int)pk->DstLeft, (int)pk->DstTop,
                                     (int)pk->SrcLeft, (int)pk->SrcTop,
                                     (int)(pk->DstRight - pk->DstLeft),
                                     (int)(pk->DstBottom - pk->DstTop));
                }
            }
        }
            }
        if (pk->Flags & 4 /* Flip */) {
            /* preview.116: BLT and Flip in one packet - wait for the BLT to
             * land before the display is pointed at the new surface (pure
             * Flip packets - Aero - wait for nothing) */
            if (hw_emitted) {
                uint32_t irql, seqno, spins;
                if (gma900_ring_reserve_dpc(device, 16u, &irql)) {
                    seqno = ++device->ring.seqno;
                    gma900_ring_emit_mi_flush(&device->ring);
                    gma900_ring_emit_mi_store_data_index(
                        &device->ring, GMA900_HWS_SEQNO_OFF, seqno);
                    gma900_ring_emit_mi_user_interrupt(&device->ring);
                    gma900_ring_write_tail(&device->ring);
                    gma900_ring_unlock(&device->ring, irql);
                    for (spins = 0; spins < 20000u; spins++) {
                        uint32_t h = device->ring.mmio[GMA900_PRB0_HEAD >> 2] &
                                     GMA900_RING_HEAD_MASK;
                        uint32_t v = *(volatile uint32_t *)(
                            device->ring.hws + GMA900_HWS_SEQNO_OFFSET);
                        if ((h == device->ring.tail) && (v == seqno)) {
                            break;
                        }
                        KeStallExecutionProcessor(1);
                    }
                }
            }
            /* preview.77: flip = point the active plane at the destination
             * allocation (MMIO, arming write to DSPxADDR) */
            ULONG flip_addr = device->StolenSize + dstAddr;
            if (device->PlaneIndex == 1u) {
                gma900_mmio_write(device, GMA900_DSPBADDR, flip_addr);
            } else {
                gma900_mmio_write(device, GMA900_DSPAADDR, flip_addr);
            }
            device->PlaneGttAddr = flip_addr;
            gma900_sticky("flip", flip_addr);
        }
        /* posting readback: flushes the write-combining buffer to memory */
        (void)*(volatile ULONG *)(dstPix + (ULONG)(dst->Height - 1) * dstPitch);
        if (gma900_debug_trace != 0u && gma900_present_seen <= 2) {
            volatile ULONG *pv = (volatile ULONG *)dstPix;
            ULONG sum = 0;
            ULONG k;
            for (k = 0; k < 64; k++) {
                sum += pv[k * 61];
            }
            gma900_sticky("exec-sum", sum);
            gma900_sticky("exec-firstword", pv[0]);
            gma900_sticky("exec-first500", pv[500]);
        }
    }
    if (gma900_debug_trace != 0u && gma900_present_seen <= 2) {
        gma900_present_seen++;
        gma900_trace_push(1, "present-exec-flags", pk->Flags);
        gma900_trace_push(1, "present-exec-dst", dstAddr);
        gma900_trace_push(1, "present-exec-src", srcAddr);
    }
    return hw_emitted;
}

/* preview.119/120: patch the GTT addresses of one DMA record slice */
static ULONG gma900_patch_slice(GMA900_DEVICE *device, ULONG *dma,
                                ULONG dma_size, ULONG cur_dma_off,
                                ULONG total_len, const ULONG *alist,
                                ULONG alist_size, const ULONG *plist,
                                ULONG pl_size, ULONG pl_start, ULONG pl_len,
                                ULONG sub_end)
{
    ULONG bar2 = (ULONG)device->bars.bar[2].size;
    ULONG gtt_limit, i, patched = 0;

    if (bar2 == 0) {
        bar2 = 0x10000000u;
    }
    gtt_limit = (bar2 > GMA900_RING_RESERVE) ? (bar2 - GMA900_RING_RESERVE) : 0u;
    if (dma == NULL || alist == NULL || plist == NULL) {
        return 0;
    }
    for (i = 0; i < pl_len && (pl_start + i) < pl_size; i++) {
        const ULONG *pl = plist + (pl_start + i) * 6;
        ULONG alloc_index = pl[0];
        ULONG alloc_offset = pl[3];
        ULONG patch_off = pl[4];
        const ULONG *al;
        ULONG segment, phys, gtt;
        GMA900_ALLOC *alloc;

        if (alloc_index >= alist_size) {
            continue;
        }
        if (patch_off < cur_dma_off + (ULONG)sizeof(gma900_cmd_hdr) ||
            patch_off + 4u > cur_dma_off + total_len ||
            patch_off + 4u > sub_end || patch_off + 4u > dma_size) {
            continue;
        }
        al = alist + alloc_index * 4;
        segment = (al[1] >> 1) & 0x1Fu;
        if (segment != 1u) { /* not the GGTT aperture segment */
            continue;
        }
        alloc = gma900_as_alloc(al[0]);
        if (alloc != NULL && alloc->Mapped) {
            gtt = device->StolenSize + (alloc->OffsetInPages << 12) +
                  alloc_offset;
        } else {
            phys = al[2]; /* PhysicalAddress.LowPart fallback */
            gtt = device->StolenSize + phys + alloc_offset;
        }
        gma900_sticky("umd-patch-gtt", gtt);
        if (gtt < device->StolenSize || gtt >= gtt_limit) {
            continue;
        }
        *(ULONG *)((PUCHAR)dma + patch_off) = gtt;
        patched++;
    }
    return patched;
}

NTSTATUS NTAPI DxgkDdiPatch(PVOID hAdapter, PVOID pArg)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pArg;

    gma900_milestone(GMA900_MS_PATCH);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    gma900_trace_push(1, "patch", a[1]);
    /*
     * DXGKARG_PATCH (x86): DmaBufferSegmentId(0x04),
     * DmaBufferPhysicalAddress(0x08), pDmaBuffer(0x10), DmaBufferSize(0x14),
     * DmaBufferSubmissionStartOffset(0x18), DmaBufferSubmissionEndOffset(0x1C),
     * pDmaBufferPrivateData(0x20), DmaBufferPrivateDataSize(0x24),
     * DmaBufferPrivateDataSubmissionStartOffset(0x28),
     * DmaBufferPrivateDataSubmissionEndOffset(0x2C),
     * pAllocationList(0x30), AllocationListSize(0x34),
     * pPatchLocationList(0x38), PatchLocationListSize(0x3C),
     * PatchLocationListSubmissionStart(0x40),
     * PatchLocationListSubmissionLength(0x44), SubmissionFenceId(0x48).
     * The Present DDI wrote our packet at the submission start; all final
     * allocation addresses are available here.
     */
    if (device != NULL) {
        gma900_run_pending(device);
        /* preview.120: diagnostics + walk the private slice, the whole
         * private buffer (slice offsets unusable) and finally the 'G9CM'
         * header directly in the DMA buffer at the submission start. */
        {
            ULONG *dma = (ULONG *)(ULONG_PTR)a[4];
            ULONG dma_size = a[5];
            ULONG sub_start = a[6];
            ULONG sub_end = a[7];
            ULONG *pdata = (ULONG *)(ULONG_PTR)a[8];
            ULONG pdata_size = a[9];
            const ULONG *alist = (const ULONG *)(ULONG_PTR)a[12];
            ULONG alist_size = a[13];
            const ULONG *plist = (const ULONG *)(ULONG_PTR)a[14];
            ULONG pl_size = a[15];
            ULONG pl_start = a[16];
            ULONG pl_len = a[17];
            UCHAR *priv_base = NULL;
            ULONG priv_len = 0;
            ULONG off = 0;
            ULONG cur_dma_off = sub_start;
            int any = 0;
            ULONG i;

            device->patch_calls_total++;
            device->diag_last_patch_priv_start = a[10];
            device->diag_last_patch_priv_end = a[11];
            device->diag_last_patch_dma_start = sub_start;
            device->diag_last_patch_dma_end = sub_end;

            if (pdata != NULL && pdata_size > 0u && a[10] <= a[11] &&
                a[11] <= pdata_size) {
                priv_base = (UCHAR *)pdata + a[10];
                priv_len = a[11] - a[10];
            } else {
                device->patch_priv_small++;
            }
            if (priv_base != NULL && priv_len >= sizeof(gma900_dma_priv)) {
                while (off + sizeof(gma900_dma_priv) <= priv_len) {
                    gma900_dma_priv *priv =
                        (gma900_dma_priv *)(priv_base + off);
                    off += (ULONG)sizeof(gma900_dma_priv);
                    if (priv->magic != GMA900_DMA_PRIV_MAGIC ||
                        priv->total_len == 0u) {
                        continue;
                    }
                    {
                        ULONG pc = gma900_patch_slice(
                            device, dma, dma_size, cur_dma_off, priv->total_len,
                            alist, alist_size, plist, pl_size, pl_start, pl_len,
                            sub_end);
                        priv->patched_cnt += pc;
                        priv->dma_va = (UCHAR *)dma + cur_dma_off;
                        priv->cmd_offset = (ULONG)sizeof(gma900_cmd_hdr);
                        priv->flags |= GMA900_DMA_FLAG_READY;
                        device->umd_dma_patched++;
                        if (pc == 0u) {
                            device->patch_zero_pl++;
                        }
                        cur_dma_off += priv->total_len;
                        any = 1;
                    }
                }
                if (!any) {
                    device->patch_no_magic++;
                }
            } else if (priv_base != NULL) {
                device->patch_priv_small++;
            }
            if (!any && pdata != NULL &&
                pdata_size >= sizeof(gma900_dma_priv)) {
                UCHAR *b = (UCHAR *)pdata;
                ULONG o = 0;
                cur_dma_off = sub_start;
                while (o + sizeof(gma900_dma_priv) <= pdata_size) {
                    gma900_dma_priv *priv = (gma900_dma_priv *)(b + o);
                    o += (ULONG)sizeof(gma900_dma_priv);
                    if (priv->magic != GMA900_DMA_PRIV_MAGIC ||
                        priv->total_len == 0u) {
                        continue;
                    }
                    {
                        ULONG pc = gma900_patch_slice(
                            device, dma, dma_size, cur_dma_off, priv->total_len,
                            alist, alist_size, plist, pl_size, pl_start, pl_len,
                            sub_end);
                        priv->patched_cnt += pc;
                        priv->dma_va = (UCHAR *)dma + cur_dma_off;
                        priv->cmd_offset = (ULONG)sizeof(gma900_cmd_hdr);
                        priv->flags |= GMA900_DMA_FLAG_READY;
                        device->umd_dma_patched++;
                        if (pc == 0u) {
                            device->patch_zero_pl++;
                        }
                        cur_dma_off += priv->total_len;
                        any = 1;
                    }
                }
            }
            (void)i;
            if (!any && dma != NULL) {
                gma900_cmd_hdr hdr;
                if (gma900_cmd_dma_hdr((const uint8_t *)dma, sub_start,
                                       sub_end, &hdr)) {
                    ULONG total = sub_end - sub_start;
                    ULONG pc = gma900_patch_slice(
                        device, dma, dma_size, sub_start, total, alist,
                        alist_size, plist, pl_size, pl_start, pl_len, sub_end);
                    if (pdata != NULL &&
                        pdata_size >= sizeof(gma900_dma_priv)) {
                        gma900_dma_priv *priv = (gma900_dma_priv *)pdata;
                        priv->magic = GMA900_DMA_PRIV_MAGIC;
                        priv->cmd_offset = (ULONG)sizeof(gma900_cmd_hdr);
                        priv->cmd_bytes = hdr.cmd_bytes;
                        priv->patched_cnt = pc;
                        priv->flags = hdr.flags |
                                      GMA900_DMA_FLAG_READY;
                        priv->total_len = total;
                        priv->dma_va = (UCHAR *)dma + sub_start;
                    }
                    device->umd_dma_patched++;
                    if (pc == 0u) {
                        device->patch_zero_pl++;
                    }
                    gma900_sticky("patch-dma-hdr", sub_start);
                }
            }
        }
    }
    gma900_sticky("patch-ret", STATUS_SUCCESS);
    return STATUS_SUCCESS;
}
typedef VOID (NTAPI *GMA900_CB_NOTIFY_INTERRUPT)(HANDLE hAdapter, PVOID pData);
typedef VOID (NTAPI *GMA900_CB_QUEUE_DPC)(HANDLE DeviceHandle);
typedef BOOLEAN (NTAPI *GMA900_SYNC_ROUTINE)(PVOID Context);
typedef NTSTATUS (NTAPI *GMA900_CB_SYNC_EXEC)(HANDLE DeviceHandle,
                                              GMA900_SYNC_ROUTINE Routine,
                                              PVOID Context, ULONG MessageNumber,
                                              PBOOLEAN ReturnValue);
static ULONG gma900_last_fence;

typedef struct _GMA900_SYNC_NOTIFY {
    GMA900_DEVICE *device;
    GMA900_ABI_NOTIFY_DATA notify; /* 8-byte aligned union, 0x50 bytes */
} GMA900_SYNC_NOTIFY;

/* Runs at DIRQL inside DxgkCbSynchronizeExecution. */
static BOOLEAN NTAPI gma900_sync_notify_cb(PVOID ctx)
{
    GMA900_SYNC_NOTIFY *s = (GMA900_SYNC_NOTIFY *)ctx;

    if (s->device->Interface.DxgkCbNotifyInterrupt != NULL) {
        ((GMA900_CB_NOTIFY_INTERRUPT)
             s->device->Interface.DxgkCbNotifyInterrupt)(
            s->device->DxgkDeviceHandle, &s->notify);
    }
    if (s->device->Interface.DxgkCbQueueDpc != NULL) {
        ((GMA900_CB_QUEUE_DPC)s->device->Interface.DxgkCbQueueDpc)(
            s->device->DxgkDeviceHandle);
    }
    return TRUE;
}

/*
 * preview.62 fence chain (audit 2026-12-17):
 *   SubmitCommand/PreemptCommand (DISPATCH_LEVEL) -> DxgkCbSynchronizeExecution
 *   (DIRQL callback) -> DxgkCbNotifyInterrupt + DxgkCbQueueDpc
 *   -> DxgkDdiDpcRoutine -> DxgkCbNotifyDpc
 * Previously only NotifyInterrupt was called (from DISPATCH_LEVEL, no DPC),
 * so dxgmms1 never closed the fence and TDR fired (0x116, preview.59-61).
 * If the adapter has no interrupt object (e.g. a VM without an IRQ line),
 * DxgkCbSynchronizeExecution fails; fall back to the direct calls.
 */
static void gma900_notify_device(GMA900_DEVICE *device,
                                 GMA900_ABI_NOTIFY_DATA *notify)
{
    if (device == NULL) {
        return;
    }
    if (device->Interface.DxgkCbSynchronizeExecution != NULL &&
        device->Interface.DxgkCbNotifyInterrupt != NULL) {
        GMA900_SYNC_NOTIFY s;
        BOOLEAN retv = FALSE;
        s.device = device;
        RtlCopyMemory(&s.notify, notify, sizeof(s.notify));
        if (NT_SUCCESS(((GMA900_CB_SYNC_EXEC)
                device->Interface.DxgkCbSynchronizeExecution)(
                device->DxgkDeviceHandle, gma900_sync_notify_cb, &s, 0,
                &retv)) && retv) {
            return;
        }
    }
    if (device->Interface.DxgkCbNotifyInterrupt != NULL) {
        ((GMA900_CB_NOTIFY_INTERRUPT)device->Interface.DxgkCbNotifyInterrupt)(
            device->DxgkDeviceHandle, notify);
    }
    if (device->Interface.DxgkCbQueueDpc != NULL) {
        ((GMA900_CB_QUEUE_DPC)device->Interface.DxgkCbQueueDpc)(
            device->DxgkDeviceHandle);
    }
}

/* preview.117: synchronous fence completion that runs entirely on DIRQL
 * (inside DxgkCbSynchronizeExecution), so the ISR cannot interleave. */
typedef struct {
    GMA900_DEVICE *dev;
    ULONG fence_id;
    int force_sync;
    int completed;
} GMA900_SYNC_FENCE_ARG;

static BOOLEAN NTAPI gma900_sync_fence_dirql_cb(PVOID ctx)
{
    GMA900_SYNC_FENCE_ARG *arg = (GMA900_SYNC_FENCE_ARG *)ctx;
    GMA900_DEVICE *dev = arg->dev;
    GMA900_ABI_NOTIFY_DATA notify;

    arg->completed = 0;
    /* a previous HW fence is still in flight: the caller must queue this
     * fence into PRB0 instead of completing it out of order */
    if (!arg->force_sync &&
        gma900_fence_gt(dev->wddm_last_hw_fence,
                        dev->wddm_last_notified_fence)) {
        return TRUE;
    }
    if (gma900_fence_gt(arg->fence_id, dev->wddm_last_notified_fence)) {
        dev->wddm_last_notified_fence = arg->fence_id;
        if (arg->force_sync &&
            !gma900_fence_gt(dev->wddm_last_hw_fence, arg->fence_id)) {
            /* keep in-flight = 0 after the forced synchronous completion */
            dev->wddm_last_hw_fence = arg->fence_id;
        }
        RtlZeroMemory(&notify, sizeof(notify));
        notify.InterruptType = 1; /* DXGK_INTERRUPT_DMA_COMPLETED */
        notify.u.DmaCompleted.SubmissionFenceId = arg->fence_id;
        notify.u.DmaCompleted.NodeOrdinal = 0;
        notify.u.DmaCompleted.EngineOrdinal = 0;
        if (dev->Interface.DxgkCbNotifyInterrupt != NULL) {
            ((VOID (NTAPI *)(HANDLE, PVOID))dev->Interface.DxgkCbNotifyInterrupt)(
                dev->DxgkDeviceHandle, &notify);
        }
        if (dev->Interface.DxgkCbQueueDpc != NULL) {
            ((VOID (NTAPI *)(HANDLE))dev->Interface.DxgkCbQueueDpc)(
                dev->DxgkDeviceHandle);
        }
        dev->wddm_sync_completed++;
    }
    arg->completed = 1;
    return TRUE;
}

static int gma900_try_sync_complete_fence(GMA900_DEVICE *dev, ULONG fence_id,
                                          int force_sync)
{
    GMA900_SYNC_FENCE_ARG arg;
    BOOLEAN retv = FALSE;

    if (dev == NULL) {
        return 0;
    }
    arg.dev = dev;
    arg.fence_id = fence_id;
    arg.force_sync = force_sync;
    arg.completed = 0;
    if (dev->Interface.DxgkCbSynchronizeExecution != NULL) {
        if (NT_SUCCESS(((GMA900_CB_SYNC_EXEC)
                dev->Interface.DxgkCbSynchronizeExecution)(
                dev->DxgkDeviceHandle, gma900_sync_fence_dirql_cb, &arg, 0,
                &retv)) && retv) {
            return arg.completed;
        }
    }
    /* no interrupt object: run the DIRQL callback directly */
    (void)gma900_sync_fence_dirql_cb(&arg);
    return arg.completed;
}

/* preview.119/120: execute one 'G9DM' record: MI_BATCH_BUFFER_START from the
 * batch pool, falling back to the inline PRB0 emission (preview.118). */
static int gma900_exec_dma_record(GMA900_DEVICE *device, gma900_dma_priv *priv,
                                  ULONG fence_id)
{
    const uint32_t *src;
    uint32_t total_dw, cnt = 0;
    int done = 0;

    if (priv == NULL || priv->magic != GMA900_DMA_PRIV_MAGIC ||
        priv->dma_va == NULL || priv->cmd_bytes == 0u) {
        return 0;
    }
    src = (const uint32_t *)((const uint8_t *)priv->dma_va + priv->cmd_offset);
    total_dw = priv->cmd_bytes >> 2;
    if (gma900_use_batch_buffer != 0u) {
        if (gma900_cmd_validate(src, total_dw, &cnt) &&
            gma900_ring_submit_batch(device, src, total_dw, fence_id, 1)) {
            done = 1;
        } else {
            device->batch_fallbacks++;
        }
    }
    if (!done) {
        uint32_t pos = 0;
        uint32_t executed = 0;
        int ok = 1;

        cnt = 0;
        while (pos < total_dw) {
            uint32_t group_start = pos;
            uint32_t group_end;
            uint32_t cmds = 0;
            uint32_t group_dw = 0;
            uint32_t irql;
            uint32_t p;

            while (pos < total_dw) {
                uint32_t pkt = gma900_cmd_packet_dwords(src[pos]);
                if (pkt == 0u || pos + pkt > total_dw) {
                    ok = 0;
                    break;
                }
                if (cmds >= 24u || group_dw + pkt > 192u) {
                    break;
                }
                group_dw += pkt;
                pos += pkt;
                cmds++;
            }
            if (!ok || cmds == 0u) {
                break;
            }
            group_end = pos;
            if (!gma900_ring_reserve_dpc(device, group_dw + 16u, &irql)) {
                ok = 0;
                break;
            }
            for (p = group_start; p < group_end;) {
                uint32_t pkt = gma900_cmd_packet_dwords(src[p]);
                uint32_t k;
                if (pkt > 1u) {
                    gma900_ring_pad_for_packet(&device->ring, pkt);
                }
                for (k = 0; k < pkt; k++) {
                    gma900_ring_put(&device->ring, src[p + k]);
                }
                p += pkt;
            }
            if (group_end >= total_dw) {
                gma900_ring_emit_mi_flush(&device->ring);
            }
            gma900_ring_write_tail(&device->ring);
            gma900_ring_unlock(&device->ring, irql);
            executed += cmds;
        }
        if (ok) {
            done = 1;
            cnt = executed;
        }
    }
    priv->magic = 0; /* never execute twice */
    if (done) {
        device->umd_dma_submitted++;
        device->umd_dma_cmds += cnt;
        if ((priv->flags & GMA900_DMA_FLAG_HAS_3D) != 0u) {
            device->umd_3d_submitted++;
        }
        {
            uint32_t p2 = 0;
            while (p2 < total_dw) {
                uint32_t pkt = gma900_cmd_packet_dwords(src[p2]);
                if (pkt == 0u || p2 + pkt > total_dw) {
                    break;
                }
                if ((src[p2] & 0xFF800000u) == 0x7F000000u) {
                    device->umd_3d_prims++;
                }
                p2 += pkt;
            }
        }
    }
    return done;
}

NTSTATUS NTAPI DxgkDdiSubmitCommand(PVOID hAdapter, PVOID pArg)
{
    gma900_milestone(GMA900_MS_SUBMIT);
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pArg;
    ULONG fence_id;
    GMA900_ABI_NOTIFY_DATA notify;

    if (a == NULL) {
        gma900_sticky("submit-ret", STATUS_INVALID_PARAMETER);
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_SUBMITCOMMAND x86: hDevice/hContext(0), DmaBufferSegmentId(4),
     * DmaBufferPhysicalAddress(8), DmaBufferSize(0x10), ...,
     * SubmissionFenceId(0x2C).  IRQL = DISPATCH_LEVEL. */
    fence_id = a[0x2C / 4];
    gma900_last_fence = fence_id;
    gma900_trace_push(1, "submitCommand", fence_id);

    if (device == NULL) {
        RtlZeroMemory(&notify, sizeof(notify));
        notify.InterruptType = 1;
        notify.u.DmaCompleted.SubmissionFenceId = fence_id;
        gma900_notify_device(device, &notify);
        gma900_sticky("submit-ret", STATUS_SUCCESS);
        return STATUS_SUCCESS;
    }

    device->wddm_last_submitted_fence = fence_id;
    /* preview.116/117: run the pending PRES packets (HW BLT when possible) */
    {
        int hw_emitted = gma900_run_pending(device);

        /* preview.119: a hardware paging FILL already queued BLTs into PRB0 -
         * the paging fence must be closed asynchronously after them */
        if (device->paging_hw_emitted != 0u) {
            device->paging_hw_emitted = 0;
            hw_emitted = 1;
        }

        /* preview.121: single pass over the private data.  If the submission
         * slice [PrivateDataSubmissionStartOffset..EndOffset) is valid and
         * non-empty scan only it; otherwise scan the whole private buffer.
         * A record is executed only when it is READY (all GTT addresses were
         * patched in DxgkDdiRender or DxgkDdiPatch) and dma_va still points
         * at its 'G9CM' header; everything else is counted and retired. */
        if (gma900_enable_umd_dma != 0u && device->ring.ready != 0u) {
            ULONG *pdata = (ULONG *)(ULONG_PTR)a[0x1C / 4];
            ULONG pdata_size = a[0x20 / 4];
            ULONG scan_start = 0;
            ULONG scan_len = 0;

            if (pdata != NULL && pdata_size >= sizeof(gma900_dma_priv)) {
                if (a[0x28 / 4] > a[0x24 / 4] && a[0x28 / 4] <= pdata_size) {
                    scan_start = a[0x24 / 4];
                    scan_len = a[0x28 / 4] - a[0x24 / 4];
                } else {
                    scan_start = 0;
                    scan_len = pdata_size;
                }
            }
            if (pdata != NULL && scan_len >= sizeof(gma900_dma_priv)) {
                UCHAR *b = (UCHAR *)pdata + scan_start;
                ULONG o = 0;

                while (o + sizeof(gma900_dma_priv) <= scan_len) {
                    gma900_dma_priv *priv =
                        (gma900_dma_priv *)(b + o);
                    o += (ULONG)sizeof(gma900_dma_priv);
                    if (priv->magic != GMA900_DMA_PRIV_MAGIC) {
                        continue;
                    }
                    if (priv->dma_va != NULL &&
                        (priv->flags & GMA900_DMA_FLAG_READY) != 0u &&
                        priv->cmd_bytes > 0u &&
                        *(volatile ULONG *)priv->dma_va ==
                            GMA900_CMD_MAGIC) {
                        if (gma900_exec_dma_record(device, priv,
                                                   fence_id)) {
                            hw_emitted = 1;
                        }
                    } else {
                        device->submit_priv_no_va++;
                    }
                    priv->magic = 0; /* never execute / count twice */
                }
            }
        }

        if (gma900_async_fence == 0u) {
            /* synchronous kill-switch mode: wait for the seqno, then complete
             * the fence on DIRQL */
            if (hw_emitted) {
                uint32_t irql, seqno, spins;
                if (gma900_ring_reserve_dpc(device, 16u, &irql)) {
                    seqno = ++device->ring.seqno;
                    gma900_ring_emit_mi_flush(&device->ring);
                    gma900_ring_emit_mi_store_data_index(
                        &device->ring, GMA900_HWS_SEQNO_OFF, seqno);
                    gma900_ring_emit_mi_user_interrupt(&device->ring);
                    gma900_ring_write_tail(&device->ring);
                    gma900_ring_unlock(&device->ring, irql);
                    for (spins = 0; spins < 50000u; spins++) {
                        uint32_t h = device->ring.mmio[GMA900_PRB0_HEAD >> 2] &
                                     GMA900_RING_HEAD_MASK;
                        uint32_t v = *(volatile uint32_t *)(
                            device->ring.hws + GMA900_HWS_SEQNO_OFFSET);
                        if ((h == device->ring.tail) && (v == seqno)) {
                            break;
                        }
                        KeStallExecutionProcessor(1);
                    }
                }
            }
            (void)gma900_try_sync_complete_fence(device, fence_id, 1);
            gma900_sticky("submit-ret", STATUS_SUCCESS);
            return STATUS_SUCCESS;
        }

        /* asynchronous mode (default) */
        if (!hw_emitted) {
            /* try to complete synchronously on DIRQL - but only when no
             * previous HW fence is still in flight */
            if (gma900_try_sync_complete_fence(device, fence_id, 0)) {
                gma900_sticky("submit-ret", STATUS_SUCCESS);
                return STATUS_SUCCESS;
            }
            /* completed == 0: a HW fence is still in flight, queue this one */
        }
        {
            uint32_t irql;
            if (gma900_ring_reserve_dpc(device, 16u, &irql)) {
                gma900_ring_emit_mi_flush(&device->ring);
                gma900_ring_emit_mi_store_data_index(
                    &device->ring, GMA900_HWS_WDDM_FENCE_OFF, fence_id);
                gma900_ring_emit_mi_user_interrupt(&device->ring);
                device->wddm_last_hw_fence = fence_id;
                device->wddm_async_submitted++;
                __asm__ __volatile__("mfence" ::: "memory");
                gma900_ring_write_tail(&device->ring);
                gma900_ring_unlock(&device->ring, irql);
                gma900_sticky("submit-ret", STATUS_SUCCESS);
                return STATUS_SUCCESS; /* completed from the ISR */
            }
            /* ring reserve failed: drain the ring and complete synchronously */
            {
                uint32_t tries;
                for (tries = 0; tries < 5000u; tries++) {
                    uint32_t h = device->ring.mmio[GMA900_PRB0_HEAD >> 2] &
                                 GMA900_RING_HEAD_MASK;
                    if (h == device->ring.tail) {
                        break;
                    }
                    KeStallExecutionProcessor(10);
                }
            }
            (void)gma900_try_sync_complete_fence(device, fence_id, 1);
        }
        gma900_sticky("submit-ret", STATUS_SUCCESS);
        return STATUS_SUCCESS;
    }
}

typedef struct {
    GMA900_DEVICE *dev;
    ULONG preempt_fence;
    ULONG node;
    ULONG engine;
} GMA900_PREEMPT_ARG;

static BOOLEAN NTAPI gma900_preempt_dirql_cb(PVOID ctx)
{
    GMA900_PREEMPT_ARG *arg = (GMA900_PREEMPT_ARG *)ctx;
    GMA900_DEVICE *dev = arg->dev;
    GMA900_ABI_NOTIFY_DATA notify;

    if (dev->ring.hws != NULL) {
        ULONG hws = *(volatile ULONG *)((PUCHAR)dev->ring.hws +
                                        GMA900_HWS_WDDM_FENCE_OFF);
        if (gma900_wddm_fence_can_notify(hws, dev->wddm_last_notified_fence,
                                         dev->wddm_last_hw_fence)) {
            dev->wddm_last_notified_fence = hws;
        }
    }
    RtlZeroMemory(&notify, sizeof(notify));
    notify.InterruptType = 2; /* DXGK_INTERRUPT_DMA_PREEMPTED */
    notify.u.DmaPreempted.PreemptionFenceId = arg->preempt_fence;
    notify.u.DmaPreempted.LastCompletedFenceId = dev->wddm_last_notified_fence;
    notify.u.DmaPreempted.NodeOrdinal = arg->node;
    notify.u.DmaPreempted.EngineOrdinal = arg->engine;
    if (dev->Interface.DxgkCbNotifyInterrupt != NULL) {
        ((VOID (NTAPI *)(HANDLE, PVOID))dev->Interface.DxgkCbNotifyInterrupt)(
            dev->DxgkDeviceHandle, &notify);
    }
    if (dev->Interface.DxgkCbQueueDpc != NULL) {
        ((VOID (NTAPI *)(HANDLE))dev->Interface.DxgkCbQueueDpc)(
            dev->DxgkDeviceHandle);
    }
    return TRUE;
}

NTSTATUS NTAPI DxgkDdiPreemptCommand(PVOID hAdapter, PVOID pArg)
{
    gma900_milestone(GMA900_MS_PREEMPT);
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pArg;
    GMA900_ABI_NOTIFY_DATA notify;

    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_PREEMPTCOMMAND: PreemptionFenceId(0), NodeOrdinal(4),
     * EngineOrdinal(8), Flags(0xC).  Must return STATUS_SUCCESS and report
     * DXGK_INTERRUPT_DMA_PREEMPTED (audit; returning NOT_SUPPORTED gives
     * 0x119 VIDEO_SCHEDULER_INTERNAL_ERROR). */
    gma900_trace_push(1, "preemptCommand", a[0]);
    if (device == NULL) {
        RtlZeroMemory(&notify, sizeof(notify));
        notify.InterruptType = 2;
        notify.u.DmaPreempted.PreemptionFenceId = a[0];
        notify.u.DmaPreempted.LastCompletedFenceId = gma900_last_fence;
        notify.u.DmaPreempted.NodeOrdinal = a[1];
        notify.u.DmaPreempted.EngineOrdinal = a[2];
        gma900_notify_device(device, &notify);
        return STATUS_SUCCESS;
    }
    {
        uint32_t tries;
        GMA900_PREEMPT_ARG arg;
        BOOLEAN retv = FALSE;
        for (tries = 0; tries < 5000u; tries++) { /* up to 50 ms */
            if (!gma900_fence_gt(device->wddm_last_hw_fence,
                                 device->wddm_last_notified_fence)) {
                break;
            }
            KeStallExecutionProcessor(10);
        }
        arg.dev = device;
        arg.preempt_fence = a[0];
        arg.node = a[1];
        arg.engine = a[2];
        if (device->Interface.DxgkCbSynchronizeExecution != NULL) {
            if (!NT_SUCCESS(((GMA900_CB_SYNC_EXEC)
                    device->Interface.DxgkCbSynchronizeExecution)(
                    device->DxgkDeviceHandle, gma900_preempt_dirql_cb, &arg, 0,
                    &retv)) || !retv) {
                (void)gma900_preempt_dirql_cb(&arg);
            }
        } else {
            (void)gma900_preempt_dirql_cb(&arg);
        }
    }
    return STATUS_SUCCESS;
}
static void gma900_paging_map(GMA900_DEVICE *device, ULONG *a, ULONG op)
{
    /* DXGKARG_BUILDPAGINGBUFFER (x86): pDmaBuffer(0), DmaSize(4),
     * pDmaBufferPrivateData(8), size(0xC), Operation(0x10),
     * MultipassOffset(0x14), union at 0x18.
     * MapApertureSegment:   hDevice(0x18), hAllocation(0x1C), SegmentId(0x20),
     *   OffsetInPages(0x24), NumberOfPages(0x28), pMdl(0x2C), Flags(0x30),
     *   MdlOffset(0x34).
     * UnmapApertureSegment: hDevice(0x18), hAllocation(0x1C), SegmentId(0x20),
     *   OffsetInPages(0x24), NumberOfPages(0x28), DummyPage(0x30).
     * hAllocation is the driver handle from CreateAllocation (same as in the
     * VirtualBox WDDM 1.1 driver). */
    ULONG hAlloc = a[0x1C / 4];
    ULONG segId = a[0x20 / 4];
    ULONG offPages = a[0x24 / 4];
    ULONG numPages = a[0x28 / 4];
    GMA900_ALLOC *al = (GMA900_ALLOC *)(ULONG_PTR)hAlloc;
    PULONG gtt;
    ULONG stolenPages, gttEntries, gttPage, i;

    if (device == NULL || device->GttBase == NULL) {
        return;
    }
    gtt = (PULONG)device->GttBase;
    stolenPages = device->StolenSize >> 12;
    gttEntries = device->GttSize >> 2;
    if (al == NULL || al->Magic != GMA900_ALLOC_MAGIC) {
        gma900_trace_push(1, "map-bad-alloc", hAlloc);
        return;
    }
    gttPage = stolenPages + offPages;
    if (numPages == 0 || gttPage >= gttEntries) {
        gma900_trace_push(1, "map-range", gttPage);
        return;
    }
    if (gttPage + numPages > gttEntries) {
        numPages = gttEntries - gttPage;
    }
    if (op == 5 /* MAP_APERTURE_SEGMENT */) {
        PMDL pMdl = (PMDL)(ULONG_PTR)a[0x2C / 4];
        ULONG mdlOffset = a[0x34 / 4];
        PULONG pfns;

        if (pMdl == NULL) {
            gma900_trace_push(1, "map-nomdl", hAlloc);
            return;
        }
        pfns = (PULONG)MmGetMdlPfnArray(pMdl); /* x86: PFN_NUMBER = ULONG */
        for (i = 0; i < numPages; i++) {
            ULONG pfn = pfns[mdlOffset + i];
            /* Gen3 GTT PTE: page frame | present(bit0); bits 1..2 = 0
             * (uncached), as in gen3_ggtt_insert_entries (i915). */
            gtt[gttPage + i] = (pfn << 12) | 0x1u;
        }
        {   /* posting readback (BAR3): force an actual load */
            volatile ULONG tmp = ((volatile ULONG *)gtt)[gttPage + numPages - 1];
            (void)tmp;
        }
        al->Mapped = 1;
        al->SegmentId = segId;
        al->OffsetInPages = offPages;
        al->NumberOfPages = numPages;
        al->MdlOffset = mdlOffset;
        al->pMdl = (ULONG)(ULONG_PTR)pMdl;
        al->GttPage = gttPage;
        {
            PUCHAR va = (PUCHAR)MmGetSystemAddressForMdlSafe(pMdl, NormalPagePriority);
            al->Va = (ULONG)(ULONG_PTR)va;
            al->VaValid = (va != NULL);
        }
        gma900_milestone(GMA900_MS_MAP_APERTURE);
        {
            static char maptext[190];
            static ULONG maplen;
            int n = gma900_snprintf(maptext + maplen, sizeof(maptext) - maplen,
                                    "%x:o%x:n%x ", (unsigned long)hAlloc,
                                    (unsigned long)offPages,
                                    (unsigned long)numPages);
            if (n > 0 && maplen + (ULONG)n < sizeof(maptext) - 1) {
                maplen += (ULONG)n;
            }
            gma900_sticky_text("maps", maptext);
        }
        gma900_sticky("gtt-map-off", offPages);
        gma900_sticky("gtt-map-pages", numPages);
        gma900_sticky("gtt-map-alloc", hAlloc);
        gma900_trace_push(1, "gtt-map", (offPages << 16) | (numPages & 0xFFFFu));
    } else if (op == 6 /* UNMAP_APERTURE_SEGMENT */) {
        ULONG phys = device->ScratchPhys & ~0xFFFu;
        for (i = 0; i < numPages; i++) {
            gtt[gttPage + i] = phys | 0x1u;
        }
        {
            volatile ULONG tmp = ((volatile ULONG *)gtt)[gttPage + numPages - 1];
            (void)tmp;
        }
        al->Mapped = 0;
        gma900_milestone(GMA900_MS_UNMAP_APERTURE);
        {
            static char utext[190];
            static ULONG ulen;
            int n = gma900_snprintf(utext + ulen, sizeof(utext) - ulen,
                                    "%x:o%x:n%x ", (unsigned long)hAlloc,
                                    (unsigned long)offPages,
                                    (unsigned long)numPages);
            if (n > 0 && ulen + (ULONG)n < sizeof(utext) - 1) {
                ulen += (ULONG)n;
            }
            gma900_sticky_text("unmaps", utext);
        }
        gma900_sticky("gtt-unmap-off", offPages);
        gma900_trace_push(1, "gtt-unmap",
                          (offPages << 16) | (numPages & 0xFFFFu));
    }
}

NTSTATUS NTAPI DxgkDdiBuildPagingBuffer(PVOID hAdapter, PVOID pArg)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pArg;
    ULONG op;

    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    op = a[0x10 / 4];
    gma900_milestone(GMA900_MS_BUILD_PAGING);
    gma900_trace_push(1, "buildPagingBuffer", op);
    if (op == 5 || op == 6) {
        gma900_paging_map(device, a, op);
    }
    /* preview.119: hardware DXGK_OPERATION_FILL - 1024-px wide
     * XY_COLOR_BLT stripes (pitch 4096, up to 4096 rows per command) in the
     * GGTT aperture, closed by the paging fence in DxgkDdiSubmitCommand */
    if (op == 1u /* DXGK_OPERATION_FILL */ && device != NULL &&
        gma900_enable_hw_blt != 0u && device->ring.ready != 0u) {
        ULONG fill_size = a[0x18 / 4 + 1];
        ULONG fill_pattern = a[0x18 / 4 + 2];
        ULONG seg_id = a[0x18 / 4 + 3];
        ULONG seg_addr = a[0x18 / 4 + 4];
        if (seg_id == 1u && fill_size >= 4096u &&
            (fill_size & 0xFFFu) == 0u && fill_pattern != 0u) {
            ULONG bar2 = (ULONG)device->bars.bar[2].size;
            ULONG gtt_limit, gtt;
            if (bar2 == 0) {
                bar2 = 0x10000000u;
            }
            gtt_limit = (bar2 > GMA900_RING_RESERVE)
                            ? (bar2 - GMA900_RING_RESERVE)
                            : 0u;
            gtt = device->StolenSize + seg_addr;
            if (gtt >= device->StolenSize && gtt < gtt_limit &&
                (unsigned long long)gtt + fill_size <=
                    (unsigned long long)gtt_limit) {
                ULONG rows = gma900_cmd_fill_rows(fill_size);
                ULONG done = 0;
                int ok = 1;
                while (rows > 0) {
                    ULONG chunk = (rows > 4096u) ? 4096u : rows;
                    uint32_t irql;
                    if (!gma900_ring_reserve_dpc(device, 16u, &irql)) {
                        ok = 0;
                        break;
                    }
                    gma900_ring_emit_xy_color_blt(&device->ring, 4096u, 0, 0,
                                                  1024, (int32_t)chunk,
                                                  gtt + done * 4096u,
                                                  fill_pattern);
                    gma900_ring_write_tail(&device->ring);
                    gma900_ring_unlock(&device->ring, irql);
                    done += chunk;
                    rows -= chunk;
                }
                if (ok) {
                    uint32_t irql;
                    if (gma900_ring_reserve_dpc(device, 8u, &irql)) {
                        gma900_ring_emit_mi_flush(&device->ring);
                        gma900_ring_write_tail(&device->ring);
                        gma900_ring_unlock(&device->ring, irql);
                    }
                    device->paging_hw_fills++;
                    device->paging_fill_bytes += fill_size;
                    device->paging_hw_emitted = 1;
                }
            }
        }
    }
    /*
     * Stage 1 has no GPU ring: emit a no-op and advance pDmaBuffer.  The
     * GTT programming above is what makes the aperture usable for the
     * display and for the CPU-side Present blit.
     */
    {
        ULONG *pbuf = (ULONG *)(ULONG_PTR)a[0]; /* pDmaBuffer */
        ULONG dmasize = a[1];                  /* DmaSize */
        if (pbuf != NULL && dmasize >= 4) {
            *pbuf = 0; /* MI_NOOP */
            a[0] = (ULONG)(ULONG_PTR)(pbuf + 1);
        }
    }
    return STATUS_SUCCESS;
}

/*
 * DxgkDdiEscape - DXGKARG_ESCAPE (x86):
 *   +0x00 hDevice, +0x04 Flags, +0x08 pPrivateDriverData,
 *   +0x0C PrivateDriverDataSize, +0x10 hContext.
 * preview.113: private data carries a gma900_ring_escape request
 * (gma900-diag.exe --test-ring); everything else is rejected politely.
 */
NTSTATUS NTAPI DxgkDdiEscape(PVOID hAdapter, PVOID pEscape)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pEscape;

    gma900_trace_push(0, "escape", 0);
    if (device == NULL || a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* per-op size validation happens inside gma900_ring_escape_io (the
     * ring / BLT test / BLT stats escape structures differ in size) */
    if (a[3] < 8u || a[2] == 0) {
        return STATUS_NOT_SUPPORTED;
    }
    return gma900_ring_escape_io(device, (PVOID)(ULONG_PTR)a[2], a[3]);
}
GMA900_STUB_2(DxgkDdiStopCapture)
GMA900_STUB_2(DxgkDdiCreateOverlay)
/*
 * DxgkDdiOpenAllocation - DXGKARG_OPENALLOCATION:
 *   +0x00 NumAllocations, +0x04 pOpenAllocation, +0x08 pPrivateDriverData,
 *   +0x0C PrivateDriverSize, +0x10 Flags.
 * DXGK_OPENALLOCATIONINFO (0x10 bytes): hAllocation (in, the handle the
 * driver returned from CreateAllocation), pPrivateDriverData, its size,
 * hDeviceSpecificAllocation (out).  preview.55 history showed the OS opening
 * the freshly created 0x300000-byte shadow surface; we hand back the same
 * allocation pointer as the device-specific handle.
 */
typedef VOID *(NTAPI *GMA900_CB_GETHANDLEDATA)(PVOID pArgs);

NTSTATUS NTAPI DxgkDdiOpenAllocation(PVOID hDevice, PVOID pArg)
{
    gma900_milestone(GMA900_MS_OPEN_ALLOC);
    GMA900_DEVICE *device = (GMA900_DEVICE *)hDevice;
    ULONG *a = (ULONG *)pArg;
    ULONG num, i;
    ULONG *infos;

    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    num = a[0];
    infos = (ULONG *)(ULONG_PTR)a[1];
    gma900_mark_stage("open-alloc", num);
    if (infos == NULL || device == NULL ||
        device->Interface.DxgkCbGetHandleData == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    for (i = 0; i < num; i++) {
        ULONG *oi = infos + i * 4;
        ULONG gh[3];
        GMA900_ALLOC *al;
        /* pOpenAllocation[i].hAllocation is a D3DKMT handle assigned by
         * dxgkrnl, not our pointer: translate it through the handle table
         * (VirtualBox does the same via DxgkCbGetHandleData).  Calling the
         * old direct-deref crashed with 0x7E/0xC0000005 at gma900+0x33F0. */
        gh[0] = oi[0];
        gh[1] = 1; /* DXGK_HANDLE_ALLOCATION */
        gh[2] = 0;
        al = (GMA900_ALLOC *)((GMA900_CB_GETHANDLEDATA)
                                  device->Interface.DxgkCbGetHandleData)(gh);
        if (al == NULL || al->Magic != GMA900_ALLOC_MAGIC) {
            return STATUS_INVALID_PARAMETER;
        }
        oi[3] = (ULONG)(ULONG_PTR)al; /* hDeviceSpecificAllocation */
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiCloseAllocation(PVOID hDevice, PVOID pArg)
{
    ULONG *a = (ULONG *)pArg;

    UNREFERENCED_PARAMETER(hDevice);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    gma900_mark_stage("close-alloc", a[0]);
    return STATUS_SUCCESS;
}
typedef struct _GMA900_CONTEXT {
    ULONG Magic;
    ULONG NodeOrdinal;
    ULONG EngineAffinity;
    GMA900_DEVICE *Device; /* preview.118: back-pointer for DxgkDdiRender */
} GMA900_CONTEXT;
#define GMA900_CONTEXT_MAGIC 0x54584347u /* 'GCXT' */

NTSTATUS NTAPI DxgkDdiCreateContext(PVOID hDevice, PVOID pArg)
{
    ULONG *a = (ULONG *)pArg;
    GMA900_CONTEXT *ctx;

    UNREFERENCED_PARAMETER(hDevice);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_CREATECONTEXT: hContext(0), NodeOrdinal(4), EngineAffinity(8),
     * Flags(0xC), pPrivateDriverData(0x10), size(0x14), ContextInfo(0x18..). */
    ctx = (GMA900_CONTEXT *)ExAllocatePoolWithTag(
        NonPagedPoolNx, sizeof(*ctx), GMA900_POOL_TAG);
    if (ctx == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(ctx, sizeof(*ctx));
    ctx->Magic = GMA900_CONTEXT_MAGIC;
    ctx->NodeOrdinal = a[1];
    ctx->EngineAffinity = a[2];
    ctx->Device = (GMA900_DEVICE *)hDevice;
    a[0] = (ULONG)(ULONG_PTR)ctx; /* hContext out */
    a[0x18 / 4 + 0] = 0x10000;    /* ContextInfo.DmaBufferSize */
    a[0x18 / 4 + 1] = 0;          /* DmaBufferSegmentSet */
    a[0x18 / 4 + 2] = 0x400;      /* DmaBufferPrivateDataSize (preview.120: 36 records) */
    a[0x18 / 4 + 3] = 0x100;      /* AllocationListSize */
    a[0x18 / 4 + 4] = 0x100;      /* PatchLocationListSize */
    a[0x18 / 4 + 5] = 0;          /* DmaBufferAllocationGroup */
    gma900_trace_push(1, "createContext", a[1]);
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI DxgkDdiRender(PVOID hContext, PVOID pArg)
{
    ULONG *a = (ULONG *)pArg;
    ULONG *cmd;
    ULONG cmd_len;
    ULONG *dma;
    ULONG dma_size;
    ULONG *pl_in, *pl_out;
    ULONG in_size, out_size;
    ULONG *pdata;
    ULONG pdata_size;
    GMA900_CONTEXT *ctx = (GMA900_CONTEXT *)hContext;
    GMA900_DEVICE *device = NULL;

    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /*
     * DXGKARG_RENDER x86: pCommand(0), CommandLength(4), pDmaBuffer(8),
     * DmaSize(0xC), pDmaBufferPrivateData(0x10), size(0x14),
     * pAllocationList(0x18), AllocationListSize(0x1C),
     * pPatchLocationListIn(0x20), PatchLocationListInSize(0x24),
     * pPatchLocationListOut(0x28), PatchLocationListOutSize(0x2C),
     * MultipassOffset(0x30), DmaBufferSegmentId(0x34),
     * DmaBufferPhysicalAddress(0x38).
     *
     * preview.118: a 'G9CM' command buffer from the UMD is validated against
     * the Gen3 opcode whitelist, copied into the DMA buffer and described by
     * a 'G9DM' gma900_dma_priv in the DMA buffer private data.  Anything
     * else keeps the legacy passthrough behaviour.
     */
    cmd = (ULONG *)(ULONG_PTR)a[0];
    cmd_len = a[1];
    dma = (ULONG *)(ULONG_PTR)a[2];
    dma_size = a[3];
    pdata = (ULONG *)(ULONG_PTR)a[4];
    pdata_size = a[5];
    pl_in = (ULONG *)(ULONG_PTR)a[8];
    in_size = a[9];
    pl_out = (ULONG *)(ULONG_PTR)a[10];
    out_size = a[11];
    if (ctx != NULL && ctx->Magic == GMA900_CONTEXT_MAGIC) {
        device = ctx->Device;
    }
    if (device == NULL) {
        device = gma900_device;
    }
    gma900_sticky_max("render-bytes", cmd_len);
    if (cmd == NULL || cmd_len == 0 || dma == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    if (cmd_len >= sizeof(gma900_cmd_hdr) &&
        ((const gma900_cmd_hdr *)cmd)->magic == GMA900_CMD_MAGIC) {
        const gma900_cmd_hdr *hdr = (const gma900_cmd_hdr *)cmd;
        const uint32_t *cmd_dw =
            (const uint32_t *)((const uint8_t *)cmd + sizeof(gma900_cmd_hdr));
        uint32_t num_dw;
        uint32_t cmd_cnt = 0;

        if (hdr->version != GMA900_CMD_VERSION ||
            (hdr->cmd_bytes & 3u) != 0u ||
            (ULONG)sizeof(gma900_cmd_hdr) + hdr->cmd_bytes > cmd_len) {
            gma900_sticky("umd-dma-hdr", hdr->cmd_bytes);
            return STATUS_INVALID_PARAMETER;
        }
        if (gma900_enable_hw_3d == 0u &&
            (hdr->flags & GMA900_CMD_FLAG_HAS_3D) != 0u) {
            gma900_sticky("umd-dma-3d-off", hdr->cmd_bytes);
            return STATUS_NOT_SUPPORTED;
        }
        num_dw = hdr->cmd_bytes >> 2;
        if (!gma900_cmd_validate(cmd_dw, num_dw, &cmd_cnt)) {
            gma900_sticky("umd-dma-bad", hdr->cmd_bytes);
            return STATUS_INVALID_PARAMETER;
        }
        /* preview.120: WDDM contract - if the current DMA buffer cannot take
         * this Render (DmaSize, private data or patch-list capacity), bounce
         * it back with STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER instead of
         * overflowing the 256-byte private data (the preview.118/119 root
         * cause of umd_dma_rendered >> umd_dma_patched). */
        if (!gma900_cmd_render_fits(
                cmd_len, dma_size,
                pdata != NULL ? pdata_size : 0u, in_size, out_size)) {
            if (device != NULL) {
                device->render_insuff_dma++;
                device->diag_last_render_pl_in = in_size;
                device->diag_last_render_priv_sz = pdata_size;
            }
            gma900_sticky("render-insuff-dma", cmd_len);
            return (NTSTATUS)GMA900_CMD_STATUS_INSUFFICIENT_DMA_BUFFER;
        }
        if (device != NULL) {
            device->diag_last_render_pl_in = in_size;
            device->diag_last_render_priv_sz = pdata_size;
        }
        {
            UCHAR *dma_base = (UCHAR *)dma;
            ULONG pl_cnt = 0;
            ULONG prepatched = 0;
            ULONG bar2 = (ULONG)device->bars.bar[2].size;
            ULONG gtt_limit;
            ULONG *pdata2 = pdata;

            if (device != NULL) {
                if (bar2 == 0) {
                    bar2 = 0x10000000u;
                }
                gtt_limit = (bar2 > GMA900_RING_RESERVE)
                                ? (bar2 - GMA900_RING_RESERVE)
                                : 0u;
            } else {
                gtt_limit = 0u;
            }
            RtlCopyMemory(dma, cmd, cmd_len);
            a[2] = (ULONG)(ULONG_PTR)((PUCHAR)dma + cmd_len);
            if (pl_in != NULL && pl_out != NULL && in_size != 0 &&
                out_size != 0) {
                ULONG n = (in_size < out_size) ? in_size : out_size;
                ULONG i;
                const ULONG *alist = (const ULONG *)(ULONG_PTR)a[6];
                ULONG alist_size = a[7];

                for (i = 0; i < n; i++) {
                    const ULONG *pl = pl_in + i * 6;
                    ULONG patch_off = pl[4];
                    if (pl[0] >= a[7] /* AllocationListSize */) {
                        return STATUS_INVALID_PARAMETER;
                    }
                    if (patch_off < (ULONG)sizeof(gma900_cmd_hdr) ||
                        !gma900_cmd_validate_patch_offset(
                            cmd_dw, num_dw,
                            patch_off - (ULONG)sizeof(gma900_cmd_hdr))) {
                        gma900_sticky("umd-dma-badpatch", patch_off);
                        return STATUS_INVALID_PARAMETER;
                    }
                }
                /* preview.121: pre-patch the GTT addresses right here, so a
                 * DxgkDdiSubmitCommand that skips DxgkDdiPatch (no allocation
                 * moved since Render - the normal WDDM 1.1 case) can execute
                 * the buffer directly.  priv->dma_va is always the VA of this
                 * record's 'G9CM' header. */
                if (device != NULL && alist != NULL &&
                    gtt_limit != 0u) {
                    for (i = 0; i < n; i++) {
                        const ULONG *pl = pl_in + i * 6;
                        ULONG alloc_index = pl[0];
                        ULONG alloc_offset = pl[3];
                        ULONG patch_off = pl[4];
                        const ULONG *al;
                        GMA900_ALLOC *alloc;
                        ULONG gtt;

                        if (alloc_index >= alist_size) {
                            continue;
                        }
                        al = alist + alloc_index * 4;
                        alloc = gma900_as_alloc(al[0]);
                        if (alloc == NULL ||
                            alloc->Magic != GMA900_ALLOC_MAGIC ||
                            alloc->Mapped == 0u) {
                            continue;
                        }
                        gtt = device->StolenSize +
                              (alloc->OffsetInPages << 12) + alloc_offset;
                        if (gtt < device->StolenSize || gtt >= gtt_limit) {
                            continue;
                        }
                        if (patch_off >= (ULONG)sizeof(gma900_cmd_hdr) &&
                            patch_off + 4u <= cmd_len) {
                            *(ULONG *)(dma_base + patch_off) = gtt;
                            prepatched++;
                        }
                    }
                }
                pl_cnt = n;
                RtlCopyMemory(pl_out, pl_in, n * 0x18u);
                a[10] = (ULONG)(ULONG_PTR)((PUCHAR)pl_out + n * 0x18u);
            }
            if (pdata2 != NULL && pdata_size >= sizeof(gma900_dma_priv)) {
                gma900_dma_priv *priv = (gma900_dma_priv *)pdata2;
                RtlZeroMemory(priv, sizeof(*priv));
                priv->magic = GMA900_DMA_PRIV_MAGIC;
                priv->cmd_offset = (ULONG)sizeof(gma900_cmd_hdr);
                priv->cmd_bytes = hdr->cmd_bytes;
                priv->patched_cnt = prepatched;
                priv->total_len = cmd_len;
                priv->dma_va = dma_base;
                priv->flags = hdr->flags |
                              ((prepatched == pl_cnt)
                                   ? GMA900_DMA_FLAG_READY
                                   : 0u);
                /* several Render records can share one DMA buffer (and its
                 * private data): advance the private data pointer */
                a[4] = (ULONG)(ULONG_PTR)((PUCHAR)pdata2 +
                                          sizeof(gma900_dma_priv));
            }
        }
        if (device != NULL) {
            device->umd_dma_rendered++;
        }
        gma900_sticky("render-umd-dma", cmd_len);
        return STATUS_SUCCESS;
    }

    /* legacy passthrough (non-'G9CM' command streams) */
    if (cmd_len > dma_size) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlCopyMemory(dma, cmd, cmd_len);
    a[2] = (ULONG)(ULONG_PTR)((PUCHAR)dma + cmd_len);
    if (pl_in != NULL && pl_out != NULL && in_size != 0 && out_size != 0) {
        ULONG n = (in_size < out_size) ? in_size : out_size;
        RtlCopyMemory(pl_out, pl_in, n * 0x18u);
        a[10] = (ULONG)(ULONG_PTR)((PUCHAR)pl_out + n * 0x18u);
    }
    /* preview.119: non-'G9CM' renders leave the private data untouched */
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI DxgkDdiPresent(PVOID hContext, PVOID pArg)
{
    ULONG *a = (ULONG *)pArg;
    ULONG flags = 0;

    UNREFERENCED_PARAMETER(hContext);
    gma900_milestone(GMA900_MS_PRESENT);
    if (a == NULL) {
        gma900_sticky("present-ret", STATUS_INVALID_PARAMETER);
        return STATUS_INVALID_PARAMETER;
    }
    /*
     * DXGKARG_PRESENT x86 (verified by the raw parg dump, preview.67):
     * pDmaBuffer(0), DmaSize(4), pDmaBufferPrivateData(8), size(0xC),
     * pAllocationList(0x10), pPatchLocationListOut(0x14), size(0x18),
     * MultipassOffset(0x1C), Color(0x20), DstRect(0x24), SrcRect(0x34),
     * SubRectCnt(0x44), pDstSubRects(0x48), FlipInterval(0x4C), Flags(0x50),
     * DmaBufferSegmentId(0x54), DmaBufferPhysicalAddress(0x58).
     */
    if (gma900_parg_dumped == 0) {
        char buf[180];
        int bi = 0;
        ULONG k;
        gma900_parg_dumped = 1;
        for (k = 0; k < 24 && bi < 140; k++) {
            int n = gma900_snprintf(buf + bi, sizeof(buf) - bi, "%x:%x ",
                                    (unsigned)(k * 4), (unsigned long)a[k]);
            if (n <= 0) break;
            bi += n;
        }
        gma900_sticky_text("parg", buf);
    }
    {
        GMA900_PRESENT_PACKET *pk = (GMA900_PRESENT_PACKET *)(ULONG_PTR)a[0];
        ULONG dmasize = a[1];
        ULONG subcnt = a[0x44 / 4];
        ULONG *subrects = (ULONG *)(ULONG_PTR)a[0x48 / 4];
        ULONG *alist = (ULONG *)(ULONG_PTR)a[0x10 / 4];
        ULONG *plist = (ULONG *)(ULONG_PTR)a[0x14 / 4];
        ULONG psize = a[0x18 / 4];
        ULONG src_h = 0, dst_h = 0;
        ULONG total, need = 0;
        ULONG *subdst;

        flags = a[0x50 / 4];
        if (flags & 4u /* Flip */) {
            gma900_present_flip_cnt++;
            gma900_sticky("present-flip-cnt", gma900_present_flip_cnt);
        }
        if (subcnt > GMA900_PRESENT_MAX_SUBRECTS) {
            subcnt = GMA900_PRESENT_MAX_SUBRECTS;
        }
        if ((ULONG)(ULONG_PTR)subrects < 0x80000000u) {
            /* not a kernel pointer: no valid subrect list */
            subcnt = 0;
        }
        total = sizeof(GMA900_PRESENT_PACKET) + subcnt * 16;
        if (alist != NULL) {
            src_h = alist[4]; /* DXGK_ALLOCATIONLIST stride 0x10: index 1 */
            dst_h = alist[8]; /* index 2 */
            if (gma900_as_alloc(src_h) == NULL && gma900_as_alloc(dst_h) == NULL) {
                /* Win7 union may point at DXGK_PRESENTALLOCATIONINFO (0x20) */
                if (gma900_as_alloc(alist[8]) != NULL ||
                    gma900_as_alloc(alist[16]) != NULL) {
                    src_h = alist[8];
                    dst_h = alist[16];
                }
            }
        }
        if (plist != NULL) {
            /* preview.94: Flip (0x4) needs the same source patch slot as
             * Blt (0x1). */
            if (((flags & 1 /* Blt */) || (flags & 4 /* Flip */)) &&
                src_h != 0) {
                need++;
            }
            if (dst_h != 0) need++;
        }
        /* preview.98: a Flip present comes with no DMA buffer at all
         * (dmasize == 0, pDmaBuffer == NULL, patch list size 0) - the flip
         * itself is performed by DxgkDdiSetVidPnSourceAddress at VSync.
         * Do not ask for a DMA buffer here: that made dxgkrnl return
         * STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER. */
        if ((flags & 4u /* Flip */) && (pk == NULL || dmasize == 0)) {
            gma900_sticky("flip-nodma", dmasize);
            gma900_sticky("present-ret", STATUS_SUCCESS);
            return STATUS_SUCCESS;
        }
        if (pk == NULL || total > dmasize ||
            (plist != NULL && psize < need * 0x18)) {
            /* dxgkrnl flushes the current DMA buffer and calls us again */
            gma900_sticky("present-dma-full", total);
            gma900_sticky("present-dmasize", dmasize);
            gma900_sticky("present-psize", psize);
            gma900_sticky("present-need", need);
            gma900_sticky("present-flags", flags);
            gma900_sticky("present-pk", (ULONG)(ULONG_PTR)pk);
            gma900_sticky("present-alist", (ULONG)(ULONG_PTR)alist);
            gma900_sticky("present-subcnt", subcnt);
            gma900_sticky("present-ret", STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER);
            return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
        }
        RtlZeroMemory(pk, sizeof(*pk));
        pk->Magic = GMA900_PRESENT_MAGIC;
        pk->PacketBytes = total;
        pk->Flags = flags;
        pk->Color = a[0x20 / 4];
        pk->DstLeft = a[0x24 / 4];
        pk->DstTop = a[0x28 / 4];
        pk->DstRight = a[0x2C / 4];
        pk->DstBottom = a[0x30 / 4];
        pk->SrcLeft = a[0x34 / 4];
        pk->SrcTop = a[0x38 / 4];
        pk->SrcRight = a[0x3C / 4];
        pk->SrcBottom = a[0x40 / 4];
        pk->SrcAlloc = src_h;
        pk->DstAlloc = dst_h;
        pk->SubRectCnt = subcnt;
        subdst = (ULONG *)((PUCHAR)pk + sizeof(GMA900_PRESENT_PACKET));
        if (subcnt != 0) {
            ULONG i;
            for (i = 0; i < subcnt * 4; i++) {
                subdst[i] = subrects[i];
            }
        }
        a[0] = (ULONG)(ULONG_PTR)((PUCHAR)pk + total);
        if (gma900_pending_tail - gma900_pending_head <
            GMA900_PRESENT_MAX_PENDING) {
            gma900_pending_pkts[gma900_pending_tail % GMA900_PRESENT_MAX_PENDING] = pk;
            gma900_pending_tail++;
        } else {
            gma900_sticky("pending-full", 1);
        }
        gma900_sticky_max("max-pending-pkts",
                          gma900_pending_tail - gma900_pending_head);
        gma900_sticky_max("max-subrects", subcnt);
        /*
         * preview.70: dxgmms1 maps the allocations referenced by the output
         * patch-location list through BuildPagingBuffer(MAP_APERTURE_SEGMENT).
         */
        if (plist != NULL && need != 0) {
            ULONG n = 0;
            if (((flags & 1 /* Blt */) || (flags & 4 /* Flip */)) &&
                src_h != 0) {
                ULONG *pe = plist + n * 6;
                pe[0] = 1;    /* AllocationIndex: DXGK_PRESENT_SOURCE_INDEX */
                pe[1] = 1;    /* SlotId */
                pe[2] = 1;    /* DriverId */
                pe[3] = 0;    /* AllocationOffset */
                pe[4] = 0x3C; /* PatchOffset: SrcPatchSlot */
                pe[5] = 0;
                n++;
            }
            if (dst_h != 0) {
                ULONG *pe = plist + n * 6;
                pe[0] = 2;    /* DXGK_PRESENT_DESTINATION_INDEX */
                pe[1] = 2;
                pe[2] = 2;
                pe[3] = 0;
                pe[4] = 0x40; /* DstPatchSlot */
                pe[5] = 0;
                n++;
            }
            if (n != 0) {
                a[0x14 / 4] = (ULONG)(ULONG_PTR)(plist + n * 6);
            }
            gma900_sticky("patchlist-n", n);
        }
        gma900_sticky("patchlist-size", psize);
    }
    gma900_sticky("present-flags", flags);
    gma900_sticky("present-ret", STATUS_SUCCESS);
    if (gma900_present_seen <= 2) {
        gma900_trace_push(1, "present-flags", flags);
        gma900_trace_push(1, "present-dst",
                          ((a[0x2C / 4] - a[0x24 / 4]) << 16) |
                              ((a[0x30 / 4] - a[0x28 / 4]) & 0xFFFFu));
        gma900_trace_push(1, "present-subrects", a[0x44 / 4]);
    }
    return STATUS_SUCCESS;
}
GMA900_STUB_2(DxgkDdiUpdateOverlay)
GMA900_STUB_2(DxgkDdiFlipOverlay)
NTSTATUS NTAPI DxgkDdiSetDisplayPrivateDriverFormat(PVOID hAdapter, PVOID pArg)
{
    /* preview.93: dxgkrnl calls this during SetDisplayMode; NOT_SUPPORTED
     * made the mode set fail. */
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pArg);
    gma900_mark_stage("set-private-driver-format", 0);
    return STATUS_SUCCESS;
}
GMA900_STUB_2(DxgkDdiDescribePageTable)
GMA900_STUB_2(DxgkDdiUpdatePageTable)
GMA900_STUB_2(DxgkDdiUpdatePageDirectory)
GMA900_STUB_2(DxgkDdiMovePageDirectory)
GMA900_STUB_2(DxgkDdiSubmitRender)
GMA900_STUB_2(DxgkDdiCreateAllocation2)
GMA900_STUB_2(DxgkDdiRenderKm)
GMA900_STUB_2(DxgkDdiQueryVidPnHWCapability)

GMA900_STUB_2_OK(DxgkDdiSetPalette)
/* ------------------------------------------------------------------ */
/* preview.73: hardware cursor (Gen3, 64x64 ARGB, physical address)   */
/* ------------------------------------------------------------------ */
#define GMA900_CURACNTR 0x70080u
#define GMA900_CURABASE 0x70084u
#define GMA900_CURAPOS  0x70088u
#define GMA900_CURBCNTR 0x700C0u
#define GMA900_CURBBASE 0x700C4u
#define GMA900_CURBPOS  0x700C8u
#define GMA900_CURSOR_MODE_64_ARGB_AX 0x27u
#define GMA900_CURSOR_PIPE_B (1u << 28)

static void gma900_cursor_regs(GMA900_DEVICE *device, ULONG *cntr, ULONG *base,
                               ULONG *pos)
{
    if (device->PipeIndex == 1u) {
        *cntr = GMA900_CURBCNTR;
        *base = GMA900_CURBBASE;
        *pos = GMA900_CURBPOS;
    } else {
        *cntr = GMA900_CURACNTR;
        *base = GMA900_CURABASE;
        *pos = GMA900_CURAPOS;
    }
}

static void gma900_cursor_flush(PVOID buf, ULONG bytes)
{
#if defined(__i386__)
    PUCHAR p = (PUCHAR)buf;
    ULONG i;
    for (i = 0; i < bytes; i += 64u) {
        __asm__ __volatile__("clflush (%0)" :: "r"(p + i) : "memory");
    }
    __asm__ __volatile__("mfence" ::: "memory");
#else
    (void)buf;
    (void)bytes;
#endif
}

static ULONG gma900_cursor_mode(GMA900_DEVICE *device)
{
    return GMA900_CURSOR_MODE_64_ARGB_AX |
           ((device->PipeIndex == 1u) ? GMA900_CURSOR_PIPE_B : 0u);
}

NTSTATUS NTAPI DxgkDdiSetPointerShape(PVOID hAdapter, PVOID pArg)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pArg;
    ULONG flags, width, height, pitch, pixels;

    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_SETPOINTERSHAPE x86: Flags(0), Width(4), Height(8), Pitch(0xC),
     * VidPnSourceId(0x10), pPixels(0x14), XHot(0x18), YHot(0x1C). */
    flags = a[0];
    width = a[1];
    height = a[2];
    pitch = a[3];
    pixels = a[5];
    gma900_sticky("ptr-shape-flags", flags);
    gma900_sticky("ptr-shape-wh", (width << 16) | (height & 0xFFFFu));
    if (device == NULL || device->CursorBuf == NULL) {
        return STATUS_SUCCESS;
    }
    {
        PUCHAR buf = (PUCHAR)device->CursorBuf;
        ULONG y;
        ULONG w = width, h = height;

        RtlZeroMemory(buf, 0x4000u);
        if (w > 64u) w = 64u;
        if (h > 64u) h = 64u;
        if ((flags & 2u /* Color */) && pixels != 0 && pitch != 0) {
            PUCHAR src = (PUCHAR)(ULONG_PTR)pixels;
            for (y = 0; y < h; y++) {
                RtlCopyMemory(buf + y * 256u, src + y * pitch, w * 4u);
            }
        } else if ((flags & 1u /* Monochrome */) && pixels != 0 && pitch != 0) {
            PUCHAR src = (PUCHAR)(ULONG_PTR)pixels;
            ULONG andBytes = pitch * height;
            static UCHAR inv[64 * 64];
            RtlZeroMemory(inv, sizeof(inv));
            for (y = 0; y < h; y++) {
                ULONG x;
                for (x = 0; x < w; x++) {
                    int ab = (src[y * pitch + (x >> 3)] >> (7 - (x & 7))) & 1;
                    int xb = (src[andBytes + y * pitch + (x >> 3)] >> (7 - (x & 7))) & 1;
                    ULONG px;
                    /* preview.87: monochrome cursor with XOR (e.g. the I-beam
                     * in a white text field).  AND=1 XOR=1 -> black, the
                     * transparent pixels next to it become a white outline. */
                    if (ab) {
                        px = xb ? 0xFF000000u : 0x00000000u;
                        if (xb) {
                            inv[y * 64 + x] = 1;
                        }
                    } else {
                        px = xb ? 0xFFFFFFFFu : 0xFF000000u;
                    }
                    *(ULONG *)(buf + y * 256u + x * 4u) = px;
                }
            }
            for (y = 0; y < h; y++) {
                ULONG x;
                for (x = 0; x < w; x++) {
                    ULONG px = *(ULONG *)(buf + y * 256u + x * 4u);
                    if (px != 0x00000000u) {
                        continue;
                    }
                    if ((x > 0 && inv[y * 64 + x - 1]) ||
                        (x + 1 < w && inv[y * 64 + x + 1]) ||
                        (y > 0 && inv[(y - 1) * 64 + x]) ||
                        (y + 1 < h && inv[(y + 1) * 64 + x])) {
                        *(ULONG *)(buf + y * 256u + x * 4u) = 0xFFFFFFFFu;
                    }
                }
            }
        } else if ((flags & 4u /* MaskedColor */) && pixels != 0 && pitch != 0) {
            PUCHAR src = (PUCHAR)(ULONG_PTR)pixels;
            for (y = 0; y < h; y++) {
                RtlCopyMemory(buf + y * 256u, src + y * pitch, w * 4u);
            }
        }
        gma900_cursor_flush(buf, 0x4000u);
        {
            ULONG cntr, base, pos;
            gma900_cursor_regs(device, &cntr, &base, &pos);
            gma900_mmio_write(device, cntr, gma900_cursor_mode(device));
            gma900_mmio_write(device, base, device->CursorPhys); /* arming */
        }
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiSetPointerPosition(PVOID hAdapter, PVOID pArg)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pArg;
    INT x, y;
    ULONG flags;

    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_SETPOINTERPOSITION x86: VidPnSourceId(0), X(4), Y(8),
     * Flags(0xC) - Visible bit 0. */
    x = (INT)a[1];
    y = (INT)a[2];
    flags = a[3];
    gma900_sticky("ptr-pos-flags", flags);
    if (device == NULL || device->MmioBase == NULL) {
        return STATUS_SUCCESS;
    }
    {
        ULONG cntr, base, pos;

        gma900_cursor_regs(device, &cntr, &base, &pos);
        if (flags & 1u /* Visible */) {
            ULONG ax = (x < 0) ? (ULONG)(-x) : (ULONG)x;
            ULONG ay = (y < 0) ? (ULONG)(-y) : (ULONG)y;
            ULONG posval = (ax & 0xFFFu) | ((x < 0) ? 0x8000u : 0u) |
                           ((ay & 0xFFFu) << 16) |
                           ((y < 0) ? 0x80000000u : 0u);
            gma900_mmio_write(device, pos, posval);
            gma900_mmio_write(device, cntr, gma900_cursor_mode(device));
            gma900_mmio_write(device, base, device->CursorPhys);
            gma900_sticky("ptr-pos-seen", posval);
        } else {
            gma900_mmio_write(device, cntr, 0u);
            /* Gen3 needs the arming write (CURxBASE) for the disable to
             * take effect */
            gma900_mmio_write(device, base, device->CursorPhys);
        }
    }
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI DxgkDdiCollectDbgInfo(PVOID hAdapter, PVOID pArg)
{
    ULONG *a = (ULONG *)pArg;
    VOID *buffer;
    ULONG size;

    UNREFERENCED_PARAMETER(hAdapter);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_COLLECTDBGINFO: Reason(0), pBuffer(4), BufferSize(8),
     * pExtension(0xC).  dxgkrnl stores the buffer content in the minidump:
     * copy the ASCII trace ring here so a bugcheck keeps the history.
     * No registry access - this DDI may run at a high IRQL. */
    buffer = (VOID *)(ULONG_PTR)a[1];
    size = a[2];
    if (buffer != NULL && size != 0) {
        gma900_trace_format((char *)buffer, size);
    }
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI DxgkDdiQueryCurrentFence(PVOID hAdapter, PVOID pArg)
{
    gma900_milestone(GMA900_MS_CURRENT_FENCE);
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pArg;
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_QUERYCURRENTFENCE: UINT CurrentFence at offset 0.
     * preview.117: the last fence notified to dxgkrnl; while a HW fence is
     * in flight peek at HWS[0x84] with the wrap-safe monotone decision (no
     * "!=" comparison - a stale HWS value must not be reported). */
    if (device != NULL) {
        ULONG notified = device->wddm_last_notified_fence;
        ULONG last_hw = device->wddm_last_hw_fence;
        ULONG hws = 0;
        if (device->ring.hws != NULL) {
            hws = *(volatile ULONG *)((PUCHAR)device->ring.hws +
                                      GMA900_HWS_WDDM_FENCE_OFF);
        }
        if (gma900_wddm_fence_can_notify(hws, notified, last_hw)) {
            a[0] = hws;
        } else {
            a[0] = (notified != 0u) ? notified : gma900_last_fence;
        }
    } else {
        a[0] = gma900_last_fence;
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiResetFromTimeout(PVOID hAdapter)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    gma900_milestone(GMA900_MS_RESET_TIMEOUT);
    gma900_trace_push(0, "resetFromTimeout", 0);
    /* preview.116: stop/wipe/restart the ring and re-run the self-test */
    if (device != NULL) {
        gma900_ring_reset(device);
        gma900_sticky("ring-ready", device->ring.ready);
        gma900_sticky("ring-resets", device->ring.reset_count);
    }
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI DxgkDdiRestartFromTimeout(PVOID hAdapter)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    gma900_trace_push(0, "restartFromTimeout", 0);
    if (device != NULL) {
        gma900_sticky("restart-ring-ready", device->ring.ready);
        if (device->ring.ready == 0u && device->ring.ring != NULL) {
            gma900_ring_reset(device);
        }
    }
    return STATUS_SUCCESS;
}
GMA900_STUB_1_OK(DxgkDdiDestroyDevice)
NTSTATUS NTAPI DxgkDdiDestroyContext(PVOID hContext)
{
    GMA900_CONTEXT *ctx = (GMA900_CONTEXT *)hContext;

    /* DXGKDDI_DESTROYCONTEXT takes the driver context handle that
     * DxgkDdiCreateContext returned in hContext (one argument). */
    if (ctx != NULL && ctx->Magic == GMA900_CONTEXT_MAGIC) {
        ctx->Magic = 0;
        ExFreePoolWithTag(ctx, GMA900_POOL_TAG);
    }
    gma900_trace_push(0, "destroyContext", 0);
    return STATUS_SUCCESS;
}
GMA900_STUB_1_OK(DxgkDdiDestroyOverlay)

typedef struct _GMA900_IRQ_SYNC {
    GMA900_DEVICE *device;
    ULONG event_bit;
    ULONG pipestat_reg;
    ULONG enable;
} GMA900_IRQ_SYNC;

static BOOLEAN NTAPI gma900_sync_irq_cb(PVOID ctx)
{
    GMA900_IRQ_SYNC *s = (GMA900_IRQ_SYNC *)ctx;
    volatile ULONG *mmio = (volatile ULONG *)s->device->MmioBase;

    if (s->enable) {
        mmio[0x020A4u / 4] = s->event_bit;   /* clear stale IIR (W1C) */
        mmio[s->pipestat_reg / 4] |= 0x20002u;
        mmio[0x020A8u / 4] &= ~s->event_bit; /* unmask */
        mmio[0x020A0u / 4] |= s->event_bit;  /* enable */
    } else {
        mmio[0x020A8u / 4] |= s->event_bit;  /* mask */
        mmio[0x020A0u / 4] &= ~s->event_bit; /* disable */
        mmio[s->pipestat_reg / 4] &= ~0x20000u;
    }
    return TRUE;
}

NTSTATUS NTAPI DxgkDdiControlInterrupt(PVOID a, ULONG InterruptType,
                                       BOOLEAN EnableInterrupt)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)a;

    gma900_milestone(GMA900_MS_CONTROL_INTERRUPT);
    if (device == NULL || device->MmioBase == NULL) {
        return STATUS_SUCCESS;
    }
    if (InterruptType != 3u /* DXGK_INTERRUPT_CRTC_VSYNC */) {
        return STATUS_SUCCESS;
    }
    /* preview.76: hardware VSync on the active pipe (Gen3).
     * PIPESTAT: bit 1 = PIPE_VBLANK_INTERRUPT_STATUS (W1C),
     *           bit 17 = PIPE_VBLANK_INTERRUPT_ENABLE.
     * IMR 0x020A8 (1 = masked) / IER 0x020A0: pipe B event bit 5 (0x20),
     * pipe A bit 4 (0x10). */
    {
        GMA900_IRQ_SYNC s;
        ULONG event_bit = (device->PipeIndex == 1u) ? 0x20u : 0x10u;
        ULONG pipestat_reg = (device->PipeIndex == 1u) ? 0x71024u : 0x70024u;
        s.device = device;
        s.event_bit = event_bit;
        s.pipestat_reg = pipestat_reg;
        s.enable = EnableInterrupt ? 1u : 0u;
        if (device->IrqCount != 0 &&
            device->Interface.DxgkCbSynchronizeExecution != NULL) {
            BOOLEAN retv = FALSE;
            if (!NT_SUCCESS(((GMA900_CB_SYNC_EXEC)
                                 device->Interface.DxgkCbSynchronizeExecution)(
                    device->DxgkDeviceHandle, gma900_sync_irq_cb, &s, 0,
                    &retv))) {
                gma900_sync_irq_cb(&s);
            }
        } else {
            gma900_sync_irq_cb(&s);
        }
        device->VsyncEnabled = EnableInterrupt ? 1u : 0u;
        if (EnableInterrupt) {
            device->CtrlIrqOn++;
        } else {
            device->CtrlIrqOff++;
        }
        gma900_sticky("vsync", device->VsyncEnabled);
    }
    return STATUS_SUCCESS;
}
