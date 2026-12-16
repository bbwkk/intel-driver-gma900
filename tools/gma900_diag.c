/*
 * tools/gma900_diag.c - user mode diagnostic helper for Intel GMA 900 machines.
 *
 * What this program can answer without a kernel driver:
 *   - which display adapters Windows sees (description, hardware IDs, status),
 *   - which driver package is bound to DEV_2592 and what its version is,
 *   - whether gma900.sys is present in %SystemRoot%\System32\drivers and when
 *     it was built,
 *   - how the gma900 service is configured (start type, image path, group),
 *   - the mode Windows currently has on screen (the one inherited from the
 *     BIOS in Stage 1).
 *
 * What it cannot do: read the GPU registers.  MMIO is privileged; the register
 * snapshot is printed by the driver itself through DbgPrint and captured with
 * DbgView (see collect-logs.bat).  The program prints that hint explicitly.
 *
 * Build (part of scripts/build_and_test.sh):
 *   i686-w64-mingw32-gcc -std=c11 -Wall -Wextra -Werror -O2 \
 *       tools/gma900_diag.c -o dist/gma900-diag.exe \
 *       -lsetupapi -lcfgmgr32 -ladvapi32 -luser32 -lgdi32
 */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <initguid.h> /* defines GUID_DEVCLASS_DISPLAY in this translation unit */
#include <devguid.h>
#include <devpkey.h>
#include <setupapi.h>
#include <cfgmgr32.h> /* CM_PROB_* constants only; no cfgmgr32 import is used */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#define GMA900_VENDOR_DEVICE L"PCI\\VEN_8086&DEV_2592"
#define GMA900_SERVICE_NAME L"gma900"
#define GMA900_SYS_NAME L"gma900.sys"

/* Every line goes to the console and to diag.txt next to the executable. */
static FILE *g_diag_log;
static wchar_t g_diag_log_path[MAX_PATH];

static int diag_printf(const char *format, ...)
{
    va_list args;
    int written;

    va_start(args, format);
    written = vprintf(format, args);
    va_end(args);
    if (g_diag_log != NULL) {
        va_start(args, format);
        vfprintf(g_diag_log, format, args);
        va_end(args);
    }
    return written;
}

#define printf diag_printf

static void open_diag_log(void)
{
    wchar_t module[MAX_PATH];
    wchar_t path[MAX_PATH];
    DWORD length = GetModuleFileNameW(NULL, module, MAX_PATH);
    DWORD i;

    if (length == 0 || length >= MAX_PATH) {
        return;
    }
    for (i = length; i > 0; i--) {
        if (module[i - 1] == L'\\') {
            break;
        }
    }
    if (i == 0 || i + 9 >= MAX_PATH) {
        return;
    }
    wcsncpy(path, module, i);
    path[i] = L'\0';
    wcscat(path, L"diag.txt");
    g_diag_log = _wfopen(path, L"w");
    if (g_diag_log == NULL) {
        /* not writable (e.g. plain user rights in Program Files) */
        wcscpy(path, L"diag.txt");
        g_diag_log = _wfopen(path, L"w");
    }
    if (g_diag_log != NULL) {
        wcsncpy(g_diag_log_path, path, MAX_PATH - 1);
        g_diag_log_path[MAX_PATH - 1] = L'\0';
    }
}

static const char *problem_text(DWORD problem)
{
    switch (problem) {
    case 0:
        return "working properly";
    case CM_PROB_DISABLED:
        return "disabled";
    case 37:
        return "cannot initialize the device driver (see stage markers)";
    case CM_PROB_FAILED_START:
        return "failed to start (see the DbgPrint log)";
    case CM_PROB_DRIVER_FAILED_LOAD:
        return "driver failed to load (signature/test signing?)";
    case CM_PROB_DRIVER_FAILED_PRIOR_UNLOAD:
        return "previous driver instance is still unloading";
    case CM_PROB_NEED_RESTART:
        return "restart required";
    case CM_PROB_NORMAL_CONFLICT:
        return "resource conflict";
    case CM_PROB_FAILED_INSTALL:
        return "driver installation failed";
    case CM_PROB_HARDWARE_DISABLED:
        return "disabled by firmware/user";
    default:
        return "problem code reported by Windows";
    }
}

