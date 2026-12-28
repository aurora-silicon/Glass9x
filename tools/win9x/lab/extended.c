/* Run from C:\G9X after QUALITY.EXE on a disposable AuroraCsm test copy.
 * Preserve the G9LAB boundaries so the trace can attribute every GPU draw.
 * No shell, startup, driver or registry changes. */
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0400
#include <windows.h>

static void emit(const char *s)
{
    while (*s) {
        __asm__ volatile ("outb %%al, %%dx" :: "a"(*s), "d"((WORD)0x3f8));
        ++s;
    }
}

static int run(const char *name, char *cmd)
{
    STARTUPINFOA si = {0};
    PROCESS_INFORMATION pi;
    DWORD status = 1;
    si.cb = sizeof(si);
    emit("[G9LAB] ");
    emit(name);
    emit(" start\r\n");
    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, "C:\\G9X", &si, &pi)) {
        CloseHandle(pi.hThread);
        /* On timeout stop the suite. Let the host recover the disposable
         * session without competing for a fullscreen surface. */
        if (WaitForSingleObject(pi.hProcess, 180000u) != WAIT_OBJECT_0 ||
            !GetExitCodeProcess(pi.hProcess, &status))
            status = 1;
        CloseHandle(pi.hProcess);
    }
    emit("[G9LAB] ");
    emit(name);
    emit(status ? " fail\r\n" : " pass\r\n");
    return status == 0;
}

void WINAPI WinMainCRTStartup(void)
{
    DWORD version = GetVersion();
    static char gl[] = "C:\\G9X\\GLGAME.EXE /compat /nofile";
    static char dx[] = "C:\\G9X\\DXGAME.EXE /compat";
    static char fs[] = "C:\\G9X\\DDFSTEST.EXE";
    if (GetModuleHandleA("ntdll.dll") || !(version & 0x80000000u) ||
        LOBYTE(LOWORD(version)) != 4 ||
        (HIBYTE(LOWORD(version)) != 0 && HIBYTE(LOWORD(version)) != 10 &&
         HIBYTE(LOWORD(version)) != 90))
        ExitProcess(2);
    ExitProcess(run("GLCOMPAT", gl) && run("DXCOMPAT", dx) && run("DDFSTEST", fs) ? 0 : 1);
}
