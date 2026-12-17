/*
 * sys/driver.c - DriverEntry and the device lifecycle callbacks.
 *
 * The WDDM start-up path is deliberately gated (see sys/driver.h):
 *
 *   GMA900_WDDM_ABI_CONFIRMED == 0 (default)
 *       DriverEntry logs the detected hardware facts it can obtain safely and
 *       returns STATUS_NOT_IMPLEMENTED without calling DxgkInitialize().  The
 *       binary is still a valid, signed-able .sys and is used to verify that
 *       the driver image loads and unloads cleanly, but it never registers an
 *       unverified DDI table with dxgkrnl.
 *
 *   GMA900_WDDM_ABI_CONFIRMED == 1 (built against the real WDK headers)
 *       The full initialisation table is handed to DxgkInitialize().
 */
#include "driver.h"

#include "../core/format.h"
#include "../core/regs.h"

static const char gma900_driver_tag[] = "gma900 WDDM 1.1 skeleton (Win7 x86)";

/* Service key path, remembered so later stages (DDIs called by dxgkrnl) can
 * record how far initialisation got. */
static WCHAR gma900_service_key[256];
static UNICODE_STRING gma900_service_key_string;
static BOOLEAN gma900_service_key_valid;

/*
 * Record in the service key that DriverEntry actually ran and which build
 * stage it is.  DbgPrint can only be seen in a kernel debugger, and the
 * Sysinternals DebugView release current in 2026 requires Windows 8+ API set
 * DLLs that Windows 7 does not have, so the driver leaves a user visible
 * breadcrumb instead: gma900-diag.exe prints it.
 *
 * This is a best effort write: failure (e.g. a read-only hive) must never stop
 * the driver from reaching its safety gate.
 */
static void gma900_record_entry_marker(PUNICODE_STRING registry_path)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING value_name;
    HANDLE key = NULL;
    ULONG ran = 1;
    ULONG interface_version = DXGKDDI_INTERFACE_VERSION_WIN7;
    /* REG_SZ data must be UTF-16; storing an ANSI literal produced the
     * "???????e" value that gma900-diag.exe showed on the reference laptop. */
    static const WCHAR stage_gate[] = L"stage1-abi-gate";
    static const WCHAR stage_wdk[] = L"abi-gate-open";

    if (registry_path == NULL || registry_path->Buffer == NULL) {
        return;
    }

    InitializeObjectAttributes(&attributes, registry_path,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL,
                               NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_SET_VALUE, &attributes))) {
        return;
    }

    RtlInitUnicodeString(&value_name, L"Gma900DriverEntryRan");
    ZwSetValueKey(key, &value_name, 0, REG_DWORD, &ran, sizeof(ran));

    RtlInitUnicodeString(&value_name, L"Gma900InterfaceVersion");
    ZwSetValueKey(key, &value_name, 0, REG_DWORD, &interface_version,
                  sizeof(interface_version));

    RtlInitUnicodeString(&value_name, L"Gma900BuildStage");
    if (GMA900_WDDM_ABI_CONFIRMED) {
        ZwSetValueKey(key, &value_name, 0, REG_SZ, (PVOID)stage_wdk,
                      (ULONG)sizeof(stage_wdk));
    } else {
        ZwSetValueKey(key, &value_name, 0, REG_SZ, (PVOID)stage_gate,
                      (ULONG)sizeof(stage_gate));
    }

    ZwClose(key);

    if (registry_path->Length < sizeof(gma900_service_key) &&
        registry_path->Length / sizeof(WCHAR) <
            sizeof(gma900_service_key) / sizeof(WCHAR)) {
        ULONG chars = registry_path->Length / sizeof(WCHAR);
        ULONG i;
        for (i = 0; i < chars; i++) {
            gma900_service_key[i] = registry_path->Buffer[i];
        }
        gma900_service_key[chars] = L'\0';
        RtlInitUnicodeString(&gma900_service_key_string, gma900_service_key);
        gma900_service_key_valid = TRUE;
    }
}