/* Problem code through SetupAPI (Vista+), which avoids importing cfgmgr32. */
static DWORD device_problem_code(HDEVINFO devices, SP_DEVINFO_DATA *info,
                                 int *known)
{
    DEVPROPTYPE type = 0;
    DWORD value = 0;
    DWORD size = 0;

    *known = 0;
    if (SetupDiGetDevicePropertyW(devices, info, &DEVPKEY_Device_ProblemCode,
                                  &type, (PBYTE)&value, sizeof(value), &size,
                                  0)) {
        if (type == DEVPROP_TYPE_UINT32) {
            *known = 1;
            return value;
        }
    }
    return 0;
}

static void print_wide(const char *label, const wchar_t *text)
{
    char buffer[1024];
    int length;

    if (text == NULL || text[0] == L'\0') {
        printf("  %-22s (none)\n", label);
        return;
    }
    /* The console uses the OEM code page (866 on Russian Windows); converting
     * explicitly keeps localized device descriptions readable, while %ls in
     * the default C locale would print nothing at all. */
    length = WideCharToMultiByte(CP_OEMCP, 0, text, -1, buffer,
                                 (int)sizeof(buffer), NULL, NULL);
    if (length <= 0) {
        printf("  %-22s (unprintable)\n", label);
        return;
    }
    printf("  %-22s %s\n", label, buffer);
}

static void print_reg_string(HKEY root, const wchar_t *path,
                             const wchar_t *value, const char *label)
{
    wchar_t buffer[512];
    DWORD size = sizeof(buffer);
    DWORD type = 0;
    LONG status = RegGetValueW(root, path, value, RRF_RT_REG_SZ, &type, buffer,
                               &size);

    if (status != ERROR_SUCCESS) {
        printf("  %-22s (missing)\n", label);
        return;
    }
    buffer[(sizeof(buffer) / sizeof(buffer[0])) - 1] = L'\0';
    print_wide(label, buffer);
}

static void print_reg_dword(HKEY root, const wchar_t *path,
                            const wchar_t *value, const char *label)
{
    DWORD data = 0;
    DWORD size = sizeof(data);
    DWORD type = 0;
    LONG status = RegGetValueW(root, path, value, RRF_RT_REG_DWORD, &type, &data,
                               &size);

    if (status != ERROR_SUCCESS) {
        printf("  %-22s (missing)\n", label);
        return;
    }
    printf("  %-22s %lu\n", label, (unsigned long)data);
}

static void dump_driver_file(void)
{
    wchar_t path[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA attributes;
    DWORD system_root = GetWindowsDirectoryW(path, MAX_PATH);

    if (system_root == 0 || system_root >= MAX_PATH - 32) {
        printf("  %-22s (cannot resolve %%SystemRoot%%)\n", "driver file");
        return;
    }
    wcscat(path, L"\\System32\\drivers\\" GMA900_SYS_NAME);

    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &attributes)) {
        printf("  %-22s NOT INSTALLED (%ls)\n", "driver file", path);
        return;
    }
    {
        ULONGLONG size = ((ULONGLONG)attributes.nFileSizeHigh << 32) |
                         attributes.nFileSizeLow;
        FILETIME local_time;
        SYSTEMTIME system_time;

        FileTimeToLocalFileTime(&attributes.ftLastWriteTime, &local_time);
        FileTimeToSystemTime(&local_time, &system_time);
        printf("  %-22s %ls\n", "driver file", path);
        printf("  %-22s %llu bytes, built %04u-%02u-%02u %02u:%02u\n", "  ",
               (unsigned long long)size, (unsigned)system_time.wYear,
               (unsigned)system_time.wMonth, (unsigned)system_time.wDay,
               (unsigned)system_time.wHour, (unsigned)system_time.wMinute);
    }
}

