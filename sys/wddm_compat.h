/*
 * sys/wddm_compat.h - WDDM 1.1 (Windows 7) kernel-mode DDI declarations.
 *
 * WHY THIS FILE EXISTS
 * --------------------
 * The WDDM DDI header (d3dkmddi.h) is a Windows Driver Kit artifact and is not
 * redistributable, so it is not part of this repository and is not shipped by
 * MinGW-w64 (the MinGW DDK provides ntoskrnl/WDM, not the display subsystem).
 * This file supplies the subset of WDDM 1.1 declarations the driver needs so
 * that the project can be compiled and reviewed on Linux.
 *
 * ABI STATUS: UNVERIFIED.  The types below are reconstructed from the public
 * documentation (Microsoft Learn: WDDM 1.x DDI reference) and from the
 * ReactOS/winapi declarations of the same public interface.  The *names* and
 * the documented *semantics* match the WDK, but the exact member order of
 * DXGKRNL_INTERFACE, DXGK_DEVICE_INFO and DRIVER_INITIALIZATION_DATA has not
 * been checked against a real WDK header.  Therefore:
 *
 *   - the default build (GMA900_WDDM_ABI_CONFIRMED == 0) compiles all of this
 *     code but *never* calls DxgkInitialize(), so a wrong layout can never be
 *     executed on a real machine (see driver.c);
 *   - building with -DGMA900_WDDM_ABI_CONFIRMED=1 -DGMA900_USE_WDK=1 and a
 *     real WDK include path replaces every declaration below with the official
 *     ones and enables start-up.
 *
 * Verify with the checklist in docs/WDDM_ABI.md before enabling the gate.
 */
#ifndef GMA900_SYS_WDDM_COMPAT_H
#define GMA900_SYS_WDDM_COMPAT_H

#include <ntddk.h>

#if defined(GMA900_USE_WDK) && GMA900_USE_WDK
#include <d3dkmddi.h>
#include <d3dkmdt.h>
#else /* !GMA900_USE_WDK */

/* ------------------------------------------------------------------ */
/* Interface version                                                  */
/*                                                                    */
/* Reference: "WDDM DDI interface versions" - DXGKDDI_INTERFACE_      */
/* VERSION_WIN7 = 0x2005 (Vista 0x1052, Vista SP1 0x1053).            */
/* ------------------------------------------------------------------ */
#define DXGKDDI_INTERFACE_VERSION_WIN7 0x2005

/* ------------------------------------------------------------------ */
/* Start-up structures                                                */
/* ------------------------------------------------------------------ */

/* Passed to DxgkDdiStartDevice; the driver only reads Size/Flags. */
typedef struct _DXGK_START_INFO {
    ULONG Size;
    ULONG Flags;
} DXGK_START_INFO;

typedef struct _DXGK_DEVICE_INFO DXGK_DEVICE_INFO;

/* Callback: DxgkCbGetDeviceInformation(DeviceHandle, DXGK_DEVICE_INFO*). */
typedef NTSTATUS(NTAPI *DXGKCB_GET_DEVICE_INFORMATION)(
    IN HANDLE DeviceHandle, IN OUT DXGK_DEVICE_INFO *pDeviceInfo);

/* Framebuffer information returned by DxgkCbAcquirePostDisplayOwnership. */
typedef struct _DXGK_DISPLAY_INFORMATION {
    ULONG Width;
    ULONG Height;
    ULONG Pitch;
    ULONG ColorFormat;
    PHYSICAL_ADDRESS PhysicAddress;
    ULONG TargetId;
    ULONG AcpiId;
} DXGK_DISPLAY_INFORMATION, *PDXGK_DISPLAY_INFORMATION;

/* Callback used in Stage 3 (D3 -> D0 restore of the BIOS framebuffer). */
typedef NTSTATUS(NTAPI *DXGKCB_ACQUIRE_POST_DISPLAY_OWNERSHIP)(
    IN HANDLE DeviceHandle, OUT PDXGK_DISPLAY_INFORMATION pDisplayInfo);

/*
 * DXGKRNL_INTERFACE: the callback table handed to the KMD by dxgkrnl.
 * The driver only uses DxgkCbGetDeviceInformation (Stage 1/2) and
 * DxgkCbAcquirePostDisplayOwnership (Stage 3).  Layout is ABI-unverified.
 */
