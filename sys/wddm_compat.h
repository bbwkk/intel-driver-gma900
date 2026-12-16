/*
 * sys/wddm_compat.h - WDDM 1.1 (Windows 7) kernel-mode DDI declarations.
 *
 * WHY THIS FILE EXISTS
 * --------------------
 * The WDDM DDI headers (d3dkmddi.h, dispmprt.h, d3dkmdt.h) are Windows Driver
 * Kit artifacts.  MinGW-w64 does not ship them, and this project builds on
 * Linux, so the subset the driver needs is declared here.
 *
 * ABI STATUS: VERIFIED.  The member order and field types below were checked
 * against the real WDK headers from Microsoft's official NuGet package
 * `Microsoft.Windows.WDK.x86` 10.0.26100.1 (files
 * `Include/10.0.26100.0/km/dispmprt.h` and
 * `Include/10.0.26100.0/shared/d3dkmddi.h`), in particular:
 *
 *   - DRIVER_INITIALIZATION_DATA: 193 members, transcribed in order;
 *   - DXGKRNL_INTERFACE: Size, Version, DeviceHandle, DxgkCbEvalAcpiMethod,
 *     DxgkCbGetDeviceInformation (the struct continues, but the prefix is all
 *     this driver reads);
 *   - DXGK_DEVICE_INFO: MiniportDeviceContext, PhysicalDeviceObject,
 *     DeviceRegistryPath, TranslatedResourceList, ...
 *     (note: it carries NO PCI vendor/device IDs - the driver reads the
 *     hardware ID with IoGetDeviceProperty, see sys/hw.c);
 *   - DXGK_START_INFO: RequiredDmaQueueEntry, AdapterGuid;
 *   - DXGK_CHILD_DESCRIPTOR / CAPABILITIES / STATUS and their enum values;
 *   - DxgkDdiEnumVidPnCofuncModality and DxgkDdiCommitVidPn take exactly two
 *     arguments (hAdapter, argument struct), not the five/three a naive
 *     reconstruction would guess.
 *
 * The struct is defined with all 193 members even though Windows 7 only
 * consumes the Win7-era prefix: dxgkrnl reads the size implied by
 * `Version`, and a struct that is larger than expected is safe, while a
 * smaller one is not.
 *
 * Building with the real WDK (a Windows host with the WDK installed) is still
 * supported through GMA900_USE_WDK=1; this header is then not used.
 */
#ifndef GMA900_SYS_WDDM_COMPAT_H
#define GMA900_SYS_WDDM_COMPAT_H

#include <ntddk.h>
#include <stddef.h> /* offsetof for the layout assertions below */

#if defined(GMA900_USE_WDK) && GMA900_USE_WDK
#include <d3dkmddi.h>
#include <dispmprt.h>
#include <d3dkmdt.h>
#else /* !GMA900_USE_WDK */

/* WDDM 1.1 interface version (Windows 7); Vista 0x1052, Vista SP1 0x1053. */
#define DXGKDDI_INTERFACE_VERSION_WIN7 0x2005

/* ------------------------------------------------------------------ */
/* Start-up structures                                                */
/* ------------------------------------------------------------------ */
typedef struct _DXGK_START_INFO {
    ULONG RequiredDmaQueueEntry;
    GUID AdapterGuid;
} DXGK_START_INFO, *PDXGK_START_INFO;

struct _DXGK_DEVICE_INFO;

/* Callback: DxgkCbGetDeviceInformation(DeviceHandle, DXGK_DEVICE_INFO*). */
typedef NTSTATUS(NTAPI *DXGKCB_GET_DEVICE_INFORMATION)(
    IN HANDLE DeviceHandle, IN OUT struct _DXGK_DEVICE_INFO *pDeviceInfo);

typedef struct _DXGK_DEVICE_INFO {
    PVOID MiniportDeviceContext;
    PDEVICE_OBJECT PhysicalDeviceObject;
    UNICODE_STRING DeviceRegistryPath;
    PCM_RESOURCE_LIST TranslatedResourceList;
    LARGE_INTEGER SystemMemorySize;
    PHYSICAL_ADDRESS HighestPhysicalAddress;
    PHYSICAL_ADDRESS AgpApertureBase;
    SIZE_T AgpApertureSize;
    ULONG DockingState;
} DXGK_DEVICE_INFO, *PDXGK_DEVICE_INFO;

/*
 * DXGKRNL_INTERFACE: the callback table handed to the KMD by dxgkrnl.  Only
 * the prefix up to DxgkCbGetDeviceInformation is modelled; the driver never
 * touches the later callbacks, whose offsets differ per WDDM version.
 */
