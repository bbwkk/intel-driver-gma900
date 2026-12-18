/*
 * tools/vsync_test.c - D3DKMTWaitForVerticalBlankEvent timing probe.
 * Opens the adapter from the display DC and calls WaitForVerticalBlankEvent
 * 10 times; at 60 Hz the 10 waits should take ~166 ms.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef struct _MY_OPENADAPTERFROMHDC {
    HDC hDc; UINT hAdapter; LUID AdapterLuid; UINT VidPnSourceId;
} MY_OPENADAPTERFROMHDC;
typedef struct _MY_WAITVB {
    UINT hAdapter; UINT hDevice; UINT VidPnSourceId;
} MY_WAITVB;
typedef struct _MY_CLOSEADAPTER { UINT hAdapter; } MY_CLOSEADAPTER;

int main(void)
{
    HMODULE gdi = GetModuleHandleA("gdi32.dll");
    LONG (WINAPI *fnOpen)(MY_OPENADAPTERFROMHDC *) =
        (LONG (WINAPI *)(MY_OPENADAPTERFROMHDC *))GetProcAddress(gdi, "D3DKMTOpenAdapterFromHdc");
    LONG (WINAPI *fnWait)(MY_WAITVB *) =
        (LONG (WINAPI *)(MY_WAITVB *))GetProcAddress(gdi, "D3DKMTWaitForVerticalBlankEvent");
    LONG (WINAPI *fnClose)(const MY_CLOSEADAPTER *) =
        (LONG (WINAPI *)(const MY_CLOSEADAPTER *))GetProcAddress(gdi, "D3DKMTCloseAdapter");
    MY_OPENADAPTERFROMHDC oa;
    MY_WAITVB w;
    HDC hdc;
    LONG nt;
    DWORD t0, t1;
    int i;
    int ok = 0;

    printf("gdi=%p open=%p wait=%p\n", (void *)gdi, (void *)fnOpen, (void *)fnWait);
    if (fnOpen == NULL || fnWait == NULL) {
        return 1;
    }
    hdc = GetDC(NULL);
    memset(&oa, 0, sizeof(oa));
    oa.hDc = hdc;
    nt = fnOpen(&oa);
    printf("OpenAdapterFromHdc nt=0x%08lx hAdapter=%x src=%u\n",
           (unsigned long)nt, (unsigned)oa.hAdapter, (unsigned)oa.VidPnSourceId);
    if (nt != 0) {
        return 1;
    }
    memset(&w, 0, sizeof(w));
    w.hAdapter = oa.hAdapter;
    w.VidPnSourceId = oa.VidPnSourceId;
    t0 = GetTickCount();
    for (i = 0; i < 10; i++) {
        DWORD s0 = GetTickCount();
        nt = fnWait(&w);
        if (nt == 0) ok++;
        printf("wait[%d] nt=0x%08lx dt=%lu ms\n", i, (unsigned long)nt,
               (unsigned long)(GetTickCount() - s0));
    }
    t1 = GetTickCount();
    printf("TOTAL: %d/10 ok, %lu ms (expected ~166 ms at 60 Hz)\n", ok,
           (unsigned long)(t1 - t0));
    if (fnClose != NULL) {
        MY_CLOSEADAPTER ca;
        memset(&ca, 0, sizeof(ca));
        ca.hAdapter = oa.hAdapter;
        fnClose(&ca);
    }
    if (hdc != NULL) ReleaseDC(NULL, hdc);
    return 0;
}
