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
#include <stdlib.h>

#define GMA900_RING_HOST 1
#include "../sys/gma900_ring.h"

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

/* D3DKMT escape plumbing (Win7 x86 layouts, d3dkmthk.h) */
typedef struct _GMA900_D3DKMT_OPENADAPTERFROMHDC {
    HDC hDc;
    UINT hAdapter;
    UINT VidPnSourceId;
} GMA900_D3DKMT_OPENADAPTERFROMHDC;

typedef struct _GMA900_D3DKMT_CLOSEADAPTER {
    UINT hAdapter;
} GMA900_D3DKMT_CLOSEADAPTER;

typedef struct _GMA900_D3DKMT_ESCAPE {
    UINT hAdapter;
    UINT hDevice;
    UINT Type;  /* D3DKMT_ESCAPE_DRIVERPRIVATE = 0 */
    UINT Flags;
    void *pPrivateDriverData;
    UINT PrivateDriverDataSize;
    UINT hContext;
} GMA900_D3DKMT_ESCAPE;

typedef LONG (WINAPI *GMA900_FN_OPENFROMHDC)(GMA900_D3DKMT_OPENADAPTERFROMHDC *);
typedef LONG (WINAPI *GMA900_FN_ESCAPE)(const GMA900_D3DKMT_ESCAPE *);
typedef LONG (WINAPI *GMA900_FN_CLOSEADAPTER)(const GMA900_D3DKMT_CLOSEADAPTER *);

/*
 * --test-ring [count]: run the PRB0 ring self-test via D3DKMTEscape and print
 * the full ring/HWS/interrupt state per iteration.
 * Returns 0 when every iteration succeeded (seqno/HWS advanced, irq count
 * followed, HEAD == TAIL, EIR == ESR == 0).
 */