typedef struct _DXGKRNL_INTERFACE {
    ULONG Size;                                   /* 0x00 */
    ULONG Version;                                /* 0x04 */
    HANDLE DeviceHandle;                          /* 0x08 */
    PVOID DxgkCbEvalAcpiMethod;                   /* 0x0C */
    DXGKCB_GET_DEVICE_INFORMATION DxgkCbGetDeviceInformation; /* 0x10 */
    PVOID DxgkCbIndicateChildStatus;              /* 0x14 */
    PVOID DxgkCbMapMemory;                       /* 0x18 */
    PVOID DxgkCbQueueDpc;                        /* 0x1C */
    PVOID DxgkCbQueryServices;                    /* 0x20 */
    PVOID DxgkCbReadDeviceSpace;                  /* 0x24 */
    PVOID DxgkCbSynchronizeExecution;             /* 0x28 */
    PVOID DxgkCbUnmapMemory;                      /* 0x2C */
    PVOID DxgkCbWriteDeviceSpace;                 /* 0x30 */
    PVOID DxgkCbIsDevicePresent;                  /* 0x34 */
    PVOID DxgkCbGetHandleData;                    /* 0x38 */
    PVOID DxgkCbGetHandleParent;                  /* 0x3C */
    PVOID DxgkCbEnumHandleChildren;               /* 0x40 */
    PVOID DxgkCbNotifyInterrupt;                  /* 0x44 */
    PVOID DxgkCbNotifyDpc;                        /* 0x48 */
    PVOID DxgkCbQueryVidPnInterface;              /* 0x4C */
    PVOID DxgkCbQueryMonitorInterface;            /* 0x50 */
    PVOID DxgkCbGetCaptureAddress;                /* 0x54 */
    PVOID DxgkCbLogEtwEvent;                      /* 0x58 */
    PVOID DxgkCbExcludeAdapterAccess;             /* 0x5C */
} DXGKRNL_INTERFACE, *PDXGKRNL_INTERFACE;

/* ------------------------------------------------------------------ */
/* Display data types used by the VidPN stubs                         */
/* ------------------------------------------------------------------ */
typedef enum _D3DKMDT_VIDEO_OUTPUT_TECHNOLOGY {
    D3DKMDT_VOT_UNINITIALIZED = -2,
    D3DKMDT_VOT_OTHER = -1,
    D3DKMDT_VOT_HD15 = 0,
    D3DKMDT_VOT_SVIDEO = 1,
    D3DKMDT_VOT_COMPOSITE_VIDEO = 2,
    D3DKMDT_VOT_COMPONENT_VIDEO = 3,
    D3DKMDT_VOT_DVI = 4,
    D3DKMDT_VOT_HDMI = 5,
    D3DKMDT_VOT_LVDS = 6,
    D3DKMDT_VOT_D_JPN = 8,
    D3DKMDT_VOT_SDI = 9,
    D3DKMDT_VOT_DISPLAYPORT_EXTERNAL = 10,
    D3DKMDT_VOT_DISPLAYPORT_EMBEDDED = 11,
    D3DKMDT_VOT_UDI_EXTERNAL = 12,
    D3DKMDT_VOT_UDI_EMBEDDED = 13,
    D3DKMDT_VOT_SDTVDONGLE = 14
} D3DKMDT_VIDEO_OUTPUT_TECHNOLOGY;

/*
 * The WDK lists D3DKMDT_VOT_INTERNAL (0x80000000) inside the enum; MSVC keeps
 * the enum 4 bytes wide, but GCC promotes an enum that mixes negative values
 * with 0x80000000 to 8 bytes, which would silently change the ABI.  Keeping it
 * as a separate constant preserves the four byte layout (verified by the
 * static assertions below).
 */
#define D3DKMDT_VOT_INTERNAL 0x80000000u

/* WDK 7.1 (d3dkmdt.h): POLLED=2, INTERRUPTIBLE=3.  ALWAYSCONNECTED is a
 * later addition; kept after the Win7 values so the Win7 ones stay stable. */
typedef enum _D3DKMDT_MONITOR_ORIENTATION_AWARENESS {
    D3DKMDT_MOA_UNINITIALIZED = 0,
    D3DKMDT_MOA_NONE = 1,
    D3DKMDT_MOA_POLLED = 2,
    D3DKMDT_MOA_INTERRUPTIBLE = 3,
    D3DKMDT_MOA_ALWAYSCONNECTED = 4
} D3DKMDT_MONITOR_ORIENTATION_AWARENESS;

/* WDK 7.1 values (d3dkmdt.h).  Later WDKs renumbered this enum, which would
 * silently change the ABI on Windows 7 - LVDS must be AlwaysConnected (1) and
 * VGA Polled (3). */
typedef enum _DXGK_CHILD_DEVICE_HPD_AWARENESS {
    HpdAwarenessUninitialized = 0,
    HpdAwarenessAlwaysConnected = 1,
    HpdAwarenessNone = 2,
    HpdAwarenessPolled = 3,
    HpdAwarenessInterruptible = 4
} DXGK_CHILD_DEVICE_HPD_AWARENESS;

