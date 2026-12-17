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
#include <stddef.h>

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
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(MessageNumber);
    return FALSE;
}

typedef VOID (NTAPI *GMA900_CB_NOTIFY_DPC)(HANDLE hAdapter);

VOID NTAPI DxgkDdiDpcRoutine(PVOID hAdapter)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;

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
            unsigned long long bar2_size = 0;
            if (device != NULL) {
                bar2_base = device->bars.bar[2].base;
                bar2_size = device->bars.bar[2].size;
            }
            if (bar2_size == 0) {
                bar2_size = 0x10000000ULL; /* fallback: 256 MiB */
            }
            seg = (GMA900_SEGMENTDESCRIPTOR *)qs->pSegmentDescriptor;
            RtlZeroMemory(seg, sizeof(*seg));
            /* The 256 MiB framebuffer aperture (BAR2 / GMADR): aperture with
             * a CPU-visible mapping, no AGP, no banking.
             * Segment ids are 1-based: this descriptor is segment 1.
             * preview.62: fill CpuTranslatedAddress (BAR2 physical base from
             * the translated resources) and CommitLimit - dxgkrnl's memory
             * manager needs both (audit 2026-12-17). */
            seg->BaseAddress = 0;
            seg->CpuTranslatedAddress = bar2_base;
            seg->Size = (ULONG)bar2_size;
            seg->CommitLimit = seg->Size;
            seg->Flags = 0x00000005UL; /* Aperture | CpuVisible */
            gma900_mark_value("Gma900SegBaseHi", (ULONG)(bar2_base >> 32));
            gma900_mark_value("Gma900SegBaseLo", (ULONG)bar2_base);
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
        /* ApertureSegmentCommitLimit (+0x0C): must be non-zero when an
         * aperture segment is reported - the size of that segment. */
        if (output_size >= 0x10) {
            GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
            unsigned long long segsize = 0;
            if (device != NULL) {
                segsize = device->bars.bar[2].size;
            }
            if (segsize == 0) {
                segsize = 0x10000000ULL; /* fallback: 256 MiB */
            }
            *(unsigned long *)((char *)output + 0x0C) = (ULONG)segsize;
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
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS NTAPI DxgkDdiIsSupportedVidPn(PVOID hAdapter,
                                       PVOID pIsSupportedVidPn)
{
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

NTSTATUS NTAPI DxgkDdiSetVidPnSourceAddress(PVOID hAdapter,
                                            PVOID pSetVidPnSourceAddress)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pSetVidPnSourceAddress);
    gma900_mark_stage("set-source-address", 0);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiSetVidPnSourceVisibility(PVOID hAdapter,
                                               PVOID pSetVidPnSourceVisibility)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pSetVidPnSourceVisibility);
    gma900_mark_stage("set-source-visibility", 0);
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
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pGetScanLine);
    gma900_mark_stage("get-scanline", 0);
    return STATUS_NOT_SUPPORTED;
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

typedef struct _GMA900_ALLOC {
    ULONG Magic;
    ULONG Width;
    ULONG Height;
    ULONG Format;
    ULONG Pitch;
    ULONG Size;
    ULONG Type;
} GMA900_ALLOC;