typedef struct _DXGKRNL_INTERFACE {
    ULONG Size;
    ULONG Version;
    HANDLE DeviceHandle;
    DXGKCB_ACQUIRE_POST_DISPLAY_OWNERSHIP DxgkCbAcquirePostDisplayOwnership;
    DXGKCB_GET_DEVICE_INFORMATION DxgkCbGetDeviceInformation;
} DXGKRNL_INTERFACE;

/*
 * DXGK_DEVICE_INFO: device identification and translated PCI resources.
 * Layout is ABI-unverified; the field names match the WDK documentation.
 */
typedef struct _DXGK_DEVICE_INFO {
    HANDLE DeviceHandle;
    PCM_RESOURCE_LIST TranslatedResourcesList;
    USHORT VendorId;
    USHORT DeviceId;
    USHORT SubSystemId;
    USHORT SubSystemVendorId;
    USHORT RevisionId;
} DXGK_DEVICE_INFO;

/* ------------------------------------------------------------------ */
/* Minimal display data types used by the VidPN stubs                 */
/* ------------------------------------------------------------------ */
typedef enum _D3DKMDT_VIDEO_OUTPUT_TECHNOLOGY {
    D3DKMDT_VOT_UNINITIALIZED = -2,
    D3DKMDT_VOT_OTHER = -1,
    D3DKMDT_VOT_HD15 = 0, /* analog VGA */
    D3DKMDT_VOT_SVIDEO = 1,
    D3DKMDT_VOT_COMPOSITE_VIDEO = 2,
    D3DKMDT_VOT_COMPONENT_VIDEO = 3,
    D3DKMDT_VOT_DVI = 4,
    D3DKMDT_VOT_HDMI = 5,
    D3DKMDT_VOT_LVDS = 6, /* internal panel */
    D3DKMDT_VOT_INTERNAL = 0x80000000
} D3DKMDT_VIDEO_OUTPUT_TECHNOLOGY;

typedef enum _D3DKMDT_MONITOR_DESCRIPTOR_TYPE {
    D3DKMDT_MDT_UNINITIALIZED = 0,
    D3DKMDT_MDT_VESA_EDID_V1_BASEBLOCK = 1,
    D3DKMDT_MDT_VESA_EDID_V1_BLOCKMAP = 2,
    D3DKMDT_MDT_OTHER = 255
} D3DKMDT_MONITOR_DESCRIPTOR_TYPE;

typedef struct _D3DKMDT_MONITOR_DESCRIPTOR {
    ULONG Id;
    D3DKMDT_MONITOR_DESCRIPTOR_TYPE Type;
    SIZE_T DataSize;
    VOID *pData;
    ULONG Origin;
} D3DKMDT_MONITOR_DESCRIPTOR;

/* Child device description returned by DxgkDdiQueryChildRelations. */
typedef enum _DXGK_CHILD_DEVICE_TYPE {
    DXGK_CHILD_DEVICE_TYPE_VIDEO_OUTPUT = 0,
    DXGK_CHILD_DEVICE_TYPE_OTHER = 1
} DXGK_CHILD_DEVICE_TYPE;

typedef struct _DXGK_CHILD_CAPABILITIES {
    DXGK_CHILD_DEVICE_TYPE Type;
    union {
        struct {
            unsigned int HpdAwareness;
        } VideoOutput;
        struct {
            unsigned int Reserved;
        } Other;
    };
} DXGK_CHILD_CAPABILITIES;

typedef struct _DXGK_CHILD_DESCRIPTOR {
    DXGK_CHILD_DEVICE_TYPE ChildDeviceType;
    DXGK_CHILD_CAPABILITIES ChildCapabilities;
    ULONG AcpiUid;
    ULONG ChildUid;
} DXGK_CHILD_DESCRIPTOR;

typedef enum _DXGK_CHILD_STATUS_TYPE {
    DXGK_CHILD_STATUS_TYPE_HPD = 1,
    DXGK_CHILD_STATUS_TYPE_CONNECTED = 2,
    DXGK_CHILD_STATUS_TYPE_ROTATION = 3
} DXGK_CHILD_STATUS_TYPE;

typedef struct _DXGK_CHILD_STATUS {
    DXGK_CHILD_STATUS_TYPE Type;
    ULONG ChildUid;
    union {
        struct {
            BOOLEAN Connected;
        } HotPlug;
        struct {
            BOOLEAN Connected;
        } NoLongerPresent;
        struct {
            ULONG Rotation;
        } Rotation;
    };
} DXGK_CHILD_STATUS;

