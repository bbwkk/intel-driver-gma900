/*
 * tools/gma900_report.c - one-click diagnostics report: collect + zip.
 *
 * Does what collect-logs.bat does (system facts, driver package list,
 * gma900 service state, SCM start, setupapi log, pecheck, diag, optional
 * DbgPrint capture), then packs everything into a single .zip next to this
 * tool so it can be sent without any further steps.
 *
 * Build (part of scripts/build_and_test.sh):
 *   i686-w64-mingw32-gcc -std=c11 -Wall -Wextra -Werror -O2 \
 *       tools/gma900_report.c -o dist/gma900-report.exe -lshell32
 */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zipmini.h"

static char g_exe_dir[MAX_PATH];
static char g_work_dir[MAX_PATH];
static char g_zip_path[MAX_PATH];
static HANDLE g_nul = INVALID_HANDLE_VALUE;

static void exe_directory(void)
{
    char module[MAX_PATH];
    DWORD length = GetModuleFileNameA(NULL, module, sizeof(module));
    DWORD i;

    if (length == 0 || length >= sizeof(module)) {
        strcpy(g_exe_dir, ".");
        return;
    }
    for (i = length; i > 0; i--) {
        if (module[i - 1] == '\\') {
            break;
        }
    }
    if (i == 0) {
        i = length;
    }
    if (i >= sizeof(g_exe_dir)) {
        i = (DWORD)sizeof(g_exe_dir) - 1;
    }
    memcpy(g_exe_dir, module, i);
    g_exe_dir[i] = '\0';
}

static void make_work_dir(void)
{
    char temp[MAX_PATH];

    _snprintf(g_work_dir, sizeof(g_work_dir), "%s\\gma900-report", g_exe_dir);
    g_work_dir[sizeof(g_work_dir) - 1] = '\0';
    if (CreateDirectoryA(g_work_dir, NULL) ||
        GetLastError() == ERROR_ALREADY_EXISTS) {
        return;
    }
    if (GetTempPathA(sizeof(temp), temp) != 0) {
        _snprintf(g_work_dir, sizeof(g_work_dir), "%sgma900-report", temp);
        g_work_dir[sizeof(g_work_dir) - 1] = '\0';
        CreateDirectoryA(g_work_dir, NULL);
    }
}

static int run_capture(const char *command, const char *output_name, int append)
{
    char out_path[MAX_PATH];
    char command_line[2048];
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    HANDLE output;
    BOOL ok;

    _snprintf(out_path, sizeof(out_path), "%s\\%s", g_work_dir, output_name);
    out_path[sizeof(out_path) - 1] = '\0';
    {
        SECURITY_ATTRIBUTES inheritable;
        inheritable.nLength = sizeof(inheritable);
        inheritable.lpSecurityDescriptor = NULL;
        inheritable.bInheritHandle = TRUE;
        output = CreateFileA(out_path,
                             append ? FILE_APPEND_DATA : GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                             append ? OPEN_ALWAYS : CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, NULL);
    }
    if (output == INVALID_HANDLE_VALUE) {
        printf("  cannot write %s\n", output_name);
        return 0;
    }
    ZeroMemory(&startup, sizeof(startup));
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = g_nul;
    startup.hStdOutput = output;
    startup.hStdError = output;
    ZeroMemory(&process, sizeof(process));

    _snprintf(command_line, sizeof(command_line), "cmd.exe /d /c %s", command);
    command_line[sizeof(command_line) - 1] = '\0';

    ok = CreateProcessA(NULL, command_line, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                        NULL, g_exe_dir, &startup, &process);
    if (ok) {
        WaitForSingleObject(process.hProcess, 180000);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    } else {
        printf("  cannot start: %s\n", command);
    }
    CloseHandle(output);
    return ok ? 1 : 0;
}

