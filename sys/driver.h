/*
 * sys/driver.h - shared declarations of the GMA 900 WDDM driver.
 */
#ifndef GMA900_SYS_DRIVER_H
#define GMA900_SYS_DRIVER_H

#include <ntddk.h>

#include "../core/bar.h"
#include "../core/display.h"
#include "../core/hal.h"
#include "wddm_compat.h"
#include "gma900_ring.h"

/*
 * GMA900_WDDM_ABI_CONFIRMED
 * -------------------------
 * 0 (default): the WDDM structures come from sys/wddm_compat.h, whose ABI is
 *              unverified.  The driver compiles, links and can be inspected,
 *              but DriverEntry refuses to call DxgkInitialize(), so no
 *              unverified function pointer can ever be invoked by dxgkrnl.
 *              This is the "cannot BSOD" mode required for the first hardware
 *              experiments.
 * 1: build against real WDK headers (-DGMA900_USE_WDK=1 with the WDK include
 *    path) and enable start-up.  Only use this after walking through
 *    docs/WDDM_ABI.md.
 */
#ifndef GMA900_WDDM_ABI_CONFIRMED
#define GMA900_WDDM_ABI_CONFIRMED 0
#endif

/* Pool tag: 'G009' (multi-character constants are implementation defined,
 * a plain numeric tag keeps the kernel's pool tracking readable). */
#define GMA900_POOL_TAG 0x39303047u

/* Children reported through DxgkDdiQueryChildRelations. */
#define GMA900_CHILD_LVDS 0u
#define GMA900_CHILD_VGA 1u
#define GMA900_CHILD_COUNT 2u

/* preview.65: low part of the aperture reserved for BIOS stolen memory (the
 * current framebuffer lives there until SetVidPnSourceAddress programs the
 * display).  8 MiB = 2048 GTT pages. */
#define GMA900_STOLEN_SIZE 0x800000u

typedef struct _GMA900_DEVICE {
    PDEVICE_OBJECT PhysicalDeviceObject;
    HANDLE DxgkDeviceHandle;
    /* Copy of the DXGKRNL_INTERFACE dxgkrnl passed to StartDevice.  The
     * original pointer was found dangling by the time a VidPN DDI ran
     * (0x8e/0x2 crash in DxgkDdiEnumVidPnCofuncModality calling a garbage
     * DxgkCbQueryVidPnInterface), so keep our own copy. */
    DXGKRNL_INTERFACE Interface;

    /* Mapped windows (BAR0 / BAR2), see core/bar.h for the layout rules. */
    PVOID MmioBase;
    ULONG MmioSize;
    PVOID GmadrBase;
    ULONG GmadrSize;
    /* preview.65: BAR3 GTT window, reserved stolen aperture, scratch page */
    PVOID GttBase;
    ULONG GttSize;
    ULONG StolenSize;
    PVOID ScratchPage;
    ULONG ScratchPhys;
    /* display plane programmed by SetVidPnSourceAddress (0=A, 1=B) */
    ULONG PlaneIndex;
    ULONG PlaneGttAddr;
    ULONG PlanePitch;
    ULONG PipeIndex;     /* pipe selected by the active plane (bit 24) */
    /* preview.73: hardware cursor 64x64 ARGB buffer (16 KiB contiguous) */
    PVOID CursorBuf;
    ULONG CursorPhys;
    /* preview.74: panel (pipe B) timing / PFIT state saved from the BIOS */
    ULONG PanelW, PanelH, PanelHTotal, PanelVTotal;
    ULONG SavedPfit;
    ULONG CurWidth, CurHeight, CurPfit;
    /* preview.76: VSync interrupt state */
    ULONG VsyncEnabled;
    volatile ULONG VsyncCount;
    /* preview.113: PRB0 ring + HWS (Stage 4, step 1) */
    gma900_ring ring;
    ULONG EnableRing; /* service key Gma900EnableRing, default 1 */

    /* preview.116: HW 2D BLT + WDDM async fences (Stage 4, step 3) */
    ULONG has_clflush;
    ULONG clflush_line_size;
    /* statistics (--blt-stats) */
    ULONG hw_blt_fill_rects;
    ULONG hw_blt_copy_rects;
    ULONG hw_blt_fallbacks;
    ULONG hw_blt_clflush_calls;
    ULONG wddm_async_submitted;
    ULONG wddm_async_completed_irq;
    ULONG wddm_sync_completed;
    /* WDDM fence state: submitted -> in PRB0 -> notified to dxgkrnl */
    /* preview.118: UMD -> KMD DMA pipeline counters */
    ULONG umd_dma_rendered;
    ULONG umd_dma_patched;
    ULONG umd_dma_submitted;
    ULONG umd_dma_cmds;
    /* preview.124: hardware 3D draw pipeline counters */
    ULONG umd_3d_submitted;
    ULONG umd_3d_prims;
    /* preview.119: MI_BATCH_BUFFER_START + hardware paging FILL */
    ULONG batch_submitted;
    ULONG batch_fallbacks;
    ULONG paging_hw_fills;
    ULONG paging_fill_bytes;
    ULONG paging_hw_emitted;
    /* preview.120: Render -> Patch -> Submit diagnostics */
    ULONG render_insuff_dma;
    ULONG patch_calls_total;
    ULONG patch_priv_small;
    ULONG patch_no_magic;
    ULONG patch_zero_pl;
    ULONG submit_priv_no_va;
    ULONG diag_last_render_pl_in;
    ULONG diag_last_render_priv_sz;
    ULONG diag_last_patch_priv_start;
    ULONG diag_last_patch_priv_end;
    ULONG diag_last_patch_dma_start;
    ULONG diag_last_patch_dma_end;
    volatile ULONG wddm_last_submitted_fence;
    volatile ULONG wddm_last_hw_fence;
    volatile ULONG wddm_last_notified_fence;
    /* preview.117: the in-flight state is NOT stored - it is derived as
     * gma900_fence_gt(wddm_last_hw_fence, wddm_last_notified_fence), so
     * DISPATCH_LEVEL and DIRQL never race on a shared flag. */
    ULONG PrimaryOffset;   /* segment offset passed to SetVidPnSourceAddress */
    ULONG IrqCount;        /* interrupt resources found in the translated list */
    ULONG CtrlIrqOn;       /* DxgkDdiControlInterrupt(CRTC_VSYNC, TRUE) calls */
    ULONG CtrlIrqOff;      /* DxgkDdiControlInterrupt(CRTC_VSYNC, FALSE) calls */

    gma900_hal hal;
    gma900_bar_layout bars;
    gma900_display_state display;

    BOOLEAN HardwareStarted;
    BOOLEAN Simulated; /* MMIO is a pool buffer (root-enumerated test device) */
} GMA900_DEVICE;