static int run_ring_test(int iterations)
{
    HMODULE gdi;
    GMA900_FN_OPENFROMHDC fn_open;
    GMA900_FN_ESCAPE fn_escape;
    GMA900_FN_CLOSEADAPTER fn_close;
    GMA900_D3DKMT_OPENADAPTERFROMHDC oa;
    HDC hdc = GetDC(NULL);
    LONG nt;
    int i, failed = 0;
    gma900_ring_escape io;
    ULONG first_seqno = 0, first_irq = 0;
    uint32_t last_seqno = 0, last_irq = 0;
    uint32_t max_latency = 0, total_latency = 0;

    printf("\n[ring self-test via D3DKMTEscape]\n");
    gdi = GetModuleHandleA("gdi32.dll");
    fn_open = gdi ? (GMA900_FN_OPENFROMHDC)GetProcAddress(
                        gdi, "D3DKMTOpenAdapterFromHdc")
                  : NULL;
    fn_escape = gdi ? (GMA900_FN_ESCAPE)GetProcAddress(gdi, "D3DKMTEscape")
                    : NULL;
    fn_close = gdi ? (GMA900_FN_CLOSEADAPTER)GetProcAddress(
                         gdi, "D3DKMTCloseAdapter")
                   : NULL;
    printf("  gdi32 D3DKMTOpenAdapterFromHdc=%p D3DKMTEscape=%p\n",
           (void *)fn_open, (void *)fn_escape);
    if (fn_open == NULL || fn_escape == NULL || hdc == NULL) {
        printf("  error: gdi32 entry points unavailable\n");
        return 1;
    }
    memset(&oa, 0, sizeof(oa));
    oa.hDc = hdc;
    nt = fn_open(&oa);
    printf("  D3DKMTOpenAdapterFromHdc nt=0x%08lx hAdapter=%x src=%u\n",
           (unsigned long)nt, (unsigned)oa.hAdapter,
           (unsigned)oa.VidPnSourceId);
    if (nt != 0 || oa.hAdapter == 0) {
        printf("  error: cannot open the display adapter\n");
        ReleaseDC(NULL, hdc);
        return 1;
    }
    memset(&io, 0, sizeof(io));
    io.size = (uint32_t)sizeof(io);
    io.op = GMA900_RING_ESCAPE_OP_TEST;
    {
        GMA900_D3DKMT_ESCAPE esc;
        memset(&esc, 0, sizeof(esc));
        esc.hAdapter = oa.hAdapter;
        esc.hDevice = 0;
        esc.Type = 0; /* D3DKMT_ESCAPE_DRIVERPRIVATE */
        esc.Flags = 0;
        esc.pPrivateDriverData = &io;
        esc.PrivateDriverDataSize = (UINT)sizeof(io);
        nt = fn_escape(&esc);
        printf("  initial escape nt=0x%08lx status=%u ready=%u enabled=%u "
               "ctl=0x%08x start=0x%08x hws_phys=0x%08x ring_phys=0x%08x\n",
               (unsigned long)nt, (unsigned)io.status, (unsigned)io.ready,
               (unsigned)io.enabled, (unsigned)io.ctl, (unsigned)io.start,
               (unsigned)io.hws_phys, (unsigned)io.ring_phys);
        if (nt != 0) {
            printf("  error: D3DKMTEscape failed (is this a WDDM driver?)\n");
            if (fn_close != NULL) {
                GMA900_D3DKMT_CLOSEADAPTER ca;
                memset(&ca, 0, sizeof(ca));
                ca.hAdapter = oa.hAdapter;
                fn_close(&ca);
            }
            ReleaseDC(NULL, hdc);
            return 1;
        }
    }
    for (i = 0; i < iterations; i++) {
        GMA900_D3DKMT_ESCAPE esc;
        memset(&io, 0, sizeof(io));
        io.size = (uint32_t)sizeof(io);
        io.op = GMA900_RING_ESCAPE_OP_TEST;
        memset(&esc, 0, sizeof(esc));
        esc.hAdapter = oa.hAdapter;
        esc.pPrivateDriverData = &io;
        esc.PrivateDriverDataSize = (UINT)sizeof(io);
        nt = fn_escape(&esc);
        if (i == 0) {
            first_seqno = io.seqno_before;
            first_irq = io.irq_before;
        }
        last_seqno = io.seqno_after;
        last_irq = io.irq_after;
        if (io.latency_us > max_latency) {
            max_latency = io.latency_us;
        }
        total_latency += io.latency_us;
        if (nt != 0 || io.status != GMA900_RING_ESCAPE_STATUS_OK ||
            (io.head_after & GMA900_RING_HEAD_MASK) !=
                (io.tail_after & GMA900_RING_HEAD_MASK) ||
            io.hws_after != io.seqno_after ||
            io.irq_after <= io.irq_before || io.eir != 0u ||
            io.esr != 0u) {
            failed++;
        }
        printf("  #%03d nt=0x%08lx status=%u ready=%u seqno %u->%u hws "
               "%u->%u irq %u->%u head 0x%x->0x%x tail 0x%x->0x%x "
               "ctl=0x%x ipehr=0x%08x instdone=0x%08x esr=0x%08x eir=0x%08x "
               "iir=0x%08x imr=0x%08x ier=0x%08x latency=%uus "
               "vsync=%u isr=%u isr_user=%u\n",
               i, (unsigned long)nt, (unsigned)io.status, (unsigned)io.ready,
               (unsigned)io.seqno_before, (unsigned)io.seqno_after,
               (unsigned)io.hws_before, (unsigned)io.hws_after,
               (unsigned)io.irq_before, (unsigned)io.irq_after,
               (unsigned)io.head_before, (unsigned)io.head_after,
               (unsigned)io.tail_before, (unsigned)io.tail_after,
               (unsigned)io.ctl, (unsigned)io.ipehr, (unsigned)io.instdone,
               (unsigned)io.esr, (unsigned)io.eir, (unsigned)io.iir,
               (unsigned)io.imr, (unsigned)io.ier, (unsigned)io.latency_us,
               (unsigned)io.vsync_count, (unsigned)io.isr_calls,
               (unsigned)io.isr_user);
    }
    printf("  summary: iterations=%d failed=%d seqno %lu->%lu (+%ld) "
           "irq %lu->%lu (+%ld) hws=%u head==tail=%s EIR=%s ESR=%s "
           "latency avg=%lu us max=%lu us\n",
           iterations, failed, (unsigned long)first_seqno,
           (unsigned long)last_seqno, (long)(last_seqno - first_seqno),
           (unsigned long)first_irq, (unsigned long)last_irq,
           (long)(last_irq - first_irq), (unsigned)io.hws_after,
           (io.head_after & GMA900_RING_HEAD_MASK) ==
                   (io.tail_after & GMA900_RING_HEAD_MASK) ? "yes" : "NO",
           io.eir == 0u ? "0" : "NONZERO", io.esr == 0u ? "0" : "NONZERO",
           (unsigned long)(iterations > 0 ? total_latency / (uint32_t)iterations
                                          : 0u),
           (unsigned long)max_latency);
    if (fn_close != NULL) {
        GMA900_D3DKMT_CLOSEADAPTER ca;
        memset(&ca, 0, sizeof(ca));
        ca.hAdapter = oa.hAdapter;
        fn_close(&ca);
    }
    ReleaseDC(NULL, hdc);
    return failed == 0 ? 0 : 1;
}