static int run_exe_capture(const char *exe_path, const char *arguments,
                           const char *output_name)
{
    char out_path[MAX_PATH];
    char command_line[2048];
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    HANDLE output;
    BOOL ok;

    _snprintf(out_path, sizeof(out_path), "%s\\%s", g_work_dir, output_name);
    out_path[sizeof(out_path) - 1] = '\0';
    {
        SECURITY_ATTRIBUTES inheritable;
        inheritable.nLength = sizeof(inheritable);
        inheritable.lpSecurityDescriptor = NULL;
        inheritable.bInheritHandle = TRUE;
        output = CreateFileA(out_path, GENERIC_WRITE, FILE_SHARE_READ,
                             &inheritable, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, NULL);
    }
    if (output == INVALID_HANDLE_VALUE) {
        return 0;
    }
    ZeroMemory(&startup, sizeof(startup));
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = g_nul;
    startup.hStdOutput = output;
    startup.hStdError = output;
    ZeroMemory(&process, sizeof(process));
    _snprintf(command_line, sizeof(command_line), "\"%s\" %s", exe_path,
              arguments != NULL ? arguments : "");
    command_line[sizeof(command_line) - 1] = '\0';
    ok = CreateProcessA(NULL, command_line, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                        NULL, g_exe_dir, &startup, &process);
    if (ok) {
        WaitForSingleObject(process.hProcess, 180000);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    CloseHandle(output);
    return ok ? 1 : 0;
}

static DWORD file_size(const char *path)
{
    WIN32_FILE_ATTRIBUTE_DATA attributes;

    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &attributes)) {
        return 0;
    }
    return attributes.nFileSizeLow;
}

