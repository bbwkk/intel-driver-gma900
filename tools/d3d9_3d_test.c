/*
 * tools/d3d9_3d_test.c - native Direct3D 9 hardware 3D test (preview.124).
 * T1 solid quad, T2 Gouraud triangle, T3 textured quad (ps_2_0 texld),
 * T4 ps_2_0 mad_sat + c0 + def c1, T5 alpha blend, T6 10 frames present.
 */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <string.h>

#define W 256
#define H 256

static void put(const char *s) { printf("%s\n", s); fflush(stdout); }

typedef struct vtx { float x, y, z, rhw; DWORD c; float u, v; } vtx;

static DWORD pattern(int x, int y)
{
    return 0xFF000000u | (((x ^ y) & 0xFF) << 16) | ((y & 0xFF) << 8) | (x & 0xFF);
}

static int readback(IDirect3DDevice9Ex *dev, IDirect3DSurface9 *rt,
                    IDirect3DSurface9 *sys, DWORD *out)
{
    D3DLOCKED_RECT lr;
    D3DSURFACE_DESC d;
    int y;
    HRESULT hr = IDirect3DDevice9Ex_GetRenderTargetData(dev, rt, sys);
    if (FAILED(hr)) return -1;
    IDirect3DSurface9_GetDesc(sys, &d);
    hr = IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY);
    if (FAILED(hr)) return -1;
    for (y = 0; y < H; y++)
        memcpy(out + y * W, (BYTE *)lr.pBits + y * lr.Pitch, W * 4);
    IDirect3DSurface9_UnlockRect(sys);
    return 0;
}

