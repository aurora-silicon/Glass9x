/*
 * Glass9x Win9x SMC Telemetry Viewer (G9XSMC.EXE)
 * Read-only Win32 i486 (PE subsystem 4.0, ANSI, no CRT) display for the
 * AuroraCsm 32-byte SMC block at linear 0x000FD000 (BIOS ROM + 0xD000).
 * Compatible with Windows 95, 98, 98 SE and Me; no port I/O, no writes,
 * no logs, and no settings.
 */
#include <windows.h>
#include <shellapi.h>

#ifndef WM_POWERBROADCAST
#define WM_POWERBROADCAST        0x0218u
#endif
#ifndef PBT_APMRESUMESUSPEND
#define PBT_APMRESUMESUSPEND     0x0007u
#endif
#ifndef PBT_APMPOWERSTATUSCHANGE
#define PBT_APMPOWERSTATUSCHANGE 0x000Au
#endif
#ifndef PBT_APMRESUMEAUTOMATIC
#define PBT_APMRESUMEAUTOMATIC   0x0012u
#endif

#define APP_CLASS      "Glass9xSmcMonitor"
#define APP_TITLE      "Glass9x SMC Monitor"
#define CLIENT_W       404
#define CLIENT_H       284
#define TIMER_POLL     1u
#define POLL_MS        2000u
#define STALE_MS       10000u
#define SMC_ADDR       0x000FD000u
#define SMC_SIZE       32u
#define SMC_MAGIC      0x4D533947u /* ASCII "G9SM" little-endian */
#define SMC_VERSION    1u
#define SMC_VALID_MASK 0x03FFu
#define SMC_RETRIES    8u

enum {
    B_BATT = 0x0001u, B_EXT = 0x0002u, B_CHG = 0x0004u, B_POL = 0x0008u,
    B_SOC  = 0x0010u, B_BTMP = 0x0020u, B_F0 = 0x0040u, B_F1 = 0x0080u,
    B_F0M  = 0x0100u, B_F1M = 0x0200u
};
enum {
    ST_OK = 0, ST_INACCESSIBLE, ST_NO_SIG, ST_BAD_VER, ST_BAD_SIZE,
    ST_BAD_VALID, ST_BAD_RSV, ST_SEQ_ZERO, ST_UNSTABLE
};

typedef struct {
    int   status, has_seq, seen_advance, stale;
    DWORD seq, last_seq, last_tick, age_sec;
    WORD  valid_raw, ok_mask, bad_mask;
    BYTE  batt_pct, ext_pwr, charging, fan_policy;
    int   soc_dc, batt_dc;
    WORD  fan0_rpm, fan1_rpm, fan0_max, fan1_max;
} SmcState;

typedef struct { char *buf; DWORD len, cap; } StrBuf;

static SmcState g_s;
/* Initialized writable global ensures a valid non-zero PE32 BaseOfData. */
static RECT g_banner_rc = { 0, 0, CLIENT_W, 30 };