/* Read a REG_DWORD from the (already open) service key. */
static ULONG gma900_read_dword(HANDLE key, const WCHAR *name, ULONG fallback)
{
    UNICODE_STRING value_name;
    UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
    ULONG result_length = 0;
    PKEY_VALUE_PARTIAL_INFORMATION info;

    RtlInitUnicodeString(&value_name, name);
    if (!NT_SUCCESS(ZwQueryValueKey(key, &value_name, KeyValuePartialInformation,
                                    buffer, sizeof(buffer), &result_length))) {
        return fallback;
    }
    info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    if (info->Type == REG_DWORD && info->DataLength == sizeof(ULONG)) {
        ULONG value;
        RtlCopyMemory(&value, info->Data, sizeof(value));
        return value;
    }
    return fallback;
}

/*
 * Record the last stage the driver reached and its NTSTATUS in the service
 * key.  gma900-diag.exe prints both, which is how DriverEntry/DxgkInitialize
 * and the first DDI calls are visible without a kernel debugger.
 *
 * A later DriverEntry (collect-logs runs "sc start gma900" every time) would
 * overwrite the StartDevice stage with dxgk-init-ok, so every stage is also
 * appended to a small numbered history:
 *   Gma900StageSeq   number of the last entry (wraps after 99)
 *   Gma900H01..      stage name of entry 01, 02, ...
 *   Gma900HS01..     NTSTATUS of entry 01, 02, ...
 */
/*
 * Current IRQL without importing KeGetCurrentIrql (x86 ntoskrnl does not
 * export it; the WDK uses an inline).  On x86 the IRQL lives in the KPCR at
 * FS:0x24.
 */
static ULONG gma900_current_irql(void)
{
    ULONG irql = 0;
#if defined(__i386__)
    __asm__ __volatile__("movl %%fs:0x24,%0" : "=r"(irql));
#endif
    return irql;
}

/*
 * Calls that arrive above PASSIVE_LEVEL (DxgkDdiQueryChildStatus and
 * DxgkDdiQueryDeviceDescriptor may run at DISPATCH_LEVEL) cannot write to the
 * registry.  They are queued in non-paged global memory and flushed by the
 * next PASSIVE_LEVEL marker (StopDevice / RemoveDevice / DriverEntry).
 */
#define GMA900_PENDING_STAGES 16
typedef struct _GMA900_PENDING_STAGE {
    const char *stage;
    ULONG status;
} GMA900_PENDING_STAGE;

static GMA900_PENDING_STAGE gma900_pending_stage[GMA900_PENDING_STAGES];
static ULONG gma900_pending_stage_count;

void gma900_mark_stage(const char *stage, ULONG status);

static void gma900_write_stage(const char *stage, ULONG status)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING value_name;
    HANDLE key = NULL;
    WCHAR wide[64];
    ULONG length = 0;

    if (!gma900_service_key_valid || stage == NULL) {
        return;
    }
    if (gma900_current_irql() != PASSIVE_LEVEL) {
        return; /* registry I/O is only legal at PASSIVE_LEVEL */
    }
    while (stage[length] != '\0' &&
           length + 1 < (ULONG)(sizeof(wide) / sizeof(wide[0]))) {
        wide[length] = (WCHAR)(unsigned char)stage[length];
        length++;
    }
    wide[length] = L'\0';

    InitializeObjectAttributes(&attributes, &gma900_service_key_string,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL,
                               NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_SET_VALUE, &attributes))) {
        return;
    }
    RtlInitUnicodeString(&value_name, L"Gma900Stage");
    ZwSetValueKey(key, &value_name, 0, REG_SZ, wide,
                  (ULONG)((length + 1) * sizeof(WCHAR)));
    RtlInitUnicodeString(&value_name, L"Gma900StageStatus");
    ZwSetValueKey(key, &value_name, 0, REG_DWORD, &status, sizeof(status));

    {
        ULONG seq = gma900_read_dword(key, L"Gma900StageSeq", 0);
        WCHAR history_name[16] = L"Gma900H00";
        WCHAR history_status_name[16] = L"Gma900HS00";

        seq = seq % 99 + 1;
        history_name[7] = (WCHAR)(L'0' + (seq / 10) % 10);
        history_name[8] = (WCHAR)(L'0' + seq % 10);
        history_status_name[8] = (WCHAR)(L'0' + (seq / 10) % 10);
        history_status_name[9] = (WCHAR)(L'0' + seq % 10);

        RtlInitUnicodeString(&value_name, history_name);
        ZwSetValueKey(key, &value_name, 0, REG_SZ, wide,
                      (ULONG)((length + 1) * sizeof(WCHAR)));
        RtlInitUnicodeString(&value_name, history_status_name);
        ZwSetValueKey(key, &value_name, 0, REG_DWORD, &status, sizeof(status));
        RtlInitUnicodeString(&value_name, L"Gma900StageSeq");
        ZwSetValueKey(key, &value_name, 0, REG_DWORD, &seq, sizeof(seq));
    }
    /* Flush so the markers survive a bugcheck: a BSOD loses unflushed hive
     * changes and the post-mortem marker read showed stale preview.58 data
     * after the 0x116 TDR failures.  ZwFlushKey is exported by ntoskrnl. */
    ZwFlushKey(key);
    ZwClose(key);
}