int main(void)
{
    HWND hwnd;
    WNDCLASSA wc;
    IDirect3D9Ex *d3d = NULL;
    IDirect3DDevice9Ex *dev = NULL;
    D3DPRESENT_PARAMETERS pp;
    IDirect3DSurface9 *rt = NULL, *sys = NULL, *bb = NULL;
    IDirect3DTexture9 *tsys = NULL, *ttex = NULL;
    IDirect3DPixelShader9 *ps = NULL;
    DWORD *px = NULL;
    HRESULT hr;
    int ok = 1, i, x, y;
    static DWORD fb[W * H];

    setvbuf(stdout, NULL, _IONBF, 0);
    put("== d3d9_3d_test start ==");
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "gma900_3d_test";
    RegisterClassA(&wc);
    hwnd = CreateWindowA("gma900_3d_test", "3d", WS_OVERLAPPEDWINDOW, 0, 0, W, H,
                         NULL, NULL, wc.hInstance, NULL);
    ShowWindow(hwnd, SW_SHOW);
    hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &d3d);
    if (FAILED(hr) || !d3d) { put("Direct3DCreate9Ex failed"); return 1; }
    memset(&pp, 0, sizeof(pp));
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD; pp.Windowed = TRUE;
    pp.BackBufferWidth = W; pp.BackBufferHeight = H;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    hr = IDirect3D9Ex_CreateDeviceEx(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL,
                                     hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING |
                                     D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev);
    printf("CreateDeviceEx hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr) || !dev) return 1;
    IDirect3DDevice9Ex_SetRenderState(dev, D3DRS_ZENABLE, FALSE);
    IDirect3DDevice9Ex_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice9Ex_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice9Ex_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice9Ex_SetRenderState(dev, D3DRS_SCISSORTESTENABLE, FALSE);
    IDirect3DDevice9Ex_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
    IDirect3DDevice9Ex_CreateRenderTarget(dev, W, H, D3DFMT_A8R8G8B8,
                                          D3DMULTISAMPLE_NONE, 0, FALSE, &rt, NULL);
    IDirect3DDevice9Ex_CreateOffscreenPlainSurface(dev, W, H, D3DFMT_A8R8G8B8,
                                                   D3DPOOL_SYSTEMMEM, &sys, NULL);
    px = (DWORD *)malloc(W * H * 4);
    if (!rt || !sys || !bb || !px) { put("resource create failed"); return 1; }

    /* ---- T1 solid quad ---- */
    IDirect3DDevice9Ex_SetRenderTarget(dev, 0, rt);
    IDirect3DDevice9Ex_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF102030, 1.0f, 0);
    IDirect3DDevice9Ex_BeginScene(dev);
    {
        vtx q[6] = {
            { 31.5f, 31.5f, 0.5f, 1.0f, 0xFFFF4080, 0, 0 },
            { 223.5f, 31.5f, 0.5f, 1.0f, 0xFFFF4080, 0, 0 },
            { 223.5f, 223.5f, 0.5f, 1.0f, 0xFFFF4080, 0, 0 },
            { 31.5f, 31.5f, 0.5f, 1.0f, 0xFFFF4080, 0, 0 },
            { 223.5f, 223.5f, 0.5f, 1.0f, 0xFFFF4080, 0, 0 },
            { 31.5f, 223.5f, 0.5f, 1.0f, 0xFFFF4080, 0, 0 } };
        IDirect3DDevice9Ex_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
        IDirect3DDevice9Ex_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, q, sizeof(vtx));
    }
    IDirect3DDevice9Ex_EndScene(dev);
    {
        DWORD exp_in = 0xFFFF4080, exp_out = 0xFF102030;
        DWORD first = 0; int bx = -1, by = -1, mism = 0;
        if (readback(dev, rt, sys, fb) != 0) { ok = 0; put("T1 readback failed"); }
        else {
            for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
                DWORD e = (x >= 32 && x < 224 && y >= 32 && y < 224) ? exp_in : exp_out;
                if ((fb[y * W + x] & 0x00FFFFFF) != (e & 0x00FFFFFF)) {
                    if (!mism) { first = fb[y * W + x]; bx = x; by = y; }
                    mism++;
                }
            }
            printf("T1 solid quad: mismatches %d / 65536 (first %d,%d got 0x%08lx)\n",
                   mism, bx, by, (unsigned long)first);
            if (mism) ok = 0;
        }
    }

    /* ---- T2 Gouraud triangle ---- */
    IDirect3DDevice9Ex_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
    IDirect3DDevice9Ex_BeginScene(dev);
    {
        vtx t[3] = {
            { 31.5f, 223.5f, 0.5f, 1.0f, 0xFFFF0000, 0, 0 },
            { 223.5f, 223.5f, 0.5f, 1.0f, 0xFF00FF00, 0, 0 },
            { 127.5f, 31.5f, 0.5f, 1.0f, 0xFF0000FF, 0, 0 } };
        IDirect3DDevice9Ex_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, t, sizeof(vtx));
    }
    IDirect3DDevice9Ex_EndScene(dev);
    {
        int mism = 0, nz = 0, r_ok, g_ok, b_ok;
        DWORD c, p, cc;
        if (readback(dev, rt, sys, fb) != 0) { ok = 0; }
        c = fb[160 * W + 128];
        p = fb[216 * W + 48]; r_ok = (((p >> 16) & 255) > ((p >> 8) & 255) && ((p >> 16) & 255) > (p & 255));
        p = fb[216 * W + 208]; g_ok = (((p >> 8) & 255) > ((p >> 16) & 255) && ((p >> 8) & 255) > (p & 255));
        p = fb[64 * W + 128]; b_ok = ((p & 255) > ((p >> 16) & 255) && (p & 255) > ((p >> 8) & 255));
        for (i = 0; i < W * H; i++) if ((fb[i] & 0xFFFFFF) != 0) nz++;
        cc = fb[10 * W + 10];
        printf("T2 Gouraud: (10,10)=0x%08lx center=0x%08lx rgb=%lu,%lu,%lu dom=%d/%d/%d nz=%d\n",
               (unsigned long)cc, (unsigned long)c, (unsigned long)((c >> 16) & 255),
               (unsigned long)((c >> 8) & 255), (unsigned long)(c & 255),
               r_ok, g_ok, b_ok, nz);
        if (cc != 0xFF000000 || !(((c >> 16) & 255) > 30 && ((c >> 8) & 255) > 30 &&
            (c & 255) > 30) || !r_ok || !g_ok || !b_ok || nz < 16000 || nz > 21000) ok = 0;
        (void)mism;
    }

    /* textures + PS 2.0 bytecode */
    IDirect3DDevice9Ex_CreateTexture(dev, W, H, 1, 0, D3DFMT_A8R8G8B8,
                                     D3DPOOL_SYSTEMMEM, &tsys, NULL);
    IDirect3DDevice9Ex_CreateTexture(dev, W, H, 1, 0, D3DFMT_A8R8G8B8,
                                     D3DPOOL_DEFAULT, &ttex, NULL);
    {
        D3DLOCKED_RECT lr;
        IDirect3DTexture9_LockRect(tsys, 0, &lr, NULL, 0);
        for (y = 0; y < H; y++) for (x = 0; x < W; x++)
            *(DWORD *)((BYTE *)lr.pBits + y * lr.Pitch + x * 4) = pattern(x, y);
        IDirect3DTexture9_UnlockRect(tsys, 0);
        IDirect3DDevice9Ex_UpdateTexture(dev, tsys, ttex);
    }
    IDirect3DDevice9Ex_SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    IDirect3DDevice9Ex_SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    IDirect3DDevice9Ex_SetSamplerState(dev, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    IDirect3DDevice9Ex_SetSamplerState(dev, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

    /* T3: texld; mov oC0, r0 */
    {
        static const DWORD code[] = {
            0xffff0200u,                              /* ps_2_0 */
            0x0200001fu, 0x80000000u, 0xb00f0000u,    /* dcl t0.xyzw */
            0x0200001fu, 0x90000000u, 0xa00f0800u,    /* dcl_2d s0 */
            0x03000042u, 0x800f0000u, 0xb0e40000u, 0xa0e40800u, /* texld r0, t0, s0 */
            0x02000001u, 0x800f0800u, 0x80e40000u,    /* mov oC0, r0 */
            0x0000ffffu                               /* end */
        };
        hr = IDirect3DDevice9Ex_CreatePixelShader(dev, code, &ps);
        printf("CreatePixelShader(T3) hr=0x%08lx ps=%p\n", (unsigned long)hr, (void *)ps);
        fflush(stdout);
        if (FAILED(hr) || ps == NULL) ok = 0;
        IDirect3DDevice9Ex_SetPixelShader(dev, ps);
    }
    IDirect3DDevice9Ex_SetTexture(dev, 0, ttex);
    IDirect3DDevice9Ex_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF112233, 1.0f, 0);
    IDirect3DDevice9Ex_BeginScene(dev);
    {
        float u0 = 40.0f / 256.0f, v0 = 40.0f / 256.0f, u1 = 200.0f / 256.0f, v1 = 200.0f / 256.0f;
        vtx q[6] = {
            { 39.5f, 39.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u0, v0 },
            { 199.5f, 39.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u1, v0 },
            { 199.5f, 199.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u1, v1 },
            { 39.5f, 39.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u0, v0 },
            { 199.5f, 199.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u1, v1 },
            { 39.5f, 199.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u0, v1 } };
        IDirect3DDevice9Ex_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
        IDirect3DDevice9Ex_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, q, sizeof(vtx));
    }
    IDirect3DDevice9Ex_EndScene(dev);
    {
        int mism = 0, bx = -1, by = -1; DWORD first = 0;
        if (readback(dev, rt, sys, fb) != 0) ok = 0;
        else {
            for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
                DWORD e = (x >= 40 && x < 200 && y >= 40 && y < 200) ? pattern(x, y) : 0xFF112233u;
                if (fb[y * W + x] != e) { if (!mism) { first = fb[y * W + x]; bx = x; by = y; } mism++; }
            }
            printf("T3 textured quad: mismatches %d / 65536 (first %d,%d got 0x%08lx)\n",
                   mism, bx, by, (unsigned long)first);
            if (mism) ok = 0;
        }
    }

    /* T4: mad_sat oC0, r0, c0, c1 (def c1) */
    {
        static const DWORD code[] = {
            0xffff0200u,                              /* ps_2_0 */
            0x05000051u, 0xa00f0001u,                 /* def c1, 0.25, 0.0, 0.125, 0.0 */
            0x3e800000u, 0x00000000u, 0x3e000000u, 0x00000000u,
            0x0200001fu, 0x80000000u, 0xb00f0000u,    /* dcl t0.xyzw */
            0x0200001fu, 0x90000000u, 0xa00f0800u,    /* dcl_2d s0 */
            0x03000042u, 0x800f0000u, 0xb0e40000u, 0xa0e40800u, /* texld r0, t0, s0 */
            0x02000001u, 0x800f0001u, 0xa0e40001u,    /* mov r1, c1 */
            0x04000004u, 0x801f0001u, 0x80e40000u, 0xa0e40000u, 0x80e40001u, /* mad_sat r1, r0, c0, r1 */
            0x02000001u, 0x800f0800u, 0x80e40001u,    /* mov oC0, r1 */
            0x0000ffffu                               /* end */
        };
        float c0[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
        IDirect3DDevice9Ex_SetPixelShader(dev, NULL);
        if (ps) { IDirect3DPixelShader9_Release(ps); ps = NULL; }
        hr = IDirect3DDevice9Ex_CreatePixelShader(dev, code, &ps);
        printf("CreatePixelShader(T4) hr=0x%08lx ps=%p\n", (unsigned long)hr, (void *)ps);
        fflush(stdout);
        if (FAILED(hr) || ps == NULL) ok = 0;
        IDirect3DDevice9Ex_SetPixelShader(dev, ps);
        IDirect3DDevice9Ex_SetPixelShaderConstantF(dev, 0, c0, 1);
        IDirect3DDevice9Ex_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF112233, 1.0f, 0);
        IDirect3DDevice9Ex_BeginScene(dev);
        {
            float u0 = 40.0f / 256.0f, v0 = 40.0f / 256.0f, u1 = 200.0f / 256.0f, v1 = 200.0f / 256.0f;
            vtx q[6] = {
                { 39.5f, 39.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u0, v0 },
                { 199.5f, 39.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u1, v0 },
                { 199.5f, 199.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u1, v1 },
                { 39.5f, 39.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u0, v0 },
                { 199.5f, 199.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u1, v1 },
                { 39.5f, 199.5f, 0.5f, 1.0f, 0xFFFFFFFFu, u0, v1 } };
            IDirect3DDevice9Ex_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
            IDirect3DDevice9Ex_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, q, sizeof(vtx));
        }
        IDirect3DDevice9Ex_EndScene(dev);
        {
            int mism = 0;
            if (readback(dev, rt, sys, fb) != 0) ok = 0;
            else {
                for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
                    DWORD e, g = fb[y * W + x];
                    if (x >= 40 && x < 200 && y >= 40 && y < 200) {
                        DWORD p = pattern(x, y);
                        int r = (int)(((p >> 16) & 255) * 0.5f + 64.0f + 0.5f);
                        int gg = (int)(((p >> 8) & 255) * 0.5f + 0.5f);
                        int b = (int)((p & 255) * 0.5f + 32.0f + 0.5f);
                        int dr = (int)((g >> 16) & 255) - r;
                        int dg = (int)((g >> 8) & 255) - gg;
                        int db = (int)(g & 255) - b;
                        if (dr < -3 || dr > 3 || dg < -3 || dg > 3 || db < -3 || db > 3) mism++;
                    } else {
                        e = 0xFF112233u;
                        if ((g & 0xFFFFFF) != (e & 0xFFFFFF)) mism++;
                    }
                }
                printf("T4 mad_sat + consts: mismatches %d / 65536\n", mism);
                if (mism) ok = 0;
            }
        }
        if (ps) { IDirect3DPixelShader9_Release(ps); ps = NULL; }
        IDirect3DDevice9Ex_SetPixelShader(dev, NULL);
    }

    /* T5: hardware alpha blend (SRCALPHA / INVSRCALPHA) */
    IDirect3DDevice9Ex_SetTexture(dev, 0, NULL);
    IDirect3DDevice9Ex_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, TRUE);
    IDirect3DDevice9Ex_SetRenderState(dev, D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    IDirect3DDevice9Ex_SetRenderState(dev, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    IDirect3DDevice9Ex_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF204080, 1.0f, 0);
    IDirect3DDevice9Ex_BeginScene(dev);
    {
        vtx q[6] = {
            { 63.5f, 63.5f, 0.5f, 1.0f, 0x80FF0000u, 0, 0 },
            { 191.5f, 63.5f, 0.5f, 1.0f, 0x80FF0000u, 0, 0 },
            { 191.5f, 191.5f, 0.5f, 1.0f, 0x80FF0000u, 0, 0 },
            { 63.5f, 63.5f, 0.5f, 1.0f, 0x80FF0000u, 0, 0 },
            { 191.5f, 191.5f, 0.5f, 1.0f, 0x80FF0000u, 0, 0 },
            { 63.5f, 191.5f, 0.5f, 1.0f, 0x80FF0000u, 0, 0 } };
        IDirect3DDevice9Ex_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
        IDirect3DDevice9Ex_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, q, sizeof(vtx));
    }
    IDirect3DDevice9Ex_EndScene(dev);
    {
        int mism = 0; DWORD c = 0;
        if (readback(dev, rt, sys, fb) != 0) ok = 0;
        else {
            c = fb[128 * W + 128];
            for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
                DWORD g = fb[y * W + x];
                if (x >= 64 && x < 192 && y >= 64 && y < 192) {
                    int r = (g >> 16) & 255, gg = (g >> 8) & 255, b = g & 255;
                    if (r < 139 || r > 147 || gg < 28 || gg > 36 || b < 60 || b > 68) mism++;
                } else if ((g & 0xFFFFFF) != 0x204080u) mism++;
            }
            printf("T5 alpha blend: mis=%d center=0x%08lx (r=%lu g=%lu b=%lu)\n",
                   mism, (unsigned long)c, (unsigned long)((c >> 16) & 255),
                   (unsigned long)((c >> 8) & 255), (unsigned long)(c & 255));
            if (mism) ok = 0;
        }
    }
    IDirect3DDevice9Ex_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE);

    /* T6: 10 frames present on the backbuffer */
    IDirect3DDevice9Ex_SetRenderTarget(dev, 0, bb);
    {
        int frames = 0;
        for (i = 0; i < 10; i++) {
            DWORD col = 0xFF000000u | ((DWORD)(i * 23) << 16) | ((DWORD)(i * 41) << 8) | (DWORD)(i * 17);
            vtx q[6];
            IDirect3DDevice9Ex_Clear(dev, 0, NULL, D3DCLEAR_TARGET, col, 1.0f, 0);
            IDirect3DDevice9Ex_BeginScene(dev);
            q[0].x = 31.5f; q[0].y = 31.5f; q[0].z = 0.5f; q[0].rhw = 1.0f; q[0].c = 0xFF00FF00u; q[0].u = q[0].v = 0;
            q[1] = q[3] = q[0]; q[1].x = 223.5f; q[3].y = 223.5f; q[2] = q[3]; q[2].x = 223.5f;
            q[4] = q[3]; q[5] = q[0]; q[5].y = 223.5f; q[5].x = 31.5f;
            IDirect3DDevice9Ex_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
            IDirect3DDevice9Ex_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, q, sizeof(vtx));
            IDirect3DDevice9Ex_EndScene(dev);
            if (SUCCEEDED(IDirect3DDevice9Ex_PresentEx(dev, NULL, NULL, NULL, NULL, 0))) frames++;
            {
                MSG msg;
                while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageA(&msg);
                }
            }
        }
        fflush(stdout);
        printf("T6 present: %d / 10 frames\n", frames);
        if (frames != 10) ok = 0;
    }

    printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    free(px);
    return ok ? 0 : 1;
}
