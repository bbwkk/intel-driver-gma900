/*
 * gma900umd.c - minimal 32-bit D3D9Ex user-mode display driver for GMA 900.
 *
 * preview.78: skeleton bring-up.
 *   - exported OpenAdapter (undecorated) fills D3DDDI_ADAPTERFUNCS
 *   - GetCaps answers the D3D9 capability queries (GETD3D9CAPS / format /
 *     query lists)
 *   - CreateDevice fills D3DDDI_DEVICEFUNCS with the state / draw / resource
 *     entry points (all logging) and stores the runtime callbacks
 *   - every DDI logs its first call to C:\Windows\Temp\gma900umd.log
 * The software rasterizer (Clear/ColorFill/Blt/2D quads) and the real
 * resource allocations (CreateResource via pfnCreateResourceCb -> KMD
 * GMA900_UMD_ALLOC_PRIV) come in the next iteration.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <d3d9types.h>
#include <d3d9caps.h>
#include <d3dumddi.h>

#define UMD_LOG_FILE "C:\\Windows\\Temp\\gma900umd.log"

static void umd_log(const char *fmt, ...)
{
    FILE *f = fopen(UMD_LOG_FILE, "a");
    if (f != NULL) {
        va_list ap;
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fputc('\n', f);
        fclose(f);
    }
}

typedef struct _UMD_ADAPTER {
    UINT Magic;
    D3DDDIARG_OPENADAPTER open;
    const D3DDDI_ADAPTERCALLBACKS *cbs;
} UMD_ADAPTER;
#define UMD_ADAPTER_MAGIC 0x41554D47u /* 'GMUA' */

typedef struct _UMD_DEVICE {
    UMD_ADAPTER *adapter;
    D3DDDI_DEVICECALLBACKS cbs;
    VOID *pCommandBuffer;
    UINT CommandBufferSize;
    D3DDDI_ALLOCATIONLIST *pAllocationList;
    UINT AllocationListSize;
    D3DDDI_PATCHLOCATIONLIST *pPatchLocationList;
    UINT PatchLocationListSize;
} UMD_DEVICE;
#define UMD_DEVICE_MAGIC 0x44554D47u /* 'GMUD' */

static HRESULT APIENTRY umd_DestroyDevice(HANDLE hDevice);

#define UMD_LOG_ONE(name)                                                    \
    do {                                                                     \
        static ULONG logged;                                                 \
        if (logged < 3) {                                                    \
            logged++;                                                        \
            umd_log("DDI %s", name);                                         \
        }                                                                    \
    } while (0)

