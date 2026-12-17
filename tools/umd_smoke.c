/*
 * tools/umd_smoke.c - load gma900umd.dll and call its OpenAdapter export.
 * Verifies the export name is undecorated (d3d9.dll uses GetProcAddress)
 * and that the adapter function table comes back filled.
 * Build (see scripts/build_and_test.sh):
 *   i686-w64-mingw32-gcc -std=c11 -O2 -D_WIN32_WINNT=0x0601 \
 *       tools/umd_smoke.c -o tools/umd_smoke.exe -idirafter .toolchain/umdinc
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <d3d9types.h>
#include <d3d9caps.h>
#include <d3dumddi.h>

typedef HRESULT (APIENTRY *UMD_OPENADAPTER)(D3DDDIARG_OPENADAPTER *);

int main(void)
{
    HMODULE mod;
    UMD_OPENADAPTER open;
    D3DDDIARG_OPENADAPTER arg;
    D3DDDI_ADAPTERFUNCS funcs;
    D3DDDI_ADAPTERCALLBACKS cbs;
    HRESULT hr;
    D3DDDIARG_GETCAPS gc;
    D3DCAPS9 caps;

    mod = LoadLibraryA("gma900umd.dll");
    if (mod == NULL) {
        printf("LoadLibrary failed: %lu\n", (unsigned long)GetLastError());
        return 1;
    }
    printf("gma900umd.dll loaded at %p\n", (void *)mod);
    open = (UMD_OPENADAPTER)GetProcAddress(mod, "OpenAdapter");
    printf("GetProcAddress(OpenAdapter) = %p\n", (void *)open);
    if (open == NULL) {
        return 2;
    }
    memset(&arg, 0, sizeof(arg));
    memset(&funcs, 0, sizeof(funcs));
    memset(&cbs, 0, sizeof(cbs));
    arg.Interface = D3D_UMD_INTERFACE_VERSION;
    arg.Version = 0x00010000;
    arg.pAdapterCallbacks = &cbs;
    arg.pAdapterFuncs = &funcs;
    hr = open(&arg);
    printf("OpenAdapter hr=0x%08lx hAdapter=%p DriverVersion=0x%lx\n",
           (unsigned long)hr, arg.hAdapter,
           (unsigned long)arg.DriverVersion);
    printf("funcs: GetCaps=%p CreateDevice=%p CloseAdapter=%p\n",
           (void *)funcs.pfnGetCaps, (void *)funcs.pfnCreateDevice,
           (void *)funcs.pfnCloseAdapter);
    if (hr == S_OK && funcs.pfnGetCaps != NULL) {
        memset(&gc, 0, sizeof(gc));
        memset(&caps, 0, sizeof(caps));
        gc.Type = D3DDDICAPS_GETD3D9CAPS;
        gc.pData = &caps;
        gc.DataSize = sizeof(caps);
        hr = funcs.pfnGetCaps(arg.hAdapter, &gc);
        printf("GetCaps(GETD3D9CAPS) hr=0x%08lx DeviceType=%lu PS=0x%lx VS=0x%lx "
               "MaxTex=%lux%lu\n",
               (unsigned long)hr, (unsigned long)caps.DeviceType,
               (unsigned long)caps.PixelShaderVersion,
               (unsigned long)caps.VertexShaderVersion,
               (unsigned long)caps.MaxTextureWidth,
               (unsigned long)caps.MaxTextureHeight);
    }
    if (hr == S_OK && funcs.pfnCreateDevice != NULL) {
        D3DDDIARG_CREATEDEVICE cd;
        D3DDDI_DEVICEFUNCS devfuncs;
        D3DDDI_DEVICECALLBACKS devcbs;
        memset(&cd, 0, sizeof(cd));
        memset(&devfuncs, 0, sizeof(devfuncs));
        memset(&devcbs, 0, sizeof(devcbs));
        cd.Interface = D3D_UMD_INTERFACE_VERSION;
        cd.Version = 0x00010000;
        cd.pCallbacks = &devcbs;
        cd.pDeviceFuncs = &devfuncs;
        cd.CommandBufferSize = 0x1000;
        cd.AllocationListSize = 4;
        cd.PatchLocationListSize = 4;
        hr = funcs.pfnCreateDevice(arg.hAdapter, &cd);
        printf("CreateDevice hr=0x%08lx hDevice=%p Clear=%p Present=%p "
               "CreateResource=%p OpenResource=%p DrawPrimitive2=%p\n",
               (unsigned long)hr, cd.hDevice, (void *)devfuncs.pfnClear,
               (void *)devfuncs.pfnPresent, (void *)devfuncs.pfnCreateResource,
               (void *)devfuncs.pfnOpenResource,
               (void *)devfuncs.pfnDrawPrimitive2);
        if (hr == S_OK && devfuncs.pfnDestroyDevice != NULL) {
            HRESULT hr2 = devfuncs.pfnDestroyDevice(cd.hDevice);
            printf("DestroyDevice hr=0x%08lx\n", (unsigned long)hr2);
        }
    }
    if (funcs.pfnCloseAdapter != NULL) {
        hr = funcs.pfnCloseAdapter(arg.hAdapter);
        printf("CloseAdapter hr=0x%08lx\n", (unsigned long)hr);
    }
    return 0;
}
