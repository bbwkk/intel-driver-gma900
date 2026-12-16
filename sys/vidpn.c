/*
 * sys/vidpn.c - Stage 1 VidPN pass-through.
 *
 * Stage 1 does not reprogram the display: the BIOS/VESA mode is inherited and
 * reported to the OS.  Consequently every VidPN callback here is deliberately
 * read-only and side-effect free:
 *
 *   QueryChildRelations   - report LVDS and VGA as the two output children
 *   QueryChildStatus      - report hot-plug state derived from the registers
 *   QueryDeviceDescriptor - no EDID yet (GMBUS/DDC lands in Stage 2)
 *   EnumVidPnCofuncModality / CommitVidPn - accept and keep the current mode
 *
 * The two VidPN callbacks take opaque arguments because the full
 * D3DKMDT VidPN data structures are part of the WDK.  They are replaced by the
 * real prototypes when the driver is compiled with GMA900_USE_WDK=1; the
 * behaviour (do not change the mode) stays identical.
 */
#include "driver.h"

#include "../core/display.h"
#include "../core/format.h"

#ifndef STATUS_GRAPHICS_CHILD_DESCRIPTOR_NOT_SUPPORTED
#define STATUS_GRAPHICS_CHILD_DESCRIPTOR_NOT_SUPPORTED ((NTSTATUS)0xC01E0438L)
#endif

static void gma900_fill_child(DXGK_CHILD_DESCRIPTOR *descriptor, ULONG childUid,
                              D3DKMDT_VIDEO_OUTPUT_TECHNOLOGY technology)
{
    RtlZeroMemory(descriptor, sizeof(*descriptor));
    descriptor->ChildDeviceType = TypeVideoOutput;
    descriptor->ChildCapabilities.Type.VideoOutput.InterfaceTechnology = technology;
    descriptor->ChildCapabilities.Type.VideoOutput.MonitorOrientationAwareness =
        D3DKMDT_MOA_NONE;
    descriptor->ChildCapabilities.Type.VideoOutput.SupportsSdtvModes = FALSE;
    descriptor->ChildCapabilities.HpdAwareness =
        (technology == D3DKMDT_VOT_LVDS) ? HpdAwarenessAlwaysConnected
                                          : HpdAwarenessPolled;
    descriptor->AcpiUid = 0;
    descriptor->ChildUid = childUid;
}

NTSTATUS NTAPI DxgkDdiQueryChildRelations(
    PVOID hAdapter, DXGK_CHILD_DESCRIPTOR *pChildRelations,
    ULONG ChildRelationsSize)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    ULONG capacity;

    if (device == NULL || pChildRelations == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    gma900_mark_value("Gma900ChildBytes", ChildRelationsSize);
    capacity = ChildRelationsSize / (ULONG)sizeof(DXGK_CHILD_DESCRIPTOR);
    if (capacity < GMA900_CHILD_COUNT) {
        DbgPrint("gma900: ERROR: QueryChildRelations buffer too small (%lu "
                 "bytes)\n",
                 (unsigned long)ChildRelationsSize);
        return STATUS_BUFFER_TOO_SMALL;
    }

    /*
     * dxgkrnl hands us a buffer larger than the child count we reported in
     * StartDevice (84 bytes in the observed Windows 7 x86 run = three
     * DXGK_CHILD_DESCRIPTOR slots for two children).  Every slot must have a
     * defined ChildDeviceType: stale pool contents in an unused slot look
     * like a bogus child to dxgkrnl.  Mark the whole buffer TypeUninitialized
     * first (value 0), then fill the children we report.
     */
    RtlZeroMemory(pChildRelations,
                  (size_t)capacity * sizeof(DXGK_CHILD_DESCRIPTOR));

    gma900_fill_child(&pChildRelations[GMA900_CHILD_LVDS], GMA900_CHILD_LVDS,
                      D3DKMDT_VOT_LVDS);
    gma900_fill_child(&pChildRelations[GMA900_CHILD_VGA], GMA900_CHILD_VGA,
                      D3DKMDT_VOT_HD15);

    DbgPrint("gma900: QueryChildRelations -> LVDS(uid 0) + VGA(uid 1)\n");
    gma900_mark_stage("child-relations", 0);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiQueryChildStatus(PVOID hAdapter,
                                       DXGK_CHILD_STATUS *pChildStatus,
                                       BOOLEAN *pChildStatusChanged)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    BOOLEAN connected;

    if (device == NULL || pChildStatus == NULL ||
        pChildStatusChanged == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    gma900_mark_stage("child-status",
                      ((ULONG)pChildStatus->Type << 8) |
                          (ULONG)pChildStatus->ChildUid);

    if (pChildStatus->Type != StatusConnection) {
        return STATUS_NOT_SUPPORTED;
    }

    if (pChildStatus->ChildUid == GMA900_CHILD_LVDS) {
        connected = device->display.lvds_enabled ? TRUE : FALSE;
    } else if (pChildStatus->ChildUid == GMA900_CHILD_VGA) {
        /* Without DDC (Stage 2) the ADPA enable bit is the best signal the
         * hardware gives us. */
        connected = device->display.adpa_enabled ? TRUE : FALSE;
    } else {
        return STATUS_INVALID_PARAMETER;
    }

    pChildStatus->HotPlug.Connected = connected;
    *pChildStatusChanged = FALSE;
    gma900_mark_stage("child-status-ok", (ULONG)pChildStatus->ChildUid);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiQueryDeviceDescriptor(
    PVOID hAdapter, ULONG ChildUid,
    D3DKMDT_MONITOR_DESCRIPTOR *pMonitorDescriptorInfo)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;

    if (device == NULL || pMonitorDescriptorInfo == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    gma900_mark_stage("child-descriptor", (ULONG)ChildUid);
    if (ChildUid != GMA900_CHILD_LVDS && ChildUid != GMA900_CHILD_VGA) {
        return STATUS_INVALID_PARAMETER;
    }

    /* Stage 2 reads the real EDID through GMBUS; until then tell dxgkrnl that
     * this child has no descriptor so it falls back to its own defaults. */
    DbgPrint("gma900: QueryDeviceDescriptor(uid=%lu) -> not supported\n",
             (unsigned long)ChildUid);
    return STATUS_GRAPHICS_CHILD_DESCRIPTOR_NOT_SUPPORTED;
}

NTSTATUS NTAPI DxgkDdiEnumVidPnCofuncModality(IN const HANDLE hAdapter,
                                              IN const VOID *pEnumCofuncModality)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    gma900_mode mode;

    if (device == NULL || pEnumCofuncModality == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    if (gma900_display_bios_mode(&device->display, &mode)) {
        DbgPrint("gma900: EnumVidPnCofuncModality: keeping %ux%u (BIOS mode, "
                 "args=%p)\n",
                 (unsigned)mode.width, (unsigned)mode.height,
                 pEnumCofuncModality);
    } else {
        DbgPrint("gma900: EnumVidPnCofuncModality: no inherited mode\n");
    }
    gma900_mark_stage("vidpn-enum", 0);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiCommitVidPn(IN const HANDLE hAdapter,
                                  IN const VOID *pCommitVidPn)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;

    if (device == NULL || pCommitVidPn == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    /* Stage 1 must not reprogram the chip; accepting the commit keeps the
     * BIOS mode and avoids a mode set that the driver cannot undo yet. */
    DbgPrint("gma900: CommitVidPn (no hardware change in Stage 1)\n");
    gma900_mark_stage("vidpn-commit", 0);
    return STATUS_SUCCESS;
}