/* ------------------------------------------------------------------ */
/* HRESULT stubs: the state-setting entry points just log and succeed. */
/* ------------------------------------------------------------------ */
#define UMD_STUB(name, type)                                                 \
static HRESULT APIENTRY umd_##name(HANDLE hDevice, CONST type *pArg)         \
{                                                                            \
    (void)hDevice; (void)pArg;                                               \
    UMD_LOG_ONE(#name);                                                      \
    return S_OK;                                                             \
}

UMD_STUB(SetRenderState, D3DDDIARG_RENDERSTATE)
UMD_STUB(UpdateWInfo, D3DDDIARG_WINFO)
UMD_STUB(SetTextureStageState, D3DDDIARG_TEXTURESTAGESTATE)
UMD_STUB(SetTransform, D3DDDIARG_SETTRANSFORM)
UMD_STUB(SetViewport, D3DDDIARG_VIEWPORTINFO)
UMD_STUB(SetZRange, D3DDDIARG_ZRANGE)
UMD_STUB(SetScissorRect, RECT)
UMD_STUB(SetStreamSource, D3DDDIARG_SETSTREAMSOURCE)
UMD_STUB(SetStreamSourceFreq, D3DDDIARG_SETSTREAMSOURCEFREQ)
UMD_STUB(Blt, D3DDDIARG_BLT)
UMD_STUB(ColorFill, D3DDDIARG_COLORFILL)
UMD_STUB(SetRenderTarget, D3DDDIARG_SETRENDERTARGET)
UMD_STUB(SetDepthStencil, D3DDDIARG_SETDEPTHSTENCIL)
UMD_STUB(SetDisplayMode, D3DDDIARG_SETDISPLAYMODE)

static HRESULT APIENTRY umd_ValidateDevice(HANDLE h, D3DDDIARG_VALIDATETEXTURESTAGESTATE *p)
{ (void)h; (void)p; UMD_LOG_ONE("ValidateDevice"); return S_OK; }

static HRESULT APIENTRY umd_SetPixelShaderConst(HANDLE h, CONST D3DDDIARG_SETPIXELSHADERCONST *p, CONST FLOAT *pv)
{ (void)h; (void)p; (void)pv; UMD_LOG_ONE("SetPixelShaderConst"); return S_OK; }

static HRESULT APIENTRY umd_SetTexture(HANDLE h, UINT stage, HANDLE tex)
{ (void)h; (void)stage; (void)tex; UMD_LOG_ONE("SetTexture"); return S_OK; }

static HRESULT APIENTRY umd_SetPixelShader(HANDLE h, HANDLE sh)
{ (void)h; (void)sh; UMD_LOG_ONE("SetPixelShader"); return S_OK; }

static HRESULT APIENTRY umd_SetStreamSourceUm(HANDLE h, CONST D3DDDIARG_SETSTREAMSOURCEUM *p, CONST VOID *pv)
{ (void)h; (void)p; (void)pv; UMD_LOG_ONE("SetStreamSourceUm"); return S_OK; }

static HRESULT APIENTRY umd_SetIndices(HANDLE h, CONST D3DDDIARG_SETINDICES *p)
{ (void)h; (void)p; UMD_LOG_ONE("SetIndices"); return S_OK; }

static HRESULT APIENTRY umd_SetIndicesUm(HANDLE h, UINT size, CONST VOID *pv)
{ (void)h; (void)size; (void)pv; UMD_LOG_ONE("SetIndicesUm"); return S_OK; }

static HRESULT APIENTRY umd_DrawPrimitive(HANDLE h, CONST D3DDDIARG_DRAWPRIMITIVE *p, CONST UINT *pf)
{ (void)h; (void)p; (void)pf; UMD_LOG_ONE("DrawPrimitive"); return S_OK; }

static HRESULT APIENTRY umd_DrawIndexedPrimitive(HANDLE h, CONST D3DDDIARG_DRAWINDEXEDPRIMITIVE *p)
{ (void)h; (void)p; UMD_LOG_ONE("DrawIndexedPrimitive"); return S_OK; }

static HRESULT APIENTRY umd_DrawPrimitive2(HANDLE h, CONST D3DDDIARG_DRAWPRIMITIVE2 *p)
{ (void)h; (void)p; UMD_LOG_ONE("DrawPrimitive2"); return S_OK; }

static HRESULT APIENTRY umd_Clear(HANDLE h, CONST D3DDDIARG_CLEAR *p, UINT flags, CONST RECT *r)
{ (void)h; (void)p; (void)flags; (void)r; UMD_LOG_ONE("Clear"); return S_OK; }

static HRESULT APIENTRY umd_Lock(HANDLE h, D3DDDIARG_LOCK *p)
{ (void)h; (void)p; UMD_LOG_ONE("Lock"); return E_NOTIMPL; }

static HRESULT APIENTRY umd_Unlock(HANDLE h, CONST D3DDDIARG_UNLOCK *p)
{ (void)h; (void)p; UMD_LOG_ONE("Unlock"); return S_OK; }

static HRESULT APIENTRY umd_CreateResource(HANDLE h, D3DDDIARG_CREATERESOURCE *p)
{ (void)h; (void)p; UMD_LOG_ONE("CreateResource"); return E_NOTIMPL; }

static HRESULT APIENTRY umd_DestroyResource(HANDLE h, HANDLE res)
{ (void)h; (void)res; UMD_LOG_ONE("DestroyResource"); return S_OK; }

static HRESULT APIENTRY umd_OpenResource(HANDLE h, D3DDDIARG_OPENRESOURCE *p)
{ (void)h; (void)p; UMD_LOG_ONE("OpenResource"); return E_NOTIMPL; }

static HRESULT APIENTRY umd_Present(HANDLE h, CONST D3DDDIARG_PRESENT *p)
{ (void)h; (void)p; UMD_LOG_ONE("Present"); return S_OK; }

static HRESULT APIENTRY umd_Flush(HANDLE h)
{ (void)h; UMD_LOG_ONE("Flush"); return S_OK; }

static HRESULT APIENTRY umd_GetInfo(HANDLE h, UINT id, VOID *buf, UINT size)
{ (void)h; (void)id; (void)buf; (void)size; UMD_LOG_ONE("GetInfo"); return E_NOTIMPL; }

static HRESULT APIENTRY umd_GetPitch(HANDLE h, D3DDDIARG_GETPITCH *p)
{ (void)h; (void)p; UMD_LOG_ONE("GetPitch"); return E_NOTIMPL; }

static HRESULT APIENTRY umd_SetVertexShaderDecl(HANDLE h, HANDLE sh)
{ (void)h; (void)sh; UMD_LOG_ONE("SetVertexShaderDecl"); return S_OK; }

static HRESULT APIENTRY umd_SetVertexShaderFunc(HANDLE h, HANDLE sh)
{ (void)h; (void)sh; UMD_LOG_ONE("SetVertexShaderFunc"); return S_OK; }

static HRESULT APIENTRY umd_SetVertexShaderConst(HANDLE h, CONST D3DDDIARG_SETVERTEXSHADERCONST *p, CONST VOID *pv)
{ (void)h; (void)p; (void)pv; UMD_LOG_ONE("SetVertexShaderConst"); return S_OK; }

static HRESULT APIENTRY umd_CreatePixelShader(HANDLE h, D3DDDIARG_CREATEPIXELSHADER *p, CONST UINT *code)
{ (void)h; (void)p; (void)code; UMD_LOG_ONE("CreatePixelShader"); return E_NOTIMPL; }

static HRESULT APIENTRY umd_DeletePixelShader(HANDLE h, HANDLE sh)
{ (void)h; (void)sh; UMD_LOG_ONE("DeletePixelShader"); return S_OK; }

static HRESULT APIENTRY umd_CreateVertexShaderDecl(HANDLE h, D3DDDIARG_CREATEVERTEXSHADERDECL *p, CONST D3DDDIVERTEXELEMENT *e)
{ (void)h; (void)p; (void)e; UMD_LOG_ONE("CreateVertexShaderDecl"); return E_NOTIMPL; }

static HRESULT APIENTRY umd_CreateVertexShaderFunc(HANDLE h, D3DDDIARG_CREATEVERTEXSHADERFUNC *p, CONST UINT *code)
{ (void)h; (void)p; (void)code; UMD_LOG_ONE("CreateVertexShaderFunc"); return E_NOTIMPL; }

static HRESULT APIENTRY umd_DeleteVertexShaderDecl(HANDLE h, HANDLE sh)
{ (void)h; (void)sh; return S_OK; }

static HRESULT APIENTRY umd_DeleteVertexShaderFunc(HANDLE h, HANDLE sh)
{ (void)h; (void)sh; return S_OK; }

static HRESULT APIENTRY umd_StateSet(HANDLE h, D3DDDIARG_STATESET *p)
{ (void)h; (void)p; UMD_LOG_ONE("StateSet"); return S_OK; }

/* ------------------------------------------------------------------ */
/* Adapter functions                                                    */
/* ------------------------------------------------------------------ */
static HRESULT APIENTRY umd_GetCaps(HANDLE hAdapter, D3DDDIARG_GETCAPS *p)
{
    UMD_ADAPTER *a = (UMD_ADAPTER *)hAdapter;

    (void)a;
    if (p == NULL) {
        return E_INVALIDARG;
    }
    UMD_LOG_ONE("GetCaps");
    umd_log("GetCaps type=%lu size=%lu", (unsigned long)p->Type,
            (unsigned long)p->DataSize);
    switch (p->Type) {
    case D3DDDICAPS_GETD3D9CAPS:
        if (p->pData != NULL && p->DataSize >= sizeof(D3DCAPS9)) {
            D3DCAPS9 *caps = (D3DCAPS9 *)p->pData;
            memset(caps, 0, sizeof(*caps));
            caps->DeviceType = D3DDEVTYPE_HAL;
            caps->AdapterOrdinal = 0;
            caps->Caps = D3DCAPS_READ_SCANLINE;
            caps->Caps2 = D3DCAPS2_DYNAMICTEXTURES;
            caps->Caps3 = 0;
            caps->PresentationIntervals = D3DPRESENT_INTERVAL_ONE;
            caps->DevCaps = 0;
            caps->MaxTextureWidth = 2048;
            caps->MaxTextureHeight = 2048;
            caps->MaxVolumeExtent = 0;
            caps->MaxVertexIndex = 0xFFFF;
            caps->MaxPrimitiveCount = 0xFFFF;
            caps->MaxTextureRepeat = 0;
            caps->MaxTextureAspectRatio = 2048;
            caps->MaxAnisotropy = 1;
            caps->MaxVertexW = 0;
            caps->PS20Caps.NumInstructionSlots = 96;
            caps->PS20Caps.Caps = 0;
            caps->VS20Caps.Caps = 0;
            caps->PixelShaderVersion = 0xFFFF0200;
            caps->VertexShaderVersion = 0;
            caps->DeclTypes = 0;
            caps->NumSimultaneousRTs = 1;
            caps->StencilCaps = 0;
            caps->FVFCaps = 0;
            caps->TextureCaps = 0;
            caps->TextureFilterCaps = 0;
            return S_OK;
        }
        return E_INVALIDARG;
    case D3DDDICAPS_GETFORMATCOUNT:
        if (p->pData != NULL && p->DataSize >= sizeof(UINT)) {
            *(UINT *)p->pData = 0; /* preview.78: no D3D formats yet */
            return S_OK;
        }
        return E_INVALIDARG;
    case D3DDDICAPS_GETD3DQUERYCOUNT:
        if (p->pData != NULL && p->DataSize >= sizeof(UINT)) {
            *(UINT *)p->pData = 0;
            return S_OK;
        }
        return E_INVALIDARG;
    case D3DDDICAPS_DDRAW:
    case D3DDDICAPS_DDRAW_MODE_SPECIFIC:
        if (p->pData != NULL) {
            memset(p->pData, 0, p->DataSize < sizeof(UINT) ? p->DataSize
                                                           : sizeof(UINT));
            return S_OK;
        }
        return E_INVALIDARG;
    default:
        umd_log("GetCaps unsupported type=%lu", (unsigned long)p->Type);
        if (p->pData != NULL && p->DataSize != 0) {
            memset(p->pData, 0, p->DataSize);
        }
        return E_NOTIMPL;
    }
}

static HRESULT APIENTRY umd_CloseAdapter(HANDLE hAdapter)
{
    UMD_ADAPTER *a = (UMD_ADAPTER *)hAdapter;
    umd_log("CloseAdapter %p", hAdapter);
    if (a != NULL && a->Magic == UMD_ADAPTER_MAGIC) {
        a->Magic = 0;
        free(a);
    }
    return S_OK;
}

static HRESULT APIENTRY umd_CreateDevice(HANDLE hAdapter, D3DDDIARG_CREATEDEVICE *p)
{
    UMD_DEVICE *d;
    D3DDDI_DEVICEFUNCS *f;

    if (hAdapter == NULL || p == NULL || p->pDeviceFuncs == NULL) {
        return E_INVALIDARG;
    }
    d = (UMD_DEVICE *)calloc(1, sizeof(*d));
    if (d == NULL) {
        return E_OUTOFMEMORY;
    }
    d->adapter = (UMD_ADAPTER *)hAdapter;
    if (p->pCallbacks != NULL) {
        d->cbs = *p->pCallbacks;
    }
    d->pCommandBuffer = p->pCommandBuffer;
    d->CommandBufferSize = p->CommandBufferSize;
    d->AllocationListSize = p->AllocationListSize;
    d->PatchLocationListSize = p->PatchLocationListSize;
    p->hDevice = (HANDLE)d;
    f = p->pDeviceFuncs;
    memset(f, 0, sizeof(*f));
    f->pfnSetRenderState = umd_SetRenderState;
    f->pfnUpdateWInfo = umd_UpdateWInfo;
    f->pfnValidateDevice = umd_ValidateDevice;
    f->pfnSetTextureStageState = umd_SetTextureStageState;
    f->pfnSetTexture = umd_SetTexture;
    f->pfnSetPixelShader = umd_SetPixelShader;
    f->pfnSetPixelShaderConst = umd_SetPixelShaderConst;
    f->pfnSetStreamSourceUm = umd_SetStreamSourceUm;
    f->pfnSetIndices = umd_SetIndices;
    f->pfnSetIndicesUm = umd_SetIndicesUm;
    f->pfnDrawPrimitive = umd_DrawPrimitive;
    f->pfnDrawIndexedPrimitive = umd_DrawIndexedPrimitive;
    f->pfnDrawPrimitive2 = umd_DrawPrimitive2;
    f->pfnStateSet = umd_StateSet;
    f->pfnClear = umd_Clear;
    f->pfnSetVertexShaderConst = umd_SetVertexShaderConst;
    f->pfnSetTransform = umd_SetTransform;
    f->pfnSetViewport = umd_SetViewport;
    f->pfnSetZRange = umd_SetZRange;
    f->pfnGetInfo = umd_GetInfo;
    f->pfnLock = umd_Lock;
    f->pfnUnlock = umd_Unlock;
    f->pfnCreateResource = umd_CreateResource;
    f->pfnDestroyResource = umd_DestroyResource;
    f->pfnSetDisplayMode = umd_SetDisplayMode;
    f->pfnPresent = umd_Present;
    f->pfnFlush = umd_Flush;
    f->pfnCreateVertexShaderDecl = umd_CreateVertexShaderDecl;
    f->pfnDeleteVertexShaderDecl = umd_DeleteVertexShaderDecl;
    f->pfnSetVertexShaderDecl = umd_SetVertexShaderDecl;
    f->pfnCreateVertexShaderFunc = umd_CreateVertexShaderFunc;
    f->pfnDeleteVertexShaderFunc = umd_DeleteVertexShaderFunc;
    f->pfnSetVertexShaderFunc = umd_SetVertexShaderFunc;
    f->pfnSetScissorRect = umd_SetScissorRect;
    f->pfnSetStreamSource = umd_SetStreamSource;
    f->pfnSetStreamSourceFreq = umd_SetStreamSourceFreq;
    f->pfnBlt = umd_Blt;
    f->pfnColorFill = umd_ColorFill;
    f->pfnSetRenderTarget = umd_SetRenderTarget;
    f->pfnSetDepthStencil = umd_SetDepthStencil;
    f->pfnCreatePixelShader = umd_CreatePixelShader;
    f->pfnDeletePixelShader = umd_DeletePixelShader;
    f->pfnOpenResource = umd_OpenResource;
    f->pfnGetPitch = umd_GetPitch;
    f->pfnDestroyDevice = umd_DestroyDevice;
    umd_log("CreateDevice hAdapter=%p hDevice=%p interface=%x version=%x",
            hAdapter, p->hDevice, p->Interface, p->Version);
    return S_OK;
}

static HRESULT APIENTRY umd_DestroyDevice(HANDLE hDevice)
{
    UMD_DEVICE *d = (UMD_DEVICE *)hDevice;
    umd_log("DestroyDevice %p", hDevice);
    if (d != NULL) {
        free(d);
    }
    return S_OK;
}

/* OpenAdapter is looked up by name via GetProcAddress: export it
 * undecorated (the .def / --add-stdcall-alias handles the @4 alias). */
HRESULT WINAPI OpenAdapter(D3DDDIARG_OPENADAPTER *pOpenData)
{
    UMD_ADAPTER *a;

    umd_log("OpenAdapter called");
    if (pOpenData == NULL || pOpenData->pAdapterFuncs == NULL) {
        return E_INVALIDARG;
    }
    a = (UMD_ADAPTER *)calloc(1, sizeof(*a));
    if (a == NULL) {
        return E_OUTOFMEMORY;
    }
    a->Magic = UMD_ADAPTER_MAGIC;
    a->open = *pOpenData;
    a->cbs = pOpenData->pAdapterCallbacks;
    pOpenData->hAdapter = (HANDLE)a;
    pOpenData->pAdapterFuncs->pfnGetCaps = umd_GetCaps;
    pOpenData->pAdapterFuncs->pfnCreateDevice = umd_CreateDevice;
    pOpenData->pAdapterFuncs->pfnCloseAdapter = umd_CloseAdapter;
    pOpenData->DriverVersion = D3D_UMD_INTERFACE_VERSION;
    umd_log("OpenAdapter ok (interface=%x version=%x driverver=%x)",
            pOpenData->Interface, pOpenData->Version,
            pOpenData->DriverVersion);
    return S_OK;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved)
{
    (void)hinst;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        umd_log("gma900umd.dll loaded");
    }
    return TRUE;
}