#define GMA900_ALLOC_MAGIC 0x434F4C41u /* 'ALOC' */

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
        ULONG width = 0, height = 0, format = 0, pitch = 0, size;
        GMA900_ALLOC *al;

        if (ppriv != NULL && psize >= sizeof(GMA900_STD_ALLOC_INFO)) {
            GMA900_STD_ALLOC_INFO *si = (GMA900_STD_ALLOC_INFO *)ppriv;
            width = si->Width;
            height = si->Height;
            format = si->Format;
            pitch = si->Pitch;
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

        info[0x0C / 4] = size; /* Size */
        info[0x10 / 4] = size; /* PitchAlignedSize */
        /* Segment ids are 1-based: our only segment is segment 1, so
         * PreferredSegment.SegmentId0 = 1 and bit 0 of the segment-set
         * masks is set (1 << (1 - 1)). */
        info[0x18 / 4] = 1;    /* PreferredSegment.SegmentId0 = 1 */
        info[0x1C / 4] = 1;    /* SupportedReadSegmentSet: segment 1 */
        info[0x20 / 4] = 1;    /* SupportedWriteSegmentSet: segment 1 */
        info[0x24 / 4] = 1;    /* EvictionSegmentSet: segment 1 */
        info[0x2C / 4] = (ULONG)(ULONG_PTR)al; /* hAllocation */
        info[0x30 / 4] = 1;    /* Flags.CpuVisible */
        info[0x38 / 4] = 0x78000000UL; /* D3DDDI_ALLOCATIONPRIORITY_NORMAL */
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiDestroyAllocation(PVOID hAdapter, PVOID pArg)
{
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
    a[6] = 0;
    a[7] = 0;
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
NTSTATUS NTAPI DxgkDdiPatch(PVOID hContext, PVOID pArg)
{
    ULONG *a = (ULONG *)pArg;
    UNREFERENCED_PARAMETER(hContext);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    gma900_mark_stage("patch", a[1]);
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

NTSTATUS NTAPI DxgkDdiSubmitCommand(PVOID hAdapter, PVOID pArg)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG *a = (ULONG *)pArg;
    ULONG fence;
    GMA900_ABI_NOTIFY_DATA notify;

    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_SUBMITCOMMAND x86: hDevice/hContext(0), DmaBufferSegmentId(4),
     * DmaBufferPhysicalAddress(8), DmaBufferSize(0x10), ...,
     * SubmissionFenceId(0x2C).  IRQL = DISPATCH_LEVEL. */
    fence = a[0x2C / 4];
    gma900_last_fence = fence;
    gma900_trace_push(1, "submitCommand", fence);
    RtlZeroMemory(&notify, sizeof(notify));
    notify.InterruptType = 1; /* DXGK_INTERRUPT_DMA_COMPLETED */
    notify.u.DmaCompleted.SubmissionFenceId = fence; /* +0x08, not +0x04! */
    notify.u.DmaCompleted.NodeOrdinal = 0;           /* +0x0C */
    notify.u.DmaCompleted.EngineOrdinal = 0;         /* +0x10 */
    gma900_notify_device(device, &notify);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiPreemptCommand(PVOID hAdapter, PVOID pArg)
{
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
    RtlZeroMemory(&notify, sizeof(notify));
    notify.InterruptType = 2; /* DXGK_INTERRUPT_DMA_PREEMPTED */
    notify.u.DmaPreempted.PreemptionFenceId = a[0];     /* +0x08 */
    notify.u.DmaPreempted.LastCompletedFenceId = gma900_last_fence; /* +0x0C */
    notify.u.DmaPreempted.NodeOrdinal = a[1];           /* +0x10 */
    notify.u.DmaPreempted.EngineOrdinal = a[2];         /* +0x14 */
    gma900_notify_device(device, &notify);
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI DxgkDdiBuildPagingBuffer(PVOID hAdapter, PVOID pArg)
{
    ULONG op;
    UNREFERENCED_PARAMETER(hAdapter);
    if (pArg == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /*
     * DXGKARG_BUILDPAGINGBUFFER x86: pDmaBuffer(0), DmaSize(4),
     * pDmaBufferPrivateData(8), DmaBufferPrivateDataSize(0xC),
     * Operation(0x10), MultipassOffset(0x14), union at 0x18.
     * Returning STATUS_NOT_SUPPORTED here made dxgmms1 bugcheck 0x10E
     * (VIDEO_MEMORY_MANAGEMENT_INTERNAL, subcode 0xB: "Driver returned an
     * invalid error code from BuildPagingBuffer") right after OpenAllocation
     * (preview.57 minidump 121726-17737-01.dmp).
     * Stage 1 has no GPU ring: build an empty paging buffer (0 commands) and
     * report success; the operation type is recorded for the next marker read.
     */
    op = *(ULONG *)((char *)pArg + 0x10);
    gma900_trace_push(1, "buildPagingBuffer", op);
    {
        ULONG *a = (ULONG *)pArg;
        ULONG *pbuf = (ULONG *)(ULONG_PTR)a[0]; /* pDmaBuffer */
        ULONG dmasize = a[1];                  /* DmaSize */
        if (pbuf != NULL && dmasize >= 4) {
            *pbuf = 0; /* MI_NOOP */
            a[0] = (ULONG)(ULONG_PTR)(pbuf + 1); /* advance pDmaBuffer */
        }
    }
    return STATUS_SUCCESS;
}

GMA900_STUB_2(DxgkDdiEscape)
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
    a[0] = (ULONG)(ULONG_PTR)ctx; /* hContext out */
    a[0x18 / 4 + 0] = 0x10000;    /* ContextInfo.DmaBufferSize */
    a[0x18 / 4 + 1] = 0;          /* DmaBufferSegmentSet */
    a[0x18 / 4 + 2] = 0x100;      /* DmaBufferPrivateDataSize */
    a[0x18 / 4 + 3] = 0x100;      /* AllocationListSize */
    a[0x18 / 4 + 4] = 0x100;      /* PatchLocationListSize */
    a[0x18 / 4 + 5] = 0;          /* DmaBufferAllocationGroup */
    gma900_trace_push(1, "createContext", a[1]);
    return STATUS_SUCCESS;
}
GMA900_STUB_2(DxgkDdiRender)
NTSTATUS NTAPI DxgkDdiPresent(PVOID hContext, PVOID pArg)
{
    ULONG *a = (ULONG *)pArg;
    UNREFERENCED_PARAMETER(hContext);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /*
     * DXGKARG_PRESENT x86: pDmaBuffer(0), DmaSize(4), pDmaBufferPrivateData(8),
     * DmaBufferPrivateDataSize(0xC), pAllocationList(0x10), ..., Color(0x20),
     * DstRect(0x24), SrcRect(0x34), ...
     * preview.58: after CreateDevice/CreateAllocation/OpenAllocation,
     * MAP_APERTURE_SEGMENT paging buffer, SetVidPnSourceAddress/Visibility the
     * OS called DxgkDdiPresent in a tight loop because the stub returned
     * STATUS_NOT_SUPPORTED ("Starting Windows" hang).  Build an empty present
     * command and report success: the hardware blit is stage 2 work.
     */
    gma900_trace_push(1, "present", a[1]);
    {
        ULONG *pbuf = (ULONG *)(ULONG_PTR)a[0]; /* pDmaBuffer */
        ULONG dmasize = a[1];                  /* DmaSize */
        if (pbuf != NULL && dmasize >= 4) {
            *pbuf = 0; /* MI_NOOP; the real blit is stage 2 */
            a[0] = (ULONG)(ULONG_PTR)(pbuf + 1);
        }
    }
    return STATUS_SUCCESS;
}
GMA900_STUB_2(DxgkDdiUpdateOverlay)
GMA900_STUB_2(DxgkDdiFlipOverlay)
GMA900_STUB_2(DxgkDdiSetDisplayPrivateDriverFormat)
GMA900_STUB_2(DxgkDdiDescribePageTable)
GMA900_STUB_2(DxgkDdiUpdatePageTable)
GMA900_STUB_2(DxgkDdiUpdatePageDirectory)
GMA900_STUB_2(DxgkDdiMovePageDirectory)
GMA900_STUB_2(DxgkDdiSubmitRender)
GMA900_STUB_2(DxgkDdiCreateAllocation2)
GMA900_STUB_2(DxgkDdiRenderKm)
GMA900_STUB_2(DxgkDdiQueryVidPnHWCapability)

GMA900_STUB_2_OK(DxgkDdiSetPalette)
GMA900_STUB_2_OK(DxgkDdiSetPointerPosition)
GMA900_STUB_2_OK(DxgkDdiSetPointerShape)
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
    ULONG *a = (ULONG *)pArg;
    UNREFERENCED_PARAMETER(hAdapter);
    if (a == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_QUERYCURRENTFENCE: UINT CurrentFence at offset 0. */
    a[0] = gma900_last_fence;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiResetFromTimeout(PVOID hAdapter)
{
    UNREFERENCED_PARAMETER(hAdapter);
    gma900_trace_push(0, "resetFromTimeout", 0);
    return STATUS_SUCCESS;
}
GMA900_STUB_1_OK(DxgkDdiRestartFromTimeout)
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

NTSTATUS NTAPI DxgkDdiControlInterrupt(PVOID a, ULONG InterruptType,
                                       BOOLEAN EnableInterrupt)
{
    UNREFERENCED_PARAMETER(a);
    UNREFERENCED_PARAMETER(InterruptType);
    UNREFERENCED_PARAMETER(EnableInterrupt);
    gma900_mark_stage("stub-DxgkDdiControlInterrupt", 0);
    return STATUS_SUCCESS;
}