static void dump_entry_marker(void)
{
    const wchar_t *path = L"SYSTEM\\CurrentControlSet\\Services\\gma900";
    DWORD ran = 0;
    DWORD size = sizeof(ran);
    DWORD type = 0;
    LONG status;

    printf("\n[driver entry marker]\n");
    status = RegGetValueW(HKEY_LOCAL_MACHINE, path, L"Gma900DriverEntryRan",
                          RRF_RT_REG_DWORD, &type, &ran, &size);
    if (status != ERROR_SUCCESS) {
        printf("  %-22s not present (DriverEntry has not run yet)\n",
               "marker");
        return;
    }
    printf("  %-22s yes (%lu)\n", "DriverEntry ran", (unsigned long)ran);
    print_reg_string(HKEY_LOCAL_MACHINE, path, L"Gma900BuildStage",
                     "build stage");
    print_reg_string(HKEY_LOCAL_MACHINE, path, L"Gma900Stage", "stage");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900StageStatus",
                    "stage status");
    {
        DWORD seq = 0;
        DWORD size = sizeof(seq);
        DWORD type = 0;
        LONG query = RegGetValueA(HKEY_LOCAL_MACHINE,
                                  "SYSTEM\\CurrentControlSet\\Services\\gma900",
                                  "Gma900StageSeq", RRF_RT_REG_DWORD, &type,
                                  &seq, &size);
        if (query == ERROR_SUCCESS && type == REG_DWORD && seq > 0 &&
            seq <= 99) {
            DWORD i;
            for (i = 1; i <= seq; i++) {
                wchar_t name[32];
                char label[48];
                _snwprintf(name, 32, L"Gma900H%02lu", (unsigned long)i);
                _snprintf(label, sizeof(label), "history %02lu",
                          (unsigned long)i);
                print_reg_string(HKEY_LOCAL_MACHINE, path, name, label);
                {
                    wchar_t status_name[32];
                    char status_label[48];
                    _snwprintf(status_name, 32, L"Gma900HS%02lu",
                               (unsigned long)i);
                    _snprintf(status_label, sizeof(status_label),
                              "history %02lu status", (unsigned long)i);
                    print_reg_dword(HKEY_LOCAL_MACHINE, path, status_name,
                                    status_label);
                }
            }
        }
    }
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Pfn2005",
                    "pfn result 0x2005");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Pfn1053",
                    "pfn result 0x1053");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Pfn1052",
                    "pfn result 0x1052");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900PfnChosen",
                    "pfn chosen");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900IfaceSize",
                    "DXGKRNL_INTERFACE size");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900IfaceVersion",
                    "DXGKRNL_INTERFACE version");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900DevInfoCtx",
                    "device info context");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900DevInfoPdo",
                    "device info PDO");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900DevInfoResList",
                    "device info resource list");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900HwidStatus",
                    "IoGetDeviceProperty status");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900HwidOk",
                    "hardware ID read+parse ok");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900ResCount",
                    "resource list count");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900ChildBytes",
                    "child buffer bytes");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900NumSources",
                    "video present sources");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900NumChildren",
                    "children reported");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900ResDescs",
                    "resource descriptors");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar0Kind",
                    "BAR0 kind");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar0Base",
                    "BAR0 base low");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar0Size",
                    "BAR0 size");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar1Kind",
                    "BAR1 kind");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar1Base",
                    "BAR1 base low");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar1Size",
                    "BAR1 size");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar2Kind",
                    "BAR2 kind");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar2Base",
                    "BAR2 base low");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar2Size",
                    "BAR2 size");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar3Kind",
                    "BAR3 kind");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar3Base",
                    "BAR3 base low");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900Bar3Size",
                    "BAR3 size");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900BarErrors",
                    "BAR validation errors");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Gma900MmioSize",
                    "MMIO size");
    print_reg_string(HKEY_LOCAL_MACHINE, path, L"Gma900BarDescribe",
                     "BAR describe");
    {
        DWORD version = 0;
        DWORD version_size = sizeof(version);
        DWORD version_type = 0;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, path, L"Gma900InterfaceVersion",
                         RRF_RT_REG_DWORD, &version_type, &version,
                         &version_size) == ERROR_SUCCESS) {
            printf("  %-22s %lu (0x%04lx = WDDM 1.1)\n", "interface version",
                   (unsigned long)version, (unsigned long)version);
        } else {
            printf("  %-22s (missing)\n", "interface version");
        }
    }
}

static void dump_service(void)
{
    const wchar_t *path = L"SYSTEM\\CurrentControlSet\\Services\\" GMA900_SERVICE_NAME;

    printf("\n[service " "gma900" "]\n");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Start", "Start (3 = demand)");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"Type", "Type (1 = kernel)");
    print_reg_dword(HKEY_LOCAL_MACHINE, path, L"ErrorControl", "ErrorControl");
    print_reg_string(HKEY_LOCAL_MACHINE, path, L"ImagePath", "ImagePath");
    print_reg_string(HKEY_LOCAL_MACHINE, path, L"Group", "Group");
    print_reg_string(HKEY_LOCAL_MACHINE, path, L"DisplayName", "DisplayName");
}

