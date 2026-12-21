/*
 * tools/d3d9_dma_test.c - Direct3D9Ex end-to-end test of the UMD -> KMD DMA
 * command pipeline (preview.118, Stage 5 step 1):
 *   A: ColorFill (full surface + sub-rectangle)  -> HW XY_COLOR_BLT
 *   B: StretchRect 1:1                           -> HW XY_SRC_COPY_BLT
 *   C: read back all 65536 pixels of both surfaces (GetRenderTargetData +
 *      LockRect) and compare them against the expected software result
 *   D: 10 x ColorFill + PresentEx                 -> hr = 0
 * Prints "RESULT: PASS" only when everything is green.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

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
    fflush(stdout);
}

#define W 256
#define H 256

static int g_mismatch_a, g_mismatch_b;

static DWORD expect_a(int x, int y)
{
    /* Test E: 64 x ColorFill [0..32, 0..16) - the last colour wins */
    if (x >= 0 && x < 32 && y >= 0 && y < 16) {
        return 0xFF00003Fu;
    }
    if (x >= 32 && x < 192 && y >= 24 && y < 144) {
        return 0xFFAABBCCu;
    }
    return 0xFF112233u;
}

static DWORD expect_a_without_e(int x, int y)
{
    if (x >= 32 && x < 192 && y >= 24 && y < 144) {
        return 0xFFAABBCCu;
    }
    return 0xFF112233u;
}

static DWORD expect_b(int x, int y)
{
    /* Test E: 64 x StretchRect A[0..32,0..16) -> B[200..232, 200..216) */
    if (x >= 200 && x < 232 && y >= 200 && y < 216) {
        return 0xFF00003Fu;
    }
    /* B dst rect [48..176, 40..136) <- A src rect [16..144, 16..112) */
    if (x >= 48 && x < 176 && y >= 40 && y < 136) {
        int sx = x - 48 + 16;
        int sy = y - 40 + 16;
        return expect_a_without_e(sx, sy);
    }
    return 0xFF445566u;
}

static DWORD expect_d(int x, int y)
{
    (void)x;
    (void)y;
    /* last frame of Test D: i = 9 */
    return 0xFF000000u | (DWORD)((9 * 23) & 0xFF) << 16 |
           (DWORD)((9 * 41) & 0xFF) << 8 | (DWORD)((9 * 17) & 0xFF);
}

static int verify_surface_masked(IDirect3DDevice9Ex *dev,
                                IDirect3DSurface9 *rt,
                                IDirect3DSurface9 *sys, const char *name,
                                DWORD (*expect)(int, int), DWORD mask)
{
    HRESULT hr;
    D3DLOCKED_RECT lr;
    int x, y, mism = 0;
    DWORD first_bad = 0;
    int bx = -1, by = -1;

    hr = IDirect3DDevice9Ex_GetRenderTargetData(dev, rt, sys);
    put("  GetRenderTargetData(%s) hr=0x%08lx\n", name, (unsigned long)hr);
    if (FAILED(hr)) {
        return -1;
    }
    memset(&lr, 0, sizeof(lr));
    hr = IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY);
    if (FAILED(hr)) {
        put("  LockRect(%s) hr=0x%08lx\n", name, (unsigned long)hr);
        return -1;
    }
    for (y = 0; y < H; y++) {
        const DWORD *row = (const DWORD *)((const BYTE *)lr.pBits +
                                           (size_t)y * lr.Pitch);
        for (x = 0; x < W; x++) {
            DWORD e = expect(x, y) & mask;
            if ((row[x] & mask) != e) {
                if (mism == 0) {
                    first_bad = row[x];
                    bx = x;
                    by = y;
                }
                mism++;
            }
        }
    }
    IDirect3DSurface9_UnlockRect(sys);
    put("  verify %s: mismatches %d / %d (first at %d,%d got 0x%08lx)\n",
        name, mism, W * H, bx, by, (unsigned long)first_bad);
    if (name[0] == 'A' || name[0] == 'a') {
        g_mismatch_a = mism;
    } else if (name[0] == 'B' || name[0] == 'b') {
        g_mismatch_b = mism;
    }
    return mism;
}

static int verify_surface(IDirect3DDevice9Ex *dev, IDirect3DSurface9 *rt,
                          IDirect3DSurface9 *sys, const char *name,
                          DWORD (*expect)(int, int))
{
    HRESULT hr;
    D3DLOCKED_RECT lr;
    int x, y, mism = 0;
    DWORD first_bad = 0;
    int bx = -1, by = -1;

    hr = IDirect3DDevice9Ex_GetRenderTargetData(dev, rt, sys);
    put("  GetRenderTargetData(%s) hr=0x%08lx\n", name, (unsigned long)hr);
    if (FAILED(hr)) {
        return -1;
    }
    memset(&lr, 0, sizeof(lr));
    hr = IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY);
    if (FAILED(hr)) {
        put("  LockRect(%s) hr=0x%08lx\n", name, (unsigned long)hr);
        return -1;
    }
    for (y = 0; y < H; y++) {
        const DWORD *row = (const DWORD *)((const BYTE *)lr.pBits +
                                           (size_t)y * lr.Pitch);
        for (x = 0; x < W; x++) {
            DWORD e = expect(x, y);
            if (row[x] != e) {
                if (mism == 0) {
                    first_bad = row[x];
                    bx = x;
                    by = y;
                }
                mism++;
            }
        }
    }
    IDirect3DSurface9_UnlockRect(sys);
    put("  verify %s: mismatches %d / %d (first at %d,%d got 0x%08lx)\n",
        name, mism, W * H, bx, by, (unsigned long)first_bad);
    if (name[0] == 'A' || name[0] == 'a') {
        g_mismatch_a = mism;
    } else if (name[0] == 'B' || name[0] == 'b') {
        g_mismatch_b = mism;
    }
    return mism;
}

