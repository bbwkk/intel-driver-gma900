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
#include "sw_rast.h"
#include "umd_3d.h"
#include "umd_cmd.h"

#define UMD_LOG_ONE(name)                                                    \
    do {                                                                     \
        static ULONG logged;                                                 \
        if (logged < 3) {                                                    \
            logged++;                                                        \
            umd_log("DDI %s", name);                                         \
        }                                                                    \
    } while (0)

#define UMD_LOG_FILE "C:\\Users\\Public\\gma900umd.log"

static int umd_log_enabled(void)
{
    static int state = -1;
    if (state < 0) {
        DWORD attr = GetFileAttributesA("C:\\Users\\Public\\gma900umd.debug");
        state = (attr != INVALID_FILE_ATTRIBUTES) ? 1 : 0;
    }
    return state;
}

void umd_log(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    if (!umd_log_enabled()) {
        return;
    }
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    OutputDebugStringA(buf);
    OutputDebugStringA("\n");
    {
        FILE *f = fopen(UMD_LOG_FILE, "a");
        if (f != NULL) {
            fputs(buf, f);
            fputc('\n', f);
            fclose(f);
        }
    }
}

static void umd_log_fail(const char *what, HRESULT hr)
{
    if (FAILED(hr)) {
        umd_log("%s FAILED hr=0x%lx", what, (unsigned long)hr);
    }
}

typedef struct _UMD_ADAPTER {
    UINT Magic;
    D3DDDIARG_OPENADAPTER open;
    const D3DDDI_ADAPTERCALLBACKS *cbs;
} UMD_ADAPTER;
#define UMD_ADAPTER_MAGIC 0x41554D47u /* 'GMUA' */

void umd_log_stub(const char *name);

static void umd_log_stub_hr(const char *name, HRESULT hr);
#include "umd_stubs_gen.h"

static void umd_log_stub_hr(const char *name, HRESULT hr)
{
    /* preview.93: generated stubs return S_OK, but report any change loudly */
    if (hr != S_OK) {
        umd_log("DDI stub %s returned hr=0x%lx", name, (unsigned long)hr);
    }
}

static void umd_log_stub_impl(const char *name)
{
    static const char *seen[128];
    static unsigned char count[128];
    UINT i;
    for (i = 0; i < 128; i++) {
        if (seen[i] == name) {
            if (count[i] < 2) {
                count[i]++;
                umd_log("DDI stub %s", name);
            }
            return;
        }
        if (seen[i] == NULL) {
            seen[i] = name;
            count[i] = 1;
            umd_log("DDI stub %s", name);
            return;
        }
    }
}

void umd_log_stub(const char *name)
{
    umd_log_stub_impl(name);
}

typedef struct _GMA900_UMD_ALLOC_PRIV2 {
    UINT Magic;
    UINT Width;
    UINT Height;
    UINT Pitch;
    UINT Format;
    UINT Usage;
} GMA900_UMD_ALLOC_PRIV2;

typedef struct _UMD_RESOURCE {
    HANDLE hRuntimeResource;   /* runtime handle (for callbacks) */
    D3DKMT_HANDLE hKMResource;
    D3DKMT_HANDLE hAllocation;
    D3DDDIFORMAT Format;
    UINT Width, Height, Pitch;
    UINT Usage;
    void *sys_mem;             /* runtime-owned system memory (pSurfList[0].pSysMem) */
    UINT pool;                 /* D3DDDIPOOL_* */
    void *shadow;              /* cached RAM copy for GPU/WDDM resources */
    int shadow_dirty;
    /* preview.111: dirty rectangle of the shadow buffer (half-open) */
    int dirty_valid;
    LONG dirty_l, dirty_t, dirty_r, dirty_b;
    /* preview.118: HW BLT coherence flags */
    int gpu_dirty;             /* fresh pixels live in the GPU allocation */
    int cpu_used;              /* resource was touched by sw_rast/TexBlt */
} UMD_RESOURCE;

typedef struct _UMD_DEVICE {
    UMD_ADAPTER *adapter;
    HANDLE hRTDevice;          /* runtime device handle for callbacks */
    D3DDDI_DEVICECALLBACKS cbs;
    VOID *pCommandBuffer;
    UINT CommandBufferSize;
    D3DDDI_ALLOCATIONLIST *pAllocationList;
    UINT AllocationListSize;
    D3DDDI_PATCHLOCATIONLIST *pPatchLocationList;
    UINT PatchLocationListSize;
    HANDLE hContext;
    UMD_RESOURCE *rt;
    UMD_RESOURCE *primary;
    /* preview.99: software rasterizer pipeline state */
    UMD_RESOURCE *tex[8];
    int tex_addr_u[8], tex_addr_v[8], tex_minf[8], tex_magf[8];
    UMD_RESOURCE *streams[16];
    UINT stream_offset[16], stream_stride[16];
    const void *stream_um_base[16];
    UMD_RESOURCE *ib;
    UINT ib_stride;
    const void *ib_um_base;
    UINT ib_um_size;
    void *vdecl;
    void *vs;
    void *ps;
    float vs_const[256][4];
    float ps_const[32][4];
    int vs_const_i[16][4], ps_const_i[16][4], ps_const_b[16];
    UINT rs_scissor_enable, rs_alpha_blend, rs_src_blend, rs_dest_blend;
    UINT rs_blend_op, rs_sep_alpha, rs_src_blend_a, rs_dest_blend_a;
    UINT rs_blend_op_a, rs_blend_factor, rs_color_write_enable, rs_cull_mode;
    INT viewport[4];
    RECT scissor;
    UINT draw_count;
    DWORD draw_ms_accum;
    /* preview.112: per-frame profiling (reset in Present) */
    DWORD frame_draw_ms, frame_blt_ms, frame_texblt_ms, frame_create_ms;
    UINT frame_draw_cnt, frame_blt_cnt;
    /* preview.118: UMD -> KMD command-buffer builder state */
    umd_cmd_state cmd;
    /* preview.124: hardware 3D draw path */
    int hw3d_enabled;
    UINT rs_z_enable, rs_alpha_test, rs_stencil_enable;
} UMD_DEVICE;

#define UMD_MAX_RESOURCES 1024
static UMD_RESOURCE g_umd_resources[UMD_MAX_RESOURCES];

static UMD_RESOURCE *umd_res_new(void)
{
    UINT i;
    for (i = 0; i < UMD_MAX_RESOURCES; i++) {
        if (g_umd_resources[i].hRuntimeResource == NULL) {
            memset(&g_umd_resources[i], 0, sizeof(g_umd_resources[i]));
            return &g_umd_resources[i];
        }
    }
    umd_log("resource table FULL (%u entries)", (unsigned)UMD_MAX_RESOURCES);
    return NULL;
}

static void umd_res_free(UMD_RESOURCE *r)
{
    if (r != NULL) {
        memset(r, 0, sizeof(*r));
    }
}

static UMD_RESOURCE *umd_res_find(HANDLE h)
{
    if (h == NULL) {
        return NULL;
    }
    if (h >= (HANDLE)&g_umd_resources[0] &&
        h < (HANDLE)&g_umd_resources[UMD_MAX_RESOURCES]) {
        return (UMD_RESOURCE *)h;
    }
    return NULL;
}
static void umd_res_mark_dirty(UMD_RESOURCE *r, int l, int t, int rgt, int b)
{
    if (r == NULL || r->shadow == NULL) {
        return;
    }
    if (l < 0) l = 0;
    if (t < 0) t = 0;
    if (rgt > (int)r->Width) rgt = (int)r->Width;
    if (b > (int)r->Height) b = (int)r->Height;
    if (l >= rgt || t >= b) {
        return;
    }
    if (!r->dirty_valid) {
        r->dirty_l = l;
        r->dirty_t = t;
        r->dirty_r = rgt;
        r->dirty_b = b;
        r->dirty_valid = 1;
    } else {
        if (l < r->dirty_l) r->dirty_l = l;
        if (t < r->dirty_t) r->dirty_t = t;
        if (rgt > r->dirty_r) r->dirty_r = rgt;
        if (b > r->dirty_b) r->dirty_b = b;
    }
}

/* ------------------------------------------------------------------ */
/* preview.99: software rasterizer pipeline state                      */
/* ------------------------------------------------------------------ */
#define UMD_DECL_MAGIC 0x444C4D47u /* 'GMLD' */
typedef struct _UMD_VS_DECL {
    UINT Magic;
    UINT Count;
    D3DDDIVERTEXELEMENT Elements[32];
} UMD_VS_DECL;

#define UMD_VS_MAGIC 0x534C4D47u /* 'GMLS' */
typedef struct _UMD_VS_FUNC {
    UINT Magic;
    UINT Count;      /* number of DWORDs */
    UINT *Code;
} UMD_VS_FUNC;

#define UMD_PS_MAGIC 0x504C4D47u /* 'GMLP' */
typedef struct _UMD_PS_FUNC {
    UINT Magic;
    UINT Count;
    UINT *Code;
    /* preview.124: cached D3D9 ps_2_0 -> Gen3 compilation */
    gen3_ps_program gen3;
    int gen3_valid;
} UMD_PS_FUNC;

static HRESULT APIENTRY umd_DrawIndexedPrimitive2(HANDLE h, CONST D3DDDIARG_DRAWINDEXEDPRIMITIVE2 *p);
static HRESULT APIENTRY umd_SetVertexShaderConstI(HANDLE h, CONST D3DDDIARG_SETVERTEXSHADERCONSTI *p, CONST INT *pv);
static HRESULT APIENTRY umd_SetVertexShaderConstB(HANDLE h, CONST D3DDDIARG_SETVERTEXSHADERCONSTB *p, CONST BOOL *pv);
static HRESULT APIENTRY umd_SetPixelShaderConstI(HANDLE h, CONST D3DDDIARG_SETPIXELSHADERCONSTI *p, CONST INT *pv);
static HRESULT APIENTRY umd_SetPixelShaderConstB(HANDLE h, CONST D3DDDIARG_SETPIXELSHADERCONSTB *p, CONST BOOL *pv);

static void umd_sw_build(UMD_DEVICE *d, sw_rast_context *c);
static HRESULT umd_draw_core(UMD_DEVICE *d, int ptype, int pcount,
                             int use_indices, int start_index, int base_vertex);

