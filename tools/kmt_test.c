/*
 * tools/kmt_test.c - raw D3DKMT display mode list diagnostics (session 0 OK).
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef struct _MY_D3DKMT_DISPLAYMODE {
    UINT Width, Height, Format, IntegerRefreshRate;
    UINT RefreshNum, RefreshDen;
    UINT ScanLineOrdering, DisplayOrientation, DisplayFixedOutput, Flags, Pad;
} MY_D3DKMT_DISPLAYMODE;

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

typedef struct _MY_CLOSEADAPTER { UINT hAdapter; } MY_CLOSEADAPTER;
typedef struct _MY_QUERYADAPTERINFO {
    UINT hAdapter;
    UINT Type;
    void *pData;
    UINT DataSize;
} MY_QUERYADAPTERINFO;

int main(void)
{
    HMODULE gdi = GetModuleHandleA("gdi32.dll");
    LONG (WINAPI *fnOpen)(MY_OPENADAPTERFROMHDC *) =
        (LONG (WINAPI *)(MY_OPENADAPTERFROMHDC *))GetProcAddress(gdi, "D3DKMTOpenAdapterFromHdc");
    LONG (WINAPI *fnList)(MY_GETDISPLAYMODELIST *) =
        (LONG (WINAPI *)(MY_GETDISPLAYMODELIST *))GetProcAddress(gdi, "D3DKMTGetDisplayModeList");
    LONG (WINAPI *fnClose)(const MY_CLOSEADAPTER *) =
        (LONG (WINAPI *)(const MY_CLOSEADAPTER *))GetProcAddress(gdi, "D3DKMTCloseAdapter");
    LONG (WINAPI *fnQuery)(MY_QUERYADAPTERINFO *) =
        (LONG (WINAPI *)(MY_QUERYADAPTERINFO *))GetProcAddress(gdi, "D3DKMTQueryAdapterInfo");
    MY_OPENADAPTERFROMHDC oa;
    LONG nt;
    HDC hdc;

    printf("gdi=%p open=%p list=%p query=%p\n", (void *)gdi, (void *)fnOpen,
           (void *)fnList, (void *)fnQuery);
    if (fnOpen == NULL || fnList == NULL) {
        return 1;
    }
    hdc = GetDC(NULL);
    printf("hdc=%p\n", (void *)hdc);
    memset(&oa, 0, sizeof(oa));
    oa.hDc = hdc;
    nt = fnOpen(&oa);
    printf("D3DKMTOpenAdapterFromHdc nt=0x%08lx hAdapter=%x luid=%08x:%08x src=%u\n",
           (unsigned long)nt, (unsigned)oa.hAdapter,
           (unsigned)oa.AdapterLuid.HighPart, (unsigned)oa.AdapterLuid.LowPart,
           (unsigned)oa.VidPnSourceId);
    if (nt == 0) {
        UINT i;
        MY_GETDISPLAYMODELIST gl;
        MY_D3DKMT_DISPLAYMODE modes[64];
        memset(&gl, 0, sizeof(gl));
        gl.hAdapter = oa.hAdapter;
        gl.VidPnSourceId = oa.VidPnSourceId;
        gl.pModeList = modes;
        gl.ModeCount = 64;
        memset(modes, 0, sizeof(modes));
        nt = fnList(&gl);
        printf("D3DKMTGetDisplayModeList nt=0x%08lx count=%u\n",
               (unsigned long)nt, (unsigned)gl.ModeCount);
        for (i = 0; i < gl.ModeCount && i < 8; i++) {
            printf("  mode[%u] %ux%u fmt=%u rr=%u %u/%u scanline=%u orient=%u "
                   "fixed=%u flags=%x\n", i,
                   (unsigned)modes[i].Width, (unsigned)modes[i].Height,
                   (unsigned)modes[i].Format,
                   (unsigned)modes[i].IntegerRefreshRate,
                   (unsigned)modes[i].RefreshNum, (unsigned)modes[i].RefreshDen,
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
    return 0;
}