int main(void)
{
    IDirect3D9Ex *d3d = NULL;
    IDirect3DDevice9Ex *dev = NULL;
    IDirect3DSurface9 *surfA = NULL, *surfB = NULL, *sysA = NULL, *sysB = NULL;
    D3DPRESENT_PARAMETERS pp;
    HRESULT hr;
    HWND hwnd;
    MSG msg;
    int i;
    int ok = 1;

    g_out = fopen("C:\\Users\\Public\\d3d9_dma_test.txt", "w");
    put("== d3d9_dma_test start ==\n");
    hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &d3d);
    put("Direct3DCreate9Ex hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr) || d3d == NULL) {
        put("RESULT: FAIL (no d3d)\n");
        return 1;
    }
    hwnd = CreateWindowA("STATIC", "GMA900 D3D9 DMA",
                         WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, W, H,
                         NULL, NULL, NULL, NULL);
    put("hwnd=%p\n", (void *)hwnd);
    if (hwnd == NULL) {
        put("RESULT: FAIL (no window)\n");
        return 3;
    }
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    memset(&pp, 0, sizeof(pp));
    pp.BackBufferWidth = W;
    pp.BackBufferHeight = H;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = hwnd;
    pp.Windowed = TRUE;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    hr = IDirect3D9Ex_CreateDeviceEx(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL,
                                     hwnd,
                                     D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                     NULL, &dev);
    put("CreateDeviceEx hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr) || dev == NULL) {
        put("RESULT: FAIL (no device)\n");
        IDirect3D9Ex_Release(d3d);
        return 2;
    }
    /* render targets A and B (D3DPOOL_DEFAULT, 32bpp) */
    hr = IDirect3DDevice9Ex_CreateRenderTarget(dev, W, H, D3DFMT_A8R8G8B8,
                                               D3DMULTISAMPLE_NONE, 0, FALSE,
                                               &surfA, NULL);
    put("CreateRenderTarget A hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr)) {
        ok = 0;
        goto done;
    }
    hr = IDirect3DDevice9Ex_CreateRenderTarget(dev, W, H, D3DFMT_A8R8G8B8,
                                               D3DMULTISAMPLE_NONE, 0, FALSE,
                                               &surfB, NULL);
    put("CreateRenderTarget B hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr)) {
        ok = 0;
        goto done;
    }
    hr = IDirect3DDevice9Ex_CreateOffscreenPlainSurface(dev, W, H,
                                                        D3DFMT_A8R8G8B8,
                                                        D3DPOOL_SYSTEMMEM,
                                                        &sysA, NULL);
    put("CreateOffscreenPlainSurface sysA hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr)) {
        ok = 0;
        goto done;
    }
    hr = IDirect3DDevice9Ex_CreateOffscreenPlainSurface(dev, W, H,
                                                        D3DFMT_A8R8G8B8,
                                                        D3DPOOL_SYSTEMMEM,
                                                        &sysB, NULL);
    put("CreateOffscreenPlainSurface sysB hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr)) {
        ok = 0;
        goto done;
    }

    /* ---- Test A: ColorFill (full surface + sub-rectangle) ---- */
    {
        RECT rc;
        hr = IDirect3DDevice9Ex_ColorFill(dev, surfA, NULL, 0xFF112233u);
        put("A ColorFill full hr=0x%08lx\n", (unsigned long)hr);
        if (FAILED(hr)) {
            ok = 0;
        }
        rc.left = 32;
        rc.top = 24;
        rc.right = 192;
        rc.bottom = 144;
        hr = IDirect3DDevice9Ex_ColorFill(dev, surfA, &rc, 0xFFAABBCCu);
        put("A ColorFill subrect [32..192,24..144) hr=0x%08lx\n",
            (unsigned long)hr);
        if (FAILED(hr)) {
            ok = 0;
        }
        /* fill B first so the whole 65536-pixel check is meaningful */
        hr = IDirect3DDevice9Ex_ColorFill(dev, surfB, NULL, 0xFF445566u);
        put("B ColorFill full hr=0x%08lx\n", (unsigned long)hr);
        if (FAILED(hr)) {
            ok = 0;
        }
    }

    /* ---- Test B: StretchRect 1:1 ---- */
    {
        RECT src, dst;
        src.left = 16;
        src.top = 16;
        src.right = 144;
        src.bottom = 112;
        dst.left = 48;
        dst.top = 40;
        dst.right = 176;
        dst.bottom = 136;
        hr = IDirect3DDevice9Ex_StretchRect(dev, surfA, &src, surfB, &dst,
                                            D3DTEXF_NONE);
        put("B StretchRect A[16..144,16..112) -> B[48..176,40..136) hr=0x%08lx\n",
            (unsigned long)hr);
        if (FAILED(hr)) {
            ok = 0;
        }
    }

    /* ---- Test E: 64 x ColorFill + StretchRect in one batch (big batch) ---- */
    {
        RECT src, dst;
        int i, fail = 0;
        src.left = 0;
        src.top = 0;
        src.right = 32;
        src.bottom = 16;
        dst.left = 200;
        dst.top = 200;
        dst.right = 232;
        dst.bottom = 216;
        for (i = 0; i < 64; i++) {
            RECT rc;
            DWORD c = 0xFF000000u | (DWORD)i;
            rc.left = 0;
            rc.top = 0;
            rc.right = 32;
            rc.bottom = 16;
            hr = IDirect3DDevice9Ex_ColorFill(dev, surfA, &rc, c);
            if (FAILED(hr)) {
                fail++;
            }
            hr = IDirect3DDevice9Ex_StretchRect(dev, surfA, &src, surfB,
                                                &dst, D3DTEXF_NONE);
            if (FAILED(hr)) {
                fail++;
            }
        }
        put("E 64 x ColorFill+StretchRect: failures %d\n", fail);
        if (fail != 0) {
            ok = 0;
        }
    }

    /* ---- Test C: read back & verify all pixels ---- */
    if (verify_surface(dev, surfA, sysA, "A", expect_a) != 0) {
        ok = 0;
    }
    if (verify_surface(dev, surfB, sysB, "B", expect_b) != 0) {
        ok = 0;
    }

    /* ---- Test D: 10 x ColorFill(backbuffer) + PresentEx, then verify ---- */
    {
        int frames = 10;
        int fail = 0;
        IDirect3DSurface9 *bb = NULL;
        IDirect3DSurface9 *sysC = NULL;

        hr = IDirect3DDevice9Ex_GetBackBuffer(dev, 0 /*swapchain*/,
                                              0 /*backbuffer*/,
                                              D3DBACKBUFFER_TYPE_MONO, &bb);
        put("D GetBackBuffer hr=0x%08lx\n", (unsigned long)hr);
        if (FAILED(hr) || bb == NULL) {
            ok = 0;
        } else {
            for (i = 0; i < frames; i++) {
                DWORD c = 0xFF000000u | (DWORD)((i * 23) & 0xFF) << 16 |
                          (DWORD)((i * 41) & 0xFF) << 8 |
                          (DWORD)((i * 17) & 0xFF);
                hr = IDirect3DDevice9Ex_ColorFill(dev, bb, NULL, c);
                if (i == 0) {
                    put("D ColorFill(backbuffer) frame0 hr=0x%08lx\n",
                        (unsigned long)hr);
                }
                if (FAILED(hr)) {
                    fail++;
                }
                hr = IDirect3DDevice9Ex_PresentEx(dev, NULL, NULL, NULL, NULL,
                                                  0);
                if (i == 0) {
                    put("D PresentEx frame0 hr=0x%08lx\n", (unsigned long)hr);
                }
                if (FAILED(hr)) {
                    fail++;
                }
                while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageA(&msg);
                }
            }
            put("D 10 frames: failures %d\n", fail);
            if (fail != 0) {
                ok = 0;
            }
            /* preview.121: verify the GPU actually filled the backbuffer */
            hr = IDirect3DDevice9Ex_CreateOffscreenPlainSurface(
                dev, W, H, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &sysC, NULL);
            put("D CreateOffscreenPlainSurface sysC(X8R8G8B8) hr=0x%08lx\n",
                (unsigned long)hr);
            if (FAILED(hr) || sysC == NULL) {
                ok = 0;
            } else {
                if (verify_surface_masked(dev, bb, sysC, "D(backbuffer)",
                                          expect_d, 0x00FFFFFFu) != 0) {
                    ok = 0;
                }
            }
        }
        if (sysC != NULL) {
            IDirect3DSurface9_Release(sysC);
        }
        if (bb != NULL) {
            IDirect3DSurface9_Release(bb);
        }
    }

done:
    put("SUMMARY: surfA mismatches=%d, surfB mismatches=%d\n", g_mismatch_a,
        g_mismatch_b);
    put("RESULT: %s\n", ok ? "PASS" : "FAIL");
    if (surfA != NULL) IDirect3DSurface9_Release(surfA);
    if (surfB != NULL) IDirect3DSurface9_Release(surfB);
    if (sysA != NULL) IDirect3DSurface9_Release(sysA);
    if (sysB != NULL) IDirect3DSurface9_Release(sysB);
    IDirect3DDevice9Ex_Release(dev);
    IDirect3D9Ex_Release(d3d);
    if (g_out != NULL) {
        fclose(g_out);
    }
    return ok ? 0 : 1;
}
