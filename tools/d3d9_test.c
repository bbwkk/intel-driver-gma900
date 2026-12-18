/*
 * tools/d3d9_test.c - minimal Direct3D9Ex bring-up check for gma900umd.dll.
 * Usage: d3d9_test.exe [seconds]
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

typedef struct _MY_D3DKMT_DISPLAYMODE {
    UINT Width, Height, Format, IntegerRefreshRate;
    UINT RefreshNum, RefreshDen;
    UINT ScanLineOrdering, DisplayOrientation, DisplayFixedOutput, Flags, Pad;
} MY_D3DKMT_DISPLAYMODE; /* 0x2c bytes, as d3d9.dll uses */

typedef struct _MY_OPENADAPTERFROMHDC {
    HDC hDc;
    UINT hAdapter;
    LUID AdapterLuid;
    UINT VidPnSourceId;
} MY_OPENADAPTERFROMHDC;

typedef struct _MY_GETDISPLAYMODELIST {
    UINT hAdapter;
    UINT VidPnSourceId;
    MY_D3DKMT_DISPLAYMODE *pModeList;
    UINT ModeCount;
} MY_GETDISPLAYMODELIST;

typedef struct _MY_CLOSEADAPTER {
    UINT hAdapter;
} MY_CLOSEADAPTER;

static FILE *g_out;

