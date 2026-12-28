/* SPDX-License-Identifier: MIT
 * Dedicated panel disk startup. Probe mode checks GDI after shell startup.
 * No screen contents, window titles or user input go to the serial port.
 */
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0400
#define _WIN32_WINNT 0x0400
#include <windows.h>
#include "metrics.h"

static void trace(const char *s) {
    while (*s) {
        __asm__ volatile("outb %%al,%%dx" ::"a"(*s), "d"((WORD)0x3f8));
        ++s;
    }
}

static void number(unsigned n) {
    if (n >= 10)
        number(n / 10);
    char text[] = {(char)('0' + n % 10), 0};
    trace(text);
}
static void field(const char *key, unsigned n) {
    trace(key);
    number(n);
}
static unsigned height(const LOGFONTA *f) {
    return f->lfHeight < 0 ? -f->lfHeight : f->lfHeight;
}

#ifdef G9_PROBE
static BOOL edges(HDC dc, int w, int h) {
    BOOL ok = TRUE;
    for (int i = 0; i < 4; i++) {
        int x = (i & 1) ? w - 2 : 1, y = (i & 2) ? h - 2 : 1;
        COLORREF before = GetPixel(dc, x, y);
        if (before == CLR_INVALID)
            return FALSE;
        COLORREF val = RGB(23 + i * 43, 55, 128 - i * 31);
        if (SetPixel(dc, x, y, val) != val || GetPixel(dc, x, y) != val)
            ok = FALSE;
        if (SetPixel(dc, x, y, before) != before)
            ok = FALSE;
    }
    return ok;
}

static BOOL cursor(int w, int h) {
    POINT from, to;
    if (!GetCursorPos(&from) || !SetCursorPos(w - 2, h - 2))
        return FALSE;
    BOOL ok = GetCursorPos(&to) && to.x == w - 2 && to.y == h - 2;
    return SetCursorPos(from.x, from.y) && ok;
}
#endif

static BOOL check_panel(void) {
    HDC dc = GetDC(NULL);
    if (!dc)
        return FALSE;
    int w = GetDeviceCaps(dc, HORZRES), h = GetDeviceCaps(dc, VERTRES);
    int x = GetDeviceCaps(dc, LOGPIXELSX), y = GetDeviceCaps(dc, LOGPIXELSY);
    int bits = GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES);
    ReleaseDC(NULL, dc);
    field("[G9HD] width=", w);
    field(" height=", h);
    field(" bpp=", bits);
    field(" dpi=", x);
    field(" ydpi=", y);
    trace("\r\n");
    if (w != 3456 || h != 2234 || x != 192 || y != 192 || bits != 32)
        return FALSE;
    NONCLIENTMETRICSA n;
    ICONMETRICSA ic;
    if (!g9_metrics(&n, &ic, 1) || !g9_metrics(&n, &ic, 0))
        return FALSE;
    field("[G9HD] menu=", height(&n.lfMenuFont));
    field(" caption=", n.iCaptionHeight);
    field(" icon=", height(&ic.lfFont));
    field(" spacing=", ic.iHorzSpacing);
    trace("\r\n");
    if (height(&n.lfMenuFont) < 22 || n.iCaptionHeight < 36 || height(&ic.lfFont) < 22 ||
        ic.iHorzSpacing < 150)
        return FALSE;
#ifdef G9_PROBE
    dc = GetDC(NULL);
    if (!dc)
        return FALSE;
    BOOL pass = edges(dc, w, h);
    ReleaseDC(NULL, dc);
    BOOL mouse = cursor(w, h);
    field("[G9HD] corners=", pass);
    field(" cursor=", mouse);
    trace("\r\n");
    if (!pass || !mouse)
        return FALSE;
#endif
    return TRUE;
}

void WINAPI WinMainCRTStartup(void) {
    DWORD v = GetVersion();
    if (!(v & 0x80000000) || LOBYTE(LOWORD(v)) != 4)
        ExitProcess(2);
    BOOL old = HIBYTE(LOWORD(v)) == 0;
    if (old) {
        MSG msg;
        /* The 95 fixture uses this slot as its shell. Do not leave
         * Explorer pointing back at this launcher on warm restart. */
        if (!WritePrivateProfileStringA("boot", "shell", "Explorer.exe", "system.ini"))
            ExitProcess(2);
        PeekMessageA(&msg, NULL, 0, 0, PM_NOREMOVE);
        if (!FindWindowA("Shell_TrayWnd", NULL))
            WinExec("C:\\WINDOWS\\EXPLORER.EXE", SW_SHOWNORMAL);
    }
    for (unsigned i = 0; i < 360 && !FindWindowA("Shell_TrayWnd", NULL); i++)
        Sleep(250);
    BOOL shell = FindWindowA("Shell_TrayWnd", NULL) != NULL;
    if (shell)
        trace("[G9HD] explorer\r\n");
    BOOL pass = shell && check_panel();
    if (old) {
        WinExec("C:\\WINDOWS\\SYSTEM\\SYSTRAY.EXE 1", SW_SHOWNORMAL);
        WinExec("C:\\G9X\\G9START.EXE", SW_SHOWNORMAL);
    }
    trace(pass ? "[G9HD] done\r\n" : "[G9HD] failed\r\n");
    ExitProcess(pass ? 0 : 1);
}
