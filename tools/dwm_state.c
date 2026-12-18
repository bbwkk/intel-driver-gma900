/* tools/dwm_state.c - print DwmIsCompositionEnabled() and dwm.exe status. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <stdio.h>

int main(void)
{
    BOOL en = FALSE;
    HRESULT hr = DwmIsCompositionEnabled(&en);
    printf("DwmIsCompositionEnabled hr=0x%08lx enabled=%d\n",
           (unsigned long)hr, en ? 1 : 0);
    return 0;
}