/* --test-blt: hardware 2D BLT self-test (XY_COLOR_BLT / XY_SRC_COPY_BLT),
 * ring wrap-around (1000 BLT commands) and HW BLT vs CPU memcpy benchmark. */
/* --blt-stats: HW BLT + WDDM fence statistics (preview.116) */
static int run_blt_stats(void)
{
    HMODULE gdi;
    GMA900_FN_OPENFROMHDC fn_open;
    GMA900_FN_ESCAPE fn_escape;
    GMA900_FN_CLOSEADAPTER fn_close;
    GMA900_D3DKMT_OPENADAPTERFROMHDC oa;
    HDC hdc = GetDC(NULL);
    LONG nt;
    gma900_blt_stats_escape st;
    GMA900_D3DKMT_ESCAPE esc;

    printf("\n[BLT / WDDM fence statistics via D3DKMTEscape]\n");
    gdi = GetModuleHandleA("gdi32.dll");
    fn_open = gdi ? (GMA900_FN_OPENFROMHDC)GetProcAddress(
                        gdi, "D3DKMTOpenAdapterFromHdc")
                  : NULL;
    fn_escape = gdi ? (GMA900_FN_ESCAPE)GetProcAddress(gdi, "D3DKMTEscape")
                    : NULL;
    fn_close = gdi ? (GMA900_FN_CLOSEADAPTER)GetProcAddress(
                         gdi, "D3DKMTCloseAdapter")
                   : NULL;
    if (fn_open == NULL || fn_escape == NULL || hdc == NULL) {
        printf("  error: gdi32 entry points unavailable\n");
        return 1;
    }
    memset(&oa, 0, sizeof(oa));
    oa.hDc = hdc;
    nt = fn_open(&oa);
    if (nt != 0 || oa.hAdapter == 0) {
        printf("  D3DKMTOpenAdapterFromHdc nt=0x%08lx\n", (unsigned long)nt);
        printf("  error: cannot open the display adapter\n");
        ReleaseDC(NULL, hdc);
        return 1;
    }
    memset(&st, 0, sizeof(st));
    st.size = (uint32_t)sizeof(st);
    st.op = GMA900_RING_ESCAPE_OP_BLT_STATS;
    memset(&esc, 0, sizeof(esc));
    esc.hAdapter = oa.hAdapter;
    esc.pPrivateDriverData = &st;
    esc.PrivateDriverDataSize = (UINT)sizeof(st);
    nt = fn_escape(&esc);
    printf("  escape nt=0x%08lx status=%u\n", (unsigned long)nt,
           (unsigned)st.status);
    printf("  enable_hw_blt          : %u\n", (unsigned)st.enable_hw_blt);
    printf("  async_fence            : %u\n", (unsigned)st.async_fence);
    printf("  has_clflush            : %u (line %u bytes)\n",
           (unsigned)st.has_clflush, (unsigned)st.clflush_line_size);
    printf("  ring_ready             : %u\n", (unsigned)st.ring_ready);
    printf("  hw_blt_fill_rects      : %u\n",
           (unsigned)st.hw_blt_fill_rects);
    printf("  hw_blt_copy_rects      : %u\n",
           (unsigned)st.hw_blt_copy_rects);
    printf("  hw_blt_fallbacks       : %u\n",
           (unsigned)st.hw_blt_fallbacks);
    printf("  hw_blt_clflush_calls   : %u\n",
           (unsigned)st.hw_blt_clflush_calls);
    printf("  wddm_async_submitted   : %u\n",
           (unsigned)st.wddm_async_submitted);
    printf("  wddm_async_completed_irq: %u\n",
           (unsigned)st.wddm_async_completed_irq);
    printf("  wddm_sync_completed    : %u\n",
           (unsigned)st.wddm_sync_completed);
    printf("  ring_reset_count       : %u\n",
           (unsigned)st.ring_reset_count);
    printf("  wddm_last_submitted_fence : %u\n",
           (unsigned)st.wddm_last_submitted_fence);
    printf("  wddm_last_notified_fence  : %u\n",
           (unsigned)st.wddm_last_notified_fence);
    printf("  wddm_last_hw_fence        : %u\n",
           (unsigned)st.wddm_last_hw_fence);
    printf("  wddm_hw_in_flight         : %u\n",
           (unsigned)st.wddm_hw_in_flight);
    printf("  hws_wddm_fence            : %u\n",
           (unsigned)st.hws_wddm_fence);
    printf("  ring: HEAD=0x%08x TAIL=0x%08x seqno=%u user_irq=%u\n",
           (unsigned)st.head, (unsigned)st.tail, (unsigned)st.ring_seqno,
           (unsigned)st.user_irq_count);
    printf("  EIR=0x%08x ESR=0x%08x\n", (unsigned)st.eir,
           (unsigned)st.esr);
    printf("  umd_dma_rendered      : %u\n", (unsigned)st.umd_dma_rendered);
    printf("  umd_dma_patched       : %u\n", (unsigned)st.umd_dma_patched);
    printf("  umd_dma_submitted     : %u\n", (unsigned)st.umd_dma_submitted);
    printf("  umd_dma_cmds          : %u\n", (unsigned)st.umd_dma_cmds);
    printf("  umd_3d_submitted      : %u\n", (unsigned)st.umd_3d_submitted);
    printf("  umd_3d_prims          : %u\n", (unsigned)st.umd_3d_prims);
    printf("  use_batch_buffer      : %u\n", (unsigned)st.use_batch_buffer);
    printf("  batch_submitted       : %u\n", (unsigned)st.batch_submitted);
    printf("  batch_fallbacks       : %u\n", (unsigned)st.batch_fallbacks);
    printf("  paging_hw_fills       : %u\n", (unsigned)st.paging_hw_fills);
    printf("  paging_fill_bytes     : %u\n", (unsigned)st.paging_fill_bytes);
    printf("  render_insuff_dma     : %u\n", (unsigned)st.render_insuff_dma);
    printf("  patch_calls_total     : %u\n", (unsigned)st.patch_calls_total);
    printf("  patch_priv_small      : %u\n", (unsigned)st.patch_priv_small);
    printf("  patch_no_magic        : %u\n", (unsigned)st.patch_no_magic);
    printf("  patch_zero_pl         : %u\n", (unsigned)st.patch_zero_pl);
    printf("  submit_priv_no_va     : %u\n", (unsigned)st.submit_priv_no_va);
    printf("  diag render pl_in=%u priv_sz=%u; patch priv [%u..%u) dma [%u..%u)\n",
           (unsigned)st.diag_last_render_pl_in,
           (unsigned)st.diag_last_render_priv_sz,
           (unsigned)st.diag_last_patch_priv_start,
           (unsigned)st.diag_last_patch_priv_end,
           (unsigned)st.diag_last_patch_dma_start,
           (unsigned)st.diag_last_patch_dma_end);
    if (fn_close != NULL) {
        GMA900_D3DKMT_CLOSEADAPTER ca;
        memset(&ca, 0, sizeof(ca));
        ca.hAdapter = oa.hAdapter;
        fn_close(&ca);
    }
    ReleaseDC(NULL, hdc);
    return (nt != 0) ? 1 : 0;
}

