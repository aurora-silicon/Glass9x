#ifndef G9X_WIFI_TRAY_H
#define G9X_WIFI_TRAY_H

#define WM_WIFI_ICON    (WM_USER + 41)
#define WM_WIFI_SHOW    (WM_USER + 42)
#define WIFI_OFF        0
#define WIFI_UNKNOWN    5

int wifi_bars(int dbm);
void wifi_draw_bars(HDC dc, int left, int bottom, int level, COLORREF color);
void tray_start(HWND window);
void tray_update(int level, int dbm);
void tray_update_state(int level, int dbm, const char *state_tip);
void tray_stop(void);
int tray_available(void);
int tray_message(HWND window, UINT message, LPARAM event);

#endif