typedef enum _DXGK_CHILD_DEVICE_TYPE {
    TypeUninitialized = 0,
    TypeVideoOutput = 1,
    TypeOther = 2,
    TypeIntegratedDisplay = 3,
    TypeLogicalGpu = 4
} DXGK_CHILD_DEVICE_TYPE;

typedef enum _DXGK_CHILD_STATUS_TYPE {
    StatusUninitialized = 0,
    StatusConnection = 1,
    StatusRotation = 2
} DXGK_CHILD_STATUS_TYPE;

typedef struct _DXGK_VIDEO_OUTPUT_CAPABILITIES {
    D3DKMDT_VIDEO_OUTPUT_TECHNOLOGY InterfaceTechnology;
    D3DKMDT_MONITOR_ORIENTATION_AWARENESS MonitorOrientationAwareness;
    BOOLEAN SupportsSdtvModes;
} DXGK_VIDEO_OUTPUT_CAPABILITIES;

typedef struct _DXGK_CHILD_CAPABILITIES {
    union {
        DXGK_VIDEO_OUTPUT_CAPABILITIES VideoOutput;
        struct {
            ULONG MustBeZero;
        } Other;
        struct {
            D3DKMDT_VIDEO_OUTPUT_TECHNOLOGY InterfaceTechnology;
            USHORT DescriptorLength;
        } IntegratedDisplayChild;
    } Type;
    DXGK_CHILD_DEVICE_HPD_AWARENESS HpdAwareness;
} DXGK_CHILD_CAPABILITIES;

typedef struct _DXGK_CHILD_DESCRIPTOR {
    DXGK_CHILD_DEVICE_TYPE ChildDeviceType;
    DXGK_CHILD_CAPABILITIES ChildCapabilities;
    ULONG AcpiUid;
    ULONG ChildUid;
} DXGK_CHILD_DESCRIPTOR, *PDXGK_CHILD_DESCRIPTOR;

typedef struct _DXGK_CHILD_STATUS {
    DXGK_CHILD_STATUS_TYPE Type;
    ULONG ChildUid;
    union {
        struct {
            BOOLEAN Connected;
        } HotPlug;
        struct {
            UCHAR Angle;
        } Rotation;
    };
} DXGK_CHILD_STATUS, *PDXGK_CHILD_STATUS;

/* Opaque: the Stage 1 driver answers "not supported" without filling it. */
typedef struct _D3DKMDT_MONITOR_DESCRIPTOR D3DKMDT_MONITOR_DESCRIPTOR;
typedef D3DKMDT_MONITOR_DESCRIPTOR *PD3DKMDT_MONITOR_DESCRIPTOR;

/* WDK 7.1 (dispmprt.h) - the buffer the KMD fills for QueryDeviceDescriptor. */
typedef struct _DXGK_DEVICE_DESCRIPTOR {
    ULONG DescriptorOffset;
    ULONG DescriptorLength;
    PVOID DescriptorBuffer;
} DXGK_DEVICE_DESCRIPTOR, *PDXGK_DEVICE_DESCRIPTOR;

/* ------------------------------------------------------------------ */
/* DDI prototypes and the initialisation table                        */
/* ------------------------------------------------------------------ */
typedef NTSTATUS(NTAPI *PDXGKDDI_ADD_DEVICE)(
    IN const PDEVICE_OBJECT PhysicalDeviceObject,
    OUT PVOID *MiniportDeviceContext);
typedef NTSTATUS(NTAPI *PDXGKDDI_START_DEVICE)(
    IN const PVOID MiniportDeviceContext, IN PDXGK_START_INFO DxgkStartInfo,
    IN PDXGKRNL_INTERFACE DxgkInterface,
    OUT PULONG NumberOfVideoPresentSources, OUT PULONG NumberOfChildren);
typedef NTSTATUS(NTAPI *PDXGKDDI_STOP_DEVICE)(IN const PVOID MiniportDeviceContext);
typedef NTSTATUS(NTAPI *PDXGKDDI_REMOVE_DEVICE)(
    IN const PVOID MiniportDeviceContext);

typedef NTSTATUS(NTAPI *PDXGKDDI_QUERY_CHILD_RELATIONS)(
    IN const HANDLE hAdapter, OUT DXGK_CHILD_DESCRIPTOR *pChildRelations,
    IN ULONG ChildRelationsSize);
/* WDK 7.1 (dispmprt.h): the third parameter is an IN BOOLEAN.  Later WDKs
 * renamed it; it is not an object the driver writes to. */
typedef NTSTATUS(NTAPI *PDXGKDDI_QUERY_CHILD_STATUS)(
    IN const HANDLE hAdapter, IN OUT DXGK_CHILD_STATUS *pChildStatus,
    IN BOOLEAN NonDestructiveOnly);
