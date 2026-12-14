/*
 * tools/gma900_bind.c - force-bind gma900.inf to the GMA 900 display adapter.
 *
 * Why this exists: gma900.inf is unsigned in the Stage 1 package, so Windows
 * ranks it below the signed in-box "Standard VGA" driver and both
 * `pnputil -i -a` and "Update driver -> search automatically" pick the VGA
 * driver instead.  Device Manager's "Have Disk" flow overrides that ranking,
 * and this tool does the same thing programmatically through the documented
 * newdev.dll API:
 *
 *   UpdateDriverForPlugAndPlayDevicesW(..., INSTALLFLAG_FORCE)
 *
 * (this is what `devcon update` does).  It targets the hardware ID of PCI
 * function 0 only, so there is no way to accidentally select the legacy
 * "Video Controller" (DEV_2792) device, which this driver does not support.
 *
 * Build (part of scripts/build_and_test.sh):
 *   i686-w64-mingw32-gcc -std=c11 -Wall -Wextra -Werror -O2 \
 *       tools/gma900_bind.c -o dist/gma900-bind.exe -lnewdev
 */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <newdev.h>
#include <stdio.h>

#define GMA900_HARDWARE_ID L"PCI\\VEN_8086&DEV_2592"
#define GMA900_INF_NAME L"gma900.inf"

static void print_last_error(const char *what)
{
    DWORD error = GetLastError();
    char *message = NULL;

    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                       FORMAT_MESSAGE_IGNORE_INSERTS,
                   NULL, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                   (LPSTR)&message, 0, NULL);
    printf("%s failed (error %lu): %s\n", what, (unsigned long)error,
           message != NULL ? message : "(no description)");
    if (message != NULL) {
        LocalFree(message);
    }
}

static int build_inf_path(wchar_t *inf, DWORD capacity)
{
    wchar_t module[MAX_PATH];
    DWORD length = GetModuleFileNameW(NULL, module, MAX_PATH);
    DWORD i;

    if (length == 0 || length >= MAX_PATH) {
        return 0;
    }
    for (i = length; i > 0; i--) {
        if (module[i - 1] == L'\\') {
            break;
        }
    }
    if (i == 0 || i + (DWORD)wcslen(GMA900_INF_NAME) + 1 > capacity) {
        return 0;
    }
    wcsncpy(inf, module, i);
    inf[i] = L'\0';
    wcscat(inf, GMA900_INF_NAME);
    return 1;
}

int main(void)
{
    wchar_t inf[MAX_PATH];
    BOOL reboot_required = FALSE;

    printf("gma900 bind tool\n");
    printf("================\n");

    if (!build_inf_path(inf, MAX_PATH)) {
        printf("error: cannot resolve the path to %ls\n", GMA900_INF_NAME);
        return 2;
    }
    if (GetFileAttributesW(inf) == INVALID_FILE_ATTRIBUTES) {
        printf("error: %ls not found next to this tool\n", inf);
        printf("       put gma900-bind.exe in the folder with gma900.inf\n");
        return 2;
    }

    printf("INF        : %ls\n", inf);
    printf("hardware ID: %ls (PCI function 0)\n", GMA900_HARDWARE_ID);
    printf("forcing the driver package onto the adapter ...\n\n");
    printf("If Windows asks whether to install an unverified driver, choose\n");
    printf("\"Install this driver software anyway\".\n\n");

    if (UpdateDriverForPlugAndPlayDevicesW(NULL, GMA900_HARDWARE_ID, inf,
                                           INSTALLFLAG_FORCE,
                                           &reboot_required)) {
        printf("OK: the driver package is bound to the GMA 900 adapter.\n");
        printf("Reboot: %s.\n",
               reboot_required ? "required" : "recommended (not required)");
        printf("\nAfter the reboot the device is expected to report code 10:\n");
        printf("that is the Stage 1 WDDM ABI gate refusing to start, not an\n");
        printf("installation error.  Check DbgPrint with collect-logs.bat.\n");
        return 0;
    }

    print_last_error("UpdateDriverForPlugAndPlayDevices");
    printf("\nHints:\n");
    printf("  * run this from an elevated prompt (right click - Run as\n");
    printf("    administrator);\n");
    printf("  * error 0xE0000247 / 0xE000020B usually means the INF is not a\n");
    printf("    valid driver package for this device - run collect-logs.bat\n");
    printf("    and check setupapi.dev.log;\n");
    printf("  * error 5 means access denied (not elevated).\n");
    return 1;
}
