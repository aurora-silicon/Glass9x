/* SPDX-License-Identifier: MIT
 * Set the current display profile with the guest registry API. This tool
 * only runs in the disposable image preparation step, before driver install.
 */
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0400
#define _WIN32_WINNT 0x0400
#include <windows.h>

static int update(void) {
    const char *const names[] = {"DPILogicalX", "DPILogicalY", "DPIPhysicalX", "DPIPhysicalY"};
    HKEY key;
    if (RegOpenKeyExA(HKEY_CURRENT_CONFIG, "Display\\Settings", 0, KEY_QUERY_VALUE | KEY_SET_VALUE,
                      &key))
        return 0;
    unsigned i;
    for (i = 0; i < 4; i++) {
        char data[8] = {0};
        DWORD size = sizeof data, type = 0;
        if (RegQueryValueExA(key, names[i], NULL, &type, (BYTE *)data, &size) || type != REG_SZ ||
            size > sizeof data || data[sizeof data - 1] ||
            (lstrcmpA(data, "96") && lstrcmpA(data, "192")))
            break;
    }
    if (i != 4) {
        RegCloseKey(key);
        return 0;
    }
    for (i = 0; i < 4; i++) {
        if (RegSetValueExA(key, names[i], 0, REG_SZ, (const BYTE *)"192", 4))
            break;
    }
    int ok = (i == 4 && !RegFlushKey(key));
    for (i = 0; ok && i < 4; i++) {
        char value[5] = {0};
        DWORD size = sizeof value, type = 0;
        ok = !RegQueryValueExA(key, names[i], NULL, &type, (BYTE *)value, &size) &&
             type == REG_SZ && size <= 4 && !lstrcmpA(value, "192");
    }
    RegCloseKey(key);
    return ok;
}
static void trace(const char *s) {
    while (*s) {
        __asm__ volatile("outb %%al,%%dx" ::"a"(*s), "d"((WORD)0x3f8));
        ++s;
    }
}
void WINAPI WinMainCRTStartup(void) {
    const char *flag = "C:\\G9X\\G9PREP.FLG";
    DWORD version = GetVersion();
    if (!(version & 0x80000000) || LOBYTE(LOWORD(version)) != 4 ||
        GetFileAttributesA(flag) == INVALID_FILE_ATTRIBUTES || !update() || !DeleteFileA(flag)) {
        trace("[G9DPI] refused\r\n");
        ExitProcess(1);
    }
    trace("[G9DPI] ready\r\n");
    /* Me can still be starting the tray and network services. Let startup
     * settle before asking the shell to end this offline session. The 95
     * fixture runs this executable as its shell and has no taskbar yet. */
    if (HIBYTE(LOWORD(version)) != 0) {
        for (unsigned i = 0; i < 120 && !FindWindowA("Shell_TrayWnd", NULL); i++)
            Sleep(250);
        Sleep(8000);
    } else {
        Sleep(1500);
    }
    if (!ExitWindowsEx(EWX_REBOOT, 0))
        trace("[G9DPI] reboot refused\r\n");
    ExitProcess(0);
}