static void run_cmd(const char *command)
{
    char command_line[2048];
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;

    ZeroMemory(&startup, sizeof(startup));
    startup.cb = sizeof(startup);
    ZeroMemory(&process, sizeof(process));
    _snprintf(command_line, sizeof(command_line), "cmd.exe /d /c %s", command);
    command_line[sizeof(command_line) - 1] = '\0';
    if (CreateProcessA(NULL, command_line, NULL, NULL, FALSE, CREATE_NO_WINDOW,
                       NULL, g_exe_dir, &startup, &process)) {
        WaitForSingleObject(process.hProcess, 30000);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}

static int file_exists(const char *path)
{
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

static int start_dbgview(void)
{
    char dbgview[MAX_PATH];
    char log_path[MAX_PATH];
    char command_line[MAX_PATH * 3];
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;

    _snprintf(dbgview, sizeof(dbgview), "%s\\dbgview.exe", g_exe_dir);
    dbgview[sizeof(dbgview) - 1] = '\0';
    if (!file_exists(dbgview)) {
        return 0;
    }
    _snprintf(log_path, sizeof(log_path), "%s\\dbgview.log", g_work_dir);
    log_path[sizeof(log_path) - 1] = '\0';
    _snprintf(command_line, sizeof(command_line),
              "\"%s\" /accepteula /k /l \"%s\"", dbgview, log_path);
    command_line[sizeof(command_line) - 1] = '\0';

    ZeroMemory(&startup, sizeof(startup));
    startup.cb = sizeof(startup);
    ZeroMemory(&process, sizeof(process));
    if (!CreateProcessA(NULL, command_line, NULL, NULL, FALSE, 0, NULL, g_exe_dir,
                        &startup, &process)) {
        return 0;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    Sleep(5000); /* let it attach to the kernel logger before sc start */
    return 1;
}

static void stop_dbgview(void)
{
    run_cmd("taskkill /im dbgview.exe /f >nul 2>&1");
}

static void copy_setupapi_log(void)
{
    char root[MAX_PATH];
    char source[MAX_PATH];
    char target[MAX_PATH];

    if (GetEnvironmentVariableA("SystemRoot", root, sizeof(root)) == 0) {
        strcpy(root, "C:\\Windows");
    }
    _snprintf(source, sizeof(source), "%s\\INF\\setupapi.dev.log", root);
    source[sizeof(source) - 1] = '\0';
    _snprintf(target, sizeof(target), "%s\\setupapi.dev.log", g_work_dir);
    target[sizeof(target) - 1] = '\0';
    {
        /* setupapi.dev.log can be several MiB; the most recent sections are
         * what matters and a huge archive may not be uploadable.  Keep the
         * last 400 KiB. */
        HANDLE in = CreateFileA(source, GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (in != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER size;
            LARGE_INTEGER position;
            HANDLE out;
            char buffer[8192];
            DWORD read = 0;
            const DWORD keep = 400 * 1024;

            if (GetFileSizeEx(in, &size) && size.QuadPart > (LONGLONG)keep) {
                position.QuadPart = size.QuadPart - (LONGLONG)keep;
                SetFilePointerEx(in, position, NULL, FILE_BEGIN);
            }
            out = CreateFileA(target, GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (out != INVALID_HANDLE_VALUE) {
                while (ReadFile(in, buffer, sizeof(buffer), &read, NULL) &&
                       read > 0) {
                    DWORD written = 0;
                    WriteFile(out, buffer, read, &written, NULL);
                }
                CloseHandle(out);
            }
            CloseHandle(in);
        }
    }
}

static void collect(void)
{
    char tool[MAX_PATH];
    const char *tools[] = {"gma900-pecheck.exe", "gma900-diag.exe"};
    const char *outputs[] = {"pecheck.txt", "diag.txt"};
    int i;
    int dbgview_started = start_dbgview();

    if (dbgview_started) {
        printf("  dbgview.exe: kernel capture started\n");
    }

    run_capture("ver", "ver.txt", 0);
    run_capture("systeminfo", "systeminfo.txt", 0);
    run_capture("bcdedit /enum {current}", "bcdedit.txt", 0);
    run_capture("wevtutil qe System /q:\"*[System[(EventID=1001)]]\" /f:text "
                "/c:10 /rd:true",
                "bugchecks.txt", 0);
    run_capture("wevtutil qe System /q:\"*[System[(Level=1 or Level=2)]]\" "
                "/f:text /c:30 /rd:true",
                "system-errors.txt", 0);
    run_capture("pnputil -e", "pnputil.txt", 0);
    run_capture("driverquery /v", "driverquery.txt", 0);
    run_capture("sc qc gma900", "service.txt", 0);
    run_capture("reg query \"HKLM\\SYSTEM\\CurrentControlSet\\Services\\gma900\" "
                "/s",
                "service.txt", 1);
    run_capture("sc start gma900", "sc-start.txt", 0);
    run_capture("sc query gma900", "sc-start.txt", 1);
    run_capture("wmic path Win32_PnPEntity get "
                "DeviceID,Name,Status,ConfigManagerErrorCode /format:list",
                "pnp-devices.txt", 0);
    copy_setupapi_log();

    for (i = 0; i < 2; i++) {
        _snprintf(tool, sizeof(tool), "%s\\%s", g_exe_dir, tools[i]);
        tool[sizeof(tool) - 1] = '\0';
        if (file_exists(tool)) {
            run_exe_capture(tool, "", outputs[i]);
        }
    }
    {
        /* gma900-diag.exe also writes its own diag.txt next to itself; use it
         * if the captured stdout ended up empty. */
        char captured[MAX_PATH];
        char own[MAX_PATH];
        _snprintf(captured, sizeof(captured), "%s\\diag.txt", g_work_dir);
        captured[sizeof(captured) - 1] = '\0';
        _snprintf(own, sizeof(own), "%s\\diag.txt", g_exe_dir);
        own[sizeof(own) - 1] = '\0';
        if (file_size(captured) == 0 && file_exists(own)) {
            CopyFileA(own, captured, FALSE);
        }
    }
    {
        char info[MAX_PATH];
        SYSTEMTIME now;
        FILE *file;

        GetLocalTime(&now);
        _snprintf(info, sizeof(info), "%s\\report-info.txt", g_work_dir);
        info[sizeof(info) - 1] = '\0';
        file = fopen(info, "w");
        if (file != NULL) {
            fprintf(file, "gma900 report collector\n");
            fprintf(file, "tools dir : %s\n", g_exe_dir);
            fprintf(file, "local time: %04u-%02u-%02u %02u:%02u:%02u\n",
                    (unsigned)now.wYear, (unsigned)now.wMonth, (unsigned)now.wDay,
                    (unsigned)now.wHour, (unsigned)now.wMinute,
                    (unsigned)now.wSecond);
            fprintf(file, "\nfiles collected:\n");
            {
                char pattern[MAX_PATH];
                WIN32_FIND_DATAA data;
                HANDLE find;
                _snprintf(pattern, sizeof(pattern), "%s\\*", g_work_dir);
                pattern[sizeof(pattern) - 1] = '\0';
                find = FindFirstFileA(pattern, &data);
                if (find != INVALID_HANDLE_VALUE) {
                    do {
                        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                            strcmp(data.cFileName, "report-info.txt") != 0) {
                            fprintf(file, "  %-24s %lu bytes\n",
                                    data.cFileName,
                                    (unsigned long)
                                        (((unsigned long long)data.nFileSizeHigh
                                          << 32) |
                                         data.nFileSizeLow));
                        }
                    } while (FindNextFileA(find, &data));
                    FindClose(find);
                }
            }
            fclose(file);
        }
    }

    if (dbgview_started) {
        Sleep(5000);
        stop_dbgview();
    }
}

static void dos_timestamp(uint16_t *dos_time, uint16_t *dos_date)
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    *dos_date = (uint16_t)(((now.wYear - 1980) << 9) | (now.wMonth << 5) |
                           now.wDay);
    *dos_time = (uint16_t)((now.wHour << 11) | (now.wMinute << 5) |
                           (now.wSecond / 2));
}

static int pack_zip(void)
{
    char pattern[MAX_PATH];
    WIN32_FIND_DATAA data;
    HANDLE find;
    gma900_zip zip;
    uint16_t dos_time, dos_date;
    SYSTEMTIME now;
    char stamp[32];
    char *separator;

    GetLocalTime(&now);
    _snprintf(stamp, sizeof(stamp), "%04u%02u%02u-%02u%02u%02u",
              (unsigned)now.wYear, (unsigned)now.wMonth, (unsigned)now.wDay,
              (unsigned)now.wHour, (unsigned)now.wMinute,
              (unsigned)now.wSecond);
    _snprintf(g_zip_path, sizeof(g_zip_path), "%s\\gma900-report-%s.zip",
              g_exe_dir, stamp);
    g_zip_path[sizeof(g_zip_path) - 1] = '\0';

    dos_timestamp(&dos_time, &dos_date);
    if (!gma900_zip_open(&zip, g_zip_path)) {
        printf("  cannot create %s\n", g_zip_path);
        return 0;
    }

    _snprintf(pattern, sizeof(pattern), "%s\\*", g_work_dir);
    pattern[sizeof(pattern) - 1] = '\0';
    find = FindFirstFileA(pattern, &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            char disk_path[MAX_PATH];

            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                continue;
            }
            _snprintf(disk_path, sizeof(disk_path), "%s\\%s", g_work_dir,
                      data.cFileName);
            disk_path[sizeof(disk_path) - 1] = '\0';
            separator = strchr(data.cFileName, '\\');
            if (separator != NULL) {
                *separator = '\0';
            }
            if (!gma900_zip_add(&zip, disk_path, data.cFileName, dos_time,
                                dos_date)) {
                printf("  cannot add %s\n", data.cFileName);
            }
        } while (FindNextFileA(find, &data));
        FindClose(find);
    }

    if (!gma900_zip_close(&zip)) {
        printf("  cannot finish %s\n", g_zip_path);
        return 0;
    }
    printf("  archive entries: %u\n", zip.entries);
    if (zip.entries == 0) {
        printf("  no files were collected - see the messages above\n");
        return 0;
    }
    return 1;
}

static void clean_work_dir(void)
{
    char pattern[MAX_PATH];
    WIN32_FIND_DATAA data;
    HANDLE find;

    _snprintf(pattern, sizeof(pattern), "%s\\*", g_work_dir);
    pattern[sizeof(pattern) - 1] = '\0';
    find = FindFirstFileA(pattern, &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            char path[MAX_PATH];
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                continue;
            }
            _snprintf(path, sizeof(path), "%s\\%s", g_work_dir,
                      data.cFileName);
            path[sizeof(path) - 1] = '\0';
            DeleteFileA(path);
        } while (FindNextFileA(find, &data));
        FindClose(find);
    }
    RemoveDirectoryA(g_work_dir);
}