/* sys/displib_glue.c: randomise the /GS security cookie before any code
 * from displib.lib / the kernel CRT runs (gate-open build only). */
void gma900_security_init_cookie(void);
/* preview.116: registry kill-switches (default 1) */
extern ULONG gma900_enable_hw_blt;
extern ULONG gma900_async_fence;
extern ULONG gma900_enable_umd_dma;
extern ULONG gma900_enable_hw_3d;
extern ULONG gma900_use_batch_buffer;
extern ULONG gma900_debug_trace;

/* sys/driver.c: record the last init stage + NTSTATUS in the service key. */
void gma900_mark_stage(const char *stage, ULONG status);
void gma900_mark_value(const char *name, ULONG value);
void gma900_mark_text(const char *name, const char *text);
/* preview.62: in-memory trace ring (no registry in hot DDIs). */
void gma900_trace_push(ULONG kind, const char *name, ULONG value);
ULONG gma900_trace_format(char *out, ULONG cap);
void gma900_trace_dump_registry(void);
void gma900_trace_thread_start(void);
void gma900_trace_thread_stop(void);

/* preview.65: DDI milestone counters (survive the 256-entry ring wrap) */
enum {
    GMA900_MS_QUERY_ADAPTER = 0,
    GMA900_MS_IS_SUPPORTED,
    GMA900_MS_ENUM_VIDPN,
    GMA900_MS_COMMIT_VIDPN,
    GMA900_MS_CREATE_DEVICE,
    GMA900_MS_STD_ALLOC,
    GMA900_MS_CREATE_ALLOC,
    GMA900_MS_OPEN_ALLOC,
    GMA900_MS_BUILD_PAGING,
    GMA900_MS_MAP_APERTURE,
    GMA900_MS_UNMAP_APERTURE,
    GMA900_MS_PRESENT,
    GMA900_MS_PATCH,
    GMA900_MS_SUBMIT,
    GMA900_MS_DPC,
    GMA900_MS_PREEMPT,
    GMA900_MS_SET_ADDRESS,
    GMA900_MS_SET_VISIBILITY,
    GMA900_MS_SET_POWER,
    GMA900_MS_DESTROY_ALLOC,
    GMA900_MS_RESET_TIMEOUT,
    GMA900_MS_CURRENT_FENCE,
    GMA900_MS_CONTROL_INTERRUPT,
    GMA900_MS_GET_SCANLINE,
    GMA900_MS_COUNT
};
void gma900_milestone(ULONG id);
ULONG gma900_milestone_format(char *out, ULONG cap);

