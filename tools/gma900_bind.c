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

#define GMA900_INF_NAME L"gma900.inf"

/* PCI function 0 of every supported GMA 900 device (cores in core/pci.c).
 * DEV_2792 (the legacy "Video Controller" function 1) is deliberately absent:
 * the INF does not match it and the driver refuses to start on it. */
static const wchar_t *const gma900_hardware_ids[] = {
    L"PCI\\VEN_8086&DEV_2592", /* 915GM/GMS/910GML - the Acer Aspire 1640 */
    L"PCI\\VEN_8086&DEV_2582", /* 915G/915GV/910GL */
    L"PCI\\VEN_8086&DEV_258A", /* E7221 */
    L"PCI\\VEN_1B36&DEV_0005", /* QEMU pci-testdev (VM bring-up) */
};
#define GMA900_HARDWARE_ID_COUNT \
    (sizeof(gma900_hardware_ids) / sizeof(gma900_hardware_ids[0]))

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

int main(int argc, char **argv)
{
    wchar_t inf[MAX_PATH];
    BOOL reboot_required = FALSE;
    size_t i;
    size_t first_id = 0;
    size_t id_count = GMA900_HARDWARE_ID_COUNT;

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

    if (argc > 1) {
        /* VM / test use: bind to an explicit hardware ID, e.g. the QEMU
         * stdvga "PCI\VEN_1234&DEV_1111". */
        printf("INF        : %ls\n", inf);
        printf("explicit hardware ID: %s\n", argv[1]);
        {
            wchar_t wide_id[256];
            MultiByteToWideChar(CP_ACP, 0, argv[1], -1, wide_id, 256);
            SetLastError(0);
            if (!UpdateDriverForPlugAndPlayDevicesW(NULL, wide_id, inf,
                                                    INSTALLFLAG_FORCE,
                                                    &reboot_required)) {
                print_last_error("UpdateDriverForPlugAndPlayDevices");
                return 1;
            }
        }
        printf("The driver package is bound to %s.\n", argv[1]);
        printf("Reboot: %s.\n", reboot_required ? "required" : "recommended");
        return 0;
    }

    printf("INF        : %ls\n", inf);
    printf("forcing the driver package onto the adapter ...\n\n");
    printf("If Windows asks whether to install an unverified driver, choose\n");
    printf("\"Install this driver software anyway\".\n\n");

    for (i = first_id; i < first_id + id_count; i++) {
        DWORD last_error;
        BOOL ok;

        SetLastError(0);
        ok = UpdateDriverForPlugAndPlayDevicesW(NULL, gma900_hardware_ids[i],
                                                inf, INSTALLFLAG_FORCE,
                                                &reboot_required);
        last_error = GetLastError();

        printf("hardware ID %ls: ", gma900_hardware_ids[i]);
        if (ok) {
            printf("OK\n");
            printf("The driver package is bound to the GMA 900 adapter.\n");
            printf("Reboot: %s.\n",
                   reboot_required ? "required" : "recommended (not required)");
            printf("\nAfter the reboot check Device Manager and run\n");
            printf("collect-logs.bat.  A driver error (e.g. code 10) means\n");
            printf("dxgkrnl rejected the stub DDIs, not an install failure.\n");
            return 0;
        }
        printf("not bound\n");
        /* The other supported IDs may simply not be present on this machine. */
        if (last_error != ERROR_NO_SUCH_DEVINST &&
            last_error != ERROR_NOT_SUPPORTED) {
            SetLastError(last_error);
            print_last_error("UpdateDriverForPlugAndPlayDevices");
            if (last_error == ERROR_ACCESS_DENIED) {
                printf("  elevated rights are required (Run as administrator).\n");
                return 1;
            }
            if (last_error == ERROR_SERVICE_MARKED_FOR_DELETE) {
                printf("  the old gma900 service is still held by dxgkrnl and is\n");
                printf("  marked for deletion; Windows cannot recreate it in this\n");
                printf("  session. Reboot, then run the installer again.\n");
                return 4;
            }
            if (last_error == 0xE0000247u || last_error == 0xE000020Bu) {
                printf("  the INF is not a valid package for this device - run\n");
                printf("  collect-logs.bat and check setupapi.dev.log.\n");
                return 1;
            }
        }
    }

    printf("\nNo supported GMA 900 adapter was found or bound.\n");
    printf("Check Device Manager - Display adapters: DEV_2592/2582/258A must be\n");
    printf("present; the legacy 'Video Controller' (DEV_2792) is not supported.\n");
    return 1;
}
