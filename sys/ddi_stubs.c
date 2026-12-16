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

VOID NTAPI DxgkDdiDpcRoutine(PVOID hAdapter)
{
    UNREFERENCED_PARAMETER(hAdapter);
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
        seg = (GMA900_SEGMENTDESCRIPTOR *)qs->pSegmentDescriptor;
        RtlZeroMemory(seg, sizeof(*seg));
        /* The 256 MiB framebuffer aperture (BAR2 / GMADR): aperture with a
         * CPU-visible mapping, no AGP, no banking. */
        seg->Size = 256UL * 1024UL * 1024UL;
        seg->Flags = 0x00000005UL; /* Aperture | CpuVisible */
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
        /* HighestAcceptableAddress: every physical address is acceptable. */
        *(unsigned long long *)output = 0xFFFFFFFFFFFFFFFFULL;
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

GMA900_STUB_2(DxgkDdiCreateDevice)
GMA900_STUB_2(DxgkDdiCreateAllocation)
GMA900_STUB_2(DxgkDdiDestroyAllocation)
GMA900_STUB_2(DxgkDdiDescribeAllocation)
GMA900_STUB_2(DxgkDdiGetStandardAllocationDriverData)
GMA900_STUB_2(DxgkDdiAcquireSwizzlingRange)
GMA900_STUB_2(DxgkDdiReleaseSwizzlingRange)
GMA900_STUB_2(DxgkDdiPatch)
GMA900_STUB_2(DxgkDdiSubmitCommand)
GMA900_STUB_2(DxgkDdiPreemptCommand)
GMA900_STUB_2(DxgkDdiBuildPagingBuffer)
GMA900_STUB_2(DxgkDdiEscape)
GMA900_STUB_2(DxgkDdiStopCapture)
GMA900_STUB_2(DxgkDdiCreateOverlay)
GMA900_STUB_2(DxgkDdiOpenAllocation)
GMA900_STUB_2(DxgkDdiCloseAllocation)
GMA900_STUB_2(DxgkDdiCreateContext)
GMA900_STUB_2(DxgkDdiRender)
GMA900_STUB_2(DxgkDdiPresent)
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
GMA900_STUB_2_OK(DxgkDdiCollectDbgInfo)
GMA900_STUB_2_OK(DxgkDdiQueryCurrentFence)

GMA900_STUB_1_OK(DxgkDdiResetFromTimeout)
GMA900_STUB_1_OK(DxgkDdiRestartFromTimeout)
GMA900_STUB_1_OK(DxgkDdiDestroyDevice)
GMA900_STUB_1_OK(DxgkDdiDestroyContext)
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
