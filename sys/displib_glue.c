/*
 * sys/displib_glue.c - symbols that Microsoft's Displib/CRT expect from the
 * kernel but that MinGW's link does not provide.
 *
 * Only compiled into the gate-open build (GMA900_WDDM_ABI_CONFIRMED=1), where
 * displib.lib implements DxgkInitialize().  libcntpr.lib (the kernel CRT pulled
 * in by displib) references:
 *
 *   __invalid_parameter  - would terminate the process; a no-op stub is enough
 *                          for the formatting helpers displib uses;
 *   _KeTickCount         - used only to seed the /GS security cookie, so any
 *                          value works.
 *
 * Nothing here runs in the gate-closed build.
 */
#include <ntddk.h>

#if GMA900_WDDM_ABI_CONFIRMED
/* libcntpr's /GS support: randomise the security cookie the way MSVC's
 * GsDriverEntry would before DriverEntry runs. */
void gma900_security_init_cookie(void)
{
    void crt_security_init_cookie(void) __asm__("___security_init_cookie");
    crt_security_init_cookie();
}
#else
void gma900_security_init_cookie(void)
{
}
#endif

void gma900_invalid_parameter(void) __asm__("__invalid_parameter");
void gma900_invalid_parameter(void)
{
}

unsigned long gma900_ke_tick_count __asm__("_KeTickCount") = 1;