/* ------------------------------------------------------------------ */
/* Driver initialisation table                                        */
/*                                                                    */
/* Member order follows the documented WDK order (DxgkDdiAddDevice     */
/* first, Version at offset 0).  Slots the driver does not implement   */
/* stay NULL; they are omitted here and must be added when the file    */
/* is compiled against the real WDK (GMA900_USE_WDK).                  */
/* ------------------------------------------------------------------ */
typedef NTSTATUS(NTAPI *PDXGKDDI_ADD_DEVICE)(
    IN PDEVICE_OBJECT pPhysicalDeviceObject, OUT PVOID *ppDeviceContext);
typedef NTSTATUS(NTAPI *PDXGKDDI_START_DEVICE)(
    IN PVOID hAdapter, IN DXGK_START_INFO *pDxgkStartInfo,
    IN DXGKRNL_INTERFACE *pDxgkInterface, OUT PULONG pNumberOfVideoPresentSources,
    OUT PULONG pNumberOfChildren);
typedef NTSTATUS(NTAPI *PDXGKDDI_STOP_DEVICE)(IN PVOID hAdapter);
typedef NTSTATUS(NTAPI *PDXGKDDI_REMOVE_DEVICE)(IN PVOID pDeviceContext);
typedef VOID(NTAPI *PDXGKDDI_UNLOAD)(VOID);
typedef NTSTATUS(NTAPI *PDXGKDDI_QUERY_CHILD_RELATIONS)(
    IN PVOID hAdapter, OUT DXGK_CHILD_DESCRIPTOR *pChildRelations,
    IN ULONG ChildRelationsSize);
typedef NTSTATUS(NTAPI *PDXGKDDI_QUERY_CHILD_STATUS)(
    IN PVOID hAdapter, IN OUT DXGK_CHILD_STATUS *pChildStatus,
    OUT BOOLEAN *pChildStatusChanged);
typedef NTSTATUS(NTAPI *PDXGKDDI_QUERY_DEVICE_DESCRIPTOR)(
    IN PVOID hAdapter, IN ULONG ChildUid,
    IN OUT D3DKMDT_MONITOR_DESCRIPTOR *pMonitorDescriptorInfo);

typedef NTSTATUS(NTAPI *PDXGKDDI_ENUMVIDPNCOFUNCMODALITY)(
    IN PVOID hAdapter, IN HANDLE hVidPn, IN ULONG EnumPivotType,
    IN const VOID *pEnumPivot, IN OUT VOID *pConstrainedModalityTypes);
typedef NTSTATUS(NTAPI *PDXGKDDI_COMMITVIDPN)(IN PVOID hAdapter,
                                                 IN HANDLE hVidPn,
                                                 IN const VOID *pVidPn);

typedef struct _DRIVER_INITIALIZATION_DATA {
    ULONG Version;
    PDXGKDDI_ADD_DEVICE DxgkDdiAddDevice;
    PDXGKDDI_START_DEVICE DxgkDdiStartDevice;
    PDXGKDDI_STOP_DEVICE DxgkDdiStopDevice;
    PDXGKDDI_REMOVE_DEVICE DxgkDdiRemoveDevice;
    PDXGKDDI_QUERY_CHILD_RELATIONS DxgkDdiQueryChildRelations;
    PDXGKDDI_QUERY_CHILD_STATUS DxgkDdiQueryChildStatus;
    PDXGKDDI_QUERY_DEVICE_DESCRIPTOR DxgkDdiQueryDeviceDescriptor;
    /*
     * Real WDK signatures take DXGKARG_ENUMVIDPNCOFUNCMODALITY /
     * DXGKARG_COMMITVIDPN; the VidPN argument types are kept opaque here
     * because Stage 1 forwards the BIOS mode without touching the VidPN.
     */
    PDXGKDDI_ENUMVIDPNCOFUNCMODALITY DxgkDdiEnumVidPnCofuncModality;
    PDXGKDDI_COMMITVIDPN DxgkDdiCommitVidPn;
    PDXGKDDI_UNLOAD DxgkDdiUnload;
} DRIVER_INITIALIZATION_DATA, *PDRIVER_INITIALIZATION_DATA;

/* Exported by dxgkrnl.sys; imported through sys/imports/dxgkrnl.def. */
NTSTATUS NTAPI DxgkInitialize(IN PDRIVER_OBJECT DriverObject,
                              IN PUNICODE_STRING RegistryPath,
                              IN PDRIVER_INITIALIZATION_DATA DriverInitData);

#endif /* GMA900_USE_WDK */

#endif /* GMA900_SYS_WDDM_COMPAT_H */