static void dump_display_class(DEVINST devinst, HDEVINFO devices,
                               SP_DEVINFO_DATA *info)
{
    wchar_t buffer[1024];
    DWORD size = 0;
    DWORD type = 0;

    (void)devinst;

    if (SetupDiGetDeviceRegistryPropertyW(devices, info, SPDRP_DEVICEDESC, &type,
                                          (PBYTE)buffer, sizeof(buffer),
                                          &size)) {
        print_wide("description", buffer);
    }
    if (SetupDiGetDeviceRegistryPropertyW(devices, info, SPDRP_MFG, &type,
                                          (PBYTE)buffer, sizeof(buffer),
                                          &size)) {
        print_wide("manufacturer", buffer);
    }
    if (SetupDiGetDeviceRegistryPropertyW(devices, info, SPDRP_DRIVER, &type,
                                          (PBYTE)buffer, sizeof(buffer),
                                          &size)) {
        wchar_t class_path[1024];
        print_wide("driver key", buffer);
        /* SPDRP_DRIVER returns either "0000" (relative to the class key) or a
         * full "{class-guid}\\0000" path, depending on the Windows version. */
        if (buffer[0] == L'{') {
            swprintf(class_path, sizeof(class_path) / sizeof(wchar_t),
                     L"SYSTEM\\CurrentControlSet\\Control\\Class\\%ls",
                     buffer);
        } else {
            swprintf(class_path, sizeof(class_path) / sizeof(wchar_t),
                     L"SYSTEM\\CurrentControlSet\\Control\\Class\\"
                     L"{4d36e968-e325-11ce-bfc1-08002be10318}\\%ls",
                     buffer);
        }
        print_reg_string(HKEY_LOCAL_MACHINE, class_path, L"DriverDesc",
                         "DriverDesc");
        {
            HKEY class_key;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, class_path, 0, KEY_READ,
                              &class_key) == ERROR_SUCCESS) {
                wchar_t value[256];
                DWORD value_type = 0;
                DWORD value_size = sizeof(value);
                if (RegQueryValueExW(class_key, L"UserModeDriverName", NULL,
                                     &value_type, (LPBYTE)value,
                                     &value_size) == ERROR_SUCCESS &&
                    (value_type == REG_MULTI_SZ || value_type == REG_SZ)) {
                    DWORD chars = value_size / (DWORD)sizeof(wchar_t);
                    if (chars >= 256) {
                        chars = 255;
                    }
                    value[chars] = L'\0';
                    printf("  %-22s %ls\n", "UserModeDriverName", value);
                } else {
                    printf("  %-22s (missing)\n", "UserModeDriverName");
                }
                RegCloseKey(class_key);
            }
        }
        print_reg_string(HKEY_LOCAL_MACHINE, class_path, L"ProviderName",
                         "ProviderName");
        print_reg_string(HKEY_LOCAL_MACHINE, class_path, L"DriverVersion",
                         "DriverVersion");
        print_reg_string(HKEY_LOCAL_MACHINE, class_path, L"InfPath", "InfPath");
    }
    if (SetupDiGetDeviceRegistryPropertyW(devices, info, SPDRP_SERVICE, &type,
                                          (PBYTE)buffer, sizeof(buffer),
                                          &size)) {
        print_wide("service", buffer);
    }
}

static void dump_mode(void)
{
    DEVMODEW mode;
    HDC dc;

    ZeroMemory(&mode, sizeof(mode));
    mode.dmSize = sizeof(mode);

    printf("\n[display mode]\n");
    if (!EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &mode)) {
        printf("  %-22s (no current desktop mode)\n", "current");
        dc = GetDC(NULL);
        if (dc != NULL) {
            printf("  %-22s %d x %d, %d bpp (GetDeviceCaps)\n", "metrics",
                   GetDeviceCaps(dc, HORZRES), GetDeviceCaps(dc, VERTRES),
                   GetDeviceCaps(dc, BITSPIXEL));
            ReleaseDC(NULL, dc);
        }
        return;
    }
    if (mode.dmDisplayFrequency <= 1) {
        printf("  %-22s %lu x %lu, default refresh, %lu bpp\n", "current",
               (unsigned long)mode.dmPelsWidth,
               (unsigned long)mode.dmPelsHeight,
               (unsigned long)mode.dmBitsPerPel);
    } else {
        printf("  %-22s %lu x %lu, %lu Hz, %lu bpp\n", "current",
               (unsigned long)mode.dmPelsWidth, (unsigned long)mode.dmPelsHeight,
               (unsigned long)mode.dmDisplayFrequency,
               (unsigned long)mode.dmBitsPerPel);
    }
    if (mode.dmPelsWidth == 1280 && mode.dmPelsHeight == 800) {
        printf("  %-22s native 1280x800 panel mode\n", "note");
    }
    printf("  %-22s register/MMIO snapshot comes from the driver's DbgPrint\n",
           "note");
}

