/*
 * sys/dxgk_init.c - the DxgkInitialize handshake, implemented here so every
 * step can be traced in the service key.
 *
 * The WDK's static Displib library does exactly this (verified against its
 * disassembly and against the public nvdriver-windows research):
 *
 *   1. IoGetDeviceObjectPointer("\\Device\\DxgKrnl")
 *   2. IOCTL 0x0023003F with no input and a 4-byte output (x86): dxgkrnl
 *      returns the address of its internal DxgkInitialize implementation
 *   3. call that function with (DriverObject, RegistryPath, initData)
 *
 * Displib returned STATUS_REVISION_MISMATCH (0xC0000059) to us; doing the
 * calls ourselves tells us which of the three calls produced it:
 *   open-dxgkrnl-fail / ioctl-fail / ioctl-ok / pfn-null / pfn-fail / pfn-ok
 */
#include "driver.h"

#if GMA900_WDDM_ABI_CONFIRMED
typedef NTSTATUS(NTAPI *GMA900_DXGK_INIT_FN)(PDRIVER_OBJECT DriverObject,
                                             PUNICODE_STRING RegistryPath,
                                             PDRIVER_INITIALIZATION_DATA InitData);

NTSTATUS gma900_dxgk_initialize(PDRIVER_OBJECT DriverObject,
                                PUNICODE_STRING RegistryPath,
                                PDRIVER_INITIALIZATION_DATA initData)
{
    static const WCHAR device_name[] = L"\\Device\\DxgKrnl";
    static const WCHAR dxgk_service[] =
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\DXGKrnl";
    UNICODE_STRING name;
    UNICODE_STRING service_name;
    PFILE_OBJECT file_object = NULL;
    PDEVICE_OBJECT device_object = NULL;
    KEVENT event;
    IO_STATUS_BLOCK iosb;
    ULONG pfn = 0;
    PIRP irp;
    NTSTATUS status;
    GMA900_DXGK_INIT_FN function;

    /* Displib starts dxgkrnl first: on Windows 7 the display miniport may be
     * loaded before win32k brings dxgkrnl.sys in, and the device does not
     * exist until then. */
    RtlInitUnicodeString(&service_name, dxgk_service);
    status = ZwLoadDriver(&service_name);
    if (!NT_SUCCESS(status) && status != STATUS_IMAGE_ALREADY_LOADED) {
        gma900_mark_stage("load-dxgkrnl-fail", (ULONG)status);
        return status;
    }
    gma900_mark_stage(status == STATUS_IMAGE_ALREADY_LOADED
                          ? "load-dxgkrnl-already"
                          : "load-dxgkrnl-ok",
                      0);

    RtlInitUnicodeString(&name, device_name);
    status = IoGetDeviceObjectPointer(&name, GENERIC_READ | GENERIC_WRITE,
                                      &file_object, &device_object);
    if (!NT_SUCCESS(status)) {
        gma900_mark_stage("open-dxgkrnl-fail", (ULONG)status);
        return status;
    }
    gma900_mark_stage("open-dxgkrnl-ok", 0);

    KeInitializeEvent(&event, NotificationEvent, FALSE);
    RtlZeroMemory(&iosb, sizeof(iosb));
    irp = IoBuildDeviceIoControlRequest(0x0023003f, device_object, NULL, 0,
                                        &pfn, sizeof(pfn), TRUE, &event, &iosb);
    if (irp == NULL) {
        ObDereferenceObject(file_object);
        gma900_mark_stage("ioctl-build-fail",
                          (ULONG)STATUS_INSUFFICIENT_RESOURCES);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    status = IofCallDriver(device_object, irp);
    if (status == STATUS_PENDING) {
        KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
        status = iosb.Status;
    }
    if (!NT_SUCCESS(status)) {
        ObDereferenceObject(file_object);
        gma900_mark_stage("ioctl-fail", (ULONG)status);
        return status;
    }
    gma900_mark_stage("ioctl-ok", 0);

    if (pfn == 0) {
        ObDereferenceObject(file_object);
        gma900_mark_stage("pfn-null", 0);
        return STATUS_PROCEDURE_NOT_FOUND;
    }

    function = (GMA900_DXGK_INIT_FN)(ULONG_PTR)pfn;

    /*
     * Probe: dxgkrnl's pfnDxgkInitialize rejected 0x2005 with
     * STATUS_REVISION_MISMATCH.  Record the result for every WDDM interface
     * version this system could plausibly support, and continue with the
     * first one it accepts.
     */
    {
        static const ULONG candidates[] = {0x2005, 0x1053, 0x1052};
        static const char *const names[] = {"Gma900Pfn2005",
                                            "Gma900Pfn1053",
                                            "Gma900Pfn1052"};
        ULONG i;
        ULONG chosen = 0;

        for (i = 0; i < 3; i++) {
            initData->Version = candidates[i];
            status = function(DriverObject, RegistryPath, initData);
            gma900_mark_value(names[i], (ULONG)status);
            if (NT_SUCCESS(status)) {
                chosen = candidates[i];
                break;
            }
            if ((ULONG)status != 0xC0000059u) {
                break; /* a different failure: retrying with another version
                          would not help */
            }
        }
        ObDereferenceObject(file_object);
        if (chosen == 0) {
            gma900_mark_stage("pfn-fail", (ULONG)status);
            return status;
        }
        gma900_mark_value("Gma900PfnChosen", chosen);
        gma900_mark_stage("pfn-ok", 0);
        return STATUS_SUCCESS;
    }
}
#else
NTSTATUS gma900_dxgk_initialize(PDRIVER_OBJECT DriverObject,
                                PUNICODE_STRING RegistryPath,
                                PDRIVER_INITIALIZATION_DATA initData)
{
    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(initData);
    return STATUS_NOT_IMPLEMENTED;
}
#endif
