/*
 * sys/hw.c - Windows kernel side of the hardware abstraction layer.
 *
 * Responsibilities (Stage 1):
 *   1. turn DXGK_DEVICE_INFO.TranslatedResourcesList into a validated
 *      gma900_bar_layout (BAR0/BAR1/BAR2/BAR3),
 *   2. map BAR0 (MMIO, non-cached) and BAR2 (GMADR, write-combined),
 *   3. bind the gma900_hal to volatile MMIO accesses so the
 *      exact same core/ code that the Linux unit tests exercise runs here,
 *   4. snapshot the BIOS display state and print it through DbgPrint.
 *
 * Nothing in this file programs the video hardware: the plan for Stage 1 is to
 * inherit the VESA/BIOS mode untouched.  If the inherited state cannot be
 * validated the driver refuses to start instead of guessing.
 */
#include "driver.h"

#include "../core/display.h"
#include "../core/format.h"
#include "../core/pci.h"
#include "../core/regs.h"

/* ------------------------------------------------------------------ */
/* HAL implementation over real MMIO                                  */
/* ------------------------------------------------------------------ */
/*
 * MMIO access is a plain volatile load/store.  The WDK defines
 * READ_REGISTER_ULONG/WRITE_REGISTER_ULONG as exactly this on x86 (they are
 * macros, not exports), and Windows 7's ntoskrnl.exe does not export those
 * names at all: importing them made the loader fail with error 127
 * (ERROR_PROC_NOT_FOUND) and Device Manager report code 39.  A volatile
 * access has the same semantics and cannot break on load.
 */
static uint32_t gma900_kmd_read32(void *ctx, uint32_t reg)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)ctx;
    volatile uint32_t *address =
        (volatile uint32_t *)((uint8_t *)device->MmioBase + reg);

    return *address;
}

static void gma900_kmd_write32(void *ctx, uint32_t reg, uint32_t value)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)ctx;
    volatile uint32_t *address =
        (volatile uint32_t *)((uint8_t *)device->MmioBase + reg);

    *address = value;
}

static void gma900_kmd_delay_us(void *ctx, uint32_t microseconds)
{
    UNREFERENCED_PARAMETER(ctx);
    KeStallExecutionProcessor((ULONG)microseconds);
}

static void gma900_kmd_log(void *ctx, int level, const char *message)
{
    UNREFERENCED_PARAMETER(ctx);

    if (level == GMA900_LOG_ERROR) {
        DbgPrint("gma900: ERROR: %s\n", message);
    } else if (level == GMA900_LOG_WARN) {
        DbgPrint("gma900: WARN: %s\n", message);
    } else if (level == GMA900_LOG_DEBUG) {
        DbgPrint("gma900: dbg: %s\n", message);
    } else {
        DbgPrint("gma900: %s\n", message);
    }
}

/* ------------------------------------------------------------------ */
/* Resource -> BAR layout                                             */
/* ------------------------------------------------------------------ */

/*
 * The PCI bus driver reports resources in BAR order: BAR0 (memory),
 * BAR1 (I/O), BAR2 (memory), BAR3 (memory).  We rely on that ordering and
 * then *validate* the result against the documented 915GM layout; an
 * unexpected order is therefore detected and reported, never silently used.
 */