static int run_batch_test(void)
{
    HMODULE gdi;
    GMA900_FN_OPENFROMHDC fn_open;
    GMA900_FN_ESCAPE fn_escape;
    GMA900_FN_CLOSEADAPTER fn_close;
    GMA900_D3DKMT_OPENADAPTERFROMHDC oa;
    HDC hdc = GetDC(NULL);
    LONG nt;
    gma900_batch_escape io;
    GMA900_D3DKMT_ESCAPE esc;
    int bad = 0;

    printf("\n[MI_BATCH_BUFFER_START self-test via D3DKMTEscape]\n");
    gdi = GetModuleHandleA("gdi32.dll");
    fn_open = gdi ? (GMA900_FN_OPENFROMHDC)GetProcAddress(
                        gdi, "D3DKMTOpenAdapterFromHdc")
                  : NULL;
    fn_escape = gdi ? (GMA900_FN_ESCAPE)GetProcAddress(gdi, "D3DKMTEscape")
                    : NULL;
    fn_close = gdi ? (GMA900_FN_CLOSEADAPTER)GetProcAddress(
                         gdi, "D3DKMTCloseAdapter")
                   : NULL;
    if (fn_open == NULL || fn_escape == NULL || hdc == NULL) {
        printf("  error: gdi32 entry points unavailable\n");
        return 1;
    }
    memset(&oa, 0, sizeof(oa));
    oa.hDc = hdc;
    nt = fn_open(&oa);
    if (nt != 0 || oa.hAdapter == 0) {
        printf("  D3DKMTOpenAdapterFromHdc nt=0x%08lx\n", (unsigned long)nt);
        printf("  error: cannot open the display adapter\n");
        ReleaseDC(NULL, hdc);
        return 1;
    }
    memset(&io, 0, sizeof(io));
    io.size = (uint32_t)sizeof(io);
    io.op = GMA900_RING_ESCAPE_OP_BATCH_TEST;
    memset(&esc, 0, sizeof(esc));
    esc.hAdapter = oa.hAdapter;
    esc.pPrivateDriverData = &io;
    esc.PrivateDriverDataSize = (UINT)sizeof(io);
    nt = fn_escape(&esc);
    printf("  escape nt=0x%08lx status=%u\n", (unsigned long)nt,
           (unsigned)io.status);
    printf("  batch: DW0=0x%08x DW1=0x%08x (gtt 0x%08x)\n",
           (unsigned)io.dw0, (unsigned)io.dw1, (unsigned)io.batch_gtt);
    printf("  B1 3-command batch          : mismatches %u / %u\n",
           (unsigned)io.b1_mismatch, (unsigned)io.b1_pixels);
    printf("  B2 %u batches / %u BLT cmds : mismatches %u / %u\n",
           (unsigned)io.b2_batches, (unsigned)io.b2_cmds,
           (unsigned)io.b2_mismatch, (unsigned)io.b2_pixels);
    printf("  B2 time %u us -> %u MB/s (batch submit)\n",
           (unsigned)io.b2_us, (unsigned)io.b2_mbytes_per_s);
    printf("  ring: HEAD=0x%08x TAIL=0x%08x seqno=%u hws=%u irq=%u\n",
           (unsigned)io.head, (unsigned)io.tail, (unsigned)io.seqno,
           (unsigned)io.hws, (unsigned)io.irq);
    printf("  diag: IPEHR=0x%08x IPEIR=0x%08x ACTHD=0x%08x "
           "INSTDONE=0x%08x ESR=0x%08x EIR=0x%08x\n",
           (unsigned)io.ipehr, (unsigned)io.ipeir, (unsigned)io.acthd,
           (unsigned)io.instdone, (unsigned)io.esr, (unsigned)io.eir);
    printf("  batch_submitted=%u batch_fallbacks=%u\n",
           (unsigned)io.batch_submitted, (unsigned)io.batch_fallbacks);
    if (nt != 0 || io.status != 0u || io.b1_mismatch != 0u ||
        io.b2_mismatch != 0u) {
        bad = 1;
    }
    printf("  result: %s\n", bad ? "FAIL" : "PASS");
    if (fn_close != NULL) {
        GMA900_D3DKMT_CLOSEADAPTER ca;
        memset(&ca, 0, sizeof(ca));
        ca.hAdapter = oa.hAdapter;
        fn_close(&ca);
    }
    ReleaseDC(NULL, hdc);
    return bad;
}

