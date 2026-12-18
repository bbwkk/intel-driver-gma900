/*
 * tools/d3d10l9_test.c - D3D10 Feature Level 9_1 via d3d10level9 (Windows 7).
 * dwm.exe/milcore uses Direct3D 10.1 on top of the D3D9 UMD
 * (d3d10level9.dll, FL 9_1), so this is the DWM bring-up probe.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <d3d10_1.h>
#include <dxgi.h>

typedef HRESULT (WINAPI *PFN_D3D10CREATE1)(
    IDXGIAdapter *pAdapter, D3D10_DRIVER_TYPE DriverType, HMODULE Software,
    UINT Flags, D3D10_FEATURE_LEVEL1 HardwareLevel, UINT SDKVersion,
    ID3D10Device1 **ppDevice);

int main(void)
{
    HMODULE mod = LoadLibraryA("d3d10_1.dll");
    PFN_D3D10CREATE1 create1;
    ID3D10Device1 *dev = NULL;
    HRESULT hr;

    printf("d3d10_1.dll = %p\n", (void *)mod);
    if (mod == NULL) {
        printf("LoadLibrary failed err=%lu\n", (unsigned long)GetLastError());
        return 1;
    }
    create1 = (PFN_D3D10CREATE1)GetProcAddress(mod, "D3D10CreateDevice1");
    printf("D3D10CreateDevice1 = %p\n", (void *)create1);
    if (create1 == NULL) {
        return 2;
    }
    hr = create1(NULL, D3D10_DRIVER_TYPE_HARDWARE, NULL, 0,
                 D3D10_FEATURE_LEVEL_9_1, D3D10_1_SDK_VERSION, &dev);
    printf("D3D10CreateDevice1(HARDWARE, FL 9_1) hr=0x%08lx dev=%p\n",
           (unsigned long)hr, (void *)dev);
    {
        ID3D10Device1 *d2 = NULL;
        HRESULT h2 = create1(NULL, D3D10_DRIVER_TYPE_WARP, NULL, 0,
                             D3D10_FEATURE_LEVEL_9_1, D3D10_1_SDK_VERSION, &d2);
        printf("D3D10CreateDevice1(WARP, FL 9_1) hr=0x%08lx dev=%p\n",
               (unsigned long)h2, (void *)d2);
        if (d2 != NULL) d2->lpVtbl->Release(d2);
    }
    {
        HMODULE m10 = LoadLibraryA("d3d10.dll");
        PFN_D3D10CREATE1 c10 = (PFN_D3D10CREATE1)(m10 ? GetProcAddress(m10, "D3D10CreateDevice") : NULL);
        ID3D10Device1 *d3 = NULL;
        HRESULT h3 = c10 ? ((HRESULT (WINAPI *)(IDXGIAdapter*, D3D10_DRIVER_TYPE, HMODULE, UINT, UINT, ID3D10Device1**))c10)(
            NULL, D3D10_DRIVER_TYPE_HARDWARE, NULL, 0, 0, &d3) : (HRESULT)0x80004005;
        printf("D3D10CreateDevice(HARDWARE, d3d10.dll) hr=0x%08lx dev=%p\n",
               (unsigned long)h3, (void *)d3);
        if (d3 != NULL) d3->lpVtbl->Release(d3);
    }
    if (dev != NULL) {
        D3D10_FEATURE_LEVEL1 fl = dev->lpVtbl->GetFeatureLevel(dev);
        printf("FeatureLevel=0x%x\n", (unsigned)fl);
        dev->lpVtbl->Release(dev);
    }
    return hr == S_OK ? 0 : 3;
}