static HRESULT APIENTRY umd_SetRenderState(HANDLE h, CONST D3DDDIARG_RENDERSTATE *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetRenderState");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    switch ((int)p->State) {
    case 19:  d->rs_src_blend = p->Value; break;      /* SRCBLEND */
    case 20:  d->rs_dest_blend = p->Value; break;     /* DESTBLEND */
    case 22:  d->rs_cull_mode = p->Value; break;      /* CULLMODE */
    case 7:   d->rs_z_enable = p->Value; break;       /* ZENABLE */
    case 15:  d->rs_alpha_test = p->Value; break;     /* ALPHATESTENABLE */
    case 52:  d->rs_stencil_enable = p->Value; break; /* STENCILENABLE */
    case 27:  d->rs_alpha_blend = p->Value; break;    /* ALPHABLENDENABLE */
    case 168: d->rs_color_write_enable = p->Value; break;
    case 171: d->rs_blend_op = p->Value; break;       /* BLENDOP */
    case 174: d->rs_scissor_enable = p->Value; break; /* SCISSORTESTENABLE */
    case 193: d->rs_blend_factor = p->Value; break;   /* BLENDFACTOR */
    case 206: d->rs_sep_alpha = p->Value; break;      /* SEPARATEALPHABLENDENABLE */
    case 207: d->rs_src_blend_a = p->Value; break;    /* SRCBLENDALPHA */
    case 208: d->rs_dest_blend_a = p->Value; break;   /* DESTBLENDALPHA */
    case 209: d->rs_blend_op_a = p->Value; break;     /* BLENDOPALPHA */
    default: break;
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetTextureStageState(HANDLE h,
                                                 CONST D3DDDIARG_TEXTURESTAGESTATE *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetTextureStageState");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    if (p->Stage < 8) {
        switch ((int)p->State) {
        case 13: d->tex_addr_u[p->Stage] = (int)p->Value; break;
        case 14: d->tex_addr_v[p->Stage] = (int)p->Value; break;
        case 16: d->tex_magf[p->Stage] = (int)p->Value; break;
        case 17: d->tex_minf[p->Stage] = (int)p->Value; break;
        default: break;
        }
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetViewport(HANDLE h, CONST D3DDDIARG_VIEWPORTINFO *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetViewport");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    d->viewport[0] = (INT)p->X;
    d->viewport[1] = (INT)p->Y;
    d->viewport[2] = (INT)p->Width;
    d->viewport[3] = (INT)p->Height;
    return S_OK;
}

static HRESULT APIENTRY umd_SetScissorRect(HANDLE h, CONST RECT *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetScissorRect");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    d->scissor = *p;
    return S_OK;
}

static HRESULT APIENTRY umd_SetStreamSource(HANDLE h,
                                            CONST D3DDDIARG_SETSTREAMSOURCE *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetStreamSource");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    if (p->Stream < 16) {
        d->streams[p->Stream] = umd_res_find(p->hVertexBuffer);
        d->stream_um_base[p->Stream] = NULL;
        d->stream_offset[p->Stream] = p->Offset;
        d->stream_stride[p->Stream] = p->Stride;
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetStreamSourceFreq(HANDLE h, CONST D3DDDIARG_SETSTREAMSOURCEFREQ *p)
{ (void)h; (void)p; UMD_LOG_ONE("SetStreamSourceFreq"); return S_OK; }

static HRESULT APIENTRY umd_SetDepthStencil(HANDLE h, CONST D3DDDIARG_SETDEPTHSTENCIL *p)
{ (void)h; (void)p; UMD_LOG_ONE("SetDepthStencil"); return S_OK; }

static HRESULT APIENTRY umd_SetVertexShaderDecl(HANDLE h, HANDLE sh)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetVertexShaderDecl");
    if (d != NULL) {
        UMD_VS_DECL *decl = (UMD_VS_DECL *)sh;
        d->vdecl = (decl != NULL && decl->Magic == UMD_DECL_MAGIC) ? decl : NULL;
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetVertexShaderFunc(HANDLE h, HANDLE sh)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetVertexShaderFunc");
    if (d != NULL) {
        UMD_VS_FUNC *vs = (UMD_VS_FUNC *)sh;
        d->vs = (vs != NULL && vs->Magic == UMD_VS_MAGIC) ? vs : NULL;
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetVertexShaderConst(HANDLE h, CONST D3DDDIARG_SETVERTEXSHADERCONST *p, CONST VOID *pv)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetVertexShaderConst");
    if (d != NULL && p != NULL && pv != NULL) {
        const float *src = (const float *)pv;
        UINT i, n = p->Count;
        if (n > 256) n = 256;
        for (i = 0; i < n; i++) {
            UINT reg = p->Register + i;
            if (reg < 256) {
                memcpy(d->vs_const[reg], src + i * 4, 16);
            }
        }
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetVertexShaderConstI(HANDLE h, CONST D3DDDIARG_SETVERTEXSHADERCONSTI *p, CONST INT *pv)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetVertexShaderConstI");
    if (d != NULL && p != NULL && pv != NULL) {
        UINT i, n = p->Count;
        if (n > 16) n = 16;
        for (i = 0; i < n; i++) {
            UINT reg = p->Register + i;
            if (reg < 16) {
                memcpy(d->vs_const_i[reg], pv + i * 4, 16);
            }
        }
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetVertexShaderConstB(HANDLE h, CONST D3DDDIARG_SETVERTEXSHADERCONSTB *p, CONST BOOL *pv)
{
    (void)h; (void)p; (void)pv; UMD_LOG_ONE("SetVertexShaderConstB");
    return S_OK;
}

static HRESULT APIENTRY umd_SetPixelShaderConst(HANDLE h, CONST D3DDDIARG_SETPIXELSHADERCONST *p, CONST FLOAT *pv)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetPixelShaderConst");
    if (d != NULL && p != NULL && pv != NULL) {
        UINT i, n = p->Count;
        if (n > 32) n = 32;
        for (i = 0; i < n; i++) {
            UINT reg = p->Register + i;
            if (reg < 32) {
                memcpy(d->ps_const[reg], pv + i * 4, 16);
            }
        }
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetPixelShaderConstI(HANDLE h, CONST D3DDDIARG_SETPIXELSHADERCONSTI *p, CONST INT *pv)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetPixelShaderConstI");
    if (d != NULL && p != NULL && pv != NULL) {
        UINT i, n = p->Count;
        if (n > 16) n = 16;
        for (i = 0; i < n; i++) {
            UINT reg = p->Register + i;
            if (reg < 16) {
                memcpy(d->ps_const_i[reg], pv + i * 4, 16);
            }
        }
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetPixelShaderConstB(HANDLE h, CONST D3DDDIARG_SETPIXELSHADERCONSTB *p, CONST BOOL *pv)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetPixelShaderConstB");
    if (d != NULL && p != NULL && pv != NULL) {
        UINT i, n = p->Count;
        if (n > 16) n = 16;
        for (i = 0; i < n; i++) {
            UINT reg = p->Register + i;
            if (reg < 16) {
                d->ps_const_b[reg] = pv[i] ? 1 : 0;
            }
        }
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetTexture(HANDLE h, UINT stage, HANDLE tex)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetTexture");
    if (d != NULL && stage < 8) {
        d->tex[stage] = umd_res_find(tex);
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetPixelShader(HANDLE h, HANDLE sh)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetPixelShader");
    if (d != NULL) {
        UMD_PS_FUNC *ps = (UMD_PS_FUNC *)sh;
        d->ps = (ps != NULL && ps->Magic == UMD_PS_MAGIC) ? ps : NULL;
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetStreamSourceUm(HANDLE h, CONST D3DDDIARG_SETSTREAMSOURCEUM *p, CONST VOID *pv)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetStreamSourceUm");
    if (d != NULL && p != NULL && p->Stream < 16) {
        d->streams[p->Stream] = NULL;
        d->stream_um_base[p->Stream] = pv;
        d->stream_offset[p->Stream] = 0;
        d->stream_stride[p->Stream] = p->Stride;
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetIndices(HANDLE h, CONST D3DDDIARG_SETINDICES *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetIndices");
    if (d != NULL && p != NULL) {
        d->ib = umd_res_find(p->hIndexBuffer);
        d->ib_stride = p->Stride;
        d->ib_um_base = NULL;
    }
    return S_OK;
}

static HRESULT APIENTRY umd_SetIndicesUm(HANDLE h, UINT size, CONST VOID *pv)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetIndicesUm");
    if (d != NULL) {
        d->ib = NULL;
        d->ib_um_base = pv;
        d->ib_um_size = size;
    }
    return S_OK;
}

static HRESULT APIENTRY umd_DrawPrimitive(HANDLE h, CONST D3DDDIARG_DRAWPRIMITIVE *p, CONST UINT *pf)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    (void)pf;
    UMD_LOG_ONE("DrawPrimitive");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    return umd_draw_core(d, (int)p->PrimitiveType, (int)p->PrimitiveCount,
                         0, 0, (int)p->VStart);
}

static HRESULT APIENTRY umd_DrawIndexedPrimitive(HANDLE h, CONST D3DDDIARG_DRAWINDEXEDPRIMITIVE *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("DrawIndexedPrimitive");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    return umd_draw_core(d, (int)p->PrimitiveType, (int)p->PrimitiveCount,
                         1, (int)p->StartIndex, (int)p->BaseVertexIndex);
}

static HRESULT APIENTRY umd_DrawPrimitive2(HANDLE h, CONST D3DDDIARG_DRAWPRIMITIVE2 *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UINT stride;
    UMD_LOG_ONE("DrawPrimitive2");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    stride = d->stream_stride[0] != 0 ? d->stream_stride[0] : 1;
    return umd_draw_core(d, (int)p->PrimitiveType, (int)p->PrimitiveCount,
                         0, 0, (int)(p->FirstVertexOffset / stride));
}

static HRESULT APIENTRY umd_DrawIndexedPrimitive2(HANDLE h, CONST D3DDDIARG_DRAWINDEXEDPRIMITIVE2 *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UINT stride0;
    UINT istride;
    UMD_LOG_ONE("DrawIndexedPrimitive2");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    stride0 = d->stream_stride[0] != 0 ? d->stream_stride[0] : 1;
    istride = d->ib_stride != 0 ? d->ib_stride : 2;
    return umd_draw_core(d, (int)p->PrimitiveType, (int)p->PrimitiveCount, 1,
                         (int)(p->StartIndexOffset / istride),
                         (int)(p->BaseVertexOffset / (INT)stride0));
}

static UINT umd_bpp_of(ULONG fmt);

#define UMD_DEVICE_MAGIC 0x44554D47u /* 'GMUD' */

static HRESULT APIENTRY umd_DestroyDevice(HANDLE hDevice);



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

UMD_STUB(UpdateWInfo, D3DDDIARG_WINFO)
UMD_STUB(SetTransform, D3DDDIARG_SETTRANSFORM)
UMD_STUB(SetZRange, D3DDDIARG_ZRANGE)


static HRESULT APIENTRY umd_CreatePixelShader(HANDLE h, D3DDDIARG_CREATEPIXELSHADER *p, CONST UINT *code)
{
    UMD_PS_FUNC *ps;
    UINT i;
    UMD_LOG_ONE("CreatePixelShader");
    if (p == NULL || code == NULL) {
        return E_INVALIDARG;
    }
    if (p->CodeSize > 4096) {
        return E_INVALIDARG;
    }
    ps = (UMD_PS_FUNC *)malloc(sizeof(*ps));
    if (ps == NULL) {
        return E_OUTOFMEMORY;
    }
    memset(ps, 0, sizeof(*ps));
    ps->Magic = UMD_PS_MAGIC;
    ps->Count = p->CodeSize / 4u;
    if (ps->Count == 0) ps->Count = 1;
    ps->Code = (UINT *)malloc(ps->Count * 4u);
    if (ps->Code == NULL) {
        free(ps);
        return E_OUTOFMEMORY;
    }
    for (i = 0; i < ps->Count; i++) ps->Code[i] = code[i];
    ps->gen3_valid = gen3_ps_compile(ps->Code, ps->Count, &ps->gen3);
    p->ShaderHandle = (HANDLE)ps;
    {
        char ops[160];
        sw_rast_format_opcodes(ps->Code, (int)ps->Count, ops, (int)sizeof(ops));
        umd_log("CreatePixelShader %p size=%lu ver=%08lx ops=%s",
                (void *)ps, (unsigned long)p->CodeSize,
                ps->Code != NULL ? (unsigned long)ps->Code[0] : 0u, ops);
        if (ps->Count <= 160u) {
            UINT k;
            for (k = 0; k < ps->Count; k += 40u) {
                char tk[420];
                size_t off = 0;
                UINT n;
                tk[0] = 0;
                for (n = 0; n < 40u && k + n < ps->Count; n++) {
                    off += (size_t)snprintf(tk + off, sizeof(tk) - off,
                                            "%08lx ", (unsigned long)ps->Code[k + n]);
                }
                umd_log("  PS tokens[%lu]: %s", (unsigned long)k, tk);
            }
        }
    }
    return S_OK;
}

static HRESULT APIENTRY umd_DeletePixelShader(HANDLE h, HANDLE sh)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_PS_FUNC *ps = (UMD_PS_FUNC *)sh;
    UMD_LOG_ONE("DeletePixelShader");
    if (ps != NULL && ps->Magic == UMD_PS_MAGIC) {
        if (d != NULL && d->ps == ps) d->ps = NULL;
        free(ps->Code);
        ps->Magic = 0;
        free(ps);
    }
    return S_OK;
}

static HRESULT APIENTRY umd_CreateVertexShaderDecl(HANDLE h, D3DDDIARG_CREATEVERTEXSHADERDECL *p, CONST D3DDDIVERTEXELEMENT *e)
{
    UMD_VS_DECL *decl;
    UINT n, i;
    UMD_LOG_ONE("CreateVertexShaderDecl");
    (void)h;
    if (p == NULL) {
        return E_INVALIDARG;
    }
    n = p->NumVertexElements;
    if (n > 32) n = 32;
    decl = (UMD_VS_DECL *)malloc(sizeof(*decl));
    if (decl == NULL) {
        return E_OUTOFMEMORY;
    }
    memset(decl, 0, sizeof(*decl));
    decl->Magic = UMD_DECL_MAGIC;
    decl->Count = n;
    for (i = 0; i < n && e != NULL; i++) {
        decl->Elements[i] = e[i];
    }
    p->ShaderHandle = (HANDLE)decl;
    umd_log("CreateVertexShaderDecl %p num=%lu", (void *)decl, (unsigned long)n);
    return S_OK;
}

static HRESULT APIENTRY umd_CreateVertexShaderFunc(HANDLE h, D3DDDIARG_CREATEVERTEXSHADERFUNC *p, CONST UINT *code)
{
    UMD_VS_FUNC *vs;
    UINT i;
    UMD_LOG_ONE("CreateVertexShaderFunc");
    (void)h;
    if (p == NULL || code == NULL) {
        return E_INVALIDARG;
    }
    if (p->Size > 4096) {
        return E_INVALIDARG;
    }
    vs = (UMD_VS_FUNC *)malloc(sizeof(*vs));
    if (vs == NULL) {
        return E_OUTOFMEMORY;
    }
    memset(vs, 0, sizeof(*vs));
    vs->Magic = UMD_VS_MAGIC;
    vs->Count = p->Size / 4u;
    if (vs->Count == 0) vs->Count = 1;
    vs->Code = (UINT *)malloc(vs->Count * 4u);
    if (vs->Code == NULL) {
        free(vs);
        return E_OUTOFMEMORY;
    }
    for (i = 0; i < vs->Count; i++) vs->Code[i] = code[i];
    p->ShaderHandle = (HANDLE)vs;
    {
        char ops[160];
        sw_rast_format_opcodes(vs->Code, (int)vs->Count, ops, (int)sizeof(ops));
        umd_log("CreateVertexShaderFunc %p size=%lu ver=%08lx ops=%s",
                (void *)vs, (unsigned long)p->Size,
                vs->Code != NULL ? (unsigned long)vs->Code[0] : 0u, ops);
    }
    return S_OK;
}

static HRESULT APIENTRY umd_DeleteVertexShaderDecl(HANDLE h, HANDLE sh)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_VS_DECL *decl = (UMD_VS_DECL *)sh;
    if (decl != NULL && decl->Magic == UMD_DECL_MAGIC) {
        if (d != NULL && d->vdecl == decl) d->vdecl = NULL;
        decl->Magic = 0;
        free(decl);
    }
    return S_OK;
}

static HRESULT APIENTRY umd_DeleteVertexShaderFunc(HANDLE h, HANDLE sh)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_VS_FUNC *vs = (UMD_VS_FUNC *)sh;
    if (vs != NULL && vs->Magic == UMD_VS_MAGIC) {
        if (d != NULL && d->vs == vs) d->vs = NULL;
        free(vs->Code);
        vs->Magic = 0;
        free(vs);
    }
    return S_OK;
}

static HRESULT APIENTRY umd_ValidateDevice(HANDLE h, D3DDDIARG_VALIDATETEXTURESTAGESTATE *p)
{ (void)h; (void)p; UMD_LOG_ONE("ValidateDevice"); return S_OK; }

static void *umd_lock_alloc(UMD_DEVICE *d, UMD_RESOURCE *r)
{
    D3DDDICB_LOCK l;
    if (d == NULL || r == NULL) {
        return NULL;
    }
    /* preview.102: DWM's ring VB/IB and staging textures live in
     * D3DDDIPOOL_SYSTEMMEM memory owned by the runtime (pSurfList[0].pSysMem).
     * There is no WDDM allocation for them - read the system memory directly */
    if (r->sys_mem != NULL) {
        return r->sys_mem;
    }
    if (r->shadow != NULL) {
        r->shadow_dirty = 1;
        return r->shadow;
    }
    if (r->hAllocation == 0 || d->cbs.pfnLockCb == NULL) {
        return NULL;
    }
    memset(&l, 0, sizeof(l));
    l.hAllocation = r->hAllocation;
    l.Flags.LockEntire = 1;
    if (FAILED(d->cbs.pfnLockCb(d->hRTDevice, &l))) {
        umd_log("LockCb failed hAlloc=%x", (unsigned)r->hAllocation);
        return NULL;
    }
    return l.pData;
}

static void umd_unlock_alloc(UMD_DEVICE *d, UMD_RESOURCE *r)
{
    D3DDDICB_UNLOCK u;
    if (d == NULL || r == NULL) {
        return;
    }
    if (r->sys_mem != NULL || r->shadow != NULL || r->hAllocation == 0 ||
        d->cbs.pfnUnlockCb == NULL) {
        return;
    }
    memset(&u, 0, sizeof(u));
    u.NumAllocations = 1;
    u.phAllocations = &r->hAllocation;
    d->cbs.pfnUnlockCb(d->hRTDevice, &u);
}

/* ------------------------------------------------------------------ */
/* preview.118: UMD -> KMD command buffer plumbing                     */
/* ------------------------------------------------------------------ */
static int umd_cmd_do_flush(void *ctx)
{
    UMD_DEVICE *d = (UMD_DEVICE *)ctx;
    D3DDDICB_RENDER r;
    HRESULT hr;

    if (d == NULL || d->cbs.pfnRenderCb == NULL || d->cmd.cmd_used_bytes == 0u) {
        return -1;
    }
    memset(&r, 0, sizeof(r));
    r.CommandLength = d->cmd.cmd_used_bytes;
    r.CommandOffset = 0;
    r.NumAllocations = d->cmd.alloc_used;
    r.NumPatchLocations = d->cmd.patch_used;
    r.hContext = d->cmd.hContext;
    hr = d->cbs.pfnRenderCb(d->hRTDevice, &r);
    if (SUCCEEDED(hr)) {
        d->pCommandBuffer = r.pNewCommandBuffer;
        d->CommandBufferSize = r.NewCommandBufferSize;
        d->pAllocationList = r.pNewAllocationList;
        d->AllocationListSize = r.NewAllocationListSize;
        d->pPatchLocationList = r.pNewPatchLocationList;
        d->PatchLocationListSize = r.NewPatchLocationListSize;
        d->cmd.cmd_buf = (uint8_t *)d->pCommandBuffer;
        d->cmd.cmd_size = d->CommandBufferSize;
        d->cmd.alloc_list = (umd_cmd_alloc_entry *)d->pAllocationList;
        d->cmd.alloc_list_size = d->AllocationListSize;
        d->cmd.patch_list = (umd_cmd_patch_entry *)d->pPatchLocationList;
        d->cmd.patch_list_size = d->PatchLocationListSize;
        return 0;
    }
    umd_log("RenderCb failed hr=0x%lx", (unsigned long)hr);
    return -1;
}

static void umd_cmd_state_init(UMD_DEVICE *d)
{
    if (d == NULL) {
        return;
    }
    memset(&d->cmd, 0, sizeof(d->cmd));
    d->cmd.cmd_buf = (uint8_t *)d->pCommandBuffer;
    d->cmd.cmd_size = d->CommandBufferSize;
    d->cmd.alloc_list = (umd_cmd_alloc_entry *)d->pAllocationList;
    d->cmd.alloc_list_size = d->AllocationListSize;
    d->cmd.patch_list = (umd_cmd_patch_entry *)d->pPatchLocationList;
    d->cmd.patch_list_size = d->PatchLocationListSize;
    d->cmd.hContext = d->hContext;
    d->cmd.hRTDevice = d->hRTDevice;
    d->cmd.flush_cb = umd_cmd_do_flush;
    d->cmd.flush_ctx = d;
    umd_cmd_reset(&d->cmd);
}

/* copy the GPU-side pixels of a gpu_dirty resource back into the shadow
 * (flushes the command buffer first; LockCb waits for the WDDM fence) */
static void umd_res_sync_gpu_to_shadow(UMD_DEVICE *d, UMD_RESOURCE *r)
{
    D3DDDICB_LOCK l;
    D3DDDICB_UNLOCK u;
    D3DKMT_HANDLE ha;
    UINT y;

    if (d == NULL || r == NULL || !r->gpu_dirty) {
        return;
    }
    (void)umd_cmd_flush(&d->cmd);
    if (r->shadow == NULL || r->hAllocation == 0 ||
        d->cbs.pfnLockCb == NULL || d->cbs.pfnUnlockCb == NULL) {
        r->gpu_dirty = 0;
        r->dirty_valid = 0;
        return;
    }
    memset(&l, 0, sizeof(l));
    l.hAllocation = r->hAllocation;
    l.Flags.LockEntire = 1;
    if (SUCCEEDED(d->cbs.pfnLockCb(d->hRTDevice, &l)) && l.pData != NULL) {
        for (y = 0; y < r->Height; y++) {
            memcpy((uint8_t *)r->shadow + (size_t)y * r->Pitch,
                   (const uint8_t *)l.pData + (size_t)y * r->Pitch,
                   (size_t)r->Width * 4u);
        }
        ha = r->hAllocation;
        memset(&u, 0, sizeof(u));
        u.NumAllocations = 1;
        u.phAllocations = &ha;
        d->cbs.pfnUnlockCb(d->hRTDevice, &u);
    }
    r->gpu_dirty = 0;
    r->dirty_valid = 0;
}

/* flush the dirty shadow rectangle into the GPU allocation (before a HW BLT
 * that reads this surface) */
static void umd_res_sync_shadow_to_gpu(UMD_DEVICE *d, UMD_RESOURCE *r)
{
    D3DDDICB_LOCK l;
    D3DDDICB_UNLOCK u;
    D3DKMT_HANDLE ha;
    int y;

    if (d == NULL || r == NULL || !r->dirty_valid || r->shadow == NULL ||
        r->hAllocation == 0 || d->cbs.pfnLockCb == NULL ||
        d->cbs.pfnUnlockCb == NULL) {
        return;
    }
    if (r->dirty_r <= r->dirty_l || r->dirty_b <= r->dirty_t) {
        r->dirty_valid = 0;
        return;
    }
    memset(&l, 0, sizeof(l));
    l.hAllocation = r->hAllocation;
    l.Flags.LockEntire = 1;
    if (SUCCEEDED(d->cbs.pfnLockCb(d->hRTDevice, &l)) && l.pData != NULL) {
        for (y = (int)r->dirty_t; y < (int)r->dirty_b; y++) {
            memcpy((uint8_t *)l.pData + (size_t)y * r->Pitch +
                       (size_t)r->dirty_l * 4u,
                   (const uint8_t *)r->shadow + (size_t)y * r->Pitch +
                       (size_t)r->dirty_l * 4u,
                   (size_t)(r->dirty_r - r->dirty_l) * 4u);
        }
        ha = r->hAllocation;
        memset(&u, 0, sizeof(u));
        u.NumAllocations = 1;
        u.phAllocations = &ha;
        d->cbs.pfnUnlockCb(d->hRTDevice, &u);
    }
    r->dirty_valid = 0;
    r->shadow_dirty = 0;
}

static int umd_res_hw_blt_ok(UMD_DEVICE *d, UMD_RESOURCE *r)
{
    return d != NULL && r != NULL && d->hContext != NULL &&
           d->cbs.pfnRenderCb != NULL && d->cmd.cmd_buf != NULL &&
           (r->pool == 2 || r->pool == 3) && r->hAllocation != 0 &&
           (r->Format == 21 || r->Format == 22) && r->Pitch > 0 &&
           r->Pitch <= 0xFFFF && (r->Pitch & 3) == 0 && !r->cpu_used;
}

static int umd_addr_mode(int v)
{
    /* D3DTADDRESS: WRAP=1 MIRROR=2 CLAMP=3 BORDER=4 MIRRORONCE=5 */
    switch (v) {
    case 1: return 0;
    case 2: return 1;
    case 3: return 2;
    case 4: return 3;
    case 5: return 4;
    default: return 0;
    }
}

static void umd_sw_build(UMD_DEVICE *d, sw_rast_context *c)
{
    int i;
    memset(c, 0, sizeof(*c));
    c->vp_x = d->viewport[0];
    c->vp_y = d->viewport[1];
    c->vp_w = d->viewport[2];
    c->vp_h = d->viewport[3];
    c->scissor_enable = d->rs_scissor_enable ? 1 : 0;
    c->sc_left = d->scissor.left;
    c->sc_top = d->scissor.top;
    c->sc_right = d->scissor.right;
    c->sc_bottom = d->scissor.bottom;
    c->blend_enable = d->rs_alpha_blend ? 1 : 0;
    c->src_blend = (int)d->rs_src_blend;
    c->dest_blend = (int)d->rs_dest_blend;
    c->blend_op = (int)d->rs_blend_op;
    c->separate_alpha = d->rs_sep_alpha ? 1 : 0;
    c->src_blend_alpha = (int)d->rs_src_blend_a;
    c->dest_blend_alpha = (int)d->rs_dest_blend_a;
    c->blend_op_alpha = (int)d->rs_blend_op_a;
    c->blend_factor = d->rs_blend_factor;
    c->color_write_enable = (int)d->rs_color_write_enable;
    if (d->vs != NULL) {
        UMD_VS_FUNC *vs = (UMD_VS_FUNC *)d->vs;
        if (vs->Magic == UMD_VS_MAGIC && vs->Code != NULL) {
            c->vs_code = vs->Code;
            c->vs_len = (int)vs->Count;
        }
    }
    if (d->ps != NULL) {
        UMD_PS_FUNC *ps = (UMD_PS_FUNC *)d->ps;
        if (ps->Magic == UMD_PS_MAGIC && ps->Code != NULL) {
            c->ps_code = ps->Code;
            c->ps_len = (int)ps->Count;
        }
    }
    memcpy(c->vs_const, d->vs_const, sizeof(c->vs_const));
    memcpy(c->ps_const, d->ps_const, sizeof(c->ps_const));
    memcpy(c->vs_const_i, d->vs_const_i, sizeof(c->vs_const_i));
    memcpy(c->ps_const_i, d->ps_const_i, sizeof(c->ps_const_i));
    memcpy(c->ps_const_b, d->ps_const_b, sizeof(c->ps_const_b));
    if (d->vdecl != NULL) {
        UMD_VS_DECL *decl = (UMD_VS_DECL *)d->vdecl;
        int n;
        if (decl->Magic == UMD_DECL_MAGIC) {
            n = (int)decl->Count;
            if (n > SW_RAST_MAX_ELEMENTS) n = SW_RAST_MAX_ELEMENTS;
            for (i = 0; i < n; i++) {
                c->elements[i].stream = decl->Elements[i].Stream;
                c->elements[i].offset = decl->Elements[i].Offset;
                c->elements[i].type = decl->Elements[i].Type;
                c->elements[i].usage = decl->Elements[i].Usage;
                c->elements[i].usage_index = decl->Elements[i].UsageIndex;
            }
            c->element_count = n;
        }
    }
}

static int umd_hw3d_try(UMD_DEVICE *d, sw_rast_context *c, int ptype,
                        int pcount, int use_indices, const UINT *idx,
                        int start_index, int base_vertex)
{
    UMD_RESOURCE *rt = d->rt != NULL ? d->rt : d->primary;
    gen3_ps_program ff;
    const gen3_ps_program *ps = NULL;
    umd_3d_draw dr;
    umd_3d_vertex *verts;
    uint32_t i, k, n;
    int rc;

    if (!d->hw3d_enabled || d->hContext == NULL || ptype != 4) {
        umd_log("hw3d: skip basic en=%d ctx=%p ptype=%d prims=%d",
                (int)d->hw3d_enabled, d->hContext, ptype, pcount);
        return 0;
    }
    if (d->rs_z_enable || d->rs_alpha_test || d->rs_stencil_enable ||
        d->rs_sep_alpha) {
        umd_log("hw3d: skip state z=%u st=%u at=%u sep=%u",
                (unsigned)d->rs_z_enable, (unsigned)d->rs_stencil_enable,
                (unsigned)d->rs_alpha_test, (unsigned)d->rs_sep_alpha);
        return 0;
    }
    if (d->ps != NULL) {
        UMD_PS_FUNC *p = (UMD_PS_FUNC *)d->ps;
        if (p->Magic != UMD_PS_MAGIC || !p->gen3_valid) {
            umd_log("hw3d: skip ps ptr=%p magic=0x%x valid=%d tcmask=0x%x",
                    d->ps, (unsigned)p->Magic, p->gen3_valid,
                    (unsigned)p->gen3.texcoord_mask);
            return 0;
        }
        ps = &p->gen3;
    } else {
        if (!gen3_ps_build_ff_diffuse(&ff)) {
            return 0;
        }
        ps = &ff;
    }
    if (rt == NULL || rt->hAllocation == 0 ||
        !(rt->pool == 2 || rt->pool == 3) ||
        !(rt->Format == 21 || rt->Format == 22) || rt->Pitch == 0 ||
        rt->Pitch > 0x3FFCu || (rt->Pitch & 3u) != 0u) {
        umd_log("hw3d: skip rt ptr=%p hAlloc=0x%x pool=%u fmt=%u pitch=%u",
                rt, rt ? (unsigned)rt->hAllocation : 0u,
                rt ? (unsigned)rt->pool : 0u, rt ? (unsigned)rt->Format : 0u,
                rt ? (unsigned)rt->Pitch : 0u);
        return 0;
    }
    if (ps->texcoord_mask & ~0xFu) {
        umd_log("hw3d: skip tcmask 0x%x", (unsigned)ps->texcoord_mask);
        return 0;
    }
    for (i = 0; i < 8u; i++) {
        if ((ps->sampler_mask & (1u << i)) != 0u) {
            UMD_RESOURCE *t = d->tex[i];
            if (t == NULL || t->hAllocation == 0 ||
                !(t->pool == 2 || t->pool == 3) ||
                !(t->Format == 21 || t->Format == 22) ||
                t->Width == 0 || t->Height == 0 || t->Width > 2048 ||
                t->Height > 2048 || t->Pitch == 0 || t->Pitch > 0x3FFCu ||
                (t->Pitch & 3u) != 0u) {
                umd_log("hw3d: skip tex[%d] ptr=%p hAlloc=0x%x pool=%u fmt=%u %ux%u pitch=%u",
                        (int)i, t, t ? (unsigned)t->hAllocation : 0u,
                        t ? (unsigned)t->pool : 0u,
                        t ? (unsigned)t->Format : 0u,
                        t ? (unsigned)t->Width : 0u,
                        t ? (unsigned)t->Height : 0u,
                        t ? (unsigned)t->Pitch : 0u);
                return 0;
            }
        }
    }
    n = (uint32_t)pcount * 3u;
    if (n == 0u || n > 65536u) {
        return 0;
    }
    verts = (umd_3d_vertex *)malloc(n * sizeof(*verts));
    if (verts == NULL) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        float pos[4], d0[4], d1[4], t[8][4];
        int vtx;

        if (use_indices && idx != NULL) {
            vtx = (int)idx[i] + start_index + base_vertex;
        } else {
            vtx = start_index + base_vertex + (int)i;
        }
        if (sw_rast_vertex_eval(c, vtx, pos, d0, d1, t) != 0) {
            free(verts);
            return 0;
        }
        {
            /* preview.124: D3DCOLOR is 0xAARRGGBB; POSITIONT vertices are
             * screen-space (D3D9 half-pixel offset -> +0.5 for Gen3) */
            uint32_t r = (uint32_t)(d0[0] * 255.0f + 0.5f);
            uint32_t g = (uint32_t)(d0[1] * 255.0f + 0.5f);
            uint32_t b = (uint32_t)(d0[2] * 255.0f + 0.5f);
            uint32_t a = (uint32_t)(d0[3] * 255.0f + 0.5f);

            if (r > 255u) r = 255u;
            if (g > 255u) g = 255u;
            if (b > 255u) b = 255u;
            if (a > 255u) a = 255u;
            if (sw_rast_decl_is_positiont(c)) {
                verts[i].x = pos[0] + 0.5f;
                verts[i].y = pos[1] + 0.5f;
                verts[i].z = pos[2];
            } else {
                float iw = (pos[3] != 0.0f) ? pos[3] : 1.0f;
                verts[i].x = (float)c->vp_x + (pos[0] / iw * 0.5f + 0.5f) *
                                                 (float)c->vp_w;
                verts[i].y = (float)c->vp_y + (0.5f - pos[1] / iw * 0.5f) *
                                                 (float)c->vp_h;
                verts[i].z = pos[2] / iw;
            }
            verts[i].diffuse = (a << 24) | (r << 16) | (g << 8) | b;
            for (k = 0; k < 4u; k++) {
                verts[i].u[k] = t[k][0];
                verts[i].v[k] = t[k][1];
            }
        }
    }
    memset(&dr, 0, sizeof(dr));
    dr.hRt = rt->hAllocation;
    dr.rt_w = rt->Width;
    dr.rt_h = rt->Height;
    dr.rt_pitch = rt->Pitch;
    for (i = 0; i < 8u; i++) {
        if ((ps->sampler_mask & (1u << i)) != 0u) {
            UMD_RESOURCE *t = d->tex[i];
            dr.tex[i].hAlloc = t->hAllocation;
            dr.tex[i].width = t->Width;
            dr.tex[i].height = t->Height;
            dr.tex[i].pitch = t->Pitch;
            dr.tex[i].mag_filter = (uint32_t)d->tex_magf[i];
            dr.tex[i].min_filter = (uint32_t)d->tex_minf[i];
            dr.tex[i].addr_u = (uint32_t)d->tex_addr_u[i];
            dr.tex[i].addr_v = (uint32_t)d->tex_addr_v[i];
        }
    }
    dr.ps = ps;
    dr.ps_consts = d->ps_const;
    dr.blend_enable = d->rs_alpha_blend ? 1 : 0;
    dr.src_blend = d->rs_src_blend;
    dr.dest_blend = d->rs_dest_blend;
    dr.blend_op = d->rs_blend_op ? d->rs_blend_op : 1u;
    dr.blend_factor = d->rs_blend_factor;
    dr.scissor_enable = d->rs_scissor_enable ? 1 : 0;
    dr.sc_xmin = (uint32_t)(d->scissor.left < 0 ? 0 : d->scissor.left);
    dr.sc_ymin = (uint32_t)(d->scissor.top < 0 ? 0 : d->scissor.top);
    dr.sc_xmax = (uint32_t)(d->scissor.right < 0 ? 0 : d->scissor.right);
    dr.sc_ymax = (uint32_t)(d->scissor.bottom < 0 ? 0 : d->scissor.bottom);
    dr.verts = verts;
    dr.num_tris = (uint32_t)pcount;
    if (rt->dirty_valid) {
        umd_res_sync_shadow_to_gpu(d, rt);
    }
    for (i = 0; i < 8u; i++) {
        if ((ps->sampler_mask & (1u << i)) != 0u && d->tex[i] != NULL &&
            d->tex[i]->dirty_valid) {
            umd_res_sync_shadow_to_gpu(d, d->tex[i]);
        }
    }
    rc = umd_3d_emit_draw(&d->cmd, &dr);
    free(verts);
    if (rc != 1) {
        umd_log("hw3d: skip emit blend=%u(%u,%u,op=%u) sc=%u[%d,%d,%d,%d] ps_insns=%u",
                (unsigned)d->rs_alpha_blend, (unsigned)d->rs_src_blend,
                (unsigned)d->rs_dest_blend, (unsigned)d->rs_blend_op,
                (unsigned)d->rs_scissor_enable, (int)d->scissor.left,
                (int)d->scissor.top, (int)d->scissor.right,
                (int)d->scissor.bottom, (unsigned)ps->num_insns);
        return 0;
    }
    umd_log("hw3d: OK tris=%d ps_insns=%u smask=0x%x cmask=0x%x blend=%u",
            pcount, (unsigned)ps->num_insns, (unsigned)ps->sampler_mask,
            (unsigned)ps->const_mask, (unsigned)d->rs_alpha_blend);
    rt->gpu_dirty = 1;
    return 1;
}

static HRESULT umd_draw_core(UMD_DEVICE *d, int ptype, int pcount,
                             int use_indices, int start_index, int base_vertex)
{
    sw_rast_context ctx;
    UMD_RESOURCE *rt;
    void *rt_data = NULL;
    void *tex_data[8];
    void *stream_locked[16];
    void *ib_locked = NULL;
    UINT *idx = NULL;
    DWORD t0;
    DWORD dt;
    int i;
    int nverts;
    int ps_class;

    if (d == NULL || pcount <= 0) {
        return S_OK;
    }
    if (ptype == 4) {
        nverts = pcount * 3;
    } else if (ptype == 5 || ptype == 6) {
        nverts = pcount + 2;
    } else {
        nverts = 0;
    }
    if (nverts <= 0 || nverts > 65536) {
        return S_OK;
    }
    rt = d->rt != NULL ? d->rt : d->primary;
    if (rt == NULL || rt->Width == 0 || rt->Height == 0) {
        umd_log("draw: no RT");
        return S_OK;
    }
    memset(tex_data, 0, sizeof(tex_data));
    memset(stream_locked, 0, sizeof(stream_locked));
    umd_sw_build(d, &ctx);
    ctx.rt_width = (int)rt->Width;
    ctx.rt_height = (int)rt->Height;
    ctx.rt_pitch = (int)rt->Pitch;
    ctx.rt_format = (int)rt->Format;
    if (ctx.vp_w <= 0 || ctx.vp_h <= 0) {
        ctx.vp_x = 0;
        ctx.vp_y = 0;
        ctx.vp_w = (int)rt->Width;
        ctx.vp_h = (int)rt->Height;
    }
    for (i = 0; i < 16; i++) {
        UMD_RESOURCE *s = d->streams[i];
        if (s != NULL) {
            stream_locked[i] = umd_lock_alloc(d, s);
            if (stream_locked[i] != NULL) {
                ctx.streams[i].base = (const uint8_t *)stream_locked[i] +
                                      d->stream_offset[i];
                ctx.streams[i].stride = (int)d->stream_stride[i];
            }
        } else if (d->stream_um_base[i] != NULL) {
            ctx.streams[i].base = (const uint8_t *)d->stream_um_base[i];
            ctx.streams[i].stride = (int)d->stream_stride[i];
        }
    }
    if (use_indices) {
        const uint8_t *ibp = NULL;
        if (d->ib != NULL) {
            ib_locked = umd_lock_alloc(d, d->ib);
            ibp = (const uint8_t *)ib_locked;
        } else if (d->ib_um_base != NULL) {
            ibp = (const uint8_t *)d->ib_um_base;
        }
        if (ibp == NULL) {
            umd_log("draw: no IB");
            goto done;
        }
        idx = (UINT *)malloc((size_t)nverts * sizeof(UINT));
        if (idx == NULL) {
            goto done;
        }
        if (d->ib_stride == 4) {
            const UINT *src = (const UINT *)ibp + start_index;
            for (i = 0; i < nverts; i++) {
                idx[i] = src[i];
            }
        } else {
            const USHORT *src = (const USHORT *)ibp + start_index;
            for (i = 0; i < nverts; i++) {
                idx[i] = src[i];
            }
        }
    }
    /* preview.124: try the hardware 3D path BEFORE any rt/tex lock or
     * cpu_used flag (the vertex buffers are locked, rt/tex are not) */
    if (umd_hw3d_try(d, &ctx, ptype, pcount, use_indices, idx, start_index,
                     base_vertex)) {
        goto done;
    }
    /* ---- CPU fallback: lock rt + textures for sw_rast ---- */
    if (rt->gpu_dirty) {
        umd_res_sync_gpu_to_shadow(d, rt);
    }
    rt->cpu_used = 1;
    rt_data = umd_lock_alloc(d, rt);
    if (rt_data == NULL) {
        goto done;
    }
    ctx.rt = (uint8_t *)rt_data;
    for (i = 0; i < 8; i++) {
        UMD_RESOURCE *t = d->tex[i];
        if (t != NULL) {
            if (t->gpu_dirty) {
                umd_res_sync_gpu_to_shadow(d, t);
            }
            t->cpu_used = 1;
            tex_data[i] = umd_lock_alloc(d, t);
            if (tex_data[i] != NULL) {
                ctx.tex[i].data = (const uint8_t *)tex_data[i];
                ctx.tex[i].width = (int)t->Width;
                ctx.tex[i].height = (int)t->Height;
                ctx.tex[i].pitch = (int)t->Pitch;
                ctx.tex[i].format = (int)t->Format;
                ctx.tex[i].addr_u = umd_addr_mode(d->tex_addr_u[i]);
                ctx.tex[i].addr_v = umd_addr_mode(d->tex_addr_v[i]);
                ctx.tex[i].min_filter = d->tex_minf[i] >= 2 ? 1 : 0;
                ctx.tex[i].mag_filter = d->tex_magf[i] >= 2 ? 1 : 0;
            }
        }
    }
    ps_class = sw_rast_ps_classify(ctx.ps_code, ctx.ps_len);
    t0 = GetTickCount();
    sw_rast_draw(&ctx, ptype, pcount, idx, base_vertex);
    dt = GetTickCount() - t0;
    d->frame_draw_ms += dt;
    d->frame_draw_cnt++;
    if (ctx.bbox_x1 > ctx.bbox_x0 && ctx.bbox_y1 > ctx.bbox_y0) {
        umd_res_mark_dirty(rt, ctx.bbox_x0, ctx.bbox_y0, ctx.bbox_x1,
                           ctx.bbox_y1);
    }
    d->draw_count++;
    d->draw_ms_accum += dt;
    if (d->draw_count <= 10) {
        umd_log("draw#%lu type=%d prims=%d idx=%d vstart=%d rt=%ux%u ps=%d vslen=%d pslen=%d vp=%d,%d,%d,%d sc=%d[%ld,%ld,%ld,%ld] blend=%u(0x%x,0x%x) ms=%lu",
                (unsigned long)d->draw_count, ptype, pcount, use_indices,
                base_vertex, (unsigned)rt->Width, (unsigned)rt->Height,
                ps_class, ctx.vs_len, ctx.ps_len, ctx.vp_x, ctx.vp_y,
                ctx.vp_w, ctx.vp_h, ctx.scissor_enable,
                (long)ctx.sc_left, (long)ctx.sc_top, (long)ctx.sc_right,
                (long)ctx.sc_bottom, (unsigned)ctx.blend_enable,
                (unsigned)ctx.src_blend, (unsigned)ctx.dest_blend,
                (unsigned long)dt);
        umd_log("  stats: pixels=%lu tris=%lu fast=%lu",
                (unsigned long)ctx.stat_pixels,
                (unsigned long)ctx.stat_triangles,
                (unsigned long)ctx.stat_fast);
        if (d->draw_count <= 3) {
            int dbg, el, st;
            for (el = 0; el < ctx.element_count && el < 8; el++) {
                umd_log("  decl[%d] st=%d off=%u type=%u usage=%u uidx=%u",
                        el, ctx.elements[el].stream, ctx.elements[el].offset,
                        ctx.elements[el].type, ctx.elements[el].usage,
                        ctx.elements[el].usage_index);
            }
            for (st = 0; st < 4; st++) {
                umd_log("  stream[%d] res=%p off=%u stride=%u ptr=%p",
                        st, (void *)d->streams[st],
                        (unsigned)d->stream_offset[st],
                        (unsigned)d->stream_stride[st],
                        (void *)ctx.streams[st].base);
            }
            if (ctx.streams[0].base != NULL) {
                const float *f = (const float *)(ctx.streams[0].base +
                                                 (size_t)base_vertex *
                                                 (size_t)ctx.streams[0].stride);
                umd_log("  vb0: %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f",
                        f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7],
                        f[8], f[9], f[10], f[11]);
            }
        }
        if (ctx.stat_triangles == 0) {
            int dbg;
            for (dbg = 0; dbg < 3; dbg++) {
                float pos[4], t0[4], vin[4][4];
                sw_rast_debug_vertex(&ctx, base_vertex + dbg, pos, t0, vin);
                umd_log("  vtx%d oPos=%.3f,%.3f,%.3f,%.3f t0=%.3f,%.3f in0=%.3f,%.3f,%.3f,%.3f in1=%.3f,%.3f,%.3f,%.3f",
                        dbg, pos[0], pos[1], pos[2], pos[3], t0[0], t0[1],
                        vin[0][0], vin[0][1], vin[0][2], vin[0][3],
                        vin[1][0], vin[1][1], vin[1][2], vin[1][3]);
            }
        }
    } else if ((d->draw_count % 300u) == 0u || dt > 100u) {
        umd_log("draws=%lu acc_ms=%lu last_ms=%lu px=%lu tris=%lu",
                (unsigned long)d->draw_count,
                (unsigned long)d->draw_ms_accum, (unsigned long)dt,
                (unsigned long)ctx.stat_pixels, (unsigned long)ctx.stat_triangles);
    }
done:
    if (idx != NULL) {
        free(idx);
    }
    for (i = 0; i < 16; i++) {
        if (stream_locked[i] != NULL && d->streams[i] != NULL) {
            umd_unlock_alloc(d, d->streams[i]);
        }
    }
    for (i = 0; i < 8; i++) {
        if (tex_data[i] != NULL && d->tex[i] != NULL) {
            umd_unlock_alloc(d, d->tex[i]);
        }
    }
    if (ib_locked != NULL && d->ib != NULL) {
        umd_unlock_alloc(d, d->ib);
    }
    umd_unlock_alloc(d, rt);
    return S_OK;
}

static HRESULT APIENTRY umd_Lock(HANDLE h, D3DDDIARG_LOCK *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *r;
    void *data;

    UMD_LOG_ONE("Lock");
    if (d == NULL || p == NULL) {
        umd_log_fail("Lock", E_INVALIDARG);
        return E_INVALIDARG;
    }
    r = umd_res_find(p->hResource);
    if (r == NULL) {
        umd_log("Lock FAILED hr=0x%lx res=%p", (unsigned long)E_INVALIDARG,
                (void *)p->hResource);
        return E_INVALIDARG;
    }
    /* preview.118: the app is about to read/write the surface - wait for the
     * GPU and bring the shadow copy up to date first */
    if (r->gpu_dirty) {
        umd_res_sync_gpu_to_shadow(d, r);
    }
    if (r->sys_mem != NULL || p->Flags.NotifyOnly) {
        data = r->sys_mem; /* runtime-owned memory, no LockCb */
    } else if (r->shadow != NULL) {
        data = r->shadow;  /* cached RAM copy, no LockCb */
        r->shadow_dirty = 1;
    } else {
        data = umd_lock_alloc(d, r);
        if (data == NULL) {
            umd_log("Lock FAILED hr=0x%lx res=%p", (unsigned long)E_FAIL,
                    (void *)p->hResource);
            return E_FAIL;
        }
    }
    {
        /* preview.101: the runtime locks sub-ranges of ring vertex buffers
         * and sub-rects of textures - honour Range/Area/Box offsets */
        UINT bpp = umd_bpp_of(r->Format);
        if (p->Flags.RangeValid) {
            data = (BYTE *)data + p->Range.Offset;
        } else if (p->Flags.AreaValid) {
            data = (BYTE *)data + (SIZE_T)p->Area.top * (SIZE_T)r->Pitch +
                   (SIZE_T)p->Area.left * (SIZE_T)bpp;
        } else if (p->Flags.BoxValid) {
            data = (BYTE *)data + (SIZE_T)p->Box.Top * (SIZE_T)r->Pitch +
                   (SIZE_T)p->Box.Left * (SIZE_T)bpp;
        }
    }
    p->pSurfData = data;
    p->Pitch = r->Pitch;
    p->SlicePitch = r->Pitch * r->Height;
    if (r->shadow != NULL) {
        if (p->Flags.AreaValid) {
            umd_res_mark_dirty(r, p->Area.left, p->Area.top, p->Area.right,
                               p->Area.bottom);
        } else if (p->Flags.BoxValid) {
            umd_res_mark_dirty(r, p->Box.Left, p->Box.Top, p->Box.Right,
                               p->Box.Bottom);
        } else if (r->shadow != NULL) {
            umd_res_mark_dirty(r, 0, 0, (int)r->Width, (int)r->Height);
        }
    }
    {
        static ULONG lock_logged;
        if (lock_logged < 10) {
            lock_logged++;
            umd_log("Lock#%lu hRes=%p flags=0x%x range=%u,%u area=%ld,%ld,%ld,%ld data=%p",
                    (unsigned long)lock_logged, (void *)p->hResource,
                    (unsigned)p->Flags.Value, (unsigned)p->Range.Offset,
                    (unsigned)p->Range.Size, (long)p->Area.left,
                    (long)p->Area.top, (long)p->Area.right, (long)p->Area.bottom,
                    data);
        }
    }
    return S_OK;
}

static HRESULT APIENTRY umd_Unlock(HANDLE h, CONST D3DDDIARG_UNLOCK *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *r;

    UMD_LOG_ONE("Unlock");
    if (d == NULL || p == NULL) {
        umd_log_fail("Unlock", E_INVALIDARG);
        return E_INVALIDARG;
    }
    r = umd_res_find(p->hResource);
    if (r != NULL) {
        umd_unlock_alloc(d, r);
    }
    return S_OK;
}

static HRESULT APIENTRY umd_CreateResource(HANDLE h, D3DDDIARG_CREATERESOURCE *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *r;
    D3DDDI_ALLOCATIONINFO ai;
    D3DDDICB_ALLOCATE alloc;
    HRESULT hr;
    UINT w = 0, hgt = 0;

    UMD_LOG_ONE("CreateResource");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    if (p->pSurfList != NULL && p->SurfCount > 0) {
        w = p->pSurfList[0].Width;
        hgt = p->pSurfList[0].Height;
    }
    if (w == 0) {
        w = 1;
    }
    if (hgt == 0) {
        hgt = 1;
    }
    r = umd_res_new();
    if (r == NULL) {
        return E_OUTOFMEMORY;
    }
    r->hRuntimeResource = p->hResource;
    r->Format = p->Format;
    r->Width = w;
    r->Height = hgt;
    r->Pitch = w * 4;
    r->pool = p->Pool;
    if (p->pSurfList != NULL && p->pSurfList[0].pSysMem != NULL) {
        r->sys_mem = (void *)p->pSurfList[0].pSysMem;
        if (p->pSurfList[0].SysMemPitch != 0) {
            r->Pitch = p->pSurfList[0].SysMemPitch;
        }
    }
    r->Usage = p->Flags.RenderTarget ? 1u
             : (p->Flags.Texture ? 2u
             : ((p->Flags.VertexBuffer || p->Flags.IndexBuffer) ? 3u : 4u));
    umd_log("CreateResource %p %ux%u fmt=%lu pool=%u sysmem=%p syspitch=%u flags=0x%x",
            (void *)r, w, hgt, (unsigned long)p->Format, (unsigned)p->Pool,
            r->sys_mem, (unsigned)r->Pitch, (unsigned)p->Flags.Value);
    /* preview.103: D3DDDIPOOL_SYSTEMMEM is 1 (not 3!) */
    if (r->sys_mem == NULL && !(p->Flags.Value & 0x800u /* SharedResource */)) {
        size_t ssz = (size_t)r->Pitch * (size_t)r->Height;
        if (r->Pitch > 0 && r->Height > 0 && ssz <= 16u * 1024u * 1024u) {
            /* preview.112: non-primary GPU resources are overwritten by
             * Blt/Clear/TexBlt before use - malloc instead of calloc */
            if (p->Pool == 2u && !(p->Flags.Value & 0x8000u /* Primary */)) {
                r->shadow = malloc(ssz);
            } else {
                r->shadow = calloc(1, ssz);
            }
            if (r->shadow != NULL) {
                r->dirty_valid = 1;
                r->dirty_l = 0;
                r->dirty_t = 0;
                r->dirty_r = (LONG)r->Width;
                r->dirty_b = (LONG)r->Height;
            }
        }
    }
    if (r->sys_mem != NULL && p->Pool == 1u /* D3DDDIPOOL_SYSTEMMEM */) {
        /* pure system-memory resource owned by the runtime: no WDDM
         * allocation at all (saves aperture and kernel transitions) */
        p->hResource = (HANDLE)r;
        if (p->Flags.Primary) {
            d->primary = r;
        }
        umd_log("CreateResource %p SYSTEM pool usage=%lu pitch=%u", (void *)r,
                (unsigned long)r->Usage, (unsigned)r->Pitch);
        return S_OK;
    }
    memset(&ai, 0, sizeof(ai));
    {
        GMA900_UMD_ALLOC_PRIV2 priv;
        priv.Magic = 0x414C4D55u; /* 'UMLA' */
        priv.Width = w;
        priv.Height = hgt;
        priv.Pitch = r->Pitch;
        priv.Format = p->Format;
        priv.Usage = r->Usage;
        ai.pPrivateDriverData = &priv;
        ai.PrivateDriverDataSize = sizeof(priv);
        ai.VidPnSourceId = p->VidPnSourceId;
        ai.Flags.Primary = p->Flags.Primary ? 1u : 0u;
        memset(&alloc, 0, sizeof(alloc));
        alloc.hResource = p->hResource;
        alloc.NumAllocations = 1;
        alloc.pAllocationInfo = &ai;
        {
            DWORD tc = GetTickCount();
            hr = d->cbs.pfnAllocateCb(d->hRTDevice, &alloc);
            if (d != NULL) {
                d->frame_create_ms += GetTickCount() - tc;
            }
        }
    }
    if (FAILED(hr)) {
        umd_log("CreateResource FAILED hr=0x%lx flags=0x%x %ux%u fmt=%lu",
                (unsigned long)hr, (unsigned)p->Flags.Value, w, hgt,
                (unsigned long)p->Format);
        umd_res_free(r);
        return hr;
    }
    r->hKMResource = alloc.hKMResource;
    r->hAllocation = ai.hAllocation;
    p->hResource = (HANDLE)r;
    if (p->Flags.Primary) {
        d->primary = r;
    }
    umd_log("CreateResource %p %ux%u fmt=%lu usage=%lu flags=0x%x vidpn=%u surfcount=%u hAlloc=%x kmres=%x",
            p->hResource, w, hgt, (unsigned long)p->Format,
            (unsigned long)r->Usage, (unsigned)p->Flags.Value,
            (unsigned)p->VidPnSourceId, (unsigned)p->SurfCount,
            (unsigned)r->hAllocation, (unsigned)r->hKMResource);
    return S_OK;
}

static HRESULT APIENTRY umd_DestroyResource(HANDLE h, HANDLE res)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *r = umd_res_find(res);
    UMD_LOG_ONE("DestroyResource");
    if (d != NULL && r != NULL) {
        if (d->rt == r) {
            d->rt = NULL;
        }
        if (d->primary == r) {
            d->primary = NULL;
        }
        if (r->hAllocation != 0 && d->cbs.pfnDeallocateCb != NULL) {
            D3DDDICB_DEALLOCATE dealloc;
            memset(&dealloc, 0, sizeof(dealloc));
            dealloc.hResource = r->hRuntimeResource;
            d->cbs.pfnDeallocateCb(d->hRTDevice, &dealloc);
        }
        if (r->shadow != NULL) {
            free(r->shadow);
            r->shadow = NULL;
        }
        umd_res_free(r);
    }
    return S_OK;
}

static HRESULT APIENTRY umd_OpenResource(HANDLE h, D3DDDIARG_OPENRESOURCE *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *r;
    D3DDDICB_ALLOCATE alloc;
    D3DDDI_ALLOCATIONINFO ai[8];
    GMA900_UMD_ALLOC_PRIV2 priv;
    HRESULT hr;
    UINT n;
    UINT w = 0, hgt = 0, pitch = 0, fmt = 0, usage = 2;

    UMD_LOG_ONE("OpenResource");
    if (d == NULL || p == NULL) {
        umd_log_fail("OpenResource", E_INVALIDARG);
        return E_INVALIDARG;
    }
    n = p->NumAllocations;
    if (n == 0 || p->pOpenAllocationInfo == NULL) {
        umd_log("OpenResource FAILED hr=0x%lx num=%u", (unsigned long)E_INVALIDARG,
                (unsigned)n);
        return E_INVALIDARG;
    }
    if (n > 8) {
        n = 8;
    }
    r = umd_res_new();
    if (r == NULL) {
        umd_log_fail("OpenResource", E_OUTOFMEMORY);
        return E_OUTOFMEMORY;
    }
    n = 1; /* preview.79: single allocation (level 0) only */
    memset(ai, 0, sizeof(ai));
    ai[0].hAllocation = p->pOpenAllocationInfo[0].hAllocation;
    memset(&alloc, 0, sizeof(alloc));
    alloc.hResource = p->hResource;
    alloc.hKMResource = p->hKMResource;
    alloc.NumAllocations = n;
    alloc.pAllocationInfo = ai;
    if (p->pPrivateDriverData != NULL &&
        p->PrivateDriverDataSize >= sizeof(GMA900_UMD_ALLOC_PRIV2) &&
        *(const UINT *)p->pPrivateDriverData == 0x414C4D55u) {
        const GMA900_UMD_ALLOC_PRIV2 *up =
            (const GMA900_UMD_ALLOC_PRIV2 *)p->pPrivateDriverData;
        w = up->Width;
        hgt = up->Height;
        pitch = up->Pitch;
        fmt = up->Format;
        usage = up->Usage;
    }
    priv.Magic = 0x414C4D55u;
    priv.Width = w;
    priv.Height = hgt;
    priv.Pitch = pitch;
    priv.Format = fmt;
    priv.Usage = usage;
    ai[0].pPrivateDriverData = &priv;
    ai[0].PrivateDriverDataSize = sizeof(priv);
    hr = d->cbs.pfnAllocateCb(d->hRTDevice, &alloc);
    if (FAILED(hr)) {
        umd_log("OpenResource AllocateCb failed hr=0x%lx", (unsigned long)hr);
        umd_res_free(r);
        return hr;
    }
    r->hRuntimeResource = p->hResource;
    r->hKMResource = alloc.hKMResource;
    r->hAllocation = p->pOpenAllocationInfo[0].hAllocation;
    r->Format = (D3DDDIFORMAT)fmt;
    r->Width = w;
    r->Height = hgt;
    r->Pitch = pitch ? pitch : w * 4;
    r->Usage = usage;
    p->hResource = (HANDLE)r;
    return S_OK;
}

static HRESULT APIENTRY umd_Present(HANDLE h, CONST D3DDDIARG_PRESENT *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *src, *dst;
    D3DDDICB_PRESENT pres;

    UMD_LOG_ONE("Present");
    if (d == NULL || p == NULL) {
        umd_log_fail("Present", E_INVALIDARG);
        return E_INVALIDARG;
    }
    src = umd_res_find(p->hSrcResource);
    if (src == NULL) {
        umd_log("Present FAILED hr=0x%lx src=%p", (unsigned long)E_INVALIDARG,
                (void *)p->hSrcResource);
        return E_INVALIDARG;
    }
    dst = umd_res_find(p->hDstResource);
    memset(&pres, 0, sizeof(pres));
    pres.hSrcAllocation = src->hAllocation;
    pres.hDstAllocation = (dst != NULL && src->hAllocation != dst->hAllocation)
                              ? dst->hAllocation
                              : 0;
    pres.hContext = d->hContext;
    {
        DWORD copy_ms = 0, cb_ms = 0;
        int dw = 0, dh = 0;
        DWORD t0 = GetTickCount();
        /* preview.118: submit any pending UMD DMA commands before presenting */
        if (d->cmd.cmd_used_bytes > sizeof(gma900_cmd_hdr)) {
            (void)umd_cmd_flush(&d->cmd);
        }
        if (src->gpu_dirty && !src->dirty_valid) {
            /* the fresh frame is already in the GPU allocation (HW BLT):
             * do not overwrite it with the stale shadow copy */
        } else if (src->shadow != NULL && src->hAllocation != 0 &&
            d->cbs.pfnLockCb != NULL && d->cbs.pfnUnlockCb != NULL) {
            if (src->dirty_valid && src->dirty_r > src->dirty_l &&
                src->dirty_b > src->dirty_t) {
                /* preview.111: flush only the dirty rectangle into the WDDM
                 * allocation (full-screen memcpy only when something was
                 * drawn across the whole surface) */
                D3DDDICB_LOCK l;
                D3DDDICB_UNLOCK u;
                D3DKMT_HANDLE ha = src->hAllocation;
                int l0 = (int)src->dirty_l, t0r = (int)src->dirty_t;
                int r0 = (int)src->dirty_r, b0 = (int)src->dirty_b;
                memset(&l, 0, sizeof(l));
                l.hAllocation = src->hAllocation;
                l.Flags.LockEntire = 1;
                if (SUCCEEDED(d->cbs.pfnLockCb(d->hRTDevice, &l)) &&
                    l.pData != NULL) {
                    int y2;
                    for (y2 = t0r; y2 < b0; y2++) {
                        const uint8_t *sp = (const uint8_t *)src->shadow +
                            (size_t)y2 * src->Pitch + (size_t)l0 * 4u;
                        uint8_t *dp = (uint8_t *)l.pData +
                            (size_t)y2 * src->Pitch + (size_t)l0 * 4u;
                        memcpy(dp, sp, (size_t)(r0 - l0) * 4u);
                    }
                    memset(&u, 0, sizeof(u));
                    u.NumAllocations = 1;
                    u.phAllocations = &ha;
                    d->cbs.pfnUnlockCb(d->hRTDevice, &u);
                }
                dw = r0 - l0;
                dh = b0 - t0r;
                src->shadow_dirty = 0;
                src->dirty_valid = 0;
            } else if (!src->dirty_valid) {
                /* nothing was drawn into this buffer since the last present */
            }
        }
        copy_ms = GetTickCount() - t0;
        {
            DWORD tb = GetTickCount();
            HRESULT phr = d->cbs.pfnPresentCb(d->hRTDevice, &pres);
            cb_ms = GetTickCount() - tb;
            umd_log("Present flags=0x%x flipInt=%u srcAlloc=%x dstAlloc=%x hr=0x%lx copy_ms=%lu cb_ms=%lu dirty=%dx%d frame(draw=%lu/%lu blt=%lu/%lu texblt=%lu create=%lu)",
                    (unsigned)p->Flags.Value, (unsigned)p->FlipInterval,
                    (unsigned)pres.hSrcAllocation, (unsigned)pres.hDstAllocation,
                    (unsigned long)phr, (unsigned long)copy_ms,
                    (unsigned long)cb_ms, dw, dh,
                    (unsigned long)d->frame_draw_ms,
                    (unsigned long)d->frame_draw_cnt,
                    (unsigned long)d->frame_blt_ms,
                    (unsigned long)d->frame_blt_cnt,
                    (unsigned long)d->frame_texblt_ms,
                    (unsigned long)d->frame_create_ms);
            d->frame_draw_ms = 0; d->frame_blt_ms = 0;
            d->frame_texblt_ms = 0; d->frame_create_ms = 0;
            d->frame_draw_cnt = 0; d->frame_blt_cnt = 0;
            return phr;
        }
    }
}

static void umd_fill(UMD_RESOURCE *r, void *data, int x0, int y0, int x1, int y1,
                     UINT color)
{
    int y;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)r->Width) x1 = (int)r->Width;
    if (y1 > (int)r->Height) y1 = (int)r->Height;
    for (y = y0; y < y1; y++) {
        UINT *line = (UINT *)((PUCHAR)data + (UINT)y * r->Pitch);
        int x;
        for (x = x0; x < x1; x++) {
            line[x] = color;
        }
    }
}

static HRESULT APIENTRY umd_Clear(HANDLE h, CONST D3DDDIARG_CLEAR *p,
                                  UINT rect_count, CONST RECT *rects)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *rt;
    void *data;
    UINT i;

    UMD_LOG_ONE("Clear");
    if (d == NULL || p == NULL) {
        umd_log_fail("Clear", E_INVALIDARG);
        return E_INVALIDARG;
    }
    if ((p->Flags & 1u /* D3DCLEAR_TARGET */) == 0) {
        return S_OK;
    }
    rt = d->rt != NULL ? d->rt : d->primary;
    if (rt == NULL) {
        return S_OK;
    }
    if ((p->Flags & 0x0Eu) == 0u && d->hw3d_enabled != 0 &&
        umd_res_hw_blt_ok(d, rt)) {
        int rc = 0;
        if (rt->dirty_valid) {
            umd_res_sync_shadow_to_gpu(d, rt);
        }
        if (rect_count == 0 || rects == NULL) {
            rc = umd_cmd_emit_color_blt(&d->cmd, (uint32_t)rt->hAllocation,
                                        rt->Pitch, 0, 0, (int)rt->Width,
                                        (int)rt->Height, p->FillColor);
        } else {
            rc = 1;
            for (i = 0; i < rect_count && rc > 0; i++) {
                int x1 = rects[i].left, y1 = rects[i].top;
                int x2 = rects[i].right, y2 = rects[i].bottom;
                if (x1 < 0) x1 = 0;
                if (y1 < 0) y1 = 0;
                if (x2 > (int)rt->Width) x2 = (int)rt->Width;
                if (y2 > (int)rt->Height) y2 = (int)rt->Height;
                if (x2 > x1 && y2 > y1) {
                    rc = umd_cmd_emit_color_blt(
                        &d->cmd, (uint32_t)rt->hAllocation, rt->Pitch, x1, y1,
                        x2, y2, p->FillColor);
                }
            }
        }
        if (rc > 0) {
            rt->gpu_dirty = 1;
            return S_OK;
        }
    }
    if (rt->gpu_dirty) {
        umd_res_sync_gpu_to_shadow(d, rt);
    }
    data = umd_lock_alloc(d, rt);
    if (data == NULL) {
        umd_log_fail("Clear", E_FAIL);
        return E_FAIL;
    }
    if (rect_count == 0 || rects == NULL) {
        umd_fill(rt, data, 0, 0, (int)rt->Width, (int)rt->Height, p->FillColor);
        umd_res_mark_dirty(rt, 0, 0, (int)rt->Width, (int)rt->Height);
    } else {
        for (i = 0; i < rect_count; i++) {
            umd_fill(rt, data, rects[i].left, rects[i].top, rects[i].right,
                     rects[i].bottom, p->FillColor);
            umd_res_mark_dirty(rt, rects[i].left, rects[i].top,
                               rects[i].right, rects[i].bottom);
        }
    }
    umd_unlock_alloc(d, rt);
    return S_OK;
}

static HRESULT APIENTRY umd_ColorFill(HANDLE h, CONST D3DDDIARG_COLORFILL *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *r;
    void *data;

    UMD_LOG_ONE("ColorFill");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    r = umd_res_find(p->hResource);
    if (r == NULL) {
        return E_INVALIDARG;
    }
    /* preview.118: HW XY_COLOR_BLT when the resource is a GPU-visible 32bpp
     * surface that the CPU rasterizer has not touched */
    if (umd_res_hw_blt_ok(d, r)) {
        int x1 = (int)p->DstRect.left, y1 = (int)p->DstRect.top;
        int x2 = (int)p->DstRect.right, y2 = (int)p->DstRect.bottom;
        if (x1 < 0) x1 = 0;
        if (y1 < 0) y1 = 0;
        if (x2 > (int)r->Width) x2 = (int)r->Width;
        if (y2 > (int)r->Height) y2 = (int)r->Height;
        if (x2 > x1 && y2 > y1) {
            if (r->dirty_valid) {
                umd_res_sync_shadow_to_gpu(d, r);
            }
            if (umd_cmd_emit_color_blt(&d->cmd, (uint32_t)r->hAllocation,
                                       r->Pitch, x1, y1, x2, y2, p->Color) > 0) {
                r->gpu_dirty = 1;
                return S_OK;
            }
        }
    }
    if (r->gpu_dirty) {
        umd_res_sync_gpu_to_shadow(d, r);
    }
    r->cpu_used = 1;
    data = umd_lock_alloc(d, r);
    if (data == NULL) {
        return E_FAIL;
    }
    umd_fill(r, data, p->DstRect.left, p->DstRect.top, p->DstRect.right,
             p->DstRect.bottom, p->Color);
    umd_res_mark_dirty(r, p->DstRect.left, p->DstRect.top, p->DstRect.right,
                       p->DstRect.bottom);
    umd_unlock_alloc(d, r);
    return S_OK;
}

static HRESULT APIENTRY umd_Blt(HANDLE h, CONST D3DDDIARG_BLT *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *src, *dst;
    void *sd, *dd;
    int dx, dy;
    DWORD t0;

    UMD_LOG_ONE("Blt");
    if (d == NULL || p == NULL) {
        umd_log_fail("Blt", E_INVALIDARG);
        return E_INVALIDARG;
    }
    src = umd_res_find(p->hSrcResource);
    dst = umd_res_find(p->hDstResource);
    if (src == NULL || dst == NULL) {
        umd_log("Blt FAILED hr=0x%lx src=%p dst=%p", (unsigned long)E_INVALIDARG,
                (void *)p->hSrcResource, (void *)p->hDstResource);
        return E_INVALIDARG;
    }
    /* preview.118: HW XY_SRC_COPY_BLT for a 1:1 blit between GPU-visible
     * 32bpp surfaces not touched by the CPU rasterizer */
    if (umd_res_hw_blt_ok(d, src) && umd_res_hw_blt_ok(d, dst)) {
        int sw = (int)(p->SrcRect.right - p->SrcRect.left);
        int sh = (int)(p->SrcRect.bottom - p->SrcRect.top);
        int dw = (int)(p->DstRect.right - p->DstRect.left);
        int dh = (int)(p->DstRect.bottom - p->DstRect.top);
        if (sw > 0 && sh > 0 && sw == dw && sh == dh) {
            if (src->dirty_valid) {
                umd_res_sync_shadow_to_gpu(d, src);
            }
            if (dst->dirty_valid) {
                umd_res_sync_shadow_to_gpu(d, dst);
            }
            if (umd_cmd_emit_src_copy_blt(
                    &d->cmd, (uint32_t)dst->hAllocation, dst->Pitch,
                    (int32_t)p->DstRect.left, (int32_t)p->DstRect.top,
                    (int32_t)p->DstRect.right, (int32_t)p->DstRect.bottom,
                    (uint32_t)src->hAllocation, src->Pitch,
                    (int32_t)p->SrcRect.left, (int32_t)p->SrcRect.top) > 0) {
                dst->gpu_dirty = 1;
                return S_OK;
            }
        }
    }
    if (src->gpu_dirty) {
        umd_res_sync_gpu_to_shadow(d, src);
    }
    if (dst->gpu_dirty) {
        umd_res_sync_gpu_to_shadow(d, dst);
    }
    /* preview.120: only the CPU-written destination becomes shadow-
     * authoritative; the source surface (e.g. a GPU-coloured render target
     * read by GetRenderTargetData) stays eligible for HW BLT (Test D of
     * d3d9_dma_test relies on it). */
    dst->cpu_used = 1;
    sd = umd_lock_alloc(d, src);
    dd = umd_lock_alloc(d, dst);
    if (sd == NULL || dd == NULL) {
        umd_unlock_alloc(d, src);
        umd_unlock_alloc(d, dst);
        umd_log_fail("Blt", E_FAIL);
        return E_FAIL;
    }
    t0 = GetTickCount();
    {
        int sw = p->SrcRect.right - p->SrcRect.left;
        int sh = p->SrcRect.bottom - p->SrcRect.top;
        int dw = p->DstRect.right - p->DstRect.left;
        int dh = p->DstRect.bottom - p->DstRect.top;
        if (sw > 0 && sh > 0 && dw > 0 && dh > 0) {
            if (sw == dw && sh == dh) {
                /* preview.112: 1:1 Blt (>95% of DWM's calls during a window
                 * drag) - one memmove per row instead of per-pixel idiv */
                int y, step;
                if (src == dst && p->SrcRect.top < p->DstRect.top) {
                    y = dh - 1;
                    step = -1;
                } else {
                    y = 0;
                    step = 1;
                }
                while (y >= 0 && y < dh) {
                    int ty = p->DstRect.top + y;
                    int sy = p->SrcRect.top + y;
                    if (ty >= 0 && ty < (int)dst->Height && sy >= 0 &&
                        sy < (int)src->Height) {
                        int tx0 = p->DstRect.left;
                        int sx0 = p->SrcRect.left;
                        int count = dw;
                        if (tx0 < 0) { count += tx0; sx0 -= tx0; tx0 = 0; }
                        if (sx0 < 0) { count += sx0; tx0 -= sx0; sx0 = 0; }
                        if (tx0 + count > (int)dst->Width) {
                            count = (int)dst->Width - tx0;
                        }
                        if (sx0 + count > (int)src->Width) {
                            count = (int)src->Width - sx0;
                        }
                        if (count > 0) {
                            memmove((uint8_t *)dd + (size_t)ty * dst->Pitch +
                                        (size_t)tx0 * 4u,
                                    (const uint8_t *)sd + (size_t)sy * src->Pitch +
                                        (size_t)sx0 * 4u,
                                    (size_t)count * 4u);
                        }
                    }
                    y += step;
                }
            } else {
                /* scaled Blt: 16.16 horizontal stepping, no idiv/imul in x
                 * (32-bit arithmetic only: 64-bit division pulls
                 * libgcc_s_dw2-1.dll which is not present on Windows) */
                int du = (sw << 16) / dw;
                for (dy = 0; dy < dh; dy++) {
                    int y = p->DstRect.top + dy;
                    int sy = p->SrcRect.top + (dy * sh) / dh;
                    int x = p->DstRect.left;
                    int sxfp = p->SrcRect.left * 65536;
                    const uint8_t *srow;
                    uint8_t *drow;
                    if (y < 0 || y >= (int)dst->Height || sy < 0 ||
                        sy >= (int)src->Height) {
                        continue;
                    }
                    srow = (const uint8_t *)sd + (size_t)sy * src->Pitch;
                    drow = (uint8_t *)dd + (size_t)y * dst->Pitch;
                    for (dx = 0; dx < dw; dx++, x++, sxfp += du) {
                        int sx = (int)(sxfp >> 16);
                        if (x < 0 || x >= (int)dst->Width || sx < 0 ||
                            sx >= (int)src->Width) {
                            continue;
                        }
                        ((UINT *)drow)[x] = ((const UINT *)srow)[sx];
                    }
                }
            }
        }
    }
    umd_res_mark_dirty(dst, p->DstRect.left, p->DstRect.top,
                       p->DstRect.right, p->DstRect.bottom);
    dst->dirty_valid = 1;
    dst->gpu_dirty = 0;
    d->frame_blt_ms += GetTickCount() - t0;
    d->frame_blt_cnt++;
    umd_unlock_alloc(d, src);
    umd_unlock_alloc(d, dst);
    return S_OK;
}

typedef struct _UMD_QUERY {
    D3DDDIQUERYTYPE Type;
} UMD_QUERY;

static HRESULT APIENTRY umd_CreateQuery(HANDLE h, D3DDDIARG_CREATEQUERY *p)
{
    UMD_QUERY *q;
    UMD_LOG_ONE("CreateQuery");
    if (h == NULL || p == NULL) {
        umd_log_fail("CreateQuery", E_INVALIDARG);
        return E_INVALIDARG;
    }
    q = (UMD_QUERY *)malloc(sizeof(*q));
    if (q == NULL) {
        umd_log_fail("CreateQuery", E_OUTOFMEMORY);
        return E_OUTOFMEMORY;
    }
    q->Type = p->QueryType;
    p->hQuery = (HANDLE)q;
    return S_OK;
}

static HRESULT APIENTRY umd_DestroyQuery(HANDLE h, HANDLE hQuery)
{
    (void)h;
    if (hQuery != NULL) {
        free(hQuery);
    }
    return S_OK;
}

static HRESULT APIENTRY umd_IssueQuery(HANDLE h, CONST D3DDDIARG_ISSUEQUERY *p)
{
    UMD_LOG_ONE("IssueQuery");
    (void)h;
    if (p == NULL) {
        return E_INVALIDARG;
    }
    return S_OK;
}

static UINT umd_bpp_of(ULONG fmt)
{
    switch (fmt) {
    case 50: /* L8 */
    case 28: /* A8 */
        return 1;
    case 51: /* A8L8 */
    case 23: /* R5G6B5 */
    case 24: /* X1R5G5B5 */
    case 25: /* A1R5G5B5 */
    case 26: /* A4R4G4B4 */
    case 30: /* X4R4G4B4 */
    case 80: /* D16 */
        return 2;
    default:
        return 4;
    }
}

static HRESULT APIENTRY umd_TexBlt(HANDLE h, CONST D3DDDIARG_TEXBLT *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *src, *dst;
    void *sd, *dd;
    UINT bpp;
    int sw, sh, y, x;
    DWORD t0;

    UMD_LOG_ONE("TexBlt");
    if (d == NULL || p == NULL) {
        umd_log_fail("TexBlt", E_INVALIDARG);
        return E_INVALIDARG;
    }
    src = umd_res_find(p->hSrcResource);
    dst = umd_res_find(p->hDstResource);
    if (src == NULL || dst == NULL) {
        umd_log("TexBlt FAILED hr=0x%lx src=%p dst=%p",
                (unsigned long)E_INVALIDARG, (void *)p->hSrcResource,
                (void *)p->hDstResource);
        return E_INVALIDARG;
    }
    if (src->gpu_dirty) {
        umd_res_sync_gpu_to_shadow(d, src);
    }
    if (dst->gpu_dirty) {
        umd_res_sync_gpu_to_shadow(d, dst);
    }
    src->cpu_used = 1;
    sd = umd_lock_alloc(d, src);
    dd = umd_lock_alloc(d, dst);
    if (sd == NULL || dd == NULL) {
        umd_unlock_alloc(d, src);
        umd_unlock_alloc(d, dst);
        umd_log_fail("TexBlt", E_FAIL);
        return E_FAIL;
    }
    bpp = umd_bpp_of(dst->Format != 0 ? dst->Format : src->Format);
    sw = (int)(p->SrcRect.right - p->SrcRect.left);
    sh = (int)(p->SrcRect.bottom - p->SrcRect.top);
    {
        /* preview.112: clip once, then memcpy whole rows */
        int tx0 = (int)p->DstPoint.x, ty0 = (int)p->DstPoint.y;
        int sx0 = (int)p->SrcRect.left, sy0 = (int)p->SrcRect.top;
        int cw = sw, ch = sh;
        t0 = GetTickCount();
        if (tx0 < 0) { cw += tx0; sx0 -= tx0; tx0 = 0; }
        if (ty0 < 0) { ch += ty0; sy0 -= ty0; ty0 = 0; }
        if (tx0 + cw > (int)dst->Width) cw = (int)dst->Width - tx0;
        if (ty0 + ch > (int)dst->Height) ch = (int)dst->Height - ty0;
        if (sx0 < 0) { cw += sx0; tx0 -= sx0; sx0 = 0; }
        if (sy0 < 0) { ch += sy0; ty0 -= sy0; sy0 = 0; }
        if (sx0 + cw > (int)src->Width) cw = (int)src->Width - sx0;
        if (sy0 + ch > (int)src->Height) ch = (int)src->Height - sy0;
        if (cw > 0 && ch > 0) {
            for (y = 0; y < ch; y++) {
                if (dst->shadow != NULL) {
                    memcpy((uint8_t *)dst->shadow +
                               (size_t)(ty0 + y) * dst->Pitch +
                               (size_t)tx0 * bpp,
                           (const uint8_t *)sd +
                               (size_t)(sy0 + y) * src->Pitch +
                               (size_t)sx0 * bpp, (size_t)cw * bpp);
                }
                memcpy((uint8_t *)dd + (size_t)(ty0 + y) * dst->Pitch +
                           (size_t)tx0 * bpp,
                       (const uint8_t *)sd + (size_t)(sy0 + y) * src->Pitch +
                           (size_t)sx0 * bpp,
                       (size_t)cw * bpp);
            }
        }
        d->frame_texblt_ms += GetTickCount() - t0;
    }
    umd_res_mark_dirty(dst, p->DstPoint.x, p->DstPoint.y,
                       p->DstPoint.x + (p->SrcRect.right - p->SrcRect.left), p->DstPoint.y + (p->SrcRect.bottom - p->SrcRect.top));
    umd_unlock_alloc(d, src);
    umd_unlock_alloc(d, dst);
    return S_OK;
}

static HRESULT APIENTRY umd_GetQueryData(HANDLE h, CONST D3DDDIARG_GETQUERYDATA *p)
{
    UMD_QUERY *q;
    UMD_LOG_ONE("GetQueryData");
    (void)h;
    if (p == NULL) {
        umd_log_fail("GetQueryData", E_INVALIDARG);
        return E_INVALIDARG;
    }
    q = (UMD_QUERY *)p->hQuery;
    if (q != NULL && q->Type == D3DQUERYTYPE_EVENT && p->pData != NULL) {
        /* commands are executed synchronously: the event is always signaled */
        *(BOOL *)p->pData = TRUE;
        return S_OK;
    }
    umd_log("GetQueryData FAILED hr=0x%lx q=%p type=%lu data=%p",
            (unsigned long)E_INVALIDARG, (void *)q,
            q != NULL ? (unsigned long)q->Type : 0u, (void *)p->pData);
    return E_INVALIDARG;
}

static HRESULT APIENTRY umd_GetPitch(HANDLE h, D3DDDIARG_GETPITCH *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *r;
    UMD_LOG_ONE("GetPitch");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    r = umd_res_find(p->hResource);
    p->Pitch = (r != NULL) ? r->Pitch : 0;
    return S_OK;
}

static HRESULT APIENTRY umd_SetRenderTarget(HANDLE h, CONST D3DDDIARG_SETRENDERTARGET *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("SetRenderTarget");
    if (d == NULL || p == NULL) {
        return E_INVALIDARG;
    }
    d->rt = umd_res_find(p->hRenderTarget);
    return S_OK;
}

static HRESULT APIENTRY umd_SetDisplayMode(HANDLE h, CONST D3DDDIARG_SETDISPLAYMODE *p)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_RESOURCE *r;
    D3DDDICB_SETDISPLAYMODE sdm;
    HRESULT hr;
    UMD_LOG_ONE("SetDisplayMode");
    if (d == NULL || p == NULL) {
        umd_log_fail("SetDisplayMode", E_INVALIDARG);
        return E_INVALIDARG;
    }
    r = umd_res_find(p->hResource);
    umd_log("SetDisplayMode hRes=%p hAlloc=%x sub=%u found=%p",
            (void *)p->hResource, (unsigned)(r != NULL ? r->hAllocation : 0u),
            (unsigned)p->SubResourceIndex, (void *)r);
    if (r == NULL || d->cbs.pfnSetDisplayModeCb == NULL) {
        umd_log("SetDisplayMode FAILED hr=0x%lx", (unsigned long)E_INVALIDARG);
        return E_INVALIDARG;
    }
    memset(&sdm, 0, sizeof(sdm));
    sdm.hPrimaryAllocation = r->hAllocation;
    hr = d->cbs.pfnSetDisplayModeCb(d->hRTDevice, &sdm);
    umd_log("SetDisplayMode hr=0x%lx hPrimaryAllocation=%x privFmt=%lu",
            (unsigned long)hr, (unsigned)sdm.hPrimaryAllocation,
            (unsigned long)sdm.PrivateDriverFormatAttribute);
    return hr;
}

static HRESULT APIENTRY umd_Flush(HANDLE h)
{
    UMD_DEVICE *d = (UMD_DEVICE *)h;
    UMD_LOG_ONE("Flush");
    if (d == NULL) {
        return E_INVALIDARG;
    }
    return (umd_cmd_flush(&d->cmd) == 0) ? S_OK : E_FAIL;
}

static HRESULT APIENTRY umd_GetInfo(HANDLE h, UINT id, VOID *buf, UINT size)
{ (void)h; (void)id; (void)buf; (void)size; UMD_LOG_ONE("GetInfo"); return E_NOTIMPL; }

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
    case D3DDDICAPS_GETFORMATCOUNT:
        if (p->pData != NULL && p->DataSize >= sizeof(UINT)) {
            *(UINT *)p->pData = 24;
            return S_OK;
        }
        return E_INVALIDARG;
    case D3DDDICAPS_GETFORMATDATA: {
        /* preview.81: WDK 7.1 passes pInfo == NULL and pData pointing at
         * the whole array of count FORMATOP structures. */
        static const FORMATOP ops[24] = {
            { D3DDDIFMT_X8R8G8B8, FORMATOP_DISPLAYMODE |
                  FORMATOP_3DACCELERATION |
                  FORMATOP_SAME_FORMAT_UP_TO_ALPHA_RENDERTARGET |
                  FORMATOP_OFFSCREEN_RENDERTARGET |
                  FORMATOP_SAME_FORMAT_RENDERTARGET | FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN |
                  FORMATOP_SRGBREAD | FORMATOP_SRGBWRITE |
                  FORMATOP_MEMBEROFGROUP_ARGB |
                  FORMATOP_VOLUMETEXTURE | FORMATOP_CUBETEXTURE, 0, 0, 0 },
            /* preview.84: d3d9 locks out a driver that reports an alpha
             * format with DISPLAYMODE or 3DACCELERATION
             * ("***Driver disabled because it reported an alpha format with
             * D3DFORMAT_OP_3DACCELERATION", d3d9 0x7541ba8c) */
            { D3DDDIFMT_A8R8G8B8,
                  FORMATOP_SAME_FORMAT_UP_TO_ALPHA_RENDERTARGET |
                  FORMATOP_OFFSCREEN_RENDERTARGET |
                  FORMATOP_SAME_FORMAT_RENDERTARGET | FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN |
                  FORMATOP_SRGBREAD | FORMATOP_SRGBWRITE |
                  FORMATOP_MEMBEROFGROUP_ARGB |
                  FORMATOP_VOLUMETEXTURE | FORMATOP_CUBETEXTURE, 0, 0, 0 },
            { D3DDDIFMT_R5G6B5, FORMATOP_DISPLAYMODE |
                  FORMATOP_3DACCELERATION |
                  FORMATOP_SAME_FORMAT_UP_TO_ALPHA_RENDERTARGET |
                  FORMATOP_OFFSCREEN_RENDERTARGET |
                  FORMATOP_SAME_FORMAT_RENDERTARGET | FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN, 0, 0, 0 },
            { D3DDDIFMT_D24S8, FORMATOP_ZSTENCIL |
                  FORMATOP_ZSTENCIL_WITH_ARBITRARY_COLOR_DEPTH, 0, 0, 0 },
            { D3DDDIFMT_D16, FORMATOP_ZSTENCIL |
                  FORMATOP_ZSTENCIL_WITH_ARBITRARY_COLOR_DEPTH, 0, 0, 0 },
            /* preview.90: formats D3D10 FL 9_1 (d3d10level9) expects */
            { D3DDDIFMT_A8, FORMATOP_TEXTURE | FORMATOP_CONVERT_TO_ARGB |
                  FORMATOP_OFFSCREENPLAIN, 0, 0, 0 },
            { D3DDDIFMT_L8, FORMATOP_TEXTURE | FORMATOP_CONVERT_TO_ARGB |
                  FORMATOP_OFFSCREENPLAIN | FORMATOP_VOLUMETEXTURE |
                  FORMATOP_CUBETEXTURE, 0, 0, 0 },
            { D3DDDIFMT_A8L8, FORMATOP_TEXTURE | FORMATOP_CONVERT_TO_ARGB |
                  FORMATOP_OFFSCREENPLAIN, 0, 0, 0 },
            { D3DDDIFMT_DXT1, FORMATOP_TEXTURE | FORMATOP_CUBETEXTURE |
                  FORMATOP_SRGBREAD, 0, 0, 0 },
            /* preview.92: d3d10level9 maps BC2/BC3 to DXT2/DXT4 (skips
             * DXT3/DXT5); keep DXT3/DXT5 with the same ops for D3D9 apps. */
            { D3DDDIFMT_DXT2, FORMATOP_TEXTURE | FORMATOP_CUBETEXTURE |
                  FORMATOP_SRGBREAD, 0, 0, 0 },
            { D3DDDIFMT_DXT3, FORMATOP_TEXTURE | FORMATOP_CUBETEXTURE |
                  FORMATOP_SRGBREAD, 0, 0, 0 },
            { D3DDDIFMT_DXT4, FORMATOP_TEXTURE | FORMATOP_CUBETEXTURE |
                  FORMATOP_SRGBREAD, 0, 0, 0 },
            { D3DDDIFMT_DXT5, FORMATOP_TEXTURE | FORMATOP_CUBETEXTURE |
                  FORMATOP_SRGBREAD, 0, 0, 0 },
            /* preview.91: formats mapped to the DXGI ids d3d10level9
             * requires for FL 9_1 (R8G8B8A8, SNORM, float, ...) */
            { D3DDDIFMT_A8B8G8R8, FORMATOP_DISPLAYMODE |
                  FORMATOP_3DACCELERATION |
                  FORMATOP_SAME_FORMAT_UP_TO_ALPHA_RENDERTARGET |
                  FORMATOP_OFFSCREEN_RENDERTARGET |
                  FORMATOP_SAME_FORMAT_RENDERTARGET | FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN |
                  FORMATOP_SRGBREAD | FORMATOP_SRGBWRITE |
                  FORMATOP_MEMBEROFGROUP_ARGB, 0, 0, 0 },
            { D3DDDIFMT_X8B8G8R8, FORMATOP_DISPLAYMODE |
                  FORMATOP_3DACCELERATION |
                  FORMATOP_SAME_FORMAT_UP_TO_ALPHA_RENDERTARGET |
                  FORMATOP_OFFSCREEN_RENDERTARGET |
                  FORMATOP_SAME_FORMAT_RENDERTARGET | FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN |
                  FORMATOP_SRGBREAD | FORMATOP_SRGBWRITE, 0, 0, 0 },
            { D3DDDIFMT_Q8W8V8U8, FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN |
                  FORMATOP_CUBETEXTURE, 0, 0, 0 },
            { D3DDDIFMT_V8U8, FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN, 0, 0, 0 },
            { D3DDDIFMT_V16U16, FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN, 0, 0, 0 },
            { D3DDDIFMT_A32B32G32R32F, FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN, 0, 0, 0 },
            { D3DDDIFMT_R32F, FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN, 0, 0, 0 },
            { D3DDDIFMT_G32R32F, FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN, 0, 0, 0 },
            { D3DDDIFMT_A16B16G16R16F, FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN, 0, 0, 0 },
            { D3DDDIFMT_R16F, FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN, 0, 0, 0 },
            { D3DDDIFMT_A16B16G16R16, FORMATOP_TEXTURE |
                  FORMATOP_CONVERT_TO_ARGB | FORMATOP_OFFSCREENPLAIN, 0, 0, 0 },
        };
        if (p->pData == NULL || p->DataSize < sizeof(ops)) {
            return E_INVALIDARG;
        }
        memcpy(p->pData, ops, sizeof(ops));
        return S_OK;
    }
    case D3DDDICAPS_GETGAMMARAMPCAPS:
        if (p->pData != NULL && p->DataSize >= sizeof(DDIGAMMACAPS)) {
            DDIGAMMACAPS *g = (DDIGAMMACAPS *)p->pData;
            g->GammaCaps = 0;
            return S_OK;
        }
        return E_INVALIDARG;
    case D3DDDICAPS_GETD3DQUERYDATA:
        /* preview.90: D3D10 FL 9_1 (d3d10level9 / dwm.exe) requires the
         * EVENT query (8). */
        if (p->pData != NULL && p->DataSize >= sizeof(D3DQUERYTYPE)) {
            *(D3DQUERYTYPE *)p->pData = D3DQUERYTYPE_EVENT;
            return S_OK;
        }
        return E_INVALIDARG;
    case D3DDDICAPS_GETD3DQUERYCOUNT:
        if (p->pData != NULL && p->DataSize >= sizeof(UINT)) {
            *(UINT *)p->pData = 1;
            return S_OK;
        }
        return E_INVALIDARG;
    case D3DDDICAPS_GETD3D9CAPS:
        if (p->pData != NULL && p->DataSize >= sizeof(D3DCAPS9)) {
            D3DCAPS9 *caps = (D3DCAPS9 *)p->pData;
            const UINT blend = D3DPBLENDCAPS_ZERO | D3DPBLENDCAPS_ONE |
                               D3DPBLENDCAPS_SRCCOLOR |
                               D3DPBLENDCAPS_INVSRCCOLOR |
                               D3DPBLENDCAPS_SRCALPHA |
                               D3DPBLENDCAPS_INVSRCALPHA |
                               D3DPBLENDCAPS_DESTALPHA |
                               D3DPBLENDCAPS_INVDESTALPHA |
                               D3DPBLENDCAPS_DESTCOLOR |
                               D3DPBLENDCAPS_INVDESTCOLOR |
                               D3DPBLENDCAPS_BOTHSRCALPHA |
                               D3DPBLENDCAPS_BOTHINVSRCALPHA;
            memset(caps, 0, sizeof(*caps));
            caps->DeviceType = D3DDEVTYPE_HAL;
            caps->AdapterOrdinal = 0;
            caps->Caps = D3DCAPS_READ_SCANLINE;
            caps->Caps2 = D3DCAPS2_DYNAMICTEXTURES | D3DCAPS2_FULLSCREENGAMMA |
                          D3DCAPS2_CANAUTOGENMIPMAP |
                          D3DCAPS2_CANSHARERESOURCE;
            caps->Caps3 = 0x000003A0u;
            caps->CursorCaps = 1;
            caps->PresentationIntervals = D3DPRESENT_INTERVAL_ONE |
                                          D3DPRESENT_INTERVAL_IMMEDIATE;
            caps->NumberOfAdaptersInGroup = 1;
            caps->MasterAdapterOrdinal = 0;
            caps->AdapterOrdinalInGroup = 0;
            caps->DevCaps = 0x000BBFF0u; /* includes HWTRANSFORMANDLIGHT |
                                          * CANBLTSYSTONONLOCAL */
            caps->DevCaps2 = D3DDEVCAPS2_CAN_STRETCHRECT_FROM_TEXTURES |
                             D3DDEVCAPS2_STREAMOFFSET;
            /* preview.86: d3d9 validator 0x7541bf71 tests bit 0x2000
             * (and 0x20000 is the D3D9 separate-alpha-blend flag); bit 4
             * must stay clear (0x7541bfbf forbids it). */
            caps->PrimitiveMiscCaps = 0x00022CF2u;
            caps->RasterCaps = D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_ZTEST |
                               D3DPRASTERCAPS_SCISSORTEST |
                               D3DPRASTERCAPS_SLOPESCALEDEPTHBIAS |
                               D3DPRASTERCAPS_DEPTHBIAS;
            caps->SrcBlendCaps = blend;
            caps->DestBlendCaps = blend;
            caps->TextureCaps = D3DPTEXTURECAPS_PERSPECTIVE |
                                D3DPTEXTURECAPS_POW2 |
                                D3DPTEXTURECAPS_ALPHA |
                                D3DPTEXTURECAPS_NONPOW2CONDITIONAL |
                                D3DPTEXTURECAPS_TEXREPEATNOTSCALEDBYSIZE |
                                D3DPTEXTURECAPS_CUBEMAP |
                                D3DPTEXTURECAPS_MIPMAP;
            caps->TextureFilterCaps = D3DPTFILTERCAPS_MINFPOINT |
                                      D3DPTFILTERCAPS_MINFLINEAR |
                                      D3DPTFILTERCAPS_MAGFPOINT |
                                      D3DPTFILTERCAPS_MAGFLINEAR;
            caps->TextureAddressCaps = D3DPTADDRESSCAPS_WRAP |
                                       D3DPTADDRESSCAPS_MIRROR |
                                       D3DPTADDRESSCAPS_CLAMP |
                                       D3DPTADDRESSCAPS_INDEPENDENTUV;
            caps->TextureOpCaps = D3DTEXOPCAPS_DISABLE |
                                  D3DTEXOPCAPS_SELECTARG1 |
                                  D3DTEXOPCAPS_SELECTARG2 |
                                  D3DTEXOPCAPS_MODULATE |
                                  D3DTEXOPCAPS_ADD |
                                  D3DTEXOPCAPS_BLENDDIFFUSEALPHA |
                                  D3DTEXOPCAPS_BLENDTEXTUREALPHA;
            caps->MaxTextureWidth = 2048;
            caps->MaxTextureHeight = 2048;
            caps->MaxVolumeExtent = 256;
            caps->MaxTextureRepeat = 2048;
            caps->MaxTextureAspectRatio = 2048;
            caps->MaxAnisotropy = 2;
            caps->MaxVertexW = 1.0f;
            caps->MaxPointSize = 64.0f;
            caps->MaxTextureBlendStages = 8;
            caps->MaxSimultaneousTextures = 8;
            caps->MaxActiveLights = 8;
            caps->MaxUserClipPlanes = 6;
            caps->MaxVertexBlendMatrices = 4;
            caps->MaxVShaderInstructionsExecuted = 65535;
            caps->MaxPShaderInstructionsExecuted = 65535;
            caps->MaxStreams = 16;
            caps->MaxStreamStride = 256;
            caps->MaxPrimitiveCount = 0xFFFF;
            caps->MaxVertexIndex = 0xFFFF;
            caps->MaxVertexShaderConst = 256;
            caps->VertexProcessingCaps = 0x0000017Bu;
            caps->ZCmpCaps = 0xFF;
            caps->AlphaCmpCaps = 0xFF;
            caps->StencilCaps = 0x1FF;
            caps->ShadeCaps = 0x00084208u;
            caps->LineCaps = 0x1Fu;
            caps->FVFCaps = 0x00180008u;
            caps->StretchRectFilterCaps = 0x03000300u;
            caps->PS20Caps.NumInstructionSlots = 96;
            caps->PS20Caps.DynamicFlowControlDepth = 0;
            caps->PS20Caps.NumTemps = 12;
            caps->PS20Caps.StaticFlowControlDepth = 0;
            caps->PS20Caps.Caps = 0;
            caps->VS20Caps.NumTemps = 12;
            caps->VS20Caps.StaticFlowControlDepth = 1;
            caps->VS20Caps.DynamicFlowControlDepth = 0;
            caps->VS20Caps.Caps = 0;
            caps->PixelShaderVersion = 0xFFFF0200;
            caps->PixelShader1xMaxValue = 8.0f;
            caps->VertexShaderVersion = 0xFFFE0200;
            caps->DeclTypes = 0x000003FFu;
            caps->NumSimultaneousRTs = 1;
            umd_log("caps13: raster=%08x stencil=%x tex=%x vol=%u aniso=%u prim=%x dev2=%x",
                    (unsigned long)caps->RasterCaps,
                    (unsigned long)caps->StencilCaps,
                    (unsigned long)caps->TextureCaps,
                    (unsigned)caps->MaxVolumeExtent,
                    (unsigned)caps->MaxAnisotropy,
                    (unsigned long)caps->PrimitiveMiscCaps,
                    (unsigned long)caps->DevCaps2);
            return S_OK;
        }
        return E_INVALIDARG;
    case D3DDDICAPS_DDRAW:
    case D3DDDICAPS_DDRAW_MODE_SPECIFIC:
        if (p->pData != NULL) {
            memset(p->pData, 0, p->DataSize);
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
    d->hRTDevice = p->hDevice;
    if (p->pCallbacks != NULL) {
        d->cbs = *p->pCallbacks;
    }
    d->pCommandBuffer = p->pCommandBuffer;
    d->CommandBufferSize = p->CommandBufferSize;
    d->AllocationListSize = p->AllocationListSize;
    d->PatchLocationListSize = p->PatchLocationListSize;
    p->hDevice = (HANDLE)d;
    f = p->pDeviceFuncs;
    d->rs_color_write_enable = 0xFu;
    d->hw3d_enabled = umd_hw3d_is_enabled();
    d->viewport[0] = 0; d->viewport[1] = 0;
    d->viewport[2] = 0; d->viewport[3] = 0;
    d->rs_src_blend = 2; d->rs_dest_blend = 1; d->rs_blend_op = 1;
    d->rs_src_blend_a = 2; d->rs_dest_blend_a = 1; d->rs_blend_op_a = 1;
    memset(f, 0, sizeof(*f));
    umd_fill_stubs(f); /* preview.87: every one of the 121 slots non-NULL */
    f->pfnSetRenderState = umd_SetRenderState;
    f->pfnUpdateWInfo = umd_UpdateWInfo;
    f->pfnValidateDevice = umd_ValidateDevice;
    f->pfnSetTextureStageState = umd_SetTextureStageState;
    f->pfnSetTexture = umd_SetTexture;
    f->pfnCreateQuery = umd_CreateQuery;
    f->pfnDestroyQuery = umd_DestroyQuery;
    f->pfnIssueQuery = umd_IssueQuery;
    f->pfnGetQueryData = umd_GetQueryData;
    f->pfnSetPixelShader = umd_SetPixelShader;
    f->pfnSetPixelShaderConst = umd_SetPixelShaderConst;
    f->pfnSetStreamSourceUm = umd_SetStreamSourceUm;
    f->pfnSetIndices = umd_SetIndices;
    f->pfnSetIndicesUm = umd_SetIndicesUm;
    f->pfnDrawPrimitive = umd_DrawPrimitive;
    f->pfnDrawIndexedPrimitive = umd_DrawIndexedPrimitive;
    f->pfnDrawPrimitive2 = umd_DrawPrimitive2;
    f->pfnDrawIndexedPrimitive2 = umd_DrawIndexedPrimitive2;
    f->pfnSetVertexShaderConstI = umd_SetVertexShaderConstI;
    f->pfnSetVertexShaderConstB = umd_SetVertexShaderConstB;
    f->pfnSetPixelShaderConstI = umd_SetPixelShaderConstI;
    f->pfnSetPixelShaderConstB = umd_SetPixelShaderConstB;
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
    f->pfnTexBlt = umd_TexBlt;
    f->pfnColorFill = umd_ColorFill;
    f->pfnSetRenderTarget = umd_SetRenderTarget;
    f->pfnSetDepthStencil = umd_SetDepthStencil;
    f->pfnCreatePixelShader = umd_CreatePixelShader;
    f->pfnDeletePixelShader = umd_DeletePixelShader;
    f->pfnOpenResource = umd_OpenResource;
    f->pfnGetPitch = umd_GetPitch;
    f->pfnDestroyDevice = umd_DestroyDevice;
    p->hDevice = (HANDLE)d;
    if (d->cbs.pfnCreateContextCb != NULL) {
        D3DDDICB_CREATECONTEXT cc;
        memset(&cc, 0, sizeof(cc));
        if (d->cbs.pfnCreateContextCb(d->hRTDevice, &cc) == S_OK) {
            d->hContext = cc.hContext;
            d->pCommandBuffer = cc.pCommandBuffer;
            d->CommandBufferSize = cc.CommandBufferSize;
            d->pAllocationList = cc.pAllocationList;
            d->AllocationListSize = cc.AllocationListSize;
            d->pPatchLocationList = cc.pPatchLocationList;
            d->PatchLocationListSize = cc.PatchLocationListSize;
            umd_log("CreateContext hContext=%p cmdbuf=%p size=%x",
                    cc.hContext, cc.pCommandBuffer,
                    (unsigned)cc.CommandBufferSize);
        } else {
            umd_log("CreateContextCb failed");
        }
    }
    umd_cmd_state_init(d);
    umd_log("CreateDevice hAdapter=%p hDevice=%p interface=%x version=%x",
            hAdapter, p->hDevice, p->Interface, p->Version);
    return S_OK;
}

static HRESULT APIENTRY umd_DestroyDevice(HANDLE hDevice)
{
    UMD_DEVICE *d = (UMD_DEVICE *)hDevice;
    umd_log("DestroyDevice %p", hDevice);
    if (d != NULL) {
        /* safety sweep: the runtime normally calls DestroyResource for every
         * resource first, but if any slots are left over free their shadow
         * buffers and recycle the slot so the 1024-entry table never fills */
        UINT i;
        for (i = 0; i < UMD_MAX_RESOURCES; i++) {
            if (g_umd_resources[i].shadow != NULL) {
                free(g_umd_resources[i].shadow);
            }
            if (g_umd_resources[i].shadow != NULL ||
                g_umd_resources[i].hRuntimeResource != NULL) {
                memset(&g_umd_resources[i], 0, sizeof(g_umd_resources[i]));
            }
        }
        if (d->hContext != NULL && d->cbs.pfnDestroyContextCb != NULL) {
            D3DDDICB_DESTROYCONTEXT dc;
            memset(&dc, 0, sizeof(dc));
            dc.hContext = d->hContext;
            d->cbs.pfnDestroyContextCb(d->hRTDevice, &dc);
        }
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