static void put(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (g_out != NULL) {
        vfprintf(g_out, fmt, ap);
        fflush(g_out);
    }
    va_end(ap);
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

int main(int argc, char **argv)
{
    IDirect3D9Ex *d3d = NULL;
    IDirect3DDevice9Ex *dev = NULL;
    D3DPRESENT_PARAMETERS pp;
    D3DADAPTER_IDENTIFIER9 id;
    D3DCAPS9 caps;
    HRESULT hr;
    int secs = 3;
    int i;
    HWND hwnd;
    MSG msg;

    if (argc > 1) {
        secs = atoi(argv[1]);
        if (secs < 1) secs = 1;
    }
    g_out = fopen("C:\\Users\\Public\\d3d9test.txt", "a");
    put("== d3d9_test start ==\n");
    hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &d3d);
    put("Direct3DCreate9Ex hr=0x%08lx d3d=%p\n", (unsigned long)hr, (void *)d3d);
    if (FAILED(hr) || d3d == NULL) {
        return 1;
    }
    memset(&id, 0, sizeof(id));
    hr = IDirect3D9Ex_GetAdapterIdentifier(d3d, D3DADAPTER_DEFAULT, 0, &id);
    put("GetAdapterIdentifier hr=0x%08lx desc='%s' driver='%s'\n",
           (unsigned long)hr, id.Description, id.Driver);
    {
        D3DDISPLAYMODEEX dmEx;
        D3DDISPLAYROTATION rot = D3DDISPLAYROTATION_IDENTITY;
        memset(&dmEx, 0, sizeof(dmEx));
        dmEx.Size = sizeof(dmEx);
        hr = IDirect3D9Ex_GetAdapterDisplayModeEx(d3d, D3DADAPTER_DEFAULT,
                                                  &dmEx, &rot);
        put("GetAdapterDisplayModeEx hr=0x%08lx %ux%u fmt=%lu rr=%u "
            "scanline=%lu rot=%lu\n", (unsigned long)hr,
            (unsigned)dmEx.Width, (unsigned)dmEx.Height,
            (unsigned long)dmEx.Format, (unsigned)dmEx.RefreshRate,
            (unsigned long)dmEx.ScanLineOrdering, (unsigned long)rot);
        put("GetAdapterModeCount(X8R8G8B8)=%u A8R8G8B8=%u R5G6B5=%u\n",
            (unsigned)IDirect3D9Ex_GetAdapterModeCount(d3d, D3DADAPTER_DEFAULT,
                                                       D3DFMT_X8R8G8B8),
            (unsigned)IDirect3D9Ex_GetAdapterModeCount(d3d, D3DADAPTER_DEFAULT,
                                                       D3DFMT_A8R8G8B8),
            (unsigned)IDirect3D9Ex_GetAdapterModeCount(d3d, D3DADAPTER_DEFAULT,
                                                       D3DFMT_R5G6B5));
        /* raw gdi32 D3DKMT display mode list */
        {
            HMODULE gdi = GetModuleHandleA("gdi32.dll");
            typedef LONG (WINAPI *FNOpenHdc)(MY_OPENADAPTERFROMHDC *);
            typedef LONG (WINAPI *FNList)(MY_GETDISPLAYMODELIST *);
            typedef LONG (WINAPI *FNClose)(const MY_CLOSEADAPTER *);
            FNOpenHdc fnOpen = (FNOpenHdc)GetProcAddress(gdi, "D3DKMTOpenAdapterFromHdc");
            FNList fnList = (FNList)GetProcAddress(gdi, "D3DKMTGetDisplayModeList");
            FNClose fnClose = (FNClose)GetProcAddress(gdi, "D3DKMTCloseAdapter");
            MY_OPENADAPTERFROMHDC oa;
            MY_GETDISPLAYMODELIST gl;
            MY_D3DKMT_DISPLAYMODE modes[32];
            LONG nt;
            HDC hdc = GetDC(NULL);
            memset(&oa, 0, sizeof(oa));
            oa.hDc = hdc;
            nt = fnOpen ? fnOpen(&oa) : -1;
            put("D3DKMTOpenAdapterFromHdc nt=0x%08lx hAdapter=%x src=%u "
                "fn=%p/%p\n", (unsigned long)nt, (unsigned)oa.hAdapter,
                (unsigned)oa.VidPnSourceId, (void *)fnOpen, (void *)fnList);
            if (nt == 0 && fnList != NULL) {
                UINT i;
                memset(&gl, 0, sizeof(gl));
                gl.hAdapter = oa.hAdapter;
                gl.VidPnSourceId = oa.VidPnSourceId;
                gl.pModeList = modes;
                gl.ModeCount = 32;
                memset(modes, 0, sizeof(modes));
                nt = fnList(&gl);
                put("D3DKMTGetDisplayModeList nt=0x%08lx count=%u\n",
                    (unsigned long)nt, (unsigned)gl.ModeCount);
                for (i = 0; i < gl.ModeCount && i < 5; i++) {
                    put("  mode[%u] %ux%u fmt=%u rr=%u %u/%u scanline=%u "
                        "orient=%u fixed=%u flags=%x\n", i,
                        (unsigned)modes[i].Width, (unsigned)modes[i].Height,
                        (unsigned)modes[i].Format,
                        (unsigned)modes[i].IntegerRefreshRate,
                        (unsigned)modes[i].RefreshNum,
                        (unsigned)modes[i].RefreshDen,
                        (unsigned)modes[i].ScanLineOrdering,
                        (unsigned)modes[i].DisplayOrientation,
                        (unsigned)modes[i].DisplayFixedOutput,
                        (unsigned)modes[i].Flags);
                }
                if (fnClose != NULL) {
                    MY_CLOSEADAPTER ca;
                    memset(&ca, 0, sizeof(ca));
                    ca.hAdapter = oa.hAdapter;
                    fnClose(&ca);
                }
            }
            if (hdc != NULL) {
                ReleaseDC(NULL, hdc);
            }
        }
    }
    put("CheckDeviceType(hal,x8r8g8b8,x8r8g8b8,windowed) hr=0x%08lx\n",
        (unsigned long)IDirect3D9Ex_CheckDeviceType(d3d, D3DADAPTER_DEFAULT,
                                                    D3DDEVTYPE_HAL,
                                                    D3DFMT_X8R8G8B8,
                                                    D3DFMT_X8R8G8B8, TRUE));
    put("CheckDeviceType(hal,a8r8g8b8,a8r8g8b8,windowed) hr=0x%08lx\n",
        (unsigned long)IDirect3D9Ex_CheckDeviceType(d3d, D3DADAPTER_DEFAULT,
                                                    D3DDEVTYPE_HAL,
                                                    D3DFMT_A8R8G8B8,
                                                    D3DFMT_A8R8G8B8, TRUE));
    memset(&caps, 0, sizeof(caps));
    hr = IDirect3D9Ex_GetDeviceCaps(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps);
    put("GetDeviceCaps hr=0x%08lx PS=0x%lx VS=0x%lx MaxTex=%lux%lu\n",
           (unsigned long)hr, (unsigned long)caps.PixelShaderVersion,
           (unsigned long)caps.VertexShaderVersion,
           (unsigned long)caps.MaxTextureWidth,
           (unsigned long)caps.MaxTextureHeight);
    hwnd = CreateWindowA("STATIC", "GMA900 D3D9Ex",
                         WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 640, 480,
                         NULL, NULL, NULL, NULL);
    put("hwnd=%p\n", (void *)hwnd);
    if (hwnd == NULL) {
        put("CreateWindowA failed err=%lu\n", (unsigned long)GetLastError());
        IDirect3D9Ex_Release(d3d);
        return 3;
    }
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    memset(&pp, 0, sizeof(pp));
    pp.BackBufferWidth = 0;
    pp.BackBufferHeight = 0;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = hwnd;
    pp.Windowed = TRUE;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    hr = IDirect3D9Ex_CreateDeviceEx(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL,
                                     hwnd,
                                     D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                     NULL, &dev);
    put("CreateDeviceEx hr=0x%08lx dev=%p\n", (unsigned long)hr, (void *)dev);
    if (FAILED(hr) || dev == NULL) {
        IDirect3D9Ex_Release(d3d);
        return 2;
    }
    for (i = 0; i < secs * 10; i++) {
        DWORD c = 0xFF000000u | ((i * 7) & 0xFF) << 16 |
                  ((i * 13) & 0xFF) << 8 | ((i * 29) & 0xFF);
        hr = IDirect3DDevice9Ex_Clear(dev, 0, NULL, D3DCLEAR_TARGET, c,
                                      1.0f, 0);
        if (i == 0) {
            put("Clear hr=0x%08lx\n", (unsigned long)hr);
        }
        hr = IDirect3DDevice9Ex_PresentEx(dev, NULL, NULL, NULL, NULL, 0);
        if (i == 0) {
            put("PresentEx hr=0x%08lx\n", (unsigned long)hr);
        }
        Sleep(100);
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    put("done %d presents\n", i);
    IDirect3DDevice9Ex_Release(dev);
    IDirect3D9Ex_Release(d3d);
    return 0;
}
