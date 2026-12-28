/* Report only memory and fixed diagnostic milestones on COM1. Never log URLs,
 * user input or arbitrary window titles. Run before the Wi-Fi chooser. */
#include <windows.h>

static void report(const char *event)
{
    MEMORYSTATUS state;
    char buf[180], *s;
    state.dwLength = sizeof(state);
    GlobalMemoryStatus(&state);
    wsprintfA(buf, "[G9WEB] %s total_kib=%lu free_kib=%lu uptime_ms=%lu\r\n",
              event, state.dwTotalPhys / 1024, state.dwAvailPhys / 1024, GetTickCount());
    for (s = buf; *s; ++s)
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s), "d"((WORD)0x3f8));
}

void WINAPI WinMainCRTStartup(void)
{
    MSG msg;
    DWORD result = 1;
    PeekMessageA(&msg, NULL, 0, 0, PM_NOREMOVE);
    report("start");
    if (WinExec("C:\\G9X\\WEB.EXE", SW_SHOWNORMAL) <= 31) {
        report("launch-failed");
    } else {
        DWORD start = GetTickCount();
        while (GetTickCount() - start < 300000UL) {
            HWND ready = FindWindowA("MozillaUIWindowClass", "Glass9x | Ready - RetroZilla");
            if (ready && IsWindowVisible(ready)) {
                result = 0;
                break;
            }
            Sleep(500);
        }
        report(result ? "timeout" : "local-page-PASS");
    }
#ifdef G9_OPEN_WIFI
    /* One-shot desktop boot only. Never send keys to either window. */
    if (WinExec("C:\\G9X\\G9XWIFI.EXE", SW_SHOWNORMAL) <= 31)
        report("wifi-launch-failed");
#endif
    ExitProcess(result);
}