/* WDK 7.1 passes DXGK_DEVICE_DESCRIPTOR, not the Windows 8
 * D3DKMDT_MONITOR_DESCRIPTOR.  Stage 1 answers "not supported" without
 * touching either. */
typedef NTSTATUS(NTAPI *PDXGKDDI_QUERY_DEVICE_DESCRIPTOR)(
    IN const HANDLE hAdapter, IN ULONG ChildUid,
    IN OUT PDXGK_DEVICE_DESCRIPTOR pDeviceDescriptor);

/* Both take exactly two arguments: the adapter handle and one argument
 * struct (DXGKARG_ENUMVIDPNCOFUNCMODALITY / DXGKARG_COMMITVIDPN).  The
 * argument struct is opaque in Stage 1. */
typedef NTSTATUS(NTAPI *PDXGKDDI_ENUMVIDPNCOFUNCMODALITY)(
    IN const HANDLE hAdapter, IN const VOID *pEnumCofuncModality);
typedef NTSTATUS(NTAPI *PDXGKDDI_COMMITVIDPN)(
    IN const HANDLE hAdapter, IN const VOID *pCommitVidPn);

typedef VOID(NTAPI *PDXGKDDI_UNLOAD)(VOID);

/* ------------------------------------------------------------------ */
/* Video present network (VidPN) data used by DxgkDdiEnumVidPnCofuncModality */
/* ------------------------------------------------------------------ */
typedef struct _D3DDDI_RATIONAL {
    ULONG Numerator;
    ULONG Denominator;
} D3DDDI_RATIONAL;

typedef struct _D3DKMDT_2DREGION {
    ULONG cx;
    ULONG cy;
} D3DKMDT_2DREGION;

typedef struct _D3DKMDT_VIDEO_SIGNAL_INFO {
    ULONG VideoStandard;           /* D3DKMDT_VIDEO_SIGNAL_STANDARD */
    D3DKMDT_2DREGION TotalSize;
    D3DKMDT_2DREGION ActiveSize;
    D3DDDI_RATIONAL VSyncFreq;     /* Hz */
    D3DDDI_RATIONAL HSyncFreq;     /* Hz */
    ULONG PixelRate;               /* Hz */
    ULONG ScanLineOrdering;        /* D3DDDI_VIDEO_SIGNAL_SCANLINE_ORDERING */
} D3DKMDT_VIDEO_SIGNAL_INFO;

typedef struct _D3DKMDT_GRAPHICS_RENDERING_FORMAT {
    D3DKMDT_2DREGION PrimSurfSize;
    D3DKMDT_2DREGION VisibleRegionSize;
    ULONG Stride;
    ULONG PixelFormat;
    ULONG ColorBasis;
    ULONG PixelValueAccessMode;
} D3DKMDT_GRAPHICS_RENDERING_FORMAT;

typedef struct _D3DKMDT_VIDPN_SOURCE_MODE {
    ULONG Id;
    ULONG Type;                     /* D3DKMDT_VIDPN_SOURCE_MODE_TYPE */
    union {
        D3DKMDT_GRAPHICS_RENDERING_FORMAT Graphics;
        ULONG ReservedText[8];
    } Format;
} D3DKMDT_VIDPN_SOURCE_MODE;

typedef struct _D3DKMDT_VIDPN_PRESENT_PATH {
    ULONG VidPnSourceId;
    ULONG VidPnTargetId;
    ULONG ImportanceOrdinal;
    struct {
        ULONG Scaling;
        ULONG ScalingSupport;
        ULONG Rotation;
        ULONG RotationSupport;
    } ContentTransformation;
    ULONG VisibleFromActiveTLOffset[2];
    ULONG VisibleFromActiveBROffset[2];
    ULONG VidPnTargetColorBasis;
    ULONG VidPnTargetColorCoeffDynamicRanges[4];
    ULONG Content;
    ULONG CopyProtectionType;
    ULONG APSTriggerBits;
    unsigned char OEMCopyProtection[256];
    ULONG CopyProtectionSupport;
    ULONG GammaType;
    ULONG GammaDataSize;
    ULONG GammaDataPtr;
} D3DKMDT_VIDPN_PRESENT_PATH;

typedef struct _D3DKMDT_VIDPN_TARGET_MODE {
    ULONG Id;
    D3DKMDT_VIDEO_SIGNAL_INFO VideoSignalInfo;
    ULONG Preference;               /* D3DKMDT_MODE_PREFERENCE */
} D3DKMDT_VIDPN_TARGET_MODE;

/* Interface tables exposed by dxgkrnl; only the function slots the driver
 * calls are named.  The OS fills these pointers; calling convention is
 * NTAPI (stdcall) with the argument counts noted at each call site. */