static int run_blt_test(void)
{
    HMODULE gdi;
    GMA900_FN_OPENFROMHDC fn_open;
    GMA900_FN_ESCAPE fn_escape;
    GMA900_FN_CLOSEADAPTER fn_close;
    GMA900_D3DKMT_OPENADAPTERFROMHDC oa;
    HDC hdc = GetDC(NULL);
    LONG nt;
    gma900_blt_escape io;
    GMA900_D3DKMT_ESCAPE esc;
    int bad = 0;
    unsigned long long total_bytes;
    uint32_t hw_batch_us, hw_single_us, cpu_us;

    printf("\n[BLT self-test via D3DKMTEscape]\n");
    gdi = GetModuleHandleA("gdi32.dll");
    fn_open = gdi ? (GMA900_FN_OPENFROMHDC)GetProcAddress(
                        gdi, "D3DKMTOpenAdapterFromHdc")
                  : NULL;
    fn_escape = gdi ? (GMA900_FN_ESCAPE)GetProcAddress(gdi, "D3DKMTEscape")
                    : NULL;
    fn_close = gdi ? (GMA900_FN_CLOSEADAPTER)GetProcAddress(
                         gdi, "D3DKMTCloseAdapter")
                   : NULL;
    if (fn_open == NULL || fn_escape == NULL || hdc == NULL) {
        printf("  error: gdi32 entry points unavailable\n");
        return 1;
    }
    memset(&oa, 0, sizeof(oa));
    oa.hDc = hdc;
    nt = fn_open(&oa);
    printf("  D3DKMTOpenAdapterFromHdc nt=0x%08lx hAdapter=%x src=%u\n",
           (unsigned long)nt, (unsigned)oa.hAdapter,
           (unsigned)oa.VidPnSourceId);
    if (nt != 0 || oa.hAdapter == 0) {
        printf("  error: cannot open the display adapter\n");
        ReleaseDC(NULL, hdc);
        return 1;
    }
    memset(&io, 0, sizeof(io));
    io.size = (uint32_t)sizeof(io);
    io.op = GMA900_RING_ESCAPE_OP_BLT_TEST;
    memset(&esc, 0, sizeof(esc));
    esc.hAdapter = oa.hAdapter;
    esc.pPrivateDriverData = &io;
    esc.PrivateDriverDataSize = (UINT)sizeof(io);
    nt = fn_escape(&esc);
    printf("  escape nt=0x%08lx status=%u ready=%u\n", (unsigned long)nt,
           (unsigned)io.status, (unsigned)io.ready);
    if (nt != 0) {
        printf("  error: D3DKMTEscape failed\n");
        if (fn_close != NULL) {
            GMA900_D3DKMT_CLOSEADAPTER ca;
            memset(&ca, 0, sizeof(ca));
            ca.hAdapter = oa.hAdapter;
            fn_close(&ca);
        }
        ReleaseDC(NULL, hdc);
        return 1;
    }
    printf("  t1 XY_COLOR_BLT fill+rect     : mismatches %u / %u\n",
           (unsigned)io.t1_mismatch, (unsigned)io.t1_pixels);
    printf("  t2 XY_SRC_COPY_BLT pattern    : mismatches %u / %u\n",
           (unsigned)io.t2_mismatch, (unsigned)io.t2_pixels);
    printf("  t3 overlap dst->dst right-down: mismatches %u, left-up: %u "
           "(of %u)\n", (unsigned)io.t3_down_mismatch,
           (unsigned)io.t3_up_mismatch, (unsigned)io.t3_pixels);
    printf("  t4 wrap-around (%u BLT cmds) : mismatches %u / %u, wraps %u "
           "(total %u)\n", (unsigned)io.t4_commands,
           (unsigned)io.t4_mismatch, (unsigned)io.t4_pixels,
           (unsigned)io.t4_wraps, (unsigned)io.wraps_total);
    printf("  t4 ring: HEAD=0x%08x TAIL=0x%08x ctl=0x%08x start=0x%08x "
           "seqno=%u hws=%u irq=%u\n", (unsigned)io.head,
           (unsigned)io.tail, (unsigned)io.ctl, (unsigned)io.start,
           (unsigned)io.seqno, (unsigned)io.hws, (unsigned)io.irq);
    printf("  t4 diag: IPEHR=0x%08x IPEIR=0x%08x INSTDONE=0x%08x "
           "ACTHD=0x%08x ESR=0x%08x EIR=0x%08x\n", (unsigned)io.ipehr,
           (unsigned)io.ipeir, (unsigned)io.instdone, (unsigned)io.acthd,
           (unsigned)io.esr, (unsigned)io.eir);
    total_bytes = (unsigned long long)io.bench_bytes *
                  (unsigned long long)io.bench_frames;
    hw_batch_us = io.bench_hw_batch_us;
    hw_single_us = io.bench_hw_single_us;
    cpu_us = io.bench_cpu_us;
    printf("  bench: %u frames x %u bytes = %llu bytes (%.1f MiB)\n",
           (unsigned)io.bench_frames, (unsigned)io.bench_bytes,
           total_bytes, (double)total_bytes / (1024.0 * 1024.0));
    printf("  bench HW BLT batch : %u us total, %.2f us/frame, %.1f MB/s\n",
           (unsigned)hw_batch_us,
           io.bench_frames ? (double)hw_batch_us / io.bench_frames : 0.0,
           hw_batch_us ? (double)total_bytes / hw_batch_us : 0.0);
    printf("  bench HW BLT single: %u us total, %.2f us/frame, %.1f MB/s\n",
           (unsigned)hw_single_us,
           io.bench_frames ? (double)hw_single_us / io.bench_frames : 0.0,
           hw_single_us ? (double)total_bytes / hw_single_us : 0.0);
    printf("  bench CPU memcpy   : %u us total, %.2f us/frame, %.1f MB/s\n",
           (unsigned)cpu_us,
           io.bench_frames ? (double)cpu_us / io.bench_frames : 0.0,
           cpu_us ? (double)total_bytes / cpu_us : 0.0);
    printf("  max commit latency : %u us\n", (unsigned)io.max_latency_us);
    printf("  result: %s\n",
           io.status == 0u ? "PASS" : "FAIL (escape timeout/status)");
    if (io.t1_mismatch != 0u || io.t2_mismatch != 0u ||
        io.t3_down_mismatch != 0u || io.t3_up_mismatch != 0u ||
        io.t4_mismatch != 0u || io.eir != 0u || io.esr != 0u ||
        io.ipehr != 0u ||
        (io.head & GMA900_RING_HEAD_MASK) !=
            (io.tail & GMA900_RING_HEAD_MASK) || io.status != 0u) {
        bad = 1;
    }
    if (fn_close != NULL) {
        GMA900_D3DKMT_CLOSEADAPTER ca;
        memset(&ca, 0, sizeof(ca));
        ca.hAdapter = oa.hAdapter;
        fn_close(&ca);
    }
    ReleaseDC(NULL, hdc);
    return bad ? 1 : 0;
}

