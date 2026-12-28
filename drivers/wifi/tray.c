/* Windows 95 Explorer speaks the original ANSI notification icon protocol. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include "tray.h"

static NOTIFYICONDATAA icon;
static HICON shapes[WIFI_UNKNOWN + 1];
static int present;
static UINT recreated;

int wifi_bars(int dbm) {
    if (dbm < -127 || dbm >= 0) return WIFI_UNKNOWN;
    if (dbm >= -55) return 4;
    if (dbm >= -67) return 3;
    if (dbm >= -75) return 2;
    return 1;
}

void wifi_draw_bars(HDC dc, int left, int bottom, int level, COLORREF color) {
    HBRUSH brush;
    RECT r;
    int i;
    if (level < 1 || level > 4) return;
    brush = CreateSolidBrush(color);
    if (!brush) return;
    for (i = 0; i < 4; ++i) {
        r.left = left + 5 * i;
        r.right = r.left + 4;
        r.bottom = bottom;
        r.top = bottom - 4 - 3 * i;
        if (i < level) FillRect(dc, &r, brush);
        else FrameRect(dc, &r, brush);
    }
    DeleteObject(brush);
}

/* One-bit masks keep the icon legible in the original VGA palette. */
static HICON make_icon(int level) {
    BYTE mask[32], pixels[32];
    int x, y;
    for (y = 0; y < 32; ++y) { mask[y] = 255; pixels[y] = 0; }
    for (x = 0; x < 16; ++x) {
        int bar = x / 4;
        int top = 11 - bar * 3;
        for (y = 0; y < 16; ++y) {
            int idx = 2 * y + x / 8;
            BYTE bit = (BYTE)(0x80u >> (x & 7));
            if (level == WIFI_OFF && x < 8 && y < 8 &&
                (x == y || x + y == 7)) {
                mask[idx] &= (BYTE)~bit;
            } else if (y >= top && y <= 14 && x % 4 != 3) {
                mask[idx] &= (BYTE)~bit;
                if ((bar >= level || level == WIFI_UNKNOWN) &&
                    x % 4 == 1 && y > top && y < 14)
                    pixels[idx] |= bit;
            }
        }
    }
    return CreateIcon(GetModuleHandleA(NULL), 16, 16, 1, 1, mask, pixels);
}

static void publish(void) {
    if (!icon.hIcon) return;
    if (present && Shell_NotifyIconA(NIM_MODIFY, &icon)) return;
    present = Shell_NotifyIconA(NIM_ADD, &icon);
}

/* Only signal strength and link state go into the tooltip (never SSID). */
void tray_update_state(int level, int dbm, const char *state_tip) {
    char tip[64];
    if (level < 0 || level > WIFI_UNKNOWN) level = WIFI_UNKNOWN;
    if (!shapes[level]) shapes[level] = make_icon(level);
    if (state_tip && state_tip[0]) {
        lstrcpynA(tip, state_tip, (int)sizeof(tip));
    } else if (level == WIFI_OFF) {
        lstrcpyA(tip, "Wi-Fi - Not connected");
    } else if (level == WIFI_UNKNOWN) {
        lstrcpyA(tip, "Wi-Fi - Signal unavailable");
    } else {
        wsprintfA(tip, "Wi-Fi - Connected (%d/4 bars, %d dBm)", level, dbm);
    }
    if (present && shapes[level] == icon.hIcon && !lstrcmpA(tip, icon.szTip)) return;
    icon.hIcon = shapes[level];
    lstrcpynA(icon.szTip, tip, 64);
    publish();
}

void tray_update(int level, int dbm) {
    tray_update_state(level, dbm, NULL);
}

void tray_start(HWND window) {
    recreated = RegisterWindowMessageA("TaskbarCreated");
    icon.cbSize = FIELD_OFFSET(NOTIFYICONDATAA, szTip) + 64;
    icon.hWnd = window;
    icon.uID = 1;
    icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    icon.uCallbackMessage = WM_WIFI_ICON;
    tray_update(WIFI_UNKNOWN, 0);
}

int tray_available(void) {
    /* Recheck the shell before hiding the only visible control surface. */
    publish();
    return present;
}

void tray_stop(void) {
    int i;
    if (present) Shell_NotifyIconA(NIM_DELETE, &icon);
    present = 0;
    for (i = 0; i <= WIFI_UNKNOWN; ++i) {
        if (shapes[i]) {
            DestroyIcon(shapes[i]);
            shapes[i] = NULL;
        }
    }
}

int tray_message(HWND window, UINT message, LPARAM event) {
    if (recreated && message == recreated) {
        present = 0;
        publish();
        return 1;
    }
    if (message == WM_WIFI_SHOW ||
        (message == WM_WIFI_ICON &&
         (event == WM_LBUTTONUP || event == WM_LBUTTONDBLCLK))) {
        ShowWindow(window, IsIconic(window) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(window);
        return 1;
    }
    if (message == WM_WIFI_ICON && event == WM_RBUTTONUP) {
        HMENU menu = CreatePopupMenu();
        POINT pt;
        int choice;
        if (!menu) return 1;
        AppendMenuA(menu, MF_STRING, 1, "&Wi-Fi Networks...");
        AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuA(menu, MF_STRING, 2, "E&xit picker");
        GetCursorPos(&pt);
        SetForegroundWindow(window);
        choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                pt.x, pt.y, 0, window, NULL);
        DestroyMenu(menu);
        PostMessageA(window, WM_NULL, 0, 0);
        if (choice == 1) PostMessageA(window, WM_WIFI_SHOW, 0, 0);
        if (choice == 2) DestroyWindow(window);
        return 1;
    }
    return 0;
}