typedef struct _DXGK_VIDPNTOPOLOGY_INTERFACE {
    PVOID pfnGetNumPaths;               /* (hTopology, SIZE_T*) */
    PVOID pfnGetNumPathsFromSource;     /* (hTopology, sourceId, SIZE_T*) */
    PVOID pfnEnumPathTargetsFromSource; /* (hTopology, sourceId, targetId*, ULONG*) */
    PVOID pfnGetPathSourceFromTarget;   /* (hTopology, targetId, sourceId*) */
    PVOID pfnAcquirePathInfo;           /* (hTopology, sourceId, targetId, path**) */
    PVOID pfnAcquireFirstPathInfo;      /* (hTopology, path**) */
    PVOID pfnAcquireNextPathInfo;       /* (hTopology, path, path**) */
    PVOID pfnUpdatePathSupportInfo;     /* (hTopology, path) */
    PVOID pfnReleasePathInfo;           /* (hTopology, path) */
    PVOID pfnCreateNewPathInfo;         /* (hTopology, path**) */
    PVOID pfnAddPath;                   /* (hTopology, path) */
    PVOID pfnRemovePath;                /* (hTopology, path) */
} DXGK_VIDPNTOPOLOGY_INTERFACE;

typedef struct _DXGK_VIDPNSOURCEMODESET_INTERFACE {
    PVOID pfnGetNumModes;           /* (hSet, SIZE_T*) */
    PVOID pfnAcquireFirstModeInfo;  /* (hSet, mode**) */
    PVOID pfnAcquireNextModeInfo;   /* (hSet, mode, mode**) */
    PVOID pfnAcquirePinnedModeInfo; /* (hSet, mode**) */
    PVOID pfnReleaseModeInfo;       /* (hSet, mode) */
    PVOID pfnCreateNewModeInfo;     /* (hSet, mode**) */
    PVOID pfnAddMode;               /* (hSet, mode) */
    PVOID pfnPinMode;               /* (hSet, modeId) */
} DXGK_VIDPNSOURCEMODESET_INTERFACE;

typedef struct _DXGK_VIDPNTARGETMODESET_INTERFACE {
    PVOID pfnGetNumModes;           /* (hSet, SIZE_T*) */
    PVOID pfnAcquireFirstModeInfo;  /* (hSet, mode**) */
    PVOID pfnAcquireNextModeInfo;   /* (hSet, mode, mode**) */
    PVOID pfnAcquirePinnedModeInfo; /* (hSet, mode**) */
    PVOID pfnReleaseModeInfo;       /* (hSet, mode) */
    PVOID pfnCreateNewModeInfo;     /* (hSet, mode**) */
    PVOID pfnAddMode;               /* (hSet, mode) */
    PVOID pfnPinMode;               /* (hSet, modeId) */
} DXGK_VIDPNTARGETMODESET_INTERFACE;

typedef struct _DXGK_VIDPN_INTERFACE {
    ULONG Version;                          /* 0x00 */
    PVOID pfnGetTopology;                   /* 0x04: (hVidPn, &hTopology, &pIfc) */
    PVOID pfnAcquireSourceModeSet;          /* 0x08: (hVidPn, src, &hSet, &pIfc) */
    PVOID pfnReleaseSourceModeSet;          /* 0x0C: (hVidPn, hSet) */
    PVOID pfnCreateNewSourceModeSet;        /* 0x10: (hVidPn, src, &hSet, &pIfc) */
    PVOID pfnAssignSourceModeSet;           /* 0x14: (hVidPn, src, hSet) */
    PVOID pfnAssignMultisamplingMethodSet;  /* 0x18 */
    PVOID pfnAcquireTargetModeSet;          /* 0x1C: (hVidPn, tgt, &hSet, &pIfc) */
    PVOID pfnReleaseTargetModeSet;          /* 0x20: (hVidPn, hSet) */
    PVOID pfnCreateNewTargetModeSet;        /* 0x24: (hVidPn, tgt, &hSet, &pIfc) */
    PVOID pfnAssignTargetModeSet;           /* 0x28: (hVidPn, tgt, hSet) */
} DXGK_VIDPN_INTERFACE;

#define DXGK_VIDPN_INTERFACE_VERSION_V1 1UL
#define D3DKMDT_RMT_GRAPHICS 1UL
#define D3DKMDT_CB_INTENSITY 1UL
#define D3DKMDT_PVAM_DIRECT 1UL
#define D3DDDIFMT_X8R8G8B8 22UL
#define D3DDDIFMT_A8R8G8B8 21UL
#define D3DKMDT_CB_SCRGB 3UL
#define D3DKMDT_FREQUENCY_NOTSPECIFIED 0xFFFFFFFEUL
#define D3DKMDT_VSS_OTHER 255UL
#define D3DDDI_VSSLO_PROGRESSIVE 1UL

