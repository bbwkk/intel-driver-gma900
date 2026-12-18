/*
 * tools/run_in_session.c - run a command in another interactive session.
 * Launched as LocalSystem (session 0) by the agent:
 *   run_in_session.exe <sessionid> "<cmdline>"
 * Uses WTSQueryUserToken + CreateProcessAsUser so Direct3D works in the
 * interactive session (D3D9Ex is unavailable in session 0).
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wtsapi32.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    DWORD sid;
    HANDLE tok = NULL, dup = NULL;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    WCHAR cmdline[2048];
    int n;
    LPVOID env = NULL;
    BOOL ok;

    if (argc < 3) {
        printf("usage: run_in_session.exe <session> \"<cmdline>\"\n");
        return 2;
    }
    {
        FILE *lf = fopen("C:\\Users\\Public\\ris_log.txt", "a");
        if (lf) { fprintf(lf, "start sid=%s cmd=[%s]\n", argv[1], argv[2]); fclose(lf); }
    }
    sid = (DWORD)atoi(argv[1]);
    if (!WTSQueryUserToken(sid, &tok)) {
        printf("WTSQueryUserToken(%lu) err=%lu\n", (unsigned long)sid,
               (unsigned long)GetLastError());
        return 1;
    }
    if (!DuplicateTokenEx(tok, TOKEN_ALL_ACCESS, NULL, SecurityImpersonation,
                          TokenPrimary, &dup)) {
        printf("DuplicateTokenEx err=%lu\n", (unsigned long)GetLastError());
        CloseHandle(tok);
        return 1;
    }
    CloseHandle(tok);
    n = MultiByteToWideChar(CP_ACP, 0, argv[2], -1, cmdline, 2048);
    if (n == 0) {
        printf("MultiByteToWideChar failed\n");
        return 1;
    }
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.lpDesktop = (LPWSTR)L"winsta0\\default";
    ZeroMemory(&pi, sizeof(pi));
    CreateEnvironmentBlock(&env, dup, FALSE);
    ok = CreateProcessAsUserW(dup, NULL, cmdline, NULL, NULL, FALSE,
                              CREATE_NEW_CONSOLE | CREATE_UNICODE_ENVIRONMENT,
                              env, NULL, &si, &pi);
    {
        FILE *lf = fopen("C:\\Users\\Public\\ris_log.txt", "a");
        if (lf) { fprintf(lf, "CreateProcessAsUser ok=%d err=%lu\n", (int)ok,
                          (unsigned long)GetLastError()); fclose(lf); }
    }
    if (!ok) {
        printf("CreateProcessAsUser err=%lu\n", (unsigned long)GetLastError());
        return 1;
    }
    printf("started pid=%lu in session %lu\n", (unsigned long)pi.dwProcessId,
           (unsigned long)sid);
    if (env) DestroyEnvironmentBlock(env);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(dup);
    return 0;
}