static int run_test3d(void)
{
    HMODULE gdi;
    GMA900_FN_OPENFROMHDC fn_open;
    GMA900_FN_ESCAPE fn_escape;
    GMA900_FN_CLOSEADAPTER fn_close;
    GMA900_D3DKMT_OPENADAPTERFROMHDC oa;
    HDC hdc = GetDC(NULL);
    LONG nt;
    gma900_3d_escape io;
    GMA900_D3DKMT_ESCAPE esc;
    int bad = 0;

    printf("\n[Gen3 3D engine self-test via D3DKMTEscape]\n");
    gdi = GetModuleHandleA("gdi32.dll");
    fn_open = gdi ? (GMA900_FN_OPENFROMHDC)GetProcAddress(
                        gdi, "D3DKMTOpenAdapterFromHdc")
                  : NULL;
    fn_escape = gdi ? (GMA900_FN_ESCAPE)GetProcAddress(gdi, "D3DKMTEscape")
                    : NULL;
    fn_close = gdi ? (GMA900_FN_CLOSEADAPTER)GetProcAddress(
                         gdi, "D3DKMTCloseAdapter")
                   : NULL;
    if (fn_open == NULL || fn_escape == NULL || hdc == NULL) {
        printf("  error: gdi32 entry points unavailable\n");
        return 1;
    }
    memset(&oa, 0, sizeof(oa));
    oa.hDc = hdc;
    nt = fn_open(&oa);
    if (nt != 0 || oa.hAdapter == 0) {
        printf("  D3DKMTOpenAdapterFromHdc nt=0x%08lx\n", (unsigned long)nt);
        printf("  error: cannot open the display adapter\n");
        ReleaseDC(NULL, hdc);
        return 1;
    }
    memset(&io, 0, sizeof(io));
    io.size = (uint32_t)sizeof(io);
    io.op = GMA900_RING_ESCAPE_OP_TEST_3D;
    memset(&esc, 0, sizeof(esc));
    esc.hAdapter = oa.hAdapter;
    esc.pPrivateDriverData = &io;
    esc.PrivateDriverDataSize = (UINT)sizeof(io);
    nt = fn_escape(&esc);
    printf("  escape nt=0x%08lx status=%u failed_stage=%u\n",
           (unsigned long)nt, (unsigned)io.status,
           (unsigned)io.failed_stage);
    printf("  T1 solid quad [32..224,32..224) 0xFFFF4080 : "
           "mismatches %u / %u  (%u us)\n",
           (unsigned)io.t1_mismatch, (unsigned)io.t1_pixels,
           (unsigned)io.t1_us);
    printf("  T2 Gouraud triangle: pixel(10,10)=0x%08x "
           "center(128,160)=0x%08x rgb=%u,%u,%u (R>30 && G>30 && B>30: %s)\n",
           (unsigned)io.t2_pixel_10_10, (unsigned)io.t2_center,
           (unsigned)io.t2_center_r, (unsigned)io.t2_center_g,
           (unsigned)io.t2_center_b,
           (io.t2_center_r > 30u && io.t2_center_g > 30u &&
            io.t2_center_b > 30u)
               ? "yes"
               : "no");
    printf("     vertex dominance: red(48,216)=%u green(208,216)=%u "
           "blue(128,64)=%u  pixels=%u  (%u us)\n",
           (unsigned)io.t2_red_ok, (unsigned)io.t2_green_ok,
           (unsigned)io.t2_blue_ok, (unsigned)io.t2_pixels,
           (unsigned)io.t2_us);
    printf("  T3 textured quad [40..200,40..200) : "
           "mismatches %u / %u  (%u us)\n",
           (unsigned)io.t3_mismatch, (unsigned)io.t3_pixels,
           (unsigned)io.t3_us);
    printf("  T3 probe (dst -> sampled texel tx,ty = got B,G):\n");
    {
        static const unsigned pts[16][2] = {
            { 40u, 40u },  { 41u, 40u },  { 42u, 40u },  { 43u, 40u },
            { 80u, 40u },  { 120u, 40u }, { 160u, 40u }, { 199u, 40u },
            { 40u, 41u },  { 40u, 42u },  { 40u, 80u },  { 40u, 120u },
            { 40u, 199u }, { 80u, 80u },  { 120u, 120u }, { 160u, 160u },
        };
        unsigned k;

        for (k = 0; k < 16u; k++) {
            unsigned v = (unsigned)io.t3_probe[k];

            printf("    (%3u,%3u) got 0x%08x -> texel (%u,%u)%s",
                   pts[k][0], pts[k][1], v, v & 0xFFu, (v >> 8) & 0xFFu,
                   ((k & 3u) == 3u) ? "\n" : "  ");
        }
    }
    if (io.first_bad_x != 0xFFFFFFFFu) {
        printf("  first mismatch: (%u,%u) got 0x%08x expected 0x%08x\n",
               (unsigned)io.first_bad_x, (unsigned)io.first_bad_y,
               (unsigned)io.first_bad_got, (unsigned)io.first_bad_exp);
    }
    printf("  ring: HEAD=0x%08x TAIL=0x%08x seqno=%u hws=%u irq=%u "
           "batch=%u fallbacks=%u\n",
           (unsigned)io.head, (unsigned)io.tail, (unsigned)io.seqno,
           (unsigned)io.hws, (unsigned)io.irq, (unsigned)io.batch_submitted,
           (unsigned)io.batch_fallbacks);
    printf("  diag: IPEHR=0x%08x IPEIR=0x%08x ACTHD=0x%08x "
           "INSTDONE=0x%08x ESR=0x%08x EIR=0x%08x\n",
           (unsigned)io.ipehr, (unsigned)io.ipeir, (unsigned)io.acthd,
           (unsigned)io.instdone, (unsigned)io.esr, (unsigned)io.eir);
    if (io.ring_reset_count != 0u) {
        printf("  ring reset: ring_reset_count=%u (timeout recovery)\n",
               (unsigned)io.ring_reset_count);
    }
    if (nt != 0 || io.status != 0u || io.t1_mismatch != 0u ||
        io.t2_pixel_10_10 != 0xFF000000u ||
        !(io.t2_center_r > 30u && io.t2_center_g > 30u &&
          io.t2_center_b > 30u) ||
        io.t2_red_ok == 0u || io.t2_green_ok == 0u ||
        io.t2_blue_ok == 0u || io.t2_pixels < 16000u ||
        io.t2_pixels > 21000u || io.t3_mismatch != 0u ||
        io.ipehr != 0u || io.eir != 0u || io.esr != 0u) {
        bad = 1;
    }
    printf("  result: %s\n", bad ? "FAIL" : "PASS");
    if (fn_close != NULL) {
        GMA900_D3DKMT_CLOSEADAPTER ca;
        memset(&ca, 0, sizeof(ca));
        ca.hAdapter = oa.hAdapter;
        fn_close(&ca);
    }
    ReleaseDC(NULL, hdc);
    return bad;
}