typedef struct _DRIVER_INITIALIZATION_DATA {
    ULONG Version;
    PDXGKDDI_ADD_DEVICE DxgkDdiAddDevice;
    PDXGKDDI_START_DEVICE DxgkDdiStartDevice;
    PDXGKDDI_STOP_DEVICE DxgkDdiStopDevice;
    PDXGKDDI_REMOVE_DEVICE DxgkDdiRemoveDevice;
    PVOID DxgkDdiDispatchIoRequest;
    PVOID DxgkDdiInterruptRoutine;
    PVOID DxgkDdiDpcRoutine;
    PDXGKDDI_QUERY_CHILD_RELATIONS DxgkDdiQueryChildRelations;
    PDXGKDDI_QUERY_CHILD_STATUS DxgkDdiQueryChildStatus;
    PDXGKDDI_QUERY_DEVICE_DESCRIPTOR DxgkDdiQueryDeviceDescriptor;
    PVOID DxgkDdiSetPowerState;
    PVOID DxgkDdiNotifyAcpiEvent;
    PVOID DxgkDdiResetDevice;
    PDXGKDDI_UNLOAD DxgkDdiUnload;
    PVOID DxgkDdiQueryInterface;
    PVOID DxgkDdiControlEtwLogging;
    PVOID DxgkDdiQueryAdapterInfo;
    PVOID DxgkDdiCreateDevice;
    PVOID DxgkDdiCreateAllocation;
    PVOID DxgkDdiDestroyAllocation;
    PVOID DxgkDdiDescribeAllocation;
    PVOID DxgkDdiGetStandardAllocationDriverData;
    PVOID DxgkDdiAcquireSwizzlingRange;
    PVOID DxgkDdiReleaseSwizzlingRange;
    PVOID DxgkDdiPatch;
    PVOID DxgkDdiSubmitCommand;
    PVOID DxgkDdiPreemptCommand;
    PVOID DxgkDdiBuildPagingBuffer;
    PVOID DxgkDdiSetPalette;
    PVOID DxgkDdiSetPointerPosition;
    PVOID DxgkDdiSetPointerShape;
    PVOID DxgkDdiResetFromTimeout;
    PVOID DxgkDdiRestartFromTimeout;
    PVOID DxgkDdiEscape;
    PVOID DxgkDdiCollectDbgInfo;
    PVOID DxgkDdiQueryCurrentFence;
    PVOID DxgkDdiIsSupportedVidPn;
    PVOID DxgkDdiRecommendFunctionalVidPn;
    PDXGKDDI_ENUMVIDPNCOFUNCMODALITY DxgkDdiEnumVidPnCofuncModality;
    PVOID DxgkDdiSetVidPnSourceAddress;
    PVOID DxgkDdiSetVidPnSourceVisibility;
    PDXGKDDI_COMMITVIDPN DxgkDdiCommitVidPn;
    PVOID DxgkDdiUpdateActiveVidPnPresentPath;
    PVOID DxgkDdiRecommendMonitorModes;
    PVOID DxgkDdiRecommendVidPnTopology;
    PVOID DxgkDdiGetScanLine;
    PVOID DxgkDdiStopCapture;
    PVOID DxgkDdiControlInterrupt;
    PVOID DxgkDdiCreateOverlay;
    PVOID DxgkDdiDestroyDevice;
    PVOID DxgkDdiOpenAllocation;
    PVOID DxgkDdiCloseAllocation;
    PVOID DxgkDdiRender;
    PVOID DxgkDdiPresent;
    PVOID DxgkDdiUpdateOverlay;
    PVOID DxgkDdiFlipOverlay;
    PVOID DxgkDdiDestroyOverlay;
    PVOID DxgkDdiCreateContext;
    PVOID DxgkDdiDestroyContext;
    PVOID DxgkDdiLinkDevice;
    PVOID DxgkDdiSetDisplayPrivateDriverFormat;
    PVOID DxgkDdiDescribePageTable;
    PVOID DxgkDdiUpdatePageTable;
    PVOID DxgkDdiUpdatePageDirectory;
    PVOID DxgkDdiMovePageDirectory;
    PVOID DxgkDdiSubmitRender;
    PVOID DxgkDdiCreateAllocation2;
    PVOID DxgkDdiRenderKm;
    PVOID Reserved;
    PVOID DxgkDdiQueryVidPnHWCapability;
    PVOID DxgkDdiSetPowerComponentFState;
    PVOID DxgkDdiQueryDependentEngineGroup;
    PVOID DxgkDdiQueryEngineStatus;
    PVOID DxgkDdiResetEngine;
    PVOID DxgkDdiStopDeviceAndReleasePostDisplayOwnership;
    PVOID DxgkDdiSystemDisplayEnable;
    PVOID DxgkDdiSystemDisplayWrite;
    PVOID DxgkDdiCancelCommand;
    PVOID DxgkDdiGetChildContainerId;
    PVOID DxgkDdiPowerRuntimeControlRequest;
    PVOID DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay;
    PVOID DxgkDdiNotifySurpriseRemoval;
    PVOID DxgkDdiGetNodeMetadata;
    PVOID DxgkDdiSetPowerPState;
    PVOID DxgkDdiControlInterrupt2;
    PVOID DxgkDdiCheckMultiPlaneOverlaySupport;
    PVOID DxgkDdiCalibrateGpuClock;
    PVOID DxgkDdiFormatHistoryBuffer;
    PVOID DxgkDdiRenderGdi;
    PVOID DxgkDdiSubmitCommandVirtual;
    PVOID DxgkDdiSetRootPageTable;
    PVOID DxgkDdiGetRootPageTableSize;
    PVOID DxgkDdiMapCpuHostAperture;
    PVOID DxgkDdiUnmapCpuHostAperture;
    PVOID DxgkDdiCheckMultiPlaneOverlaySupport2;
    PVOID DxgkDdiCreateProcess;
    PVOID DxgkDdiDestroyProcess;
    PVOID DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay2;
    PVOID Reserved1;
    PVOID Reserved2;
    PVOID DxgkDdiPowerRuntimeSetDeviceHandle;
    PVOID DxgkDdiSetStablePowerState;
    PVOID DxgkDdiSetVideoProtectedRegion;
    PVOID DxgkDdiCheckMultiPlaneOverlaySupport3;
    PVOID DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3;
    PVOID DxgkDdiPostMultiPlaneOverlayPresent;
    PVOID DxgkDdiValidateUpdateAllocationProperty;
    PVOID DxgkDdiControlModeBehavior;
    PVOID DxgkDdiUpdateMonitorLinkInfo;
    PVOID DxgkDdiCreateHwContext;
    PVOID DxgkDdiDestroyHwContext;
    PVOID DxgkDdiCreateHwQueue;
    PVOID DxgkDdiDestroyHwQueue;
    PVOID DxgkDdiSubmitCommandToHwQueue;
    PVOID DxgkDdiSwitchToHwContextList;
    PVOID DxgkDdiResetHwEngine;
    PVOID DxgkDdiCreatePeriodicFrameNotification;
    PVOID DxgkDdiDestroyPeriodicFrameNotification;
    PVOID DxgkDdiSetTimingsFromVidPn;
    PVOID DxgkDdiSetTargetGamma;
    PVOID DxgkDdiSetTargetContentType;
    PVOID DxgkDdiSetTargetAnalogCopyProtection;
    PVOID DxgkDdiSetTargetAdjustedColorimetry;
    PVOID DxgkDdiDisplayDetectControl;
    PVOID DxgkDdiQueryConnectionChange;
    PVOID DxgkDdiExchangePreStartInfo;
    PVOID DxgkDdiGetMultiPlaneOverlayCaps;
    PVOID DxgkDdiGetPostCompositionCaps;
    PVOID DxgkDdiUpdateHwContextState;
    PVOID DxgkDdiCreateProtectedSession;
    PVOID DxgkDdiDestroyProtectedSession;
    PVOID DxgkDdiSetSchedulingLogBuffer;
    PVOID DxgkDdiSetupPriorityBands;
    PVOID DxgkDdiNotifyFocusPresent;
    PVOID DxgkDdiSetContextSchedulingProperties;
    PVOID DxgkDdiSuspendContext;
    PVOID DxgkDdiResumeContext;
    PVOID DxgkDdiSetVirtualMachineData;
    PVOID DxgkDdiBeginExclusiveAccess;
    PVOID DxgkDdiEndExclusiveAccess;
    PVOID DxgkDdiQueryDiagnosticTypesSupport;
    PVOID DxgkDdiControlDiagnosticReporting;
    PVOID DxgkDdiResumeHwEngine;
    PVOID DxgkDdiSignalMonitoredFence;
    PVOID DxgkDdiPresentToHwQueue;
    PVOID DxgkDdiValidateSubmitCommand;
    PVOID DxgkDdiSetTargetAdjustedColorimetry2;
    PVOID DxgkDdiSetTrackedWorkloadPowerLevel;
    PVOID DxgkDdiSaveMemoryForHotUpdate;
    PVOID DxgkDdiRestoreMemoryForHotUpdate;
    PVOID DxgkDdiCollectDiagnosticInfo;
    PVOID Reserved3;
    PVOID DxgkDdiControlInterrupt3;
    PVOID DxgkDdiSetFlipQueueLogBuffer;
    PVOID DxgkDdiUpdateFlipQueueLog;
    PVOID DxgkDdiCancelQueuedFlips;
    PVOID DxgkDdiSetInterruptTargetPresentId;
    PVOID DxgkDdiSetAllocationBackingStore;
    PVOID DxgkDdiCreateCpuEvent;
    PVOID DxgkDdiDestroyCpuEvent;
    PVOID DxgkDdiCancelFlips;
    PVOID DxgkDdiCreateNativeFence;
    PVOID DxgkDdiDestroyNativeFence;
    PVOID DxgkDdiUpdateMonitoredValues;
    PVOID DxgkDdiUpdateCurrentValuesFromCpu;
    PVOID DxgkDdiCreateDoorbell;
    PVOID DxgkDdiConnectDoorbell;
    PVOID DxgkDdiDisconnectDoorbell;
    PVOID DxgkDdiDestroyDoorbell;
    PVOID DxgkDdiNotifyWorkSubmission;
    PVOID Reserved4;
    PVOID DxgkDdiCreateMemoryBasis;
    PVOID DxgkDdiDestroyMemoryBasis;
    PVOID DxgkDdiStartDirtyTracking;
    PVOID DxgkDdiStopDirtyTracking;
    PVOID DxgkDdiQueryDirtyBitData;
    PVOID DxgkDdiPrepareLiveMigration;
    PVOID DxgkDdiSaveImmutableMigrationData;
    PVOID DxgkDdiSaveMutableMigrationData;
    PVOID DxgkDdiEndLiveMigration;
    PVOID DxgkDdiRestoreImmutableMigrationData;
    PVOID DxgkDdiRestoreMutableMigrationData;
    PVOID DxgkDdiWriteVirtualizedInterrupt;
    PVOID DxgkDdiSetVirtualGpuResources2;
    PVOID DxgkDdiSetVirtualFunctionPauseState;
    PVOID DxgkDdiOpenNativeFence;
    PVOID DxgkDdiCloseNativeFence;
    PVOID DxgkDdiSetNativeFenceLogBuffer;
    PVOID DxgkDdiUpdateNativeFenceLogs;
    PVOID DxgkDdiCollectDbgInfo2;
    PVOID DxgkDdiNotifyContextPriorityChange;
    PVOID DxgkDdiResetDisplayEngine;
} DRIVER_INITIALIZATION_DATA, *PDRIVER_INITIALIZATION_DATA;

