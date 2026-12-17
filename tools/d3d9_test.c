/*
 * tools/d3d9_test.c - minimal Direct3D9Ex bring-up check for gma900umd.dll.
 * Usage: d3d9_test.exe [seconds]
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <string.h>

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

    if (argc > 1) {
        secs = atoi(argv[1]);
        if (secs < 1) secs = 1;
    }
    hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &d3d);
    printf("Direct3DCreate9Ex hr=0x%08lx d3d=%p\n", (unsigned long)hr, (void *)d3d);
    if (FAILED(hr) || d3d == NULL) {
        return 1;
    }
    memset(&id, 0, sizeof(id));
    hr = IDirect3D9Ex_GetAdapterIdentifier(d3d, D3DADAPTER_DEFAULT, 0, &id);
    printf("GetAdapterIdentifier hr=0x%08lx desc='%s' driver='%s'\n",
           (unsigned long)hr, id.Description, id.Driver);
    memset(&caps, 0, sizeof(caps));
    hr = IDirect3D9Ex_GetDeviceCaps(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps);
    printf("GetDeviceCaps hr=0x%08lx PS=0x%lx VS=0x%lx MaxTex=%lux%lu\n",
           (unsigned long)hr, (unsigned long)caps.PixelShaderVersion,
           (unsigned long)caps.VertexShaderVersion,
           (unsigned long)caps.MaxTextureWidth,
           (unsigned long)caps.MaxTextureHeight);
    memset(&pp, 0, sizeof(pp));
    pp.BackBufferWidth = 640;
    pp.BackBufferHeight = 480;
    pp.BackBufferFormat = D3DFMT_A8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = GetDesktopWindow();
    pp.Windowed = TRUE;
    hr = IDirect3D9Ex_CreateDeviceEx(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL,
                                     GetDesktopWindow(),
                                     D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp,
                                     NULL, &dev);
    printf("CreateDeviceEx hr=0x%08lx dev=%p\n", (unsigned long)hr, (void *)dev);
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
            printf("Clear hr=0x%08lx\n", (unsigned long)hr);
        }
        hr = IDirect3DDevice9Ex_PresentEx(dev, NULL, NULL, NULL, NULL, 0);
        if (i == 0) {
            printf("PresentEx hr=0x%08lx\n", (unsigned long)hr);
        }
        Sleep(100);
    }
    printf("done %d presents\n", i);
    IDirect3DDevice9Ex_Release(dev);
    IDirect3D9Ex_Release(d3d);
    return 0;
}