int main(int argc, char **argv)
{
    HDEVINFO devices;
    SP_DEVINFO_DATA info;
    DWORD index;
    OSVERSIONINFOEXW version;
    int found = 0;

    open_diag_log();
    {
        int argi;
        for (argi = 1; argi < argc; argi++) {
            if (strcmp(argv[argi], "--blt-stats") == 0) {
                int rc = run_blt_stats();
                if (g_diag_log != NULL) {
                    fclose(g_diag_log);
                    g_diag_log = NULL;
                }
                return rc;
            }
            if (strcmp(argv[argi], "--test-batch") == 0) {
                int rc = run_batch_test();
                if (g_diag_log != NULL) {
                    fclose(g_diag_log);
                    g_diag_log = NULL;
                }
                return rc;
            }
            if (strcmp(argv[argi], "--test-3d") == 0) {
                int rc = run_test3d();
                if (g_diag_log != NULL) {
                    fclose(g_diag_log);
                    g_diag_log = NULL;
                }
                return rc;
            }
            if (strcmp(argv[argi], "--test-blt") == 0) {
                int rc = run_blt_test();
                if (g_diag_log != NULL) {
                    fclose(g_diag_log);
                    g_diag_log = NULL;
                }
                return rc;
            }
            if (strcmp(argv[argi], "--test-ring") == 0) {
                int count = 1;
                if (argi + 1 < argc) {
                    count = atoi(argv[argi + 1]);
                }
                if (count < 1) {
                    count = 1;
                }
                {
                    int rc = run_ring_test(count);
                    if (g_diag_log != NULL) {
                        fclose(g_diag_log);
                        g_diag_log = NULL;
                    }
                    return rc;
                }
            }
        }
    }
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