/*
 * Layout assertions for the 32-bit build, taken from the WDK headers:
 *   DXGKRNL_INTERFACE: Size(0) Version(4) DeviceHandle(8)
 *                      DxgkCbEvalAcpiMethod(12) DxgkCbGetDeviceInformation(16)
 *   DRIVER_INITIALIZATION_DATA: ULONG Version at 0, pointer i at 4*(i+1);
 *                      DxgkDdiEnumVidPnCofuncModality is member index 39 and
 *                      DxgkDdiCommitVidPn index 42.
 *   DXGK_CHILD_CAPABILITIES::HpdAwareness is at 12 (the WDK has a
 *                      static_assert for exactly that offset).
 */
#if !defined(_WIN64) && !defined(GMA900_SKIP_LAYOUT_ASSERTS)
_Static_assert(offsetof(DXGKRNL_INTERFACE, DxgkCbEvalAcpiMethod) == 12,
               "DXGKRNL_INTERFACE prefix mismatch");
_Static_assert(offsetof(DXGKRNL_INTERFACE, DxgkCbGetDeviceInformation) == 16,
               "DXGKRNL_INTERFACE prefix mismatch");
_Static_assert(offsetof(DRIVER_INITIALIZATION_DATA, DxgkDdiStartDevice) == 8,
               "DRIVER_INITIALIZATION_DATA mismatch");
