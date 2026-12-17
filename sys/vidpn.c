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
#include "../core/regs.h"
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
                                       BOOLEAN NonDestructiveOnly)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    BOOLEAN connected;

    UNREFERENCED_PARAMETER(NonDestructiveOnly);
    if (device == NULL || pChildStatus == NULL) {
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
    gma900_mark_stage("child-status-ok", (ULONG)pChildStatus->ChildUid);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiQueryDeviceDescriptor(
    PVOID hAdapter, ULONG ChildUid,
    DXGK_DEVICE_DESCRIPTOR *pDeviceDescriptor)
{
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;

    if (device == NULL || pDeviceDescriptor == NULL) {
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

/* ------------------------------------------------------------------ */
/* Stage 2: VidPN mode-set enumeration                               */
/* ------------------------------------------------------------------ */
/*
 * Follows the WDDM reference driver (qxl-dod / KMDOD):
 *   DxgkCbQueryVidPnInterface -> pfnGetTopology -> path loop;
 *   per path: if the source/target mode set is not the enumeration pivot,
 *   look at the pinned mode; when nothing is pinned replace the mode set
 *   with a new one holding our modes (create mode info, add, assign);
 *   finally update the path scaling/rotation support through a *local*
 *   copy of D3DKMDT_VIDPN_PRESENT_PATH (the acquired path is const).
 */
typedef NTSTATUS (NTAPI *GMA900_QUERY_VIDPN_INTERFACE)(PVOID hVidPn, ULONG version,
                                                       PVOID *ppInterface);
typedef NTSTATUS (NTAPI *GMA900_VIDPN_GET_TOPOLOGY)(PVOID hVidPn, PVOID *phTopology,
                                                    PVOID *ppInterface);
typedef NTSTATUS (NTAPI *GMA900_VIDPN_ACQUIRE_SOURCE_SET)(PVOID hVidPn, ULONG sourceId,
                                                           PVOID *phSet, PVOID *ppInterface);
typedef NTSTATUS (NTAPI *GMA900_VIDPN_RELEASE_SOURCE_SET)(PVOID hVidPn, PVOID hSet);
typedef NTSTATUS (NTAPI *GMA900_VIDPN_ASSIGN_SOURCE_SET)(PVOID hVidPn, ULONG sourceId,
                                                          PVOID hSet);
typedef NTSTATUS (NTAPI *GMA900_VIDPN_CREATE_SOURCE_SET)(PVOID hVidPn, ULONG sourceId,
                                                          PVOID *phSet, PVOID *ppInterface);
typedef NTSTATUS (NTAPI *GMA900_VIDPN_ACQUIRE_TARGET_SET)(PVOID hVidPn, ULONG targetId,
                                                           PVOID *phSet, PVOID *ppInterface);
typedef NTSTATUS (NTAPI *GMA900_VIDPN_RELEASE_TARGET_SET)(PVOID hVidPn, PVOID hSet);
typedef NTSTATUS (NTAPI *GMA900_VIDPN_ASSIGN_TARGET_SET)(PVOID hVidPn, ULONG targetId,
                                                          PVOID hSet);
typedef NTSTATUS (NTAPI *GMA900_VIDPN_CREATE_TARGET_SET)(PVOID hVidPn, ULONG targetId,
                                                          PVOID *phSet, PVOID *ppInterface);
typedef NTSTATUS (NTAPI *GMA900_SET_GET_NUM_MODES)(PVOID hSet, SIZE_T *pNumModes);
typedef NTSTATUS (NTAPI *GMA900_SET_ACQUIRE_MODE)(PVOID hSet, PVOID *ppMode);
typedef NTSTATUS (NTAPI *GMA900_SET_RELEASE_MODE)(PVOID hSet, PVOID pMode);
typedef NTSTATUS (NTAPI *GMA900_SET_ADD_MODE)(PVOID hSet, PVOID pMode);
typedef NTSTATUS (NTAPI *GMA900_TOPOLOGY_ACQUIRE_FIRST_PATH)(PVOID hTopology, PVOID *ppPath);
typedef NTSTATUS (NTAPI *GMA900_TOPOLOGY_ACQUIRE_NEXT_PATH)(PVOID hTopology, PVOID pPath,
                                                             PVOID *ppNext);
typedef NTSTATUS (NTAPI *GMA900_TOPOLOGY_RELEASE_PATH)(PVOID hTopology, PVOID pPath);
typedef NTSTATUS (NTAPI *GMA900_TOPOLOGY_UPDATE_PATH_SUPPORT)(PVOID hTopology, PVOID pPath);

#define GMA900_EPT_VIDPNSOURCE 1UL
#define GMA900_EPT_VIDPNTARGET 2UL
#define GMA900_EPT_SCALING     3UL
#define GMA900_EPT_ROTATION    4UL
#define GMA900_VPPS_UNPINNED   254UL
#define GMA900_VPPR_UNPINNED   254UL

typedef struct _GMA900_MODE_LIST {
    ULONG Count;
    ULONG Width[3], Height[3];
    ULONG TotalW[3], TotalH[3];
    ULONG VSync[3], HSync[3], PixelRate[3];
} GMA900_MODE_LIST;

/* preview.74: native panel mode first (from the BIOS pipe timing), then
 * 1024x768 and 800x600 (scaled by the panel fitter) */
static void gma900_build_modes(GMA900_DEVICE *device, GMA900_MODE_LIST *m)
{
    ULONG pw = device->PanelW ? device->PanelW : 1280u;
    ULONG ph = device->PanelH ? device->PanelH : 800u;
    ULONG tw = device->PanelHTotal ? device->PanelHTotal : 1408u;
    ULONG th = device->PanelVTotal ? device->PanelVTotal : 816u;
    ULONG n = 0;

    m->Width[n] = pw;
    m->Height[n] = ph;
    m->TotalW[n] = tw;
    m->TotalH[n] = th;
    m->VSync[n] = 60;
    m->HSync[n] = th * 60u;
    m->PixelRate[n] = tw * th * 60u;
    n++;
    if (pw != 1024u || ph != 768u) {
        m->Width[n] = 1024;
        m->Height[n] = 768;
        m->TotalW[n] = 1344;
        m->TotalH[n] = 806;
        m->VSync[n] = 60;
        m->HSync[n] = 48363;
        m->PixelRate[n] = 65000000;
        n++;
    }
    if (pw != 800u || ph != 600u) {
        m->Width[n] = 800;
        m->Height[n] = 600;
        m->TotalW[n] = 1056;
        m->TotalH[n] = 628;
        m->VSync[n] = 60;
        m->HSync[n] = 37680;
        m->PixelRate[n] = 39790080;
        n++;
    }
    m->Count = n;
}

static NTSTATUS gma900_enum_source_modes(DXGK_VIDPN_INTERFACE *vi, PVOID hVidPn,
                                         ULONG source_id,
                                         const GMA900_MODE_LIST *modes)
{
    PVOID set = NULL;
    DXGK_VIDPNSOURCEMODESET_INTERFACE *set_ifc = NULL;
    PVOID pinned = NULL;
    NTSTATUS st;

    st = ((GMA900_VIDPN_ACQUIRE_SOURCE_SET)vi->pfnAcquireSourceModeSet)(
        hVidPn, source_id, &set, (PVOID *)&set_ifc);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    st = ((GMA900_SET_ACQUIRE_MODE)set_ifc->pfnAcquirePinnedModeInfo)(set, &pinned);
    if (!NT_SUCCESS(st)) {
        ((GMA900_VIDPN_RELEASE_SOURCE_SET)vi->pfnReleaseSourceModeSet)(hVidPn, set);
        return st;
    }
    gma900_mark_stage(pinned != NULL ? "src-pinned" : "src-unpinned",
                      source_id);
    if (pinned != NULL) {
        /* A mode is already pinned: the mode set stays as it is. */
        ((GMA900_SET_RELEASE_MODE)set_ifc->pfnReleaseModeInfo)(set, pinned);
        ((GMA900_VIDPN_RELEASE_SOURCE_SET)vi->pfnReleaseSourceModeSet)(hVidPn, set);
        return STATUS_SUCCESS;
    }
    /* Nothing pinned: throw the empty set away and build a populated one. */
    ((GMA900_VIDPN_RELEASE_SOURCE_SET)vi->pfnReleaseSourceModeSet)(hVidPn, set);

    set = NULL;
    set_ifc = NULL;
    st = ((GMA900_VIDPN_CREATE_SOURCE_SET)vi->pfnCreateNewSourceModeSet)(
        hVidPn, source_id, &set, (PVOID *)&set_ifc);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    {
        ULONG mi;
        st = STATUS_SUCCESS;
        for (mi = 0; mi < modes->Count; mi++) {
            D3DKMDT_VIDPN_SOURCE_MODE *mode = NULL;
            ULONG width = modes->Width[mi];
            ULONG height = modes->Height[mi];
            st = ((GMA900_SET_ACQUIRE_MODE)set_ifc->pfnCreateNewModeInfo)(set, (PVOID *)&mode);
            if (!NT_SUCCESS(st) || mode == NULL) {
                break;
            }
            /* Do NOT zero the structure: pfnCreateNewModeInfo already
             * assigned the mode Id; the reference driver only fills the
             * fields it owns. */
            mode->Type = D3DKMDT_RMT_GRAPHICS;
            mode->Format.Graphics.PrimSurfSize.cx = width;
            mode->Format.Graphics.PrimSurfSize.cy = height;
            mode->Format.Graphics.VisibleRegionSize.cx = width;
            mode->Format.Graphics.VisibleRegionSize.cy = height;
            mode->Format.Graphics.Stride = width * 4;
            mode->Format.Graphics.PixelFormat = D3DDDIFMT_A8R8G8B8;
            mode->Format.Graphics.ColorBasis = D3DKMDT_CB_SCRGB;
            mode->Format.Graphics.PixelValueAccessMode = D3DKMDT_PVAM_DIRECT;
            st = ((GMA900_SET_ADD_MODE)set_ifc->pfnAddMode)(set, mode);
            /*
             * WDK: pfnAddMode "On success, releases the new mode info,
             * rendering it inaccessible."  Release it only on failure.
             */
            if (!NT_SUCCESS(st)) {
                ((GMA900_SET_RELEASE_MODE)set_ifc->pfnReleaseModeInfo)(set, mode);
                break;
            }
        }
        if (NT_SUCCESS(st)) {
            st = ((GMA900_VIDPN_ASSIGN_SOURCE_SET)vi->pfnAssignSourceModeSet)(
                hVidPn, source_id, set);
        }
        if (NT_SUCCESS(st)) {
            SIZE_T n = 0;
            if (NT_SUCCESS(((GMA900_SET_GET_NUM_MODES)set_ifc->pfnGetNumModes)(
                    set, &n))) {
                gma900_mark_value("Gma900SrcModes", (ULONG)n);
            }
        }
        if (!NT_SUCCESS(st)) {
            ((GMA900_VIDPN_RELEASE_SOURCE_SET)vi->pfnReleaseSourceModeSet)(hVidPn, set);
        }
        /* On success the assigned set must not be released. */
    }
    return st;
}

static NTSTATUS gma900_enum_target_modes(DXGK_VIDPN_INTERFACE *vi, PVOID hVidPn,
                                         ULONG target_id,
                                         const GMA900_MODE_LIST *modes)
{
    PVOID set = NULL;
    DXGK_VIDPNTARGETMODESET_INTERFACE *set_ifc = NULL;
    PVOID pinned = NULL;
    NTSTATUS st;

    st = ((GMA900_VIDPN_ACQUIRE_TARGET_SET)vi->pfnAcquireTargetModeSet)(
        hVidPn, target_id, &set, (PVOID *)&set_ifc);
    gma900_mark_value("Gma900TgtS1", (ULONG)st);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    st = ((GMA900_SET_ACQUIRE_MODE)set_ifc->pfnAcquirePinnedModeInfo)(set, &pinned);
    gma900_mark_value("Gma900TgtS2", (ULONG)st);
    if (!NT_SUCCESS(st)) {
        ((GMA900_VIDPN_RELEASE_TARGET_SET)vi->pfnReleaseTargetModeSet)(hVidPn, set);
        return st;
    }
    gma900_mark_stage(pinned != NULL ? "tgt-pinned" : "tgt-unpinned",
                      target_id);
    if (pinned != NULL) {
        ((GMA900_SET_RELEASE_MODE)set_ifc->pfnReleaseModeInfo)(set, pinned);
        ((GMA900_VIDPN_RELEASE_TARGET_SET)vi->pfnReleaseTargetModeSet)(hVidPn, set);
        return STATUS_SUCCESS;
    }
    ((GMA900_VIDPN_RELEASE_TARGET_SET)vi->pfnReleaseTargetModeSet)(hVidPn, set);

    set = NULL;
    set_ifc = NULL;
    st = ((GMA900_VIDPN_CREATE_TARGET_SET)vi->pfnCreateNewTargetModeSet)(
        hVidPn, target_id, &set, (PVOID *)&set_ifc);
    gma900_mark_value("Gma900TgtS3", (ULONG)st);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    {
        ULONG mi;
        st = STATUS_SUCCESS;
        for (mi = 0; mi < modes->Count; mi++) {
        D3DKMDT_VIDPN_TARGET_MODE *mode = NULL;
        ULONG width = modes->Width[mi];
        ULONG height = modes->Height[mi];
        st = ((GMA900_SET_ACQUIRE_MODE)set_ifc->pfnCreateNewModeInfo)(set, (PVOID *)&mode);
        gma900_mark_value("Gma900TgtS4", (ULONG)st);
        if (NT_SUCCESS(st) && mode != NULL) {
            /*
             * dxgkrnl 6.1 (FUN_00044157) rejects a target mode whose
             * VSync/HSync frequency is D3DKMDT_FREQUENCY_NOTSPECIFIED with
             * STATUS_GRAPHICS_INVALID_FREQUENCY (0xC01E030A) unless an
             * internal allow flag is set.  Our marker Gma900EnumTargetStatus
             * was exactly that status, so the OS never saw a target mode.
             * Report the real VESA timings for the inherited 1024x768@60
             * mode (the qxl reference relies on the unspecified value, which
             * Windows 7 evidently does not accept here).
             */
            mode->VideoSignalInfo.VideoStandard = D3DKMDT_VSS_OTHER;
            mode->VideoSignalInfo.TotalSize.cx = modes->TotalW[mi];
            mode->VideoSignalInfo.TotalSize.cy = modes->TotalH[mi];
            mode->VideoSignalInfo.VSyncFreq.Numerator = modes->VSync[mi];
            mode->VideoSignalInfo.VSyncFreq.Denominator = 1;
            mode->VideoSignalInfo.HSyncFreq.Numerator = modes->HSync[mi];
            mode->VideoSignalInfo.HSyncFreq.Denominator = 1;
            mode->VideoSignalInfo.PixelRate = modes->PixelRate[mi];
            mode->VideoSignalInfo.ActiveSize.cx = width;
            mode->VideoSignalInfo.ActiveSize.cy = height;
            mode->VideoSignalInfo.ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
            gma900_mark_value("Gma900TgtPixel",
                              mode->VideoSignalInfo.PixelRate);
            gma900_mark_value("Gma900TgtVsyncNum",
                              mode->VideoSignalInfo.VSyncFreq.Numerator);
            gma900_mark_value("Gma900TgtHsyncNum",
                              mode->VideoSignalInfo.HSyncFreq.Numerator);
            st = ((GMA900_SET_ADD_MODE)set_ifc->pfnAddMode)(set, mode);
            gma900_mark_value("Gma900TgtS5", (ULONG)st);
            if (!NT_SUCCESS(st)) {
                ((GMA900_SET_RELEASE_MODE)set_ifc->pfnReleaseModeInfo)(set, mode);
                break;
            }
        } else {
            break;
        }
        }
        if (NT_SUCCESS(st)) {
            st = ((GMA900_VIDPN_ASSIGN_TARGET_SET)vi->pfnAssignTargetModeSet)(
                hVidPn, target_id, set);
            gma900_mark_value("Gma900TgtS6", (ULONG)st);
        }
        if (NT_SUCCESS(st)) {
            SIZE_T n = 0;
            if (NT_SUCCESS(((GMA900_SET_GET_NUM_MODES)set_ifc->pfnGetNumModes)(
                    set, &n))) {
                gma900_mark_value("Gma900TgtModes", (ULONG)n);
            }
        }
        if (!NT_SUCCESS(st)) {
            ((GMA900_VIDPN_RELEASE_TARGET_SET)vi->pfnReleaseTargetModeSet)(hVidPn, set);
        }
    }
    return st;
}

NTSTATUS NTAPI DxgkDdiEnumVidPnCofuncModality(IN const HANDLE hAdapter,
                                              IN const VOID *pEnumCofuncModality)
{
    gma900_milestone(GMA900_MS_ENUM_VIDPN);
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    DXGK_VIDPN_INTERFACE *vi = NULL;
    DXGK_VIDPNTOPOLOGY_INTERFACE *topo = NULL;
    GMA900_QUERY_VIDPN_INTERFACE query;
    NTSTATUS st;
    const unsigned char *arg = (const unsigned char *)pEnumCofuncModality;
    PVOID hVidPn;
    PVOID hTopo = NULL;
    PVOID path = NULL;
    ULONG pivot_type, pivot_src, pivot_tgt;
    gma900_mode mode;
    ULONG width = 1280, height = 800;
    ULONG path_count = 0;
    GMA900_MODE_LIST modes;

    if (device == NULL || pEnumCofuncModality == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_ENUMVIDPNCOFUNCMODALITY:
     *   hConstrainingVidPn (0), EnumPivotType (4),
     *   EnumPivot { VidPnSourceId (8), VidPnTargetId (0xC) }. */
    hVidPn = *(PVOID *)arg;
    pivot_type = *(const ULONG *)(arg + 4);
    pivot_src = *(const ULONG *)(arg + 8);
    pivot_tgt = *(const ULONG *)(arg + 0xC);

    /* Instrumentation (preview.45): which pivot dxgkrnl asks for, who calls,
     * and how many times.  The loop between IsSupportedVidPn and this DDI
     * never reaches CommitVidPn; these markers identify the driver side of
     * the conversation. */
    {
        static ULONG enum_calls;
        enum_calls++;
        gma900_mark_stage("vidpn-pivot",
                          (pivot_type << 24) |
                              ((pivot_src & 0xFFUL) << 8) |
                              (pivot_tgt & 0xFFUL));
        gma900_mark_value("Gma900EnumCalls", enum_calls);
        gma900_mark_value("Gma900EnumCaller",
                          (ULONG)(ULONG_PTR)__builtin_return_address(0));
        gma900_mark_value("Gma900EnumPivotType", pivot_type);
        gma900_mark_value("Gma900EnumPivotSrc", pivot_src);
        gma900_mark_value("Gma900EnumPivotTgt", pivot_tgt);
    }

    query = (GMA900_QUERY_VIDPN_INTERFACE)device->Interface.DxgkCbQueryVidPnInterface;
    if (query == NULL) {
        gma900_mark_stage("vidpn-no-interface", 0);
        return STATUS_NOT_SUPPORTED;
    }
    st = query(hVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, (PVOID *)&vi);
    if (!NT_SUCCESS(st) || vi == NULL) {
        gma900_mark_stage("vidpn-query-fail", (ULONG)st);
        return st;
    }
    (void)gma900_display_bios_mode(&device->display, &mode);
    gma900_build_modes(device, &modes);
    width = modes.Width[0];
    height = modes.Height[0];
    gma900_sticky("enum-modes", (modes.Count << 24) | ((width & 0xFFF) << 12) | (height & 0xFFF));
    st = ((GMA900_VIDPN_GET_TOPOLOGY)vi->pfnGetTopology)(hVidPn, &hTopo, (PVOID *)&topo);
    if (!NT_SUCCESS(st) || topo == NULL) {
        gma900_mark_stage("vidpn-topology-fail", (ULONG)st);
        return st;
    }

    st = ((GMA900_TOPOLOGY_ACQUIRE_FIRST_PATH)topo->pfnAcquireFirstPathInfo)(hTopo, &path);
    while (NT_SUCCESS(st) && path != NULL) {
        const D3DKMDT_VIDPN_PRESENT_PATH *cur = (const D3DKMDT_VIDPN_PRESENT_PATH *)path;
        ULONG source_id = cur->VidPnSourceId;
        ULONG target_id = cur->VidPnTargetId;
        D3DKMDT_VIDPN_PRESENT_PATH local = *cur;
        BOOL support_modified = FALSE;
        NTSTATUS s1 = STATUS_SUCCESS, s2 = STATUS_SUCCESS;
        PVOID next = NULL;

        path_count++;
        if (!(pivot_type == GMA900_EPT_VIDPNSOURCE && pivot_src == source_id)) {
            s1 = gma900_enum_source_modes(vi, hVidPn, source_id, &modes);
        }
        if (!(pivot_type == GMA900_EPT_VIDPNTARGET && pivot_tgt == target_id)) {
            /* preview.75: only the physical LVDS timing (native panel mode);
             * scaled sizes stay in the SourceModeSet of the same path. */
            GMA900_MODE_LIST tgt = modes;
            tgt.Count = 1;
            s2 = gma900_enum_target_modes(vi, hVidPn, target_id, &tgt);
        }
        if (!NT_SUCCESS(s1)) {
            gma900_mark_value("Gma900EnumSourceStatus", (ULONG)s1);
        }
        if (!NT_SUCCESS(s2)) {
            gma900_mark_value("Gma900EnumTargetStatus", (ULONG)s2);
        }
        if (!(pivot_type == GMA900_EPT_SCALING &&
              pivot_src == source_id && pivot_tgt == target_id) &&
            cur->ContentTransformation.Scaling == GMA900_VPPS_UNPINNED) {
            local.ContentTransformation.ScalingSupport = 1; /* Identity */
            support_modified = TRUE;
        }
        if (!(pivot_type == GMA900_EPT_ROTATION &&
              pivot_src == source_id && pivot_tgt == target_id) &&
            cur->ContentTransformation.Rotation == GMA900_VPPR_UNPINNED) {
            local.ContentTransformation.RotationSupport = 1; /* Identity */
            support_modified = TRUE;
        }
        if (support_modified) {
            ((GMA900_TOPOLOGY_UPDATE_PATH_SUPPORT)topo->pfnUpdatePathSupportInfo)(
                hTopo, &local);
        }

        st = ((GMA900_TOPOLOGY_ACQUIRE_NEXT_PATH)topo->pfnAcquireNextPathInfo)(
            hTopo, path, &next);
        ((GMA900_TOPOLOGY_RELEASE_PATH)topo->pfnReleasePathInfo)(hTopo, path);
        path = next;
    }
    gma900_mark_value("Gma900EnumPaths", path_count);
    gma900_mark_stage("vidpn-enum", (ULONG)width << 16 | height);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DxgkDdiCommitVidPn(IN const HANDLE hAdapter,
                                  IN const VOID *pCommitVidPn)
{
    gma900_milestone(GMA900_MS_COMMIT_VIDPN);
    GMA900_DEVICE *device = (GMA900_DEVICE *)hAdapter;
    const ULONG *a = (const ULONG *)pCommitVidPn;
    PVOID hVidPn;
    ULONG source_id;
    ULONG w = 0, h = 0;

    if (device == NULL || pCommitVidPn == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    /* DXGKARG_COMMITVIDPN x86: hFunctionalVidPn(0),
     * AffectedVidPnSourceId(4), MonitorConnectivityChecks(8),
     * hPrimaryAllocation(0xC), Flags(0x10). */
    hVidPn = (PVOID)(ULONG_PTR)a[0];
    source_id = a[1];
    /* preview.75: a display-settings mode change passes D3DDDI_ID_ALL
     * (0xFFFFFFFF); AcquireSourceModeSet would fail on that id. */
    if (source_id == 0xFFFFFFFFu) {
        source_id = 0;
    }
    {
        char t[32];
        gma900_snprintf(t, sizeof(t), "%x", (unsigned long)source_id);
        gma900_sticky_text("last-commit-srcid", t);
    }

    if (hVidPn != NULL && device->Interface.DxgkCbQueryVidPnInterface != NULL) {
        DXGK_VIDPN_INTERFACE *vi = NULL;
        NTSTATUS st = ((GMA900_QUERY_VIDPN_INTERFACE)
                           device->Interface.DxgkCbQueryVidPnInterface)(
            hVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, (PVOID *)&vi);
        if (NT_SUCCESS(st) && vi != NULL) {
            PVOID set = NULL;
            DXGK_VIDPNSOURCEMODESET_INTERFACE *set_ifc = NULL;
            st = ((GMA900_VIDPN_ACQUIRE_SOURCE_SET)vi->pfnAcquireSourceModeSet)(
                hVidPn, source_id, &set, (PVOID *)&set_ifc);
            if (NT_SUCCESS(st) && set != NULL) {
                PVOID pinned = NULL;
                if (NT_SUCCESS(((GMA900_SET_ACQUIRE_MODE)
                                    set_ifc->pfnAcquirePinnedModeInfo)(
                        set, &pinned)) &&
                    pinned != NULL) {
                    const D3DKMDT_VIDPN_SOURCE_MODE *sm =
                        (const D3DKMDT_VIDPN_SOURCE_MODE *)pinned;
                    if (sm->Type == D3DKMDT_RMT_GRAPHICS) {
                        w = sm->Format.Graphics.PrimSurfSize.cx;
                        h = sm->Format.Graphics.PrimSurfSize.cy;
                    }
                    ((GMA900_SET_RELEASE_MODE)set_ifc->pfnReleaseModeInfo)(
                        set, pinned);
                }
                ((GMA900_VIDPN_RELEASE_SOURCE_SET)vi->pfnReleaseSourceModeSet)(
                    hVidPn, set);
            }
        }
    }
    if (w != 0 && h != 0 && device->MmioBase != NULL) {
        PUCHAR mmio = (PUCHAR)device->MmioBase;
        ULONG want = ((w - 1u) << 16) | (h - 1u);
        ULONG cur = *(volatile ULONG *)(mmio + GMA900_PIPESRC_B);
        ULONG pfit = (w == device->PanelW && h == device->PanelH)
                         ? (device->SavedPfit & 0x8u) /* native: 1:1, only the
                                                        * 8->6 dither bit */
                         : device->SavedPfit;
        {
            char t[32];
            gma900_snprintf(t, sizeof(t), "%x", (unsigned long)pfit);
            gma900_sticky_text("last-commit-pfit", t);
        }
        if (cur != want) {
            /* preview.75: Gen3 requires the plane/pipe to be off while
             * PIPESRC_B and PFIT_CONTROL change (i915 i9xx_crtc_disable /
             * enable).  DPLL_B, LVDS and the HTOTAL..VSYNC timings are NOT
             * touched (erratum #28). */
            ULONG dspb = *(volatile ULONG *)(mmio + GMA900_DSPBCNTR);
            ULONG dspbase = *(volatile ULONG *)(mmio + GMA900_DSPBADDR);
            ULONG pbconf = *(volatile ULONG *)(mmio + GMA900_PIPECONF_B);

            LARGE_INTEGER wait;
            wait.QuadPart = -200000LL; /* 20 ms, relative */
            /* 1. plane off + arming write */
            *(volatile ULONG *)(mmio + GMA900_DSPBCNTR) = dspb & ~0x80000000u;
            *(volatile ULONG *)(mmio + GMA900_DSPBADDR) = dspbase;
            KeDelayExecutionThread(KernelMode, FALSE, &wait);
            /* 2. pipe off */
            *(volatile ULONG *)(mmio + GMA900_PIPECONF_B) = pbconf & ~0x80000000u;
            KeDelayExecutionThread(KernelMode, FALSE, &wait);
            /* 3. pipe source */
            *(volatile ULONG *)(mmio + GMA900_PIPESRC_B) = want;
            /* 4. panel fitter: ratios reset so the auto-scaler recomputes */
            *(volatile ULONG *)(mmio + 0x61234u) = 0;
            *(volatile ULONG *)(mmio + GMA900_PFIT_CONTROL) = pfit;
            /* 5. pipe on */
            *(volatile ULONG *)(mmio + GMA900_PIPECONF_B) = pbconf | 0x80000000u;
            KeDelayExecutionThread(KernelMode, FALSE, &wait);
            device->PlaneGttAddr = 0;
        } else if (*(volatile ULONG *)(mmio + GMA900_PFIT_CONTROL) != pfit) {
            /* same size: touch PFIT only when it really differs */
            *(volatile ULONG *)(mmio + 0x61234u) = 0;
            *(volatile ULONG *)(mmio + GMA900_PFIT_CONTROL) = pfit;
        }
        device->CurWidth = w;
        device->CurHeight = h;
        device->CurPfit = pfit;
        {
            char t[32];
            gma900_snprintf(t, sizeof(t), "%ux%u", (unsigned)w, (unsigned)h);
            gma900_sticky_text("last-commit-wh", t);
        }
    }
    gma900_mark_stage("vidpn-commit", (w << 16) | h);
    return STATUS_SUCCESS;
}
