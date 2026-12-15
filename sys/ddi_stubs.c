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
    ULONG type = 0xFFFFFFFFu;

    UNREFERENCED_PARAMETER(hAdapter);
    if (pQueryAdapterInfo != NULL) {
        /* DXGKARG_QUERYADAPTERINFO: pDriverData (pointer), then Type (ULONG). */
        type = *(const ULONG *)((const char *)pQueryAdapterInfo + sizeof(PVOID));
    }
    gma900_mark_stage("query-adapter", type);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS NTAPI DxgkDdiIsSupportedVidPn(PVOID hAdapter,
                                       PVOID pIsSupportedVidPn)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pIsSupportedVidPn);
    return STATUS_NOT_SUPPORTED;
    gma900_mark_stage("is-supported-vidpn", 0);
}

NTSTATUS NTAPI DxgkDdiRecommendFunctionalVidPn(PVOID hAdapter,
                                               PVOID pRecommendFunctionalVidPn)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pRecommendFunctionalVidPn);
    return STATUS_NOT_SUPPORTED;
    gma900_mark_stage("recommend-vidpn", 0);
}

NTSTATUS NTAPI DxgkDdiSetVidPnSourceAddress(PVOID hAdapter,
                                            PVOID pSetVidPnSourceAddress)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pSetVidPnSourceAddress);
    return STATUS_NOT_SUPPORTED;
    gma900_mark_stage("set-source-address", 0);
}

NTSTATUS NTAPI DxgkDdiSetVidPnSourceVisibility(PVOID hAdapter,
                                               PVOID pSetVidPnSourceVisibility)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pSetVidPnSourceVisibility);
    return STATUS_NOT_SUPPORTED;
    gma900_mark_stage("set-source-visibility", 0);
}

NTSTATUS NTAPI DxgkDdiUpdateActiveVidPnPresentPath(
    PVOID hAdapter, PVOID pUpdateActiveVidPnPresentPath)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pUpdateActiveVidPnPresentPath);
    return STATUS_NOT_SUPPORTED;
    gma900_mark_stage("update-present-path", 0);
}

NTSTATUS NTAPI DxgkDdiRecommendMonitorModes(PVOID hAdapter,
                                            PVOID pRecommendMonitorModes)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pRecommendMonitorModes);
    return STATUS_NOT_SUPPORTED;
    gma900_mark_stage("recommend-monitor-modes", 0);
}

NTSTATUS NTAPI DxgkDdiRecommendVidPnTopology(PVOID hAdapter,
                                             PVOID pRecommendVidPnTopology)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pRecommendVidPnTopology);
    return STATUS_NOT_SUPPORTED;
    gma900_mark_stage("recommend-topology", 0);
}

NTSTATUS NTAPI DxgkDdiGetScanLine(PVOID hAdapter, PVOID pGetScanLine)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pGetScanLine);
    return STATUS_NOT_SUPPORTED;
    gma900_mark_stage("get-scanline", 0);
}