_Static_assert(offsetof(DRIVER_INITIALIZATION_DATA,
                        DxgkDdiEnumVidPnCofuncModality) == 156,
               "DRIVER_INITIALIZATION_DATA mismatch");
_Static_assert(offsetof(DRIVER_INITIALIZATION_DATA, DxgkDdiCommitVidPn) == 168,
               "DRIVER_INITIALIZATION_DATA mismatch");
_Static_assert(offsetof(DXGK_DEVICE_INFO, TranslatedResourceList) == 16,
               "DXGK_DEVICE_INFO mismatch");
_Static_assert(offsetof(DXGK_CHILD_CAPABILITIES, HpdAwareness) == 12,
               "DXGK_CHILD_CAPABILITIES mismatch");
_Static_assert(sizeof(DXGK_CHILD_CAPABILITIES) == 16,
               "DXGK_CHILD_CAPABILITIES size mismatch");
_Static_assert(offsetof(DXGK_CHILD_DESCRIPTOR, ChildUid) == 24,
               "DXGK_CHILD_DESCRIPTOR mismatch");
#endif

/* Exported by dxgkrnl.sys; imported through sys/imports/dxgkrnl.def. */
NTSTATUS NTAPI DxgkInitialize(IN PDRIVER_OBJECT DriverObject,
                              IN PUNICODE_STRING RegistryPath,
                              IN PDRIVER_INITIALIZATION_DATA DriverInitData);

#endif /* GMA900_USE_WDK */

#endif /* GMA900_SYS_WDDM_COMPAT_H */
