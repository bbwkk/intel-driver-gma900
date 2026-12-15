/*
 * tools/gma900_uninstall.c - remove the gma900 driver package and service.
 *
 * Used by the NSIS uninstaller (dist/gma900-setup-*.exe) instead of the old
 * uninstall.bat, so that no console window pops up.  It does the same thing:
 *
 *   1. find every %SystemRoot%\inf\oem*.inf that mentions gma900.sys and
 *      delete that driver package with `pnputil -f -d oemNN.inf`;
 *   2. stop and delete the gma900 service.
 *
 * The Microsoft Basic Display Adapter (display.inf) takes over after a reboot.
 * Exit code 0 means nothing failed (a machine without gma900 is not an error).
 */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <stdio.h>
#include <string.h>

static void run_hidden(const wchar_t *application, const wchar_t *arguments,
                       int *failures)
{
    STARTUPINFOW startup;
    PROCESS_INFORMATION process;
    wchar_t command_line[1024];
    DWORD exit_code = 0;

    _snwprintf(command_line, 1024, L"\"%ls\" %ls", application, arguments);
    command_line[1023] = L'\0';

    ZeroMemory(&startup, sizeof(startup));
    startup.cb = sizeof(startup);
    ZeroMemory(&process, sizeof(process));

    if (!CreateProcessW(NULL, command_line, NULL, NULL, FALSE,
                        CREATE_NO_WINDOW, NULL, NULL, &startup, &process)) {
        printf("  cannot start %ls (error %lu)\n", application,
               (unsigned long)GetLastError());
        (*failures)++;
        return;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (exit_code != 0) {
        printf("  %ls %ls -> exit code %lu\n", application, arguments,
               (unsigned long)exit_code);
    }
}

static int contains_gma900(const char *text, DWORD size)
{
    static const char needle[] = "gma900.sys";
    const size_t needle_length = sizeof(needle) - 1;
    size_t i;

    for (i = 0; i + needle_length <= size; i++) {
        size_t j;
        for (j = 0; j < needle_length; j++) {
            char c = text[i + j];
            char wanted = needle[j];
            if (c >= 'A' && c <= 'Z') {
                c = (char)(c - 'A' + 'a');
            }
            if (c != wanted) {
                break;
            }
        }
        if (j == needle_length) {
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    wchar_t root[MAX_PATH];
    wchar_t pattern[MAX_PATH];
    WIN32_FIND_DATAW data;
    HANDLE find;
    int removed_packages = 0;
    int failures = 0;

    printf("gma900 uninstall tool\n");
    printf("=====================\n");

    if (!GetEnvironmentVariableW(L"SystemRoot", root, MAX_PATH) ||
        wcslen(root) + 16 >= MAX_PATH) {
        wcscpy(root, L"C:\\Windows");
    }
    _snwprintf(pattern, MAX_PATH, L"%ls\\inf\\oem*.inf", root);
    pattern[MAX_PATH - 1] = L'\0';

    find = FindFirstFileW(pattern, &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            wchar_t path[MAX_PATH];
            HANDLE file;
            char buffer[65536];
            DWORD read = 0;

            _snwprintf(path, MAX_PATH, L"%ls\\inf\\%ls", root,
                       data.cFileName);
            path[MAX_PATH - 1] = L'\0';

            file = CreateFileW(path, GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            if (file != INVALID_HANDLE_VALUE) {
                if (ReadFile(file, buffer, sizeof(buffer), &read, NULL) &&
                    contains_gma900(buffer, read)) {
                    wchar_t arguments[300];
                    _snwprintf(arguments, 300, L"-f -d \"%ls\"",
                               data.cFileName);
                    arguments[299] = L'\0';
                    printf("removing package %ls\n", data.cFileName);
                    run_hidden(L"pnputil.exe", arguments, &failures);
                    removed_packages++;
                }
                CloseHandle(file);
            }
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }

    if (removed_packages == 0) {
        printf("no oem*.inf package mentioning gma900.sys found\n");
    }

    printf("stopping and deleting the gma900 service\n");
    {
        int sc_failures = 0; /* the service may simply not be there */
        run_hidden(L"sc.exe", L"stop gma900", &sc_failures);
        run_hidden(L"sc.exe", L"delete gma900", &sc_failures);
    }

    {
        SC_HANDLE manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
        if (manager != NULL) {
            SC_HANDLE service =
                OpenServiceW(manager, L"gma900", SERVICE_QUERY_STATUS);
            DWORD error = GetLastError();
            if (service != NULL) {
                printf("note: the gma900 service still exists (it is being\n");
                printf("      released by dxgkrnl); it will disappear after a\n");
                printf("      reboot. Reboot before installing a new package.\n");
                CloseServiceHandle(service);
            } else if (error == ERROR_SERVICE_MARKED_FOR_DELETE) {
                printf("note: the gma900 service is marked for deletion; it will\n");
                printf("      disappear after a reboot. Reboot before installing a\n");
                printf("      new package.\n");
            }
            CloseServiceHandle(manager);
        }
    }

    printf("\nDone. Reboot to return to the Microsoft Basic Display Adapter.\n");
    printf("To turn test signing off again:  bcdedit /set testsigning off\n");
    return failures == 0 ? 0 : 1;
}