/* Write an ASCII diagnostic text into an arbitrary REG_SZ value. */
void gma900_mark_text(const char *name, const char *text)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING value_name;
    HANDLE key = NULL;
    WCHAR wide_name[64];
    WCHAR wide_text[256];
    ULONG name_length = 0;
    ULONG text_length = 0;

    if (!gma900_service_key_valid || name == NULL || text == NULL) {
        return;
    }
    if (gma900_current_irql() != PASSIVE_LEVEL) {
        return;
    }
    while (name[name_length] != '\0' &&
           name_length + 1 < (ULONG)(sizeof(wide_name) / sizeof(wide_name[0]))) {
        wide_name[name_length] = (WCHAR)(unsigned char)name[name_length];
        name_length++;
    }
    wide_name[name_length] = L'\0';
    while (text[text_length] != '\0' &&
           text_length + 1 < (ULONG)(sizeof(wide_text) / sizeof(wide_text[0]))) {
        wide_text[text_length] = (WCHAR)(unsigned char)text[text_length];
        text_length++;
    }
    wide_text[text_length] = L'\0';

    InitializeObjectAttributes(&attributes, &gma900_service_key_string,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL,
                               NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_SET_VALUE, &attributes))) {
        return;
    }
    RtlInitUnicodeString(&value_name, wide_name);
    ZwSetValueKey(key, &value_name, 0, REG_SZ, wide_text,
                  (ULONG)((text_length + 1) * sizeof(WCHAR)));
    ZwFlushKey(key);
    ZwClose(key);
}

void gma900_mark_stage(const char *stage, ULONG status)
{
    ULONG i;

    if (!gma900_service_key_valid || stage == NULL) {
        return;
    }
    if (gma900_current_irql() != PASSIVE_LEVEL) {
        if (gma900_pending_stage_count < GMA900_PENDING_STAGES) {
            gma900_pending_stage[gma900_pending_stage_count].stage = stage;
            gma900_pending_stage[gma900_pending_stage_count].status = status;
            gma900_pending_stage_count++;
        }
        return;
    }
    for (i = 0; i < gma900_pending_stage_count; i++) {
        gma900_write_stage(gma900_pending_stage[i].stage,
                           gma900_pending_stage[i].status);
    }
    gma900_pending_stage_count = 0;
    gma900_write_stage(stage, status);
}