static NTSTATUS gma900_hw_build_bar_layout(GMA900_DEVICE *device,
                                           const DXGK_DEVICE_INFO *deviceInfo)
{
    PCM_RESOURCE_LIST list = deviceInfo->TranslatedResourceList;
    PCM_FULL_RESOURCE_DESCRIPTOR full;
    unsigned memoryIndex = 0;
    unsigned portIndex = 0;

    if (list == NULL || list->Count == 0) {
        DbgPrint("gma900: ERROR: no translated resources reported\n");
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    RtlZeroMemory(&device->bars, sizeof(device->bars));
    full = &list->List[0];

    for (ULONG i = 0; i < full->PartialResourceList.Count; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR descriptor =
            &full->PartialResourceList.PartialDescriptors[i];

        if (descriptor->Type == CmResourceTypeMemory) {
            gma900_pci_bar *bar;

            if (memoryIndex >= 3) {
                DbgPrint("gma900: WARN: ignoring extra memory resource #%u\n",
                         memoryIndex);
                continue;
            }
            /* memory BAR 0 -> BAR0, then BAR1 stays I/O, then BAR2, BAR3 */
            bar = &device->bars.bar[memoryIndex == 0 ? 0 : memoryIndex + 1];
            bar->kind = GMA900_BAR_KIND_MEM;
            bar->base = (uint64_t)descriptor->u.Memory.Start.QuadPart;
            bar->size = (uint64_t)descriptor->u.Memory.Length;
            bar->prefetchable = false;
            bar->is_64bit = false;
            memoryIndex++;
        } else if (descriptor->Type == CmResourceTypePort) {
            if (portIndex == 0) {
                device->bars.bar[1].kind = GMA900_BAR_KIND_IO;
                device->bars.bar[1].base = (uint64_t)descriptor->u.Port.Start.QuadPart;
                device->bars.bar[1].size = (uint64_t)descriptor->u.Port.Length;
            }
            portIndex++;
        }
    }

    return STATUS_SUCCESS;
}

static void gma900_hw_log_bar_layout(const GMA900_DEVICE *device)
{
    for (unsigned i = 0; i < 4; i++) {
        const gma900_pci_bar *bar = &device->bars.bar[i];

        DbgPrint("gma900: BAR%u kind=%u base=%08lx%08lx size=%lu\n", i,
                 (unsigned)bar->kind, (unsigned long)(bar->base >> 32),
                 (unsigned long)(bar->base & 0xFFFFFFFFu),
                 (unsigned long)bar->size);
    }
}

/* ------------------------------------------------------------------ */
/* Start / stop                                                       */
/* ------------------------------------------------------------------ */
/*
 * DXGK_DEVICE_INFO carries no PCI IDs, only the physical device object.  Read
 * the hardware ID string (REG_MULTI_SZ) and decode it with core/pci.c.
 */
static bool gma900_hw_read_hardware_id(const DXGK_DEVICE_INFO *deviceInfo,
                                       char *text, size_t capacity)
{
    WCHAR buffer[512];
    ULONG length = 0;
    NTSTATUS status;
    size_t i;

    if (deviceInfo->PhysicalDeviceObject == NULL || capacity == 0) {
        return false;
    }
    status = IoGetDeviceProperty(
        deviceInfo->PhysicalDeviceObject, DevicePropertyHardwareID,
        (ULONG)sizeof(buffer) - (ULONG)sizeof(WCHAR), buffer, &length);
    gma900_mark_value("Gma900HwidStatus", (ULONG)status);
    if (!NT_SUCCESS(status)) {
        return false;
    }
    buffer[(sizeof(buffer) / sizeof(buffer[0])) - 1] = L'\0';
    for (i = 0; i + 1 < capacity && buffer[i] != L'\0'; i++) {
        text[i] = (char)(buffer[i] & 0x7F);
    }
    text[i] = '\0';
    return i > 0;
}

static NTSTATUS gma900_hw_query_device_info(GMA900_DEVICE *device,
                                            DXGK_DEVICE_INFO *deviceInfo,
                                            ULONG *numberOfChildren)
{
    const DXGKRNL_INTERFACE *dxgkInterface = device->Interface;
    NTSTATUS status;

    if (dxgkInterface == NULL ||
        dxgkInterface->DxgkCbGetDeviceInformation == NULL) {
        DbgPrint("gma900: ERROR: DXGKRNL_INTERFACE has no "
                 "DxgkCbGetDeviceInformation\n");
        return STATUS_INVALID_PARAMETER;
    }

    gma900_mark_value("Gma900IfaceSize", dxgkInterface->Size);
    gma900_mark_value("Gma900IfaceVersion", dxgkInterface->Version);

    RtlZeroMemory(deviceInfo, sizeof(*deviceInfo));
    status = dxgkInterface->DxgkCbGetDeviceInformation(device->DxgkDeviceHandle,
                                                       deviceInfo);
    if (!NT_SUCCESS(status)) {
        DbgPrint("gma900: ERROR: DxgkCbGetDeviceInformation failed %08lx\n",
                 (unsigned long)status);
        return status;
    }
    gma900_mark_value("Gma900DevInfoCtx",
                      (ULONG)(ULONG_PTR)deviceInfo->MiniportDeviceContext);
    gma900_mark_value("Gma900DevInfoPdo",
                      (ULONG)(ULONG_PTR)deviceInfo->PhysicalDeviceObject);
    gma900_mark_value("Gma900DevInfoResList",
                      (ULONG)(ULONG_PTR)deviceInfo->TranslatedResourceList);

    {
        char hardware_id[256];
        gma900_pci_id_info ids;

        {
            bool hwid_ok =
                gma900_hw_read_hardware_id(deviceInfo, hardware_id,
                                           sizeof(hardware_id)) &&
                gma900_pci_parse_hardware_id(hardware_id, &ids);
            gma900_mark_value("Gma900HwidOk", hwid_ok ? 1u : 0u);
            if (!hwid_ok) {
                DbgPrint("gma900: ERROR: cannot read/parse the PCI hardware "
                         "ID\n");
                return STATUS_DEVICE_CONFIGURATION_ERROR;
            }
        }

        DbgPrint("gma900: hardware ID %s\n", hardware_id);
        DbgPrint("gma900: vendor=%04x device=%04x subsystem=%04x:%04x "
                 "rev=%02x\n",
                 (unsigned)ids.vendor, (unsigned)ids.device,
                 (unsigned)ids.subsystem_vendor, (unsigned)ids.subsystem_device,
                 (unsigned)ids.revision);

        if (!gma900_pci_is_supported(ids.vendor, ids.device)) {
            DbgPrint("gma900: ERROR: unsupported PCI ID (%04x:%04x); this "
                     "driver only handles the Intel GMA 900 family "
                     "(2582/258a/2592)\n",
                     (unsigned)ids.vendor, (unsigned)ids.device);
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        }
        if (gma900_pci_is_secondary_function(ids.device)) {
            DbgPrint("gma900: ERROR: legacy function 1 (DEV_2792) must not be "
                     "bound; see inf/gma900.inf\n");
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        }
        DbgPrint("gma900: chipset: %s\n", gma900_pci_name(ids.device));
    }

    *numberOfChildren = GMA900_CHILD_COUNT;
    return STATUS_SUCCESS;
}

NTSTATUS gma900_hw_start(GMA900_DEVICE *device)
{
    DXGK_DEVICE_INFO deviceInfo;
    gma900_bar_report barReport;
    char text[512];
    NTSTATUS status;
    ULONG children = 0;

    status = gma900_hw_query_device_info(device, &deviceInfo, &children);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = gma900_hw_build_bar_layout(device, &deviceInfo);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    gma900_hw_log_bar_layout(device);

    gma900_mark_value("Gma900ResCount",
                      deviceInfo.TranslatedResourceList != NULL
                          ? deviceInfo.TranslatedResourceList->Count
                          : 0);
    if (deviceInfo.TranslatedResourceList != NULL &&
        deviceInfo.TranslatedResourceList->Count != 0) {
        gma900_mark_value(
            "Gma900ResDescs",
            deviceInfo.TranslatedResourceList->List[0]
                .PartialResourceList.Count);
    }
    gma900_mark_value("Gma900Bar0Kind", device->bars.bar[0].kind);
    gma900_mark_value("Gma900Bar0Base", (ULONG)device->bars.bar[0].base);
    gma900_mark_value("Gma900Bar0Size", (ULONG)device->bars.bar[0].size);
    gma900_mark_value("Gma900Bar1Kind", device->bars.bar[1].kind);
    gma900_mark_value("Gma900Bar1Base", (ULONG)device->bars.bar[1].base);
    gma900_mark_value("Gma900Bar1Size", (ULONG)device->bars.bar[1].size);
    gma900_mark_value("Gma900Bar2Kind", device->bars.bar[2].kind);
    gma900_mark_value("Gma900Bar2Base", (ULONG)device->bars.bar[2].base);
    gma900_mark_value("Gma900Bar2Size", (ULONG)device->bars.bar[2].size);
    gma900_mark_value("Gma900Bar3Kind", device->bars.bar[3].kind);
    gma900_mark_value("Gma900Bar3Base", (ULONG)device->bars.bar[3].base);
    gma900_mark_value("Gma900Bar3Size", (ULONG)device->bars.bar[3].size);

    gma900_bar_validate(&device->bars, sizeof(void *) == 8, &barReport);
    gma900_bar_describe(&barReport, text, sizeof(text));
    gma900_mark_text("Gma900BarDescribe", text);
    gma900_mark_value("Gma900BarErrors", (ULONG)barReport.errors);
    if (barReport.errors != 0) {
        DbgPrint("gma900: ERROR: invalid BAR layout: %s\n", text);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    if (barReport.warnings != 0) {
        DbgPrint("gma900: WARN: %s\n", text);
    }

    device->MmioSize = (ULONG)device->bars.bar[0].size;
    gma900_mark_value("Gma900MmioSize", device->MmioSize);
    if (device->MmioSize < GMA900_MMIO_SIZE) {
        DbgPrint("gma900: ERROR: MMIO window too small (%lu bytes)\n",
                 (unsigned long)device->MmioSize);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    device->MmioSize = GMA900_MMIO_SIZE;

    {
        PHYSICAL_ADDRESS mmioAddress;
        mmioAddress.QuadPart = (LONGLONG)device->bars.bar[0].base;
        device->MmioBase =
            MmMapIoSpace(mmioAddress, (SIZE_T)device->MmioSize, MmNonCached);
        if (device->MmioBase == NULL) {
            DbgPrint("gma900: ERROR: MmMapIoSpace(BAR0) failed\n");
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    }

    device->GmadrSize = (ULONG)device->bars.bar[2].size;
    if (device->GmadrSize != 0) {
        PHYSICAL_ADDRESS gmadrAddress;
        gmadrAddress.QuadPart = (LONGLONG)device->bars.bar[2].base;
        device->GmadrBase = MmMapIoSpace(gmadrAddress, (SIZE_T)device->GmadrSize,
                                         MmWriteCombined);
        if (device->GmadrBase == NULL) {
            DbgPrint("gma900: WARN: MmMapIoSpace(BAR2/GMADR) failed, "
                     "framebuffer overlay disabled\n");
        }
    }

    device->hal.ctx = device;
    device->hal.read32 = gma900_kmd_read32;
    device->hal.write32 = gma900_kmd_write32;
    device->hal.delay_us = gma900_kmd_delay_us;
    device->hal.log = gma900_kmd_log;

    DbgPrint("gma900: MMIO=%p (%lu KiB, phys %08lx%08lx)\n", device->MmioBase,
             (unsigned long)(device->MmioSize / 1024),
             (unsigned long)(device->bars.bar[0].base >> 32),
             (unsigned long)(device->bars.bar[0].base & 0xFFFFFFFFu));
    DbgPrint("gma900: GMADR=%p (%lu MiB)\n", device->GmadrBase,
             (unsigned long)(device->GmadrSize / (1024u * 1024u)));

    gma900_display_read(&device->hal, &device->display);

    for (unsigned pipe = 0; pipe < GMA900_MAX_PIPES; pipe++) {
        gma900_pipe_describe(&device->display.pipes[pipe], text, sizeof(text));
        DbgPrint("gma900: pipe %c: %s\n", pipe == 0 ? 'A' : 'B', text);
        if (device->display.pipes[pipe].enabled &&
            !gma900_pipe_timing_sane(&device->display.pipes[pipe])) {
            DbgPrint("gma900: WARN: pipe %c timings look implausible\n",
                     pipe == 0 ? 'A' : 'B');
        }
    }

    DbgPrint("gma900: LVDS en=%u pipe=%d ADPA en=%u panel=%s vgacntrl=%08lx\n",
             device->display.lvds_enabled ? 1u : 0u,
             (int)device->display.lvds_pipe,
             device->display.adpa_enabled ? 1u : 0u,
             (device->display.pp_status & GMA900_PP_STATUS_ON) != 0 ? "on"
                                                                   : "off",
             (unsigned long)device->display.vgacntrl);

    {
        gma900_mode mode;
        if (gma900_display_bios_mode(&device->display, &mode)) {
            DbgPrint("gma900: inherited BIOS mode %ux%u on pipe %c\n",
                     (unsigned)mode.width, (unsigned)mode.height,
                     device->display.active_pipe == GMA900_PIPE_A ? 'A' : 'B');
        } else {
            DbgPrint("gma900: ERROR: no enabled pipe found, the BIOS did not "
                     "leave a usable display state\n");
            gma900_hw_stop(device);
            return STATUS_DEVICE_NOT_READY;
        }
    }

    device->HardwareStarted = TRUE;
    return STATUS_SUCCESS;
}

VOID gma900_hw_stop(GMA900_DEVICE *device)
{
    if (device->MmioBase != NULL) {
        MmUnmapIoSpace(device->MmioBase, (SIZE_T)device->MmioSize);
        device->MmioBase = NULL;
    }
    if (device->GmadrBase != NULL) {
        MmUnmapIoSpace(device->GmadrBase, (SIZE_T)device->GmadrSize);
        device->GmadrBase = NULL;
    }
    device->HardwareStarted = FALSE;
}