/* preview.66: sticky first-occurrence diagnostics ("name=0xvalue") that
 * survive the trace ring wrap, and a global device pointer for the trace
 * thread's register snapshot. */
void gma900_sticky(const char *name, ULONG value);
void gma900_sticky_max(const char *name, ULONG value);
void gma900_sticky_text(const char *name, const char *text);
ULONG gma900_sticky_format(char *out, ULONG cap);
extern GMA900_DEVICE *gma900_device;

/* sys/dxgk_init.c: the Displib DxgkInitialize handshake, with stage markers. */
NTSTATUS gma900_dxgk_initialize(PDRIVER_OBJECT DriverObject,
                                PUNICODE_STRING RegistryPath,
                                PDRIVER_INITIALIZATION_DATA initData);

/* sys/hw.c: validate resources, map BAR0/BAR2, snapshot the display state. */
NTSTATUS gma900_hw_start(GMA900_DEVICE *device);
VOID gma900_hw_stop(GMA900_DEVICE *device);

/* sys/vidpn.c: Stage 1 VidPN pass-through of the inherited BIOS mode. */
/* Stubs dxgkrnl requires non-NULL during adapter initialisation. */
#define GMA900_STUB_DECL(name) NTSTATUS NTAPI name(PVOID, PVOID)
GMA900_STUB_DECL(DxgkDdiCreateDevice);
GMA900_STUB_DECL(DxgkDdiCreateAllocation);
GMA900_STUB_DECL(DxgkDdiDestroyAllocation);
GMA900_STUB_DECL(DxgkDdiDescribeAllocation);
GMA900_STUB_DECL(DxgkDdiGetStandardAllocationDriverData);
GMA900_STUB_DECL(DxgkDdiAcquireSwizzlingRange);
GMA900_STUB_DECL(DxgkDdiReleaseSwizzlingRange);
GMA900_STUB_DECL(DxgkDdiPatch);
GMA900_STUB_DECL(DxgkDdiSubmitCommand);
GMA900_STUB_DECL(DxgkDdiPreemptCommand);
GMA900_STUB_DECL(DxgkDdiBuildPagingBuffer);
GMA900_STUB_DECL(DxgkDdiEscape);
GMA900_STUB_DECL(DxgkDdiStopCapture);
GMA900_STUB_DECL(DxgkDdiCreateOverlay);
GMA900_STUB_DECL(DxgkDdiOpenAllocation);
GMA900_STUB_DECL(DxgkDdiCloseAllocation);
GMA900_STUB_DECL(DxgkDdiCreateContext);
GMA900_STUB_DECL(DxgkDdiRender);
GMA900_STUB_DECL(DxgkDdiPresent);
GMA900_STUB_DECL(DxgkDdiUpdateOverlay);
GMA900_STUB_DECL(DxgkDdiFlipOverlay);
GMA900_STUB_DECL(DxgkDdiSetDisplayPrivateDriverFormat);
GMA900_STUB_DECL(DxgkDdiDescribePageTable);
GMA900_STUB_DECL(DxgkDdiUpdatePageTable);
GMA900_STUB_DECL(DxgkDdiUpdatePageDirectory);
GMA900_STUB_DECL(DxgkDdiMovePageDirectory);
GMA900_STUB_DECL(DxgkDdiSubmitRender);
GMA900_STUB_DECL(DxgkDdiCreateAllocation2);
GMA900_STUB_DECL(DxgkDdiRenderKm);
GMA900_STUB_DECL(DxgkDdiQueryVidPnHWCapability);
GMA900_STUB_DECL(DxgkDdiSetPalette);
GMA900_STUB_DECL(DxgkDdiSetPointerPosition);
GMA900_STUB_DECL(DxgkDdiSetPointerShape);
GMA900_STUB_DECL(DxgkDdiCollectDbgInfo);
GMA900_STUB_DECL(DxgkDdiQueryCurrentFence);
#undef GMA900_STUB_DECL
NTSTATUS NTAPI DxgkDdiResetFromTimeout(PVOID);
NTSTATUS NTAPI DxgkDdiRestartFromTimeout(PVOID);
NTSTATUS NTAPI DxgkDdiDestroyDevice(PVOID);
NTSTATUS NTAPI DxgkDdiDestroyContext(PVOID);
NTSTATUS NTAPI DxgkDdiDestroyOverlay(PVOID);
NTSTATUS NTAPI DxgkDdiControlInterrupt(PVOID, ULONG, BOOLEAN);