int main(void)
{
    int ok;

    printf("gma900 report collector\n");
    printf("=======================\n");
    exe_directory();
    make_work_dir();
    {
        SECURITY_ATTRIBUTES inheritable;
        inheritable.nLength = sizeof(inheritable);
        inheritable.lpSecurityDescriptor = NULL;
        inheritable.bInheritHandle = TRUE;
        g_nul = CreateFileA("NUL", GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    printf("tools      : %s\n", g_exe_dir);
    printf("working dir: %s\n\n", g_work_dir);
    printf("collecting (this takes about a minute)...\n");

    collect();
    ok = pack_zip();
    clean_work_dir();
    if (g_nul != INVALID_HANDLE_VALUE) {
        CloseHandle(g_nul);
    }
    if (!ok) {
        printf("\nFAILED to create the report archive.\n");
        printf("Press Enter to close this window...");
        getchar();
        return 1;
    }
    printf("\nReport saved:\n  %s\n", g_zip_path);
    printf("\nSend this zip file back; it contains diag.txt, the driver\n");
    printf("stage markers and the system logs.\n");

    {
        char arguments[MAX_PATH + 32];
        _snprintf(arguments, sizeof(arguments), "/select,\"%s\"", g_zip_path);
        arguments[sizeof(arguments) - 1] = '\0';
        ShellExecuteA(NULL, "open", "explorer.exe", arguments, NULL, SW_SHOWNORMAL);
    }
    printf("\nPress Enter to close this window...");
    getchar();
    return 0;
}