static void ZeroBytes(void *p, DWORD n) {
    volatile unsigned char *b = (volatile unsigned char *)p;
    DWORD i; for (i = 0; i < n; i++) b[i] = 0;
}
static void BufInit(StrBuf *sb, char *m, DWORD cap) {
    sb->buf = m; sb->len = 0; sb->cap = cap; if (cap > 0u) m[0] = '\0';
}
static void BufCh(StrBuf *sb, char c) {
    if (sb->len + 1u < sb->cap) { sb->buf[sb->len++] = c; sb->buf[sb->len] = '\0'; }
}
static void BufStr(StrBuf *sb, const char *s) { while (*s) BufCh(sb, *s++); }
static void BufU32(StrBuf *sb, DWORD v) {
    char t[10]; DWORD n = 0;
    do { t[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v != 0u);
    while (n > 0u) BufCh(sb, t[--n]);
}
static void BufHex16(StrBuf *sb, WORD v) {
    static const char hx[] = "0123456789ABCDEF";
    int sh; BufStr(sb, "0x");
    for (sh = 12; sh >= 0; sh -= 4) BufCh(sb, hx[(v >> sh) & 0xFu]);
}
static void BufDeciC(StrBuf *sb, int dc) {
    DWORD a = (dc < 0) ? (BufCh(sb, '-'), (DWORD)(-dc)) : (DWORD)dc;
    BufU32(sb, a / 10u); BufCh(sb, '.'); BufCh(sb, (char)('0' + (a % 10u))); BufStr(sb, " C");
}

static WORD  RdU16(const BYTE *p) { return (WORD)((unsigned int)p[0] | ((unsigned int)p[1] << 8)); }
static DWORD RdU32(const BYTE *p) { return (DWORD)p[0] | ((DWORD)p[1] << 8) | ((DWORD)p[2] << 16) | ((DWORD)p[3] << 24); }
static int   RdI16(const BYTE *p) { unsigned int u = RdU16(p); return (u & 0x8000u) ? ((int)u - 65536) : (int)u; }

static void ResetTrack(int st) {
    g_s.status = st; g_s.has_seq = 0; g_s.seen_advance = 0; g_s.stale = 0;
    g_s.seq = 0; g_s.age_sec = 0; g_s.valid_raw = 0; g_s.ok_mask = 0; g_s.bad_mask = 0;
}

static void CheckRange(WORD bit, int ok) {
    if ((g_s.valid_raw & bit) == 0u) return;
    if (ok) g_s.ok_mask = (WORD)(g_s.ok_mask | bit);
    else    g_s.bad_mask = (WORD)(g_s.bad_mask | bit);
}

static void PollSmc(void) {
    const volatile BYTE  *base = (const volatile BYTE  *)(UINT_PTR)SMC_ADDR;
    const volatile DWORD *seqp = (const volatile DWORD *)(UINT_PTR)(SMC_ADDR + 8u);
    BYTE raw[SMC_SIZE];
    DWORD seq1 = 0, seq2 = 0, seqm = 0, now, t, i;
    WORD valid;
    int stable = 0;

    if (IsBadReadPtr((const void *)(UINT_PTR)SMC_ADDR, SMC_SIZE)) { ResetTrack(ST_INACCESSIBLE); return; }
    for (t = 0; t < SMC_RETRIES; t++) {
        seq1 = *seqp;
        __asm__ __volatile__("" ::: "memory");
        for (i = 0; i < SMC_SIZE; i++) raw[i] = base[i];
        __asm__ __volatile__("" ::: "memory");
        seq2 = *seqp;
        seqm = RdU32(raw + 8u);
        if (seq1 != 0u && (seq1 & 1u) == 0u && seq1 == seq2 && seq1 == seqm) { stable = 1; break; }
    }
    if (RdU32(raw + 0u) != SMC_MAGIC) { ResetTrack(ST_NO_SIG); return; }
    if (raw[4] != SMC_VERSION)        { ResetTrack(ST_BAD_VER); return; }
    if (raw[5] != SMC_SIZE)           { ResetTrack(ST_BAD_SIZE); return; }
    if (!stable) {
        ResetTrack((seq1 == 0u && seq2 == 0u && seqm == 0u) ? ST_SEQ_ZERO : ST_UNSTABLE);
        return;
    }
    valid = RdU16(raw + 6u);
    if ((valid & 0xFC00u) != 0u) { ResetTrack(ST_BAD_VALID); return; }
    if (RdU32(raw + 28u) != 0u)  { ResetTrack(ST_BAD_RSV); return; }

    g_s.status = ST_OK; g_s.seq = seq1; g_s.valid_raw = valid;
    g_s.ok_mask = 0;    g_s.bad_mask = 0;
    g_s.batt_pct = raw[12];       g_s.ext_pwr = raw[13];
    g_s.charging = raw[14];       g_s.fan_policy = raw[15];
    g_s.soc_dc   = RdI16(raw+16); g_s.batt_dc  = RdI16(raw+18);
    g_s.fan0_rpm = RdU16(raw+20); g_s.fan1_rpm = RdU16(raw+22);
    g_s.fan0_max = RdU16(raw+24); g_s.fan1_max = RdU16(raw+26);

    CheckRange(B_BATT, g_s.batt_pct <= 100u);  CheckRange(B_EXT, g_s.ext_pwr <= 1u);
    CheckRange(B_CHG,  g_s.charging <= 1u);    CheckRange(B_POL, g_s.fan_policy <= 2u);
    CheckRange(B_SOC,  g_s.soc_dc >= -400 && g_s.soc_dc <= 1500);
    CheckRange(B_BTMP, g_s.batt_dc >= -400 && g_s.batt_dc <= 1000);
    CheckRange(B_F0,   g_s.fan0_rpm <= 20000u); CheckRange(B_F1, g_s.fan1_rpm <= 20000u);
    CheckRange(B_F0M,  g_s.fan0_max >= 1u && g_s.fan0_max <= 20000u);
    CheckRange(B_F1M,  g_s.fan1_max >= 1u && g_s.fan1_max <= 20000u);

    now = GetTickCount();
    if (!g_s.has_seq || seq1 != g_s.last_seq) {
        g_s.seen_advance = g_s.has_seq ? 1 : 0;
        g_s.has_seq = 1; g_s.last_seq = seq1;
        g_s.last_tick = now; g_s.stale = 0; g_s.age_sec = 0;
    } else {
        DWORD el = (DWORD)(now - g_s.last_tick);
        if (!g_s.stale && el >= STALE_MS) g_s.stale = 1;
        if (g_s.age_sec < 9999u) {
            DWORD s = el / 1000u;
            g_s.age_sec = (g_s.stale && el < STALE_MS) ? 9999u : ((s > 9999u) ? 9999u : s);
        }
    }
}

static void PaintBox(HDC hdc, const RECT *r, COLORREF c, int frame) {
    HBRUSH br = CreateSolidBrush(c);
    if (br) { if (frame) FrameRect(hdc, r, br); else FillRect(hdc, r, br); DeleteObject(br); }
}

static void DrawRow(HDC hdc, int idx, const char *lbl, const char *val, COLORREF vc) {
    int y = 44 + idx * 24;
    RECT rl = { 22, y, 148, y + 22 }, rv = { 152, y, CLIENT_W - 22, y + 22 };
    SetTextColor(hdc, RGB(0, 0, 0));
    DrawTextA(hdc, lbl, -1, &rl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SetTextColor(hdc, vc);
    DrawTextA(hdc, val, -1, &rv, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (idx < 7) {
        RECT sep = { 20, y + 23, CLIENT_W - 20, y + 24 };
        PaintBox(hdc, &sep, RGB(192, 192, 192), 0);
    }
}

static void DrawScalar(HDC hdc, int idx, const char *lbl, WORD bit, int kind, int val) {
    static const char * const pol[3] = { "Unknown", "Automatic", "Boost" };
    char buf[48]; StrBuf sb; COLORREF vc = RGB(0, 0, 0);
    BufInit(&sb, buf, (DWORD)sizeof(buf));
    if (g_s.bad_mask & bit)        { BufStr(&sb, "Invalid"); vc = RGB(128, 0, 0); }
    else if (!(g_s.ok_mask & bit)) { BufStr(&sb, "Unavailable"); vc = RGB(128, 128, 128); }
    else {
        if (kind == 0)      { BufU32(&sb, (DWORD)val); BufCh(&sb, '%'); }
        else if (kind == 1) { BufStr(&sb, val ? "Yes" : "No"); }
        else if (kind == 2) { BufStr(&sb, pol[val]); }
        else                { BufDeciC(&sb, val); }
        if (g_s.stale) { BufStr(&sb, " [STALE]"); vc = RGB(128, 0, 0); }
    }
    DrawRow(hdc, idx, lbl, sb.buf, vc);
}

static void DrawFan(HDC hdc, int idx, const char *lbl, WORD rb, WORD mb, WORD rpm, WORD mx) {
    int rs = (g_s.bad_mask & rb) ? 2 : ((g_s.ok_mask & rb) ? 1 : 0);
    int ms = (g_s.bad_mask & mb) ? 2 : ((g_s.ok_mask & mb) ? 1 : 0);
    char buf[64]; StrBuf sb; COLORREF vc;
    BufInit(&sb, buf, (DWORD)sizeof(buf));
    if (rs == 0 && ms == 0)      { BufStr(&sb, "Unavailable"); vc = RGB(128, 128, 128); }
    else if (rs == 2 && ms != 1) { BufStr(&sb, "Invalid"); vc = RGB(128, 0, 0); }
    else {
        if (rs == 1 && ms == 1) { BufU32(&sb, rpm); BufStr(&sb, " / "); BufU32(&sb, mx); BufStr(&sb, " RPM"); }
        else {
            if (rs == 1) { BufU32(&sb, rpm); BufStr(&sb, " RPM"); }
            else BufStr(&sb, (rs == 2) ? "Invalid" : "N/A");
            BufStr(&sb, " (max ");
            if (ms == 1) { BufU32(&sb, mx); if (rs != 1) BufStr(&sb, " RPM"); }
            else BufStr(&sb, (ms == 2) ? "Invalid" : "N/A");
            BufCh(&sb, ')');
        }
        if (g_s.stale && (rs == 1 || ms == 1)) BufStr(&sb, " [STALE]");
        vc = (rs == 2 || ms == 2 || g_s.stale) ? RGB(128, 0, 0) : ((rs == 1) ? RGB(0, 0, 0) : RGB(128, 128, 128));
    }
    DrawRow(hdc, idx, lbl, sb.buf, vc);
}

static void PaintWindow(HWND hwnd) {
    static const char * const err_msg[] = {
        "", "Memory unreadable", "No signature", "Bad version", "Bad size",
        "Bad valid mask", "Nonzero reserved", "Sequence is zero", "Snapshot unstable"
    };
    PAINTSTRUCT ps; HDC hdc = BeginPaint(hwnd, &ps);
    HFONT fnt; HGDIOBJ oldf;
    RECT cli, card = { 12, 38, CLIENT_W - 12, 240 }, foot = { 12, 248, CLIENT_W - 12, 274 };
    COLORREF bg = RGB(128, 0, 0), fg = RGB(255, 255, 255);
    char txt[96]; StrBuf sb;
    if (!hdc) return;

    fnt = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!fnt) fnt = (HFONT)GetStockObject(SYSTEM_FONT);
    oldf = fnt ? SelectObject(hdc, fnt) : NULL;
    SetBkMode(hdc, TRANSPARENT);
    GetClientRect(hwnd, &cli);
    PaintBox(hdc, &cli, RGB(192, 192, 192), 0);

    BufInit(&sb, txt, (DWORD)sizeof(txt));
    if (g_s.status != ST_OK) { BufStr(&sb, "UNAVAILABLE: "); BufStr(&sb, err_msg[g_s.status]); }
    else if (!g_s.ok_mask && !g_s.bad_mask) BufStr(&sb, g_s.stale ? "STALE: No valid fields" : "UNAVAILABLE: No valid fields");
    else if (g_s.stale) { BufStr(&sb, g_s.bad_mask ? "STALE + RANGE ERROR (" : "STALE: Unchanged "); BufU32(&sb, g_s.age_sec); BufStr(&sb, g_s.bad_mask ? "s)" : "s"); }
    else if (g_s.bad_mask) BufStr(&sb, "RANGE ERROR: Invalid field value");
    else if (!g_s.seen_advance) { bg = RGB(0, 0, 128); BufStr(&sb, "WAITING: Initial sample ("); BufU32(&sb, g_s.age_sec); BufStr(&sb, "s)"); }
    else if (g_s.ok_mask != SMC_VALID_MASK) { bg = RGB(255, 255, 0); fg = RGB(0, 0, 0); BufStr(&sb, "LIVE (PARTIAL)"); }
    else { bg = RGB(0, 128, 0); BufStr(&sb, "LIVE"); }
    PaintBox(hdc, &g_banner_rc, bg, 0);
    SetTextColor(hdc, fg);
    DrawTextA(hdc, sb.buf, -1, &g_banner_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    PaintBox(hdc, &card, RGB(255, 255, 255), 0); PaintBox(hdc, &card, RGB(128, 128, 128), 1);
    DrawScalar(hdc, 0, "Battery",        B_BATT, 0, g_s.batt_pct);
    DrawScalar(hdc, 1, "External power", B_EXT,  1, g_s.ext_pwr);
    DrawScalar(hdc, 2, "Charging",       B_CHG,  1, g_s.charging);
    DrawScalar(hdc, 3, "SoC temp",       B_SOC,  3, g_s.soc_dc);
    DrawScalar(hdc, 4, "Battery temp",   B_BTMP, 3, g_s.batt_dc);
    DrawScalar(hdc, 5, "Fan policy",     B_POL,  2, g_s.fan_policy);
    DrawFan(hdc,    6, "Fan 0", B_F0, B_F0M, g_s.fan0_rpm, g_s.fan0_max);
    DrawFan(hdc,    7, "Fan 1", B_F1, B_F1M, g_s.fan1_rpm, g_s.fan1_max);

    PaintBox(hdc, &foot, RGB(255, 255, 255), 0); PaintBox(hdc, &foot, RGB(128, 128, 128), 1);
    BufInit(&sb, txt, (DWORD)sizeof(txt));
    BufStr(&sb, "0x000FD000 | Seq:");
    if (g_s.status == ST_OK) { BufU32(&sb, g_s.seq); BufStr(&sb, " | Age:"); BufU32(&sb, g_s.age_sec); BufStr(&sb, "s | "); BufHex16(&sb, g_s.valid_raw); }
    else BufStr(&sb, "-- | Read-only | 2s poll");
    SetTextColor(hdc, RGB(0, 0, 0));
    DrawTextA(hdc, sb.buf, -1, &foot, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (oldf) SelectObject(hdc, oldf);
    EndPaint(hwnd, &ps);
}

#define WM_BATTERY (WM_APP + 17)
static NOTIFYICONDATAA tray;
static UINT taskbar_created;
static int tray_present;
static DWORD last_state;

/* Monochrome battery with a transparent surround, including on 16-color VGA. */
static HICON BatteryIcon(unsigned int pct) {
    BYTE mask[32], pixels[32];
    unsigned int y, fill = (pct * 10u + 50u) / 100u;
    for (y = 0; y < 16u; y++) {
        WORD body = (y >= 3u && y <= 12u) ? 0xfffcu : 0u;
        WORD white = 0u;
        if (y >= 6u && y <= 9u) body |= 3u;
        if (y >= 4u && y <= 11u) white = 0x7ff8u;
        if (y >= 5u && y <= 10u && fill != 0u)
            white &= (WORD)~(((1u << fill) - 1u) << (14u - fill));
        mask[2u*y] = (BYTE)~(body >> 8);
        mask[2u*y+1u] = (BYTE)~body;
        pixels[2u*y] = (BYTE)(white >> 8);
        pixels[2u*y+1u] = (BYTE)white;
    }
    return CreateIcon(GetModuleHandleA(NULL), 16, 16, 1, 1, mask, pixels);
}

static void RemoveBattery(void) {
    if (tray_present) Shell_NotifyIconA(NIM_DELETE, &tray);
    tray_present = 0;
    if (tray.hIcon) DestroyIcon(tray.hIcon);
    tray.hIcon = NULL;
}

static void UpdateBattery(HWND hwnd) {
    SYSTEM_POWER_STATUS status;
    DWORD state;
    StrBuf sb;
    HICON icon;
    if (g_s.status != ST_OK || g_s.stale || !(g_s.ok_mask & B_BATT) ||
        !FindWindowA("Shell_TrayWnd", NULL) ||
        (GetSystemPowerStatus(&status) && status.BatteryLifePercent <= 100u &&
         (status.BatteryFlag == 0xffu || !(status.BatteryFlag & 0x80u)))) {
        RemoveBattery();
        return;
    }

    state = g_s.batt_pct;
    if ((g_s.ok_mask & B_CHG) && g_s.charging) state |= 0x100u;
    if (tray_present && state == last_state) return;
    icon = BatteryIcon(g_s.batt_pct);
    if (!icon) { RemoveBattery(); return; }
    if (tray.hIcon) DestroyIcon(tray.hIcon);
    /* Original notification layout through the 64-byte tooltip. */
    tray.cbSize = FIELD_OFFSET(NOTIFYICONDATAA, szTip) + 64u;
    tray.hWnd = hwnd;
    tray.uID = 1u;
    tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    tray.uCallbackMessage = WM_BATTERY;
    tray.hIcon = icon;
    BufInit(&sb, tray.szTip, 64u);
    BufStr(&sb, "Battery (SMC) ");
    BufU32(&sb, g_s.batt_pct);
    BufCh(&sb, '%');
    if (state & 0x100u) BufStr(&sb, " charging");
    if (!Shell_NotifyIconA(tray_present ? NIM_MODIFY : NIM_ADD, &tray)) {
        RemoveBattery();
        return;
    }
    last_state = state;
    tray_present = 1;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CREATE) {
        taskbar_created = RegisterWindowMessageA("TaskbarCreated");
        PollSmc();
        UpdateBattery(hwnd);
        SetTimer(hwnd, TIMER_POLL, POLL_MS, NULL);
        return 0;
    }
    if (taskbar_created && msg == taskbar_created) {
        tray_present = 0;
        PollSmc();
        UpdateBattery(hwnd);
        return 0;
    }
    if (msg == WM_BATTERY && lp == WM_LBUTTONUP) {
        ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        return 0;
    }
    if (msg == WM_TIMER && wp == TIMER_POLL) { PollSmc(); UpdateBattery(hwnd); InvalidateRect(hwnd, NULL, FALSE); return 0; }
    if (msg == WM_POWERBROADCAST &&
        (wp == PBT_APMPOWERSTATUSCHANGE || wp == PBT_APMRESUMESUSPEND || wp == PBT_APMRESUMEAUTOMATIC)) {
        PollSmc(); UpdateBattery(hwnd); InvalidateRect(hwnd, NULL, FALSE);
    }
    if (msg == WM_PAINT)      { PaintWindow(hwnd); return 0; }
    if (msg == WM_ERASEBKGND) { return 1; }
    if (msg == WM_ENDSESSION) { if (wp) DestroyWindow(hwnd); return 0; }
    if (msg == WM_DESTROY)    { KillTimer(hwnd, TIMER_POLL); RemoveBattery(); PostQuitMessage(0); return 0; }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

void __attribute__((noreturn)) WinMainCRTStartup(void) {
    HINSTANCE hi = GetModuleHandleA(NULL);
    WNDCLASSA wc; RECT wr = { 0, 0, CLIENT_W, CLIENT_H }; MSG msg; HWND hw;
    DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    int ww, wh, sw, sh;

    ZeroBytes(&g_s, (DWORD)sizeof(g_s)); ZeroBytes(&wc, (DWORD)sizeof(wc));
    wc.style = CS_HREDRAW | CS_VREDRAW; wc.lpfnWndProc = WndProc;
    wc.hInstance = hi; wc.hIcon = LoadIconA(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW); wc.lpszClassName = APP_CLASS;
    if (!RegisterClassA(&wc)) ExitProcess(1u);
    AdjustWindowRectEx(&wr, st, FALSE, 0);
    ww = wr.right - wr.left; wh = wr.bottom - wr.top;
    sw = GetSystemMetrics(SM_CXSCREEN); sh = GetSystemMetrics(SM_CYSCREEN);
    hw = CreateWindowExA(0, APP_CLASS, APP_TITLE, st,
        (sw > ww) ? ((sw - ww) / 2) : 0, (sh > wh) ? ((sh - wh) / 2) : 0,
        ww, wh, NULL, NULL, hi, NULL);
    if (!hw) ExitProcess(1u);
    ShowWindow(hw, SW_SHOWNORMAL); UpdateWindow(hw);
    while (GetMessageA(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    ExitProcess(0u);
}
