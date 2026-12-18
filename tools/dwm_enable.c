/* tools/dwm_enable.c - enable DWM composition for 3 s, probe, disable. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <stdio.h>

int main(void)
{
    BOOL en = FALSE;
    HRESULT hr;
    hr = DwmIsCompositionEnabled(&en);
    printf("initial enabled=%d hr=0x%08lx\n", en ? 1 : 0, (unsigned long)hr);
    hr = DwmEnableComposition(DWM_EC_ENABLECOMPOSITION);
    printf("DwmEnableComposition(ENABLE) hr=0x%08lx\n", (unsigned long)hr);
    Sleep(3000);
    hr = DwmIsCompositionEnabled(&en);
    printf("after enable enabled=%d hr=0x%08lx\n", en ? 1 : 0, (unsigned long)hr);
    hr = DwmEnableComposition(DWM_EC_DISABLECOMPOSITION);
    printf("DwmEnableComposition(DISABLE) hr=0x%08lx\n", (unsigned long)hr);
    Sleep(1000);
    hr = DwmIsCompositionEnabled(&en);
    printf("after disable enabled=%d hr=0x%08lx\n", en ? 1 : 0, (unsigned long)hr);
    return 0;
}
