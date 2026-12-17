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
    unsigned irqCount = 0;
    ULONG irqVector = 0;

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
        } else if (descriptor->Type == CmResourceTypeInterrupt) {
            /* preview.62: record whether the adapter has an IRQ resource.
             * DxgkCbSynchronizeExecution only works with an interrupt
             * object; a VM without an IRQ line must fall back to calling
             * DxgkCbNotifyInterrupt directly from SubmitCommand. */
            irqCount++;
            irqVector = (ULONG)descriptor->u.Interrupt.Vector;
        }
    }

    gma900_mark_value("Gma900IrqCount", irqCount);
    gma900_mark_value("Gma900IrqVector", irqVector);
    gma900_sticky("irq-count", irqCount);
    device->IrqCount = irqCount;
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
    const DXGKRNL_INTERFACE *dxgkInterface = &device->Interface;
    NTSTATUS status;

    if (dxgkInterface->DxgkCbGetDeviceInformation == NULL) {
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

        if (gma900_pci_is_test_device(ids.vendor, ids.device)) {
            /* QEMU pci-testdev: a real PCI device that stands in for the
             * GMA 900 in the VM.  It has BARs but no i915 registers, so the
             * simulated register file is used. */
            DbgPrint("gma900: QEMU pci-testdev (%04x:%04x) - simulated "
                     "register file\n",
                     (unsigned)ids.vendor, (unsigned)ids.device);
            device->Simulated = TRUE;
            gma900_mark_value("Gma900TestDev", 1);
            *numberOfChildren = GMA900_CHILD_COUNT;
            return STATUS_SUCCESS;
        }
        if (!gma900_pci_is_supported(ids.vendor, ids.device)) {
            /* A foreign display adapter (e.g. the QEMU stdvga of the test VM):
             * there is no GMA 900 hardware, but the WDDM handshake after
             * StartDevice can still be exercised with the simulated register
             * file.  Never reached on a real GMA 900 machine. */
            DbgPrint("gma900: WARN: foreign PCI ID (%04x:%04x) - using the "
                     "simulated register file\n",
                     (unsigned)ids.vendor, (unsigned)ids.device);
            device->Simulated = TRUE;
            gma900_mark_value("Gma900ForeignPci", 1);
            *numberOfChildren = GMA900_CHILD_COUNT;
            return STATUS_SUCCESS;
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

/* ------------------------------------------------------------------ */
/* Simulated register file (VM / root-enumerated test device)          */
/* ------------------------------------------------------------------ */
/*
 * A root-enumerated device (used to exercise the WDDM handshake in a VM)
 * reports no translated PCI resources.  Instead of failing, StartDevice then
 * uses a memory-backed 512 KiB MMIO image holding the state a 915GM BIOS
 * leaves behind for a 1280x800 LVDS panel on pipe A.  Everything above the
 * hardware access (child enumeration, VidPN, QueryAdapterInfo) can therefore
 * be tested without the real chip; this path is never taken when PCI
 * resources exist.
 */
static void gma900_hw_sim_put(uint32_t *regs, uint32_t offset, uint32_t value)
{
    regs[offset / 4u] = value;
}

static void gma900_hw_simulated_registers(PVOID base)
{
    uint32_t *regs = (uint32_t *)base;
    const uint32_t hdisplay = 1280, htotal = 1440, hsync_s = 1312,
                   hsync_e = 1376;
    const uint32_t vdisplay = 800, vtotal = 829, vsync_s = 803,
                   vsync_e = 806;

    RtlZeroMemory(base, GMA900_MMIO_SIZE);
    gma900_hw_sim_put(regs, GMA900_PIPECONF_A, GMA900_PIPECONF_ENABLE);
    gma900_hw_sim_put(regs, GMA900_HTOTAL_A,
                      ((htotal - 1) << 16) | (hdisplay - 1));
    gma900_hw_sim_put(regs, GMA900_HTOTAL_A + 0x04,
                      ((htotal - 1) << 16) | (hdisplay - 1));   /* HBLANK */
    gma900_hw_sim_put(regs, GMA900_HTOTAL_A + 0x08,
                      ((hsync_e - 1) << 16) | (hsync_s - 1));    /* HSYNC */
    gma900_hw_sim_put(regs, GMA900_HTOTAL_A + 0x0C,
                      ((vtotal - 1) << 16) | (vdisplay - 1));    /* VTOTAL */
    gma900_hw_sim_put(regs, GMA900_HTOTAL_A + 0x10,
                      ((vtotal - 1) << 16) | (vdisplay - 1));    /* VBLANK */
    gma900_hw_sim_put(regs, GMA900_HTOTAL_A + 0x14,
                      ((vsync_e - 1) << 16) | (vsync_s - 1));    /* VSYNC */
    gma900_hw_sim_put(regs, GMA900_HTOTAL_A + 0x1C,
                      ((hdisplay - 1) << 16) | (vdisplay - 1));  /* PIPESRC */
    gma900_hw_sim_put(regs, GMA900_DPLL_A, 0x80000000u);
    gma900_hw_sim_put(regs, GMA900_DSPACNTR, GMA900_DISP_ENABLE);
    gma900_hw_sim_put(regs, GMA900_DSPAADDR, 0x00100000u);
    gma900_hw_sim_put(regs, GMA900_DSPASTRIDE, hdisplay * 4u);
    gma900_hw_sim_put(regs, GMA900_DSPASIZE,
                      ((vdisplay - 1) << 16) | (hdisplay - 1));
    gma900_hw_sim_put(regs, GMA900_LVDS, GMA900_LVDS_PORT_EN);
    gma900_hw_sim_put(regs, GMA900_PP_STATUS,
                      GMA900_PP_STATUS_ON | GMA900_PP_STATUS_READY);
    gma900_hw_sim_put(regs, GMA900_VGACNTRL, 0x80000000u);
}

static NTSTATUS gma900_hw_start_simulated(GMA900_DEVICE *device)
{
    PVOID buffer;

    buffer = ExAllocatePoolWithTag(NonPagedPoolNx, GMA900_MMIO_SIZE,
                                   GMA900_POOL_TAG);
    if (buffer == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    gma900_hw_simulated_registers(buffer);

    device->Simulated = TRUE;
    device->MmioBase = buffer;
    device->MmioSize = GMA900_MMIO_SIZE;
    device->GmadrBase = NULL;
    device->GmadrSize = 0;

    RtlZeroMemory(&device->bars, sizeof(device->bars));
    device->bars.bar[0].kind = GMA900_BAR_KIND_MEM;
    device->bars.bar[0].base = 0xE0000000ull;
    device->bars.bar[0].size = GMA900_MMIO_SIZE;
    device->bars.bar[1].kind = GMA900_BAR_KIND_IO;
    device->bars.bar[1].base = 0xE000ull;
    device->bars.bar[1].size = GMA900_IO_SIZE;
    device->bars.bar[2].kind = GMA900_BAR_KIND_MEM;
    device->bars.bar[2].base = 0xD0000000ull;
    device->bars.bar[2].size = GMA900_GMADR_SIZE;
    device->bars.bar[3].kind = GMA900_BAR_KIND_MEM;
    device->bars.bar[3].base = 0xE0100000ull;
    device->bars.bar[3].size = GMA900_GTT_SIZE;

    gma900_mark_value("Gma900Simulated", 1);
    gma900_mark_value("Gma900ResCount", 0);
    DbgPrint("gma900: no translated resources - using the simulated "
             "1280x800 register file (VM test device)\n");
    return STATUS_SUCCESS;
}

/* Common tail: attach the HAL, snapshot the display and check for a mode. */
static NTSTATUS gma900_hw_finish(GMA900_DEVICE *device)
{
    char text[512];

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

    if (device->Simulated ||
        deviceInfo.TranslatedResourceList == NULL ||
        deviceInfo.TranslatedResourceList->Count == 0) {
        status = gma900_hw_start_simulated(device);
        if (!NT_SUCCESS(status)) {
            return status;
        }
        return gma900_hw_finish(device);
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

    /* preview.76: mask all GPU interrupts until the ISR is ready */
    if (device->MmioBase != NULL) {
        volatile ULONG *mmio = (volatile ULONG *)device->MmioBase;
        mmio[0x020A8u / 4] = 0xFFFFFFFFu; /* IMR: mask everything */
        mmio[0x020A0u / 4] = 0u;          /* IER: disable everything */
        mmio[0x020A4u / 4] = 0xFFFFFFFFu; /* IIR: clear */
        mmio[0x71024u / 4] = 0x0000FFFFu; /* PIPEBSTAT: clear status */
        mmio[0x70024u / 4] = 0x0000FFFFu; /* PIPEASTAT: clear status */
    }

    device->GmadrSize = (ULONG)device->bars.bar[2].size;
    /* preview.67: map only the working window (32 MiB max) - mapping the whole
     * 256 MiB aperture on x86 can exhaust the system PTE pool and return NULL
     * (then Present silently does nothing). */
    if (device->GmadrSize > 0x2000000u) {
        device->GmadrSize = 0x2000000u;
    }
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
    gma900_sticky("gmadr-mapped", device->GmadrBase != NULL);
    gma900_sticky("gmadr-size", device->GmadrSize);

    /*
     * preview.74: save the panel timing and panel-fitter state the BIOS
     * programmed on pipe B (LVDS).  HTOTAL: hdisplay-1 in [15:0], htotal-1 in
     * [31:16]; VTOTAL: vdisplay-1 / vtotal-1.  Aspire 1640: 1280x800 (htotal
     * 1408, vtotal 816) with PFIT enabled scaling a 1024x768 source.
     */
    if (device->MmioBase != NULL) {
        ULONG htotal = *(volatile ULONG *)((PUCHAR)device->MmioBase + GMA900_HTOTAL_B);
        ULONG vtotal = *(volatile ULONG *)((PUCHAR)device->MmioBase + GMA900_VTOTAL_B);
        device->PanelW = (htotal & 0xFFFFu) + 1u;
        device->PanelH = (vtotal & 0xFFFFu) + 1u;
        device->PanelHTotal = ((htotal >> 16) & 0xFFFFu) + 1u;
        device->PanelVTotal = ((vtotal >> 16) & 0xFFFFu) + 1u;
        device->SavedPfit = *(volatile ULONG *)((PUCHAR)device->MmioBase + GMA900_PFIT_CONTROL);
        if (device->PanelW < 640 || device->PanelW > 4096 ||
            device->PanelH < 480 || device->PanelH > 4096) {
            device->PanelW = 1280;
            device->PanelH = 800;
            device->PanelHTotal = 1408;
            device->PanelVTotal = 816;
        }
        gma900_sticky("panel-wh", (device->PanelW << 16) | (device->PanelH & 0xFFFFu));
        gma900_sticky("panel-total", (device->PanelHTotal << 16) | (device->PanelVTotal & 0xFFFFu));
        gma900_sticky("pfit-bios", device->SavedPfit);
    }

    /*
     * preview.65: map BAR3 (GTT, 256 KiB) and reserve the first 8 MiB of the
     * aperture for BIOS stolen memory.  The GTT maps GPU addresses to physical
     * pages; the upper segment bytes are handed to dxgmms1 after the stolen
     * area (see DxgkDdiQueryAdapterInfo).
     */
    device->StolenSize = GMA900_STOLEN_SIZE;
    device->GttSize = (ULONG)device->bars.bar[3].size;
    if (device->GttSize != 0 && device->bars.bar[3].kind == GMA900_BAR_KIND_MEM) {
        PHYSICAL_ADDRESS gttAddress;
        gttAddress.QuadPart = (LONGLONG)device->bars.bar[3].base;
        device->GttBase = MmMapIoSpace(gttAddress, (SIZE_T)device->GttSize,
                                       MmNonCached);
        if (device->GttBase == NULL) {
            DbgPrint("gma900: WARN: MmMapIoSpace(BAR3/GTT) failed\n");
        }
    }
    gma900_mark_value("Gma900GttMapped", device->GttBase != NULL);
    gma900_sticky("gtt-mapped", device->GttBase != NULL);
    gma900_mark_value("Gma900StolenSize", device->StolenSize);

    /* scratch page used for UNMAP_APERTURE_SEGMENT (never let the GPU touch
     * freed pages) */
    device->ScratchPage = ExAllocatePoolWithTag(NonPagedPoolNx, PAGE_SIZE,
                                                GMA900_POOL_TAG);
    if (device->ScratchPage != NULL) {
        PHYSICAL_ADDRESS pa = MmGetPhysicalAddress(device->ScratchPage);
        device->ScratchPhys = (ULONG)pa.QuadPart;
        RtlZeroMemory(device->ScratchPage, PAGE_SIZE);
    }
    gma900_mark_value("Gma900ScratchPhys", device->ScratchPhys);

    /*
     * preview.73: hardware cursor buffer - 64x64 ARGB = 16 KiB, physically
     * contiguous (the 915GM cursor engine reads the physical address
     * directly: cursor_needs_physical on Gen3).
     */
    {
        PHYSICAL_ADDRESS highest;
        highest.QuadPart = 0xFFFFFFFFLL;
        device->CursorBuf = MmAllocateContiguousMemory(0x4000u, highest);
        if (device->CursorBuf != NULL) {
            PHYSICAL_ADDRESS pa = MmGetPhysicalAddress(device->CursorBuf);
            device->CursorPhys = (ULONG)pa.QuadPart;
            RtlZeroMemory(device->CursorBuf, 0x4000u);
        }
        gma900_sticky("cursor-buf", device->CursorPhys);
    }

    return gma900_hw_finish(device);
}

VOID gma900_hw_stop(GMA900_DEVICE *device)
{
    if (device->MmioBase != NULL) {
        /* preview.76: mask all interrupts / disable VSync before teardown */
        volatile ULONG *mmio = (volatile ULONG *)device->MmioBase;
        mmio[0x020A8u / 4] = 0xFFFFFFFFu; /* IMR */
        mmio[0x020A0u / 4] = 0u;          /* IER */
        mmio[0x71024u / 4] = (mmio[0x71024u / 4] & ~0x20000u) | 0x2u;
        mmio[0x70024u / 4] = (mmio[0x70024u / 4] & ~0x20000u) | 0x2u;
        device->VsyncEnabled = 0;
    }
    if (device->MmioBase != NULL) {
        if (device->Simulated) {
            ExFreePoolWithTag(device->MmioBase, GMA900_POOL_TAG);
        } else {
            MmUnmapIoSpace(device->MmioBase, (SIZE_T)device->MmioSize);
        }
        device->MmioBase = NULL;
    }
    if (device->GmadrBase != NULL) {
        MmUnmapIoSpace(device->GmadrBase, (SIZE_T)device->GmadrSize);
        device->GmadrBase = NULL;
    }
    if (device->GttBase != NULL) {
        MmUnmapIoSpace(device->GttBase, (SIZE_T)device->GttSize);
        device->GttBase = NULL;
    }
    if (device->ScratchPage != NULL) {
        ExFreePoolWithTag(device->ScratchPage, GMA900_POOL_TAG);
        device->ScratchPage = NULL;
    }
    if (device->CursorBuf != NULL) {
        MmFreeContiguousMemory(device->CursorBuf);
        device->CursorBuf = NULL;
    }
    device->Simulated = FALSE;
    device->HardwareStarted = FALSE;
}