int main(void)
{
    HDEVINFO devices;
    SP_DEVINFO_DATA info;
    DWORD index;
    OSVERSIONINFOEXW version;
    int found = 0;

    open_diag_log();
    ZeroMemory(&version, sizeof(version));
    version.dwOSVersionInfoSize = sizeof(version);
    printf("gma900 diagnostic tool\n");
    printf("======================\n");
    if (g_diag_log != NULL) {
        printf("output file: %ls\n", g_diag_log_path);
    }

    if (GetVersionExW((OSVERSIONINFOW *)&version)) {
        printf("Windows %lu.%lu build %lu, %s\n",
               (unsigned long)version.dwMajorVersion,
               (unsigned long)version.dwMinorVersion,
               (unsigned long)version.dwBuildNumber,
               version.wProductType == VER_NT_WORKSTATION ? "workstation"
                                                          : "server");
    }
    printf("architecture: %s\n", sizeof(void *) == 8 ? "x64" : "x86");

    devices = SetupDiGetClassDevsW(&GUID_DEVCLASS_DISPLAY, NULL, NULL,
                                   DIGCF_PRESENT);
    if (devices == INVALID_HANDLE_VALUE) {
        printf("error: SetupDiGetClassDevs failed %lu\n",
               (unsigned long)GetLastError());
        return 1;
    }

    info.cbSize = sizeof(info);
    for (index = 0; SetupDiEnumDeviceInfo(devices, index, &info); index++) {
        wchar_t instance_id[512];
        DWORD problem = 0;
        int known = 0;

        if (!SetupDiGetDeviceInstanceIdW(devices, &info, instance_id,
                                         sizeof(instance_id) /
                                             sizeof(instance_id[0]),
                                         NULL)) {
            continue;
        }
        if (wcsstr(instance_id, L"PCI\\VEN_8086&DEV_2792") != NULL) {
            printf("\n[legacy function 1] %ls\n", instance_id);
            problem = device_problem_code(devices, &info, &known);
            if (known) {
                printf("  %-22s %lu (%s)\n", "problem code",
                       (unsigned long)problem, problem_text(problem));
            }
            printf("  %-22s PCI function 1 (DEV_2792) is the legacy XPDM\n",
                   "note");
            printf("  %-22s output; this driver intentionally does not bind\n",
                   "note");
            printf("  %-22s it. Leave it disabled/hidden - it does not\n",
                   "note");
            printf("  %-22s affect the display. Update the adapter under\n",
                   "note");
            printf("  %-22s 'Display adapters' (DEV_2592) instead.\n", "note");
            continue;
        }

        if (wcsstr(instance_id, GMA900_VENDOR_DEVICE) == NULL &&
            wcsstr(instance_id, L"PCI\\VEN_1B36&DEV_0005") == NULL) {
            continue;
        }
        found = 1;
        printf("\n[device] %ls\n", instance_id);
        dump_display_class(info.DevInst, devices, &info);
        problem = device_problem_code(devices, &info, &known);
        if (known) {
            printf("  %-22s %lu (%s)\n", "problem code",
                   (unsigned long)problem, problem_text(problem));
        } else {
            printf("  %-22s (not reported by SetupAPI)\n", "problem code");
        }
    }
    SetupDiDestroyDeviceInfoList(devices);

    if (!found) {
        printf("\nNo PCI\\VEN_8086&DEV_2592 display device is present.\n");
        printf("Wrong machine, or the device is hidden/disabled.\n");
    }

    dump_driver_file();
    dump_service();
    dump_entry_marker();
    dump_mode();

    printf("\n----------------------------------------------\n");
    printf("Reminders:\n");
    printf("  * an unsigned/test build is refused unless TESTSIGNING is on\n");
    printf("    (bcdedit) and the certificate is trusted;\n");
    printf("  * test builds open the WDDM ABI gate: DriverEntry registers with\n");
    printf("    dxgkrnl and the stage markers above show how far it got;\n");
    printf("  * DbgPrint output: an older DebugView (4.x) that runs on\n");
    printf("    Windows 7, or collect-logs.bat with a compatible dbgview.exe.\n");
    if (g_diag_log != NULL) {
        fclose(g_diag_log);
        g_diag_log = NULL;
    }
    return found ? 0 : 2;
}
