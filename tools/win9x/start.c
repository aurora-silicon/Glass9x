/* Launch the J516c Win9x desktop companions from the disposable disk.
 * Explorer owns the shell. Never start another copy of Explorer or Systray. */
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0400
#include <windows.h>

#include "../j516c/identity.h"

static void event(const char *msg) {
    for (; *msg; ++msg)
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*msg), "d"((WORD)0x3f8));
}

static int launch(const char *file, const char *window) {
    if (window && FindWindowA(window, NULL)) return 1;
    return WinExec(file, SW_SHOWNORMAL) > 31;
}

static void probe_power(void) {
    if (!launch("C:\\G9X\\G9XAPM.EXE", NULL)) event("[G9START] APM launch failed\r\n");
}

void WINAPI WinMainCRTStartup(void) {
    struct j516c_identity_report id;
    MSG m;
    HANDLE lock;
    int power, scroll, wifi, defer_apm;
    if (j516c_probe_host(J516C_RUN_REQUIRE_G9_FW | J516C_RUN_REQUIRE_TARGET, &id) != J516C_OK)
        ExitProcess(2);
    power = (id.host_flags & J516C_HOST_G9SM) != 0;
    defer_apm = id.os_kind == J516C_OS_WIN98_SE || id.os_kind == J516C_OS_WINME;
    scroll = (id.host_flags & J516C_HOST_G9TP) != 0;
    wifi = (id.host_flags & J516C_HOST_G9WB) != 0;
    lock = CreateMutexA(NULL, FALSE, "Glass9xJ516cStartup");
    if (!lock || GetLastError() == ERROR_ALREADY_EXISTS) ExitProcess(4);

    PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE);
    event(id.os_minor == 90 ? "[G9START] Me\r\n" :
          id.os_minor == 10 ? "[G9START] 98\r\n" : "[G9START] 95\r\n");
    for (int n = 0; n < 240 && !FindWindowA("Shell_TrayWnd", NULL); ++n) Sleep(250);
    if (!FindWindowA("Shell_TrayWnd", NULL)) {
        event("[G9START] shell timeout\r\n");
        ExitProcess(5);
    }
    if (j516c_labels_run(J516C_RUN_REQUIRE_G9_FW | J516C_RUN_REQUIRE_TARGET, &id) != J516C_OK || id.write_errors)
        event("[G9START] label update incomplete\r\n");
    if (power) {
        if (!defer_apm) probe_power();
        if (!launch("C:\\G9X\\G9XSMC.EXE", "Glass9xSmcMonitor"))
            event("[G9START] SMC launch failed\r\n");
    }
    if (scroll && !launch("C:\\G9X\\G9XSCRL.EXE", "Glass9xTrackpadScroll"))
        event("[G9START] scroll launch failed\r\n");
    if (wifi && !launch("C:\\G9X\\G9XWIFI.EXE", "G9XWifiPickerWnd"))
        event("[G9START] picker launch failed\r\n");

    /* Test for real windows, not just an executable accepted by WinExec. */
    for (int n = 0; n < 120; ++n) {
        if ((!power || FindWindowA("Glass9xSmcMonitor", NULL)) &&
            (!scroll || FindWindowA("Glass9xTrackpadScroll", NULL)) &&
            (!wifi || FindWindowA("G9XWifiPickerWnd", NULL))) break;
        Sleep(250);
    }
    event(FindWindowA("Glass9xSmcMonitor", NULL) ? "[G9START] SMC ready\r\n" : "[G9START] SMC absent\r\n");
    event(FindWindowA("Glass9xTrackpadScroll", NULL) ? "[G9START] scroll ready\r\n" : "[G9START] scroll absent\r\n");
    event(FindWindowA("G9XWifiPickerWnd", NULL) ? "[G9START] picker ready\r\n" : "[G9START] picker absent\r\n");
    if (power && defer_apm) {
        /* Explorer's taskbar can precede battery enumeration. Give Systray
         * time to start, but still report APM failures if it is disabled. */
        for (int n = 0; n < 60 && !FindWindowA("SystemTray_Main", NULL); ++n) Sleep(250);
        probe_power();
    }
    CloseHandle(lock);
    ExitProcess(0);
}