void gma900_mark_value(const char *name, ULONG value)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING value_name;
    HANDLE key = NULL;
    WCHAR wide[64];
    ULONG length = 0;

    if (!gma900_service_key_valid || name == NULL) {
        return;
    }
    if (gma900_current_irql() != PASSIVE_LEVEL) {
        return;
    }
    while (name[length] != '\0' &&
           length + 1 < (ULONG)(sizeof(wide) / sizeof(wide[0]))) {
        wide[length] = (WCHAR)(unsigned char)name[length];
        length++;
    }
    wide[length] = L'\0';

    InitializeObjectAttributes(&attributes, &gma900_service_key_string,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL,
                               NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_SET_VALUE, &attributes))) {
        return;
    }
    RtlInitUnicodeString(&value_name, wide);
    ZwSetValueKey(key, &value_name, 0, REG_DWORD, &value, sizeof(value));
    ZwFlushKey(key);
    ZwClose(key);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT DriverObject,
                           PUNICODE_STRING RegistryPath)
{
    DRIVER_INITIALIZATION_DATA initializationData;
    NTSTATUS status;

#if GMA900_WDDM_ABI_CONFIRMED
    /* Displib and the kernel CRT are built with /GS; initialise the cookie
     * before any of their code runs (as MSVC's GsDriverEntry would). */
    gma900_security_init_cookie();
#endif

    DbgPrint("gma900: DriverEntry (%s), ABI gate=%d\n", gma900_driver_tag,
             (int)GMA900_WDDM_ABI_CONFIRMED);

    gma900_record_entry_marker(RegistryPath);

    if (DriverObject == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    RtlZeroMemory(&initializationData, sizeof(initializationData));
    initializationData.Version = DXGKDDI_INTERFACE_VERSION_WIN7;
    initializationData.DxgkDdiAddDevice = DxgkDdiAddDevice;
    initializationData.DxgkDdiStartDevice = DxgkDdiStartDevice;
    initializationData.DxgkDdiStopDevice = DxgkDdiStopDevice;
    initializationData.DxgkDdiRemoveDevice = DxgkDdiRemoveDevice;
    initializationData.DxgkDdiDispatchIoRequest = DxgkDdiDispatchIoRequest;
    initializationData.DxgkDdiInterruptRoutine = DxgkDdiInterruptRoutine;
    initializationData.DxgkDdiDpcRoutine = DxgkDdiDpcRoutine;
    initializationData.DxgkDdiSetPowerState = DxgkDdiSetPowerState;
    initializationData.DxgkDdiResetDevice = DxgkDdiResetDevice;
    initializationData.DxgkDdiUnload = DxgkDdiUnload;
    initializationData.DxgkDdiQueryChildRelations = DxgkDdiQueryChildRelations;
    initializationData.DxgkDdiQueryChildStatus = DxgkDdiQueryChildStatus;
    initializationData.DxgkDdiQueryDeviceDescriptor =
        DxgkDdiQueryDeviceDescriptor;
    initializationData.DxgkDdiEnumVidPnCofuncModality =
        DxgkDdiEnumVidPnCofuncModality;
    initializationData.DxgkDdiCommitVidPn = DxgkDdiCommitVidPn;
    initializationData.DxgkDdiQueryAdapterInfo = DxgkDdiQueryAdapterInfo;
    initializationData.DxgkDdiIsSupportedVidPn = DxgkDdiIsSupportedVidPn;
    initializationData.DxgkDdiRecommendFunctionalVidPn =
        DxgkDdiRecommendFunctionalVidPn;
    initializationData.DxgkDdiSetVidPnSourceAddress =
        DxgkDdiSetVidPnSourceAddress;
    initializationData.DxgkDdiSetVidPnSourceVisibility =
        DxgkDdiSetVidPnSourceVisibility;
    initializationData.DxgkDdiUpdateActiveVidPnPresentPath =
        DxgkDdiUpdateActiveVidPnPresentPath;
    initializationData.DxgkDdiRecommendMonitorModes =
        DxgkDdiRecommendMonitorModes;
    initializationData.DxgkDdiRecommendVidPnTopology =
        DxgkDdiRecommendVidPnTopology;
    initializationData.DxgkDdiGetScanLine = DxgkDdiGetScanLine;

    /* The rest of the DDI table: dxgkrnl requires these to be non-NULL before
     * it finishes the adapter start (see ddi_stubs.c). */
    initializationData.DxgkDdiCreateDevice = DxgkDdiCreateDevice;
    initializationData.DxgkDdiCreateAllocation = DxgkDdiCreateAllocation;
    initializationData.DxgkDdiDestroyAllocation = DxgkDdiDestroyAllocation;
    initializationData.DxgkDdiDescribeAllocation = DxgkDdiDescribeAllocation;
    initializationData.DxgkDdiGetStandardAllocationDriverData =
        DxgkDdiGetStandardAllocationDriverData;
    initializationData.DxgkDdiAcquireSwizzlingRange =
        DxgkDdiAcquireSwizzlingRange;
    initializationData.DxgkDdiReleaseSwizzlingRange =
        DxgkDdiReleaseSwizzlingRange;
    initializationData.DxgkDdiPatch = DxgkDdiPatch;
    initializationData.DxgkDdiSubmitCommand = DxgkDdiSubmitCommand;
    initializationData.DxgkDdiPreemptCommand = DxgkDdiPreemptCommand;
    initializationData.DxgkDdiBuildPagingBuffer = DxgkDdiBuildPagingBuffer;
    initializationData.DxgkDdiSetPalette = DxgkDdiSetPalette;
    initializationData.DxgkDdiSetPointerPosition = DxgkDdiSetPointerPosition;
    initializationData.DxgkDdiSetPointerShape = DxgkDdiSetPointerShape;
    initializationData.DxgkDdiResetFromTimeout = DxgkDdiResetFromTimeout;
    initializationData.DxgkDdiRestartFromTimeout = DxgkDdiRestartFromTimeout;
    initializationData.DxgkDdiEscape = DxgkDdiEscape;
    initializationData.DxgkDdiCollectDbgInfo = DxgkDdiCollectDbgInfo;
    initializationData.DxgkDdiQueryCurrentFence = DxgkDdiQueryCurrentFence;
    initializationData.DxgkDdiStopCapture = DxgkDdiStopCapture;
    initializationData.DxgkDdiControlInterrupt = DxgkDdiControlInterrupt;
    initializationData.DxgkDdiCreateOverlay = DxgkDdiCreateOverlay;
    initializationData.DxgkDdiDestroyDevice = DxgkDdiDestroyDevice;
    initializationData.DxgkDdiOpenAllocation = DxgkDdiOpenAllocation;
    initializationData.DxgkDdiCloseAllocation = DxgkDdiCloseAllocation;
    initializationData.DxgkDdiRender = DxgkDdiRender;
    initializationData.DxgkDdiPresent = DxgkDdiPresent;
    initializationData.DxgkDdiUpdateOverlay = DxgkDdiUpdateOverlay;
    initializationData.DxgkDdiFlipOverlay = DxgkDdiFlipOverlay;
    initializationData.DxgkDdiDestroyOverlay = DxgkDdiDestroyOverlay;
    initializationData.DxgkDdiCreateContext = DxgkDdiCreateContext;
    initializationData.DxgkDdiDestroyContext = DxgkDdiDestroyContext;
    initializationData.DxgkDdiSetDisplayPrivateDriverFormat =
        DxgkDdiSetDisplayPrivateDriverFormat;
    initializationData.DxgkDdiDescribePageTable = DxgkDdiDescribePageTable;
    initializationData.DxgkDdiUpdatePageTable = DxgkDdiUpdatePageTable;
    initializationData.DxgkDdiUpdatePageDirectory = DxgkDdiUpdatePageDirectory;
    initializationData.DxgkDdiMovePageDirectory = DxgkDdiMovePageDirectory;
    initializationData.DxgkDdiSubmitRender = DxgkDdiSubmitRender;
    initializationData.DxgkDdiCreateAllocation2 = DxgkDdiCreateAllocation2;
    initializationData.DxgkDdiRenderKm = DxgkDdiRenderKm;
    initializationData.DxgkDdiQueryVidPnHWCapability =
        DxgkDdiQueryVidPnHWCapability;

#if GMA900_WDDM_ABI_CONFIRMED
    DbgPrint("gma900: calling DxgkInitialize (WDDM 1.1, interface %04x)\n",
             (unsigned)initializationData.Version);
    status = gma900_dxgk_initialize(DriverObject, RegistryPath,
                                    &initializationData);
    if (!NT_SUCCESS(status)) {
        /* The handshake already left a precise marker (load-dxgkrnl-fail,
         * open-dxgkrnl-fail, ioctl-fail, pfn-fail, ...); keep it. */
        DbgPrint("gma900: ERROR: DxgkInitialize failed %08lx\n",
                 (unsigned long)status);
        return status;
    }
    gma900_mark_stage("dxgk-init-ok", 0);
    DbgPrint("gma900: DxgkInitialize succeeded\n");
    return STATUS_SUCCESS;
#else
    /*
     * Safety gate: refuse to hand an ABI-unverified table to dxgkrnl.  The
     * WDDM DDI structures in sys/wddm_compat.h could not be validated against
     * the WDK in this build environment, and a wrong member offset would crash
     * the machine during video initialisation.  Returning an error here only
     * prevents this driver from loading; it cannot BSOD.
     */
    DbgPrint("gma900: WDDM ABI not confirmed at build time - refusing "
             "DxgkInitialize.\n");
    DbgPrint("gma900: rebuild with GMA900_WDDM_ABI_CONFIRMED=1 and WDK "
             "headers after following docs/WDDM_ABI.md.\n");
    status = STATUS_NOT_IMPLEMENTED;
    return status;
#endif
}

NTSTATUS NTAPI DxgkDdiAddDevice(PDEVICE_OBJECT pPhysicalDeviceObject,
                                PVOID *ppDeviceContext)
{
    GMA900_DEVICE *device;

    if (pPhysicalDeviceObject == NULL || ppDeviceContext == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    *ppDeviceContext = NULL;

    device = (GMA900_DEVICE *)ExAllocatePoolWithTag(
        NonPagedPoolNx, sizeof(GMA900_DEVICE), GMA900_POOL_TAG);
    if (device == NULL) {
        DbgPrint("gma900: ERROR: ExAllocatePoolWithTag failed\n");
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(device, sizeof(*device));
    device->PhysicalDeviceObject = pPhysicalDeviceObject;

    DbgPrint("gma900: AddDevice pdo=%p context=%p\n", pPhysicalDeviceObject,
             device);
    *ppDeviceContext = device;
    gma900_mark_stage("add-device", (ULONG)(ULONG_PTR)device);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiStartDevice(PVOID hAdapter,
                                  DXGK_START_INFO *pDxgkStartInfo,
                                  DXGKRNL_INTERFACE *pDxgkInterface,
                                  PULONG pNumberOfVideoPresentSources,
                                  PULONG pNumberOfChildren)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(pDxgkStartInfo);

    /* First thing a failing start can leave behind: the raw arguments. */
    gma900_mark_stage("start-called", (ULONG)(ULONG_PTR)hAdapter);

    if (device == NULL || pDxgkInterface == NULL ||
        pNumberOfVideoPresentSources == NULL || pNumberOfChildren == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    RtlCopyMemory(&device->Interface, pDxgkInterface,
                  sizeof(device->Interface));
    device->DxgkDeviceHandle = pDxgkInterface->DeviceHandle;
    gma900_mark_stage("start-enter", 0);

    DbgPrint("gma900: StartDevice interface version %04x size %lu\n",
             (unsigned)pDxgkInterface->Version,
             (unsigned long)pDxgkInterface->Size);

    status = gma900_hw_start(device);
    if (!NT_SUCCESS(status)) {
        gma900_mark_stage("start-fail", (ULONG)status);
        DbgPrint("gma900: ERROR: hardware start failed %08lx\n",
                 (unsigned long)status);
        gma900_hw_stop(device);
        return status;
    }
    gma900_mark_stage("start-ok", 0);

    /*
     * GMA 900 has two display pipes (A and B): pipe A drives the internal
     * LVDS panel, pipe B the VGA output.  WDDM video present sources are the
     * scanout pipes, so two sources match the two video output children
     * (targets) reported by QueryChildRelations.  Reporting one was wrong:
     * the adapter init path in dxgkrnl creates one display device object per
     * source.
     */
    *pNumberOfVideoPresentSources = 2;
    *pNumberOfChildren = GMA900_CHILD_COUNT;
    gma900_mark_value("Gma900NumSources", *pNumberOfVideoPresentSources);
    gma900_mark_value("Gma900NumChildren", *pNumberOfChildren);

    DbgPrint("gma900: StartDevice done (1 source, %u children)\n",
             (unsigned)GMA900_CHILD_COUNT);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiStopDevice(PVOID hAdapter)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;

    gma900_mark_stage("stop-device", (ULONG)(ULONG_PTR)device);

    if (device == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    DbgPrint("gma900: StopDevice\n");
    gma900_hw_stop(device);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiRemoveDevice(PVOID pDeviceContext)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)pDeviceContext;

    if (device == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    DbgPrint("gma900: RemoveDevice pdo=%p\n", device->PhysicalDeviceObject);
    gma900_mark_stage("remove-device", (ULONG)(ULONG_PTR)device);
    gma900_hw_stop(device);
    ExFreePoolWithTag(device, GMA900_POOL_TAG);
    return STATUS_SUCCESS;
}

VOID NTAPI DxgkDdiUnload(VOID)
{
    DbgPrint("gma900: Unload\n");
}
