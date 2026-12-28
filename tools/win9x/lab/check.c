/* Test-only launcher for an isolated AuroraCsm host with simulated services.
 * The Setup wizard still owns the desktop. Never join or change a network. */
#include <windows.h>
#include "../../j516c/identity.h"

static void event(const char *text) {
    for (; *text; ++text)
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*text), "d"((WORD)0x3f8));
}

static void start(const char *exe, UINT show) {
    if (WinExec(exe, show) <= 31) event("[LAB] launch failed\r\n");
}

void WINAPI WinMainCRTStartup(void) {
    struct j516c_identity_report id;
    MSG m;
    PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE);
    Sleep(2200);
    if (j516c_probe_host(J516C_RUN_REQUIRE_G9_FW | J516C_RUN_REQUIRE_TARGET, &id) ||
        (id.os_minor != 10 && id.os_minor != 90))
        ExitProcess(1);
    event(id.os_minor == 90 ? "[LAB] Windows Me\r\n" : "[LAB] Windows 98\r\n");
    /* Me can initialize PCnet before showing its agreement. Use an
     * explicit lab hotkey to defer the probes until that point. */
    if (GetFileAttributesA("C:\\G9X\\WAIT.F11") != INVALID_FILE_ATTRIBUTES) {
        if (!RegisterHotKey(NULL, 1, 0, VK_F11)) ExitProcess(2);
        event("[LAB] waiting for F11\r\n");
        while (GetMessageA(&m, NULL, 0, 0) > 0) {
            if (m.message == WM_HOTKEY && m.wParam == 1) break;
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        UnregisterHotKey(NULL, 1);
        if (m.message != WM_HOTKEY) ExitProcess(3);
        event("[LAB] deferred probes\r\n");
    }
    start("C:\\G9X\\G9XDISP.EXE /out:C:\\G9X\\VIDEO.TXT", SW_HIDE);
    start("C:\\G9X\\G9XSTOR.EXE /out:C:\\G9X\\STORAGE.TXT", SW_HIDE);
    start("C:\\G9X\\G9XINPT.EXE /probe /out:C:\\G9X\\INPUT.TXT", SW_HIDE);
    start("C:\\G9X\\G9XAPM.EXE", SW_HIDE);
    start("C:\\G9X\\G9XSMC.EXE", SW_SHOWNORMAL);
    start("C:\\G9X\\G9XSCRL.EXE", SW_SHOWNORMAL);
    start("C:\\G9X\\G9XWIFI.EXE", SW_SHOWNORMAL);
    Sleep(15000);
    if (FindWindowA("G9XWifiPickerWnd", NULL)) event("[LAB] picker\r\n");
    if (FindWindowA("Glass9xSmcMonitor", NULL)) event("[LAB] smc\r\n");
    if (FindWindowA("Glass9xTrackpadScroll", NULL)) event("[LAB] scroll\r\n");
    ExitProcess(0);
}