NTSTATUS NTAPI DxgkDdiQueryChildRelations(PVOID hAdapter,
                                          DXGK_CHILD_DESCRIPTOR *pChildRelations,
                                          ULONG ChildRelationsSize);
NTSTATUS NTAPI DxgkDdiQueryChildStatus(PVOID hAdapter,
                                       DXGK_CHILD_STATUS *pChildStatus,
                                       BOOLEAN NonDestructiveOnly);
NTSTATUS NTAPI DxgkDdiQueryDeviceDescriptor(
    PVOID hAdapter, ULONG ChildUid,
    DXGK_DEVICE_DESCRIPTOR *pDeviceDescriptor);
NTSTATUS NTAPI DxgkDdiEnumVidPnCofuncModality(IN const HANDLE hAdapter,
                                              IN const VOID *pEnumCofuncModality);
NTSTATUS NTAPI DxgkDdiCommitVidPn(IN const HANDLE hAdapter,
                                  IN const VOID *pCommitVidPn);

/* sys/ddi_stubs.c: DDI slots dxgkrnl requires to be non-NULL. */
NTSTATUS NTAPI DxgkDdiDispatchIoRequest(PVOID hAdapter, ULONG VidPnSourceId,
                                        PVOID pVideoRequestPacket);
BOOLEAN NTAPI DxgkDdiInterruptRoutine(PVOID hAdapter, ULONG MessageNumber);
VOID NTAPI DxgkDdiDpcRoutine(PVOID hAdapter);
NTSTATUS NTAPI DxgkDdiSetPowerState(PVOID hAdapter, ULONG DeviceUid,
                                    ULONG DevicePowerState, ULONG ActionType);
VOID NTAPI DxgkDdiResetDevice(PVOID hAdapter);
NTSTATUS NTAPI DxgkDdiQueryAdapterInfo(PVOID hAdapter, PVOID pQueryAdapterInfo);
NTSTATUS NTAPI DxgkDdiIsSupportedVidPn(PVOID hAdapter, PVOID pIsSupportedVidPn);
NTSTATUS NTAPI DxgkDdiRecommendFunctionalVidPn(PVOID hAdapter,
                                               PVOID pRecommendFunctionalVidPn);
NTSTATUS NTAPI DxgkDdiSetVidPnSourceAddress(PVOID hAdapter,
                                            PVOID pSetVidPnSourceAddress);
NTSTATUS NTAPI DxgkDdiSetVidPnSourceVisibility(PVOID hAdapter,
                                               PVOID pSetVidPnSourceVisibility);
NTSTATUS NTAPI DxgkDdiUpdateActiveVidPnPresentPath(
    PVOID hAdapter, PVOID pUpdateActiveVidPnPresentPath);
NTSTATUS NTAPI DxgkDdiRecommendMonitorModes(PVOID hAdapter,
                                            PVOID pRecommendMonitorModes);
NTSTATUS NTAPI DxgkDdiRecommendVidPnTopology(PVOID hAdapter,
                                             PVOID pRecommendVidPnTopology);
NTSTATUS NTAPI DxgkDdiGetScanLine(PVOID hAdapter, PVOID pGetScanLine);

/* sys/driver.c: device callbacks. */
NTSTATUS NTAPI DxgkDdiAddDevice(PDEVICE_OBJECT pPhysicalDeviceObject,
                                PVOID *ppDeviceContext);
NTSTATUS NTAPI DxgkDdiStartDevice(PVOID hAdapter, DXGK_START_INFO *pDxgkStartInfo,
                                  DXGKRNL_INTERFACE *pDxgkInterface,
                                  PULONG pNumberOfVideoPresentSources,
                                  PULONG pNumberOfChildren);
NTSTATUS NTAPI DxgkDdiStopDevice(PVOID hAdapter);
NTSTATUS NTAPI DxgkDdiRemoveDevice(PVOID pDeviceContext);
VOID NTAPI DxgkDdiUnload(VOID);

#endif /* GMA900_SYS_DRIVER_H */
