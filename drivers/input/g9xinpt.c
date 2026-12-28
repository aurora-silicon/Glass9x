/*
 * Glass9x Win95 PS/2 Input Exercise (G9XINPT.EXE)
 *
 * Native Win32 x86 (PE subsystem 4.0, ANSI, no CRT) interactive baseline test
 * for Windows 95 keyboard and trackpad/mouse drivers on J516c via AuroraCsm's
 * i8042 PS/2 interface (ports 0x60/0x64, IRQ 1 / IRQ 12).
 *
 * Security & privacy invariants:
 * - No global hooks (no SetWindowsHookEx / GetAsyncKeyState polling).
 * - No raw key logging (only VK_TAB and VK_ESCAPE are inspected when focused;
 *   all other key messages are ignored without recording codes or characters).
 * - No coordinate traces or machine/user identifiers in the output artifact.
 */

#include <windows.h>

#define APP_CLASS_NAME     "Glass9xWin95InputExercise"
#define APP_WINDOW_TITLE   "Glass9x Win95 PS/2 Input Exercise"
#define DEFAULT_OUT_PATH   "G9XINPT.TXT"

#define CLIENT_W           460
#define CLIENT_H           330

#define MOVE_REQ_EVENTS    2u
#define MOVE_REQ_TRAVEL    32u
#define MOVE_REQ_SPAN      16u
#define COUNTER_CAP        999999u

#define TIMER_ID_TIMEOUT   1u
#define TIMER_ID_AUTOEXIT  2u
#define AUTOEXIT_DELAY_MS  1500u

#define EXIT_CODE_PASS     0u
#define EXIT_CODE_FAIL     1u
#define EXIT_CODE_ERROR    2u

#define MAX_OUT_PATH       240u

typedef struct {
    char  *data;
    DWORD  len;
    DWORD  cap;
    int    overflow;
} StrBuf;

typedef struct {
    char   out_path[MAX_OUT_PATH];
    DWORD  timeout_sec;
    int    auto_exit;
    int    show_help;
    int    bad_args;
} AppConfig;

typedef struct {
    /* Startup OS and driver capability snapshot */
    DWORD  os_major;
    DWORD  os_minor;
    DWORD  os_build;
    DWORD  os_platform;
    int    screen_w;
    int    screen_h;
    int    kbd_type;
    int    kbd_subtype;
    int    kbd_fnkeys;
    int    mouse_present;
    int    mouse_buttons;
    int    mouse_swap;

    /* Sanitized SYSTEM.INI driver binding classification */
    const char *ini_kbd_drv;
    const char *ini_kbd_vxd;
    const char *ini_mouse_drv;
    const char *ini_mouse_vxd;

    /* Interactive gesture state (non-sensitive aggregates only) */
    int    tab_pass;
    DWORD  tab_down_count;
    DWORD  tab_up_count;
    int    focus_on_target;

    int    move_pass;
    int    move_anchored;
    int    move_anchor_x;
    int    move_anchor_y;
    int    move_prev_x;
    int    move_prev_y;
    DWORD  move_events;
    DWORD  move_travel_px;
    DWORD  move_span_px;

    int    click_pass;
    int    target_armed;
    int    close_armed;
    DWORD  click_down_count;
    DWORD  click_up_count;

    /* Timing and completion state */
    DWORD  start_tick;
    DWORD  elapsed_ms;
    int    finished;
    int    final_pass;
    int    artifact_written;
    int    artifact_write_ok;
    const char *reason;

    /* Config */
    AppConfig cfg;
} AppState;

static AppState g_app;

/* Initialized writable globals ensure a valid non-zero PE32 BaseOfData. */
static RECT g_target_rect = { 100, 218, 360, 264 };
static RECT g_footer_rect = {  16, 280, 366, 314 };
static RECT g_close_rect  = { 376, 280, CLIENT_W - 16, 314 };

/* ------------------------------------------------------------------------- */
/* Minimal zero-CRT buffer and ASCII string utilities                        */
/* ------------------------------------------------------------------------- */

static void
ZeroBytes(void *ptr, DWORD count)
{
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    DWORD i;
    for (i = 0; i < count; i++) {
        p[i] = 0;
    }
}

static char
AsciiLower(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static DWORD
StrLenA(const char *s)
{
    DWORD n = 0;
    if (!s) {
        return 0;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int
StrEqIgnoreCaseA(const char *a, const char *b)
{
    DWORD i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (AsciiLower(a[i]) != AsciiLower(b[i])) {
            return 0;
        }
        i++;
    }
    return a[i] == '\0' && b[i] == '\0';
}

static int
StrStartsWithIgnoreCaseA(const char *s, const char *prefix)
{
    DWORD i = 0;
    while (prefix[i] != '\0') {
        if (s[i] == '\0' || AsciiLower(s[i]) != AsciiLower(prefix[i])) {
            return 0;
        }
        i++;
    }
    return 1;
}

static int
StrContainsIgnoreCaseA(const char *haystack, const char *needle)
{
    DWORD i;
    DWORD nlen = StrLenA(needle);
    if (nlen == 0) {
        return 1;
    }
    for (i = 0; haystack[i] != '\0'; i++) {
        DWORD j = 0;
        while (j < nlen && haystack[i + j] != '\0' &&
               AsciiLower(haystack[i + j]) == AsciiLower(needle[j])) {
            j++;
        }
        if (j == nlen) {
            return 1;
        }
    }
    return 0;
}

static int
CopyStrSafe(char *dst, DWORD cap, const char *src)
{
    DWORD i = 0;
    if (cap == 0) {
        return 0;
    }
    while (src[i] != '\0') {
        if (i + 1u >= cap) {
            dst[i] = '\0';
            return 0;
        }
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
    return 1;
}

static int
ParseU32(const char *s, DWORD *out_val)
{
    DWORD val = 0;
    DWORD i = 0;
    if (!s || s[0] == '\0') {
        return 0;
    }
    while (s[i] != '\0') {
        char c = s[i];
        DWORD digit;
        if (c < '0' || c > '9') {
            return 0;
        }
        digit = (DWORD)(c - '0');
        if (val > (0xFFFFFFFFu - digit) / 10u) {
            return 0;
        }
        val = val * 10u + digit;
        i++;
    }
    *out_val = val;
    return 1;
}

static void
BufInit(StrBuf *b, char *storage, DWORD cap)
{
    b->data = storage;
    b->len = 0;
    b->cap = cap;
    b->overflow = 0;
    if (cap > 0) {
        b->data[0] = '\0';
    }
}

static void
BufPutChar(StrBuf *b, char c)
{
    if (b->len + 1u >= b->cap) {
        b->overflow = 1;
        return;
    }
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

static void
BufPutStr(StrBuf *b, const char *s)
{
    DWORD i = 0;
    if (!s) {
        return;
    }
    while (s[i] != '\0') {
        BufPutChar(b, s[i]);
        i++;
    }
}

static void
BufPutU32(StrBuf *b, DWORD v)
{
    char tmp[12];
    DWORD n = 0;
    if (v == 0) {
        BufPutChar(b, '0');
        return;
    }
    while (v > 0 && n < sizeof(tmp)) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0) {
        BufPutChar(b, tmp[--n]);
    }
}

static void
BufPutI32(StrBuf *b, int v)
{
    DWORD mag;
    if (v < 0) {
        BufPutChar(b, '-');
        mag = (DWORD)(-(v + 1)) + 1u;
    } else {
        mag = (DWORD)v;
    }
    BufPutU32(b, mag);
}

static void
BufPutKVStr(StrBuf *b, const char *k, const char *v)
{
    BufPutStr(b, k);
    BufPutChar(b, '=');
    BufPutStr(b, v);
    BufPutStr(b, "\r\n");
}

static void
BufPutKVU32(StrBuf *b, const char *k, DWORD v)
{
    BufPutStr(b, k);
    BufPutChar(b, '=');
    BufPutU32(b, v);
    BufPutStr(b, "\r\n");
}

static void
BufPutKVI32(StrBuf *b, const char *k, int v)
{
    BufPutStr(b, k);
    BufPutChar(b, '=');
    BufPutI32(b, v);
    BufPutStr(b, "\r\n");
}

static DWORD
AbsDiffInt(int a, int b)
{
    int d = a - b;
    if (d < 0) {
        return (DWORD)(-(d + 1)) + 1u;
    }
    return (DWORD)d;
}

static DWORD
SatAddCap(DWORD cur, DWORD delta, DWORD cap)
{
    if (cur >= cap || delta >= cap - cur) {
        return cap;
    }
    return cur + delta;
}

/* ------------------------------------------------------------------------- */
/* Command-line parsing (zero CRT, handles quoted Win95 paths)               */
/* ------------------------------------------------------------------------- */

static const char *
SkipSpaces(const char *p)
{
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    return p;
}

static const char *
NextToken(const char *p, char *out, DWORD cap, int *truncated)
{
    DWORD len = 0;
    int in_quotes = 0;

    *truncated = 0;
    p = SkipSpaces(p);
    if (*p == '\0') {
        if (cap > 0) {
            out[0] = '\0';
        }
        return p;
    }

    while (*p != '\0') {
        if (*p == '"') {
            in_quotes = !in_quotes;
            p++;
            continue;
        }
        if (!in_quotes && (*p == ' ' || *p == '\t')) {
            break;
        }
        if (len + 1u < cap) {
            out[len++] = *p;
        } else {
            *truncated = 1;
        }
        p++;
    }
    if (cap > 0) {
        out[len] = '\0';
    }
    return p;
}

static void
ParseCommandLine(AppConfig *cfg)
{
    const char *p = GetCommandLineA();
    char tok[MAX_OUT_PATH + 16u];
    int truncated = 0;

    ZeroBytes(cfg, (DWORD)sizeof(*cfg));
    CopyStrSafe(cfg->out_path, MAX_OUT_PATH, DEFAULT_OUT_PATH);

    if (!p) {
        return;
    }

    /* Skip executable name (arg0) */
    p = NextToken(p, tok, (DWORD)sizeof(tok), &truncated);

    while (*(p = SkipSpaces(p)) != '\0') {
        const char *arg;
        p = NextToken(p, tok, (DWORD)sizeof(tok), &truncated);
        if (truncated) {
            cfg->bad_args = 1;
            return;
        }
        if (tok[0] == '/' || tok[0] == '-') {
            arg = tok + 1;
            if (StrEqIgnoreCaseA(arg, "?") || StrEqIgnoreCaseA(arg, "h") ||
                StrEqIgnoreCaseA(arg, "help")) {
                cfg->show_help = 1;
                return;
            }
            if (StrEqIgnoreCaseA(arg, "autoexit")) {
                cfg->auto_exit = 1;
                continue;
            }
            if (StrStartsWithIgnoreCaseA(arg, "out:")) {
                const char *path = arg + 4;
                if (path[0] == '\0' || !CopyStrSafe(cfg->out_path, MAX_OUT_PATH, path)) {
                    cfg->bad_args = 1;
                    return;
                }
                continue;
            }
            if (StrStartsWithIgnoreCaseA(arg, "timeout:")) {
                DWORD secs = 0;
                if (!ParseU32(arg + 8, &secs) || secs > 86400u) {
                    cfg->bad_args = 1;
                    return;
                }
                cfg->timeout_sec = secs;
                continue;
            }
            cfg->bad_args = 1;
            return;
        }
        cfg->bad_args = 1;
        return;
    }
}

/* ------------------------------------------------------------------------- */
/* Win95 driver capability & SYSTEM.INI binding inspection (read-only)       */
/* ------------------------------------------------------------------------- */

static const char *
ClassifyIniKbdDrv(const char *val)
{
    if (val[0] == '\0') {
        return "MISSING";
    }
    if (StrContainsIgnoreCaseA(val, "keyboard.drv")) {
        return "OK";
    }
    return "CUSTOM";
}

static const char *
ClassifyIniKbdVxd(const char *val)
{
    if (val[0] == '\0') {
        return "MISSING";
    }
    if (StrContainsIgnoreCaseA(val, "*vkd") || StrContainsIgnoreCaseA(val, "vkd.vxd")) {
        return "OK";
    }
    return "CUSTOM";
}

static const char *
ClassifyIniMouseDrv(const char *val)
{
    if (val[0] == '\0') {
        return "MISSING";
    }
    if (StrContainsIgnoreCaseA(val, "mouse.drv")) {
        return "OK";
    }
    return "CUSTOM";
}

static const char *
ClassifyIniMouseVxd(const char *val)
{
    int has_vmouse;
    int has_msmouse;

    if (val[0] == '\0') {
        return "MISSING";
    }
    has_vmouse = StrContainsIgnoreCaseA(val, "*vmouse") ||
                 StrContainsIgnoreCaseA(val, "vmouse.vxd");
    has_msmouse = StrContainsIgnoreCaseA(val, "msmouse.vxd");
    if (has_vmouse && has_msmouse) {
        return "OK";
    }
    if (has_vmouse) {
        return "VMOUSE_ONLY";
    }
    return "CUSTOM";
}

static void
ProbeDrivers(AppState *st)
{
    OSVERSIONINFOA osvi;
    char ini_val[128];

    ZeroBytes(&osvi, (DWORD)sizeof(osvi));
    osvi.dwOSVersionInfoSize = (DWORD)sizeof(osvi);
    if (GetVersionExA(&osvi)) {
        st->os_major = osvi.dwMajorVersion;
        st->os_minor = osvi.dwMinorVersion;
        st->os_build = osvi.dwBuildNumber & 0xFFFFu;
        st->os_platform = osvi.dwPlatformId;
    }

    st->screen_w = GetSystemMetrics(SM_CXSCREEN);
    st->screen_h = GetSystemMetrics(SM_CYSCREEN);

    st->kbd_type = GetKeyboardType(0);
    st->kbd_subtype = GetKeyboardType(1);
    st->kbd_fnkeys = GetKeyboardType(2);

    st->mouse_present = GetSystemMetrics(SM_MOUSEPRESENT) ? 1 : 0;
    st->mouse_buttons = GetSystemMetrics(SM_CMOUSEBUTTONS);
    st->mouse_swap = GetSystemMetrics(SM_SWAPBUTTON) ? 1 : 0;

    ZeroBytes(ini_val, (DWORD)sizeof(ini_val));
    GetPrivateProfileStringA("boot", "keyboard.drv", "", ini_val, (DWORD)sizeof(ini_val), "system.ini");
    st->ini_kbd_drv = ClassifyIniKbdDrv(ini_val);

    ZeroBytes(ini_val, (DWORD)sizeof(ini_val));
    GetPrivateProfileStringA("386Enh", "keyboard", "", ini_val, (DWORD)sizeof(ini_val), "system.ini");
    st->ini_kbd_vxd = ClassifyIniKbdVxd(ini_val);

    ZeroBytes(ini_val, (DWORD)sizeof(ini_val));
    GetPrivateProfileStringA("boot", "mouse.drv", "", ini_val, (DWORD)sizeof(ini_val), "system.ini");
    st->ini_mouse_drv = ClassifyIniMouseDrv(ini_val);

    ZeroBytes(ini_val, (DWORD)sizeof(ini_val));
    GetPrivateProfileStringA("386Enh", "mouse", "", ini_val, (DWORD)sizeof(ini_val), "system.ini");
    st->ini_mouse_vxd = ClassifyIniMouseVxd(ini_val);
}

static int
DriverCapsReady(const AppState *st)
{
    return (st->kbd_type > 0) && (st->mouse_present != 0) && (st->mouse_buttons >= 1);
}

/* ------------------------------------------------------------------------- */
/* Minimal repeatable pass/fail artifact writer                              */
/* ------------------------------------------------------------------------- */

static int
WriteArtifact(AppState *st)
{
    char text[1024];
    StrBuf sb;
    HANDLE hFile;
    DWORD written = 0;
    BOOL ok;

    st->elapsed_ms = (DWORD)(GetTickCount() - st->start_tick);

    BufInit(&sb, text, (DWORD)sizeof(text));
    BufPutKVStr(&sb, "GLASS9X_INPUT_EXERCISE", "1");
    BufPutKVStr(&sb, "TARGET", "J516C_WIN95_PS2");
    BufPutKVStr(&sb, "RESULT", st->final_pass ? "PASS" : "FAIL");
    BufPutKVStr(&sb, "REASON", st->reason ? st->reason : "UNKNOWN");

    BufPutKVU32(&sb, "OS_MAJOR", st->os_major);
    BufPutKVU32(&sb, "OS_MINOR", st->os_minor);
    BufPutKVU32(&sb, "OS_BUILD", st->os_build);
    BufPutKVU32(&sb, "OS_PLATFORM", st->os_platform);
    BufPutKVI32(&sb, "SCREEN_W", st->screen_w);
    BufPutKVI32(&sb, "SCREEN_H", st->screen_h);

    BufPutKVI32(&sb, "KBD_TYPE", st->kbd_type);
    BufPutKVI32(&sb, "KBD_SUBTYPE", st->kbd_subtype);
    BufPutKVI32(&sb, "KBD_FNKEYS", st->kbd_fnkeys);
    BufPutKVI32(&sb, "MOUSE_PRESENT", st->mouse_present);
    BufPutKVI32(&sb, "MOUSE_BUTTONS", st->mouse_buttons);
    BufPutKVI32(&sb, "MOUSE_SWAP", st->mouse_swap);

    BufPutKVStr(&sb, "INI_KBD_DRV", st->ini_kbd_drv ? st->ini_kbd_drv : "UNKNOWN");
    BufPutKVStr(&sb, "INI_KBD_VXD", st->ini_kbd_vxd ? st->ini_kbd_vxd : "UNKNOWN");
    BufPutKVStr(&sb, "INI_MOUSE_DRV", st->ini_mouse_drv ? st->ini_mouse_drv : "UNKNOWN");
    BufPutKVStr(&sb, "INI_MOUSE_VXD", st->ini_mouse_vxd ? st->ini_mouse_vxd : "UNKNOWN");

    BufPutKVStr(&sb, "GESTURE_TAB", st->tab_pass ? "PASS" : "FAIL");
    BufPutKVU32(&sb, "TAB_DOWN_COUNT", st->tab_down_count);
    BufPutKVU32(&sb, "TAB_UP_COUNT", st->tab_up_count);

    BufPutKVStr(&sb, "GESTURE_MOVE", st->move_pass ? "PASS" : "FAIL");
    BufPutKVU32(&sb, "MOVE_EVENTS", st->move_events);
    BufPutKVU32(&sb, "MOVE_TRAVEL_PX", st->move_travel_px);
    BufPutKVU32(&sb, "MOVE_SPAN_PX", st->move_span_px);

    BufPutKVStr(&sb, "GESTURE_CLICK", st->click_pass ? "PASS" : "FAIL");
    BufPutKVU32(&sb, "CLICK_DOWN_COUNT", st->click_down_count);
    BufPutKVU32(&sb, "CLICK_UP_COUNT", st->click_up_count);

    BufPutKVU32(&sb, "ELAPSED_MS", st->elapsed_ms);

    st->artifact_written = 1;
    st->artifact_write_ok = 0;

    if (sb.overflow) {
        return 0;
    }

    hFile = CreateFileA(
        st->cfg.out_path,
        GENERIC_WRITE,
        0,
        NULL,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        return 0;
    }

    ok = WriteFile(hFile, sb.data, sb.len, &written, NULL);
    CloseHandle(hFile);

    if (ok && written == sb.len) {
        st->artifact_write_ok = 1;
        return 1;
    }
    return 0;
}

static void
FinalizeRun(HWND hwnd, int pass, const char *reason)
{
    if (g_app.finished) {
        return;
    }
    g_app.finished = 1;
    g_app.final_pass = pass;
    g_app.reason = reason;
    WriteArtifact(&g_app);
    if (g_app.cfg.timeout_sec > 0) {
        KillTimer(hwnd, TIMER_ID_TIMEOUT);
    }
    if (pass && g_app.cfg.auto_exit) {
        SetTimer(hwnd, TIMER_ID_AUTOEXIT, AUTOEXIT_DELAY_MS, NULL);
    }
    InvalidateRect(hwnd, NULL, TRUE);
}

static void
EvaluateCompletion(HWND hwnd)
{
    if (g_app.finished) {
        return;
    }
    if (g_app.tab_pass && g_app.move_pass && g_app.click_pass) {
        if (DriverCapsReady(&g_app)) {
            FinalizeRun(hwnd, 1, "ALL_GESTURES_VERIFIED");
        } else {
            FinalizeRun(hwnd, 0, "DRIVER_CAP_MISSING");
        }
    }
}

/* ------------------------------------------------------------------------- */
/* High-contrast 16-color VGA-safe GDI rendering                             */
/* ------------------------------------------------------------------------- */

static void
FillSolidRect(HDC hdc, const RECT *rc, COLORREF color)
{
    HBRUSH br = CreateSolidBrush(color);
    if (br) {
        FillRect(hdc, rc, br);
        DeleteObject(br);
    }
}

static void
FrameSolidRect(HDC hdc, const RECT *rc, COLORREF color)
{
    HBRUSH br = CreateSolidBrush(color);
    if (br) {
        FrameRect(hdc, rc, br);
        DeleteObject(br);
    }
}

static void
DrawStatusRow(HDC hdc, int y, int passed, int has_focus, const char *label)
{
    RECT box;
    RECT badge;
    RECT txt;

    box.left = 16;
    box.top = y;
    box.right = CLIENT_W - 16;
    box.bottom = y + 32;

    FillSolidRect(hdc, &box, RGB(255, 255, 255));
    FrameSolidRect(hdc, &box, passed ? RGB(0, 128, 0) : RGB(128, 128, 128));

    badge.left = box.left + 6;
    badge.top = box.top + 5;
    badge.right = box.left + 62;
    badge.bottom = box.bottom - 5;
    FillSolidRect(hdc, &badge, passed ? RGB(0, 128, 0) : RGB(128, 128, 128));

    SetTextColor(hdc, RGB(255, 255, 255));
    DrawTextA(hdc, passed ? "PASS" : "TODO", -1, &badge,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    txt.left = badge.right + 10;
    txt.top = box.top + 2;
    txt.right = box.right - 8;
    txt.bottom = box.bottom - 2;
    SetTextColor(hdc, RGB(0, 0, 0));
    DrawTextA(hdc, label, -1, &txt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    if (has_focus) {
        RECT fr = box;
        fr.left += 2;
        fr.top += 2;
        fr.right -= 2;
        fr.bottom -= 2;
        DrawFocusRect(hdc, &fr);
    }
}

static void
PaintWindow(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    HFONT hFont;
    HGDIOBJ oldFont;
    RECT client;
    RECT rc;
    char line[160];
    StrBuf sb;

    if (!hdc) {
        return;
    }

    hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!hFont) {
        hFont = (HFONT)GetStockObject(SYSTEM_FONT);
    }
    oldFont = hFont ? SelectObject(hdc, hFont) : NULL;
    SetBkMode(hdc, TRANSPARENT);

    GetClientRect(hwnd, &client);
    FillSolidRect(hdc, &client, RGB(192, 192, 192));

    /* Header banner */
    rc.left = 0;
    rc.top = 0;
    rc.right = CLIENT_W;
    rc.bottom = 32;
    FillSolidRect(hdc, &rc, RGB(0, 0, 128));
    SetTextColor(hdc, RGB(255, 255, 255));
    DrawTextA(hdc, "Glass9x Win95 Input Baseline (PS/2 Keyboard + Trackpad)",
              -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* Driver & SYSTEM.INI summary box */
    rc.left = 16;
    rc.top = 40;
    rc.right = CLIENT_W - 16;
    rc.bottom = 84;
    FillSolidRect(hdc, &rc, RGB(255, 255, 255));
    FrameSolidRect(hdc, &rc, RGB(128, 128, 128));
    SetTextColor(hdc, RGB(0, 0, 0));

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, "OS ");
    BufPutU32(&sb, g_app.os_major);
    BufPutChar(&sb, '.');
    BufPutU32(&sb, g_app.os_minor);
    BufPutChar(&sb, '.');
    BufPutU32(&sb, g_app.os_build);
    BufPutStr(&sb, " | KbdType:");
    BufPutI32(&sb, g_app.kbd_type);
    BufPutStr(&sb, " Fn:");
    BufPutI32(&sb, g_app.kbd_fnkeys);
    BufPutStr(&sb, " | Mouse:");
    BufPutStr(&sb, g_app.mouse_present ? "Yes" : "NO");
    BufPutStr(&sb, " Btns:");
    BufPutI32(&sb, g_app.mouse_buttons);
    rc.left = 24;
    rc.top = 44;
    rc.right = CLIENT_W - 24;
    rc.bottom = 62;
    DrawTextA(hdc, sb.data, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, "SYSTEM.INI: kbd=");
    BufPutStr(&sb, g_app.ini_kbd_drv ? g_app.ini_kbd_drv : "?");
    BufPutStr(&sb, " vkd=");
    BufPutStr(&sb, g_app.ini_kbd_vxd ? g_app.ini_kbd_vxd : "?");
    BufPutStr(&sb, " mouse=");
    BufPutStr(&sb, g_app.ini_mouse_drv ? g_app.ini_mouse_drv : "?");
    BufPutStr(&sb, " vmouse=");
    BufPutStr(&sb, g_app.ini_mouse_vxd ? g_app.ini_mouse_vxd : "?");
    rc.top = 62;
    rc.bottom = 80;
    DrawTextA(hdc, sb.data, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* Gesture checklist */
    BufInit(&sb, line, (DWORD)sizeof(line));
    if (g_app.tab_pass) {
        BufPutStr(&sb, "1. Tab key verified (down+up; no raw keys logged)");
    } else if (g_app.tab_down_count > g_app.tab_up_count) {
        BufPutStr(&sb, "1. Release Tab key to complete keyboard check");
    } else {
        BufPutStr(&sb, "1. Press and release Tab key (no raw keys logged)");
    }
    DrawStatusRow(hdc, 94, g_app.tab_pass, !g_app.focus_on_target, sb.data);

    BufInit(&sb, line, (DWORD)sizeof(line));
    if (g_app.move_pass) {
        BufPutStr(&sb, "2. Pointer move verified (travel ");
        BufPutU32(&sb, g_app.move_travel_px);
        BufPutStr(&sb, " px, span ");
        BufPutU32(&sb, g_app.move_span_px);
        BufPutStr(&sb, " px)");
    } else {
        BufPutStr(&sb, "2. Move pointer across window (");
        BufPutU32(&sb, g_app.move_travel_px);
        BufPutStr(&sb, "/32 px, span ");
        BufPutU32(&sb, g_app.move_span_px);
        BufPutStr(&sb, "/16)");
    }
    DrawStatusRow(hdc, 134, g_app.move_pass, 0, sb.data);

    BufInit(&sb, line, (DWORD)sizeof(line));
    if (g_app.click_pass) {
        BufPutStr(&sb, "3. Target left-click verified (down+up in box)");
    } else {
        BufPutStr(&sb, "3. Left-click inside the TARGET box below");
    }
    DrawStatusRow(hdc, 174, g_app.click_pass, 0, sb.data);

    /* Click target button box */
    {
        COLORREF fill = RGB(255, 255, 255);
        COLORREF text_col = RGB(0, 0, 0);
        const char *btn_label = "CLICK TARGET HERE";

        if (g_app.target_armed) {
            fill = RGB(0, 0, 128);
            text_col = RGB(255, 255, 255);
            btn_label = "RELEASE INSIDE TARGET";
        } else if (g_app.click_pass) {
            fill = RGB(0, 128, 0);
            text_col = RGB(255, 255, 255);
            btn_label = "TARGET CLICK VERIFIED";
        }

        FillSolidRect(hdc, &g_target_rect, fill);
        FrameSolidRect(hdc, &g_target_rect, RGB(0, 0, 0));
        SetTextColor(hdc, text_col);
        DrawTextA(hdc, btn_label, -1, &g_target_rect,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        if (g_app.focus_on_target) {
            RECT fr = g_target_rect;
            fr.left += 4;
            fr.top += 4;
            fr.right -= 4;
            fr.bottom -= 4;
            DrawFocusRect(hdc, &fr);
        }
    }

    /* Footer banner + Close button */
    if (g_app.finished) {
        COLORREF bg;
        BufInit(&sb, line, (DWORD)sizeof(line));
        if (!g_app.artifact_write_ok) {
            bg = RGB(128, 0, 0);
            BufPutStr(&sb, "ERROR: Failed to write artifact");
        } else if (g_app.final_pass) {
            bg = RGB(0, 128, 0);
            BufPutStr(&sb, "OVERALL: PASS - Artifact written (Esc/Close)");
        } else {
            bg = RGB(128, 0, 0);
            BufPutStr(&sb, "OVERALL: FAIL (");
            BufPutStr(&sb, g_app.reason ? g_app.reason : "FAILED");
            BufPutStr(&sb, ") - Artifact written");
        }
        FillSolidRect(hdc, &g_footer_rect, bg);
        FrameSolidRect(hdc, &g_footer_rect, RGB(0, 0, 0));
        SetTextColor(hdc, RGB(255, 255, 255));
        DrawTextA(hdc, sb.data, -1, &g_footer_rect,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        BufInit(&sb, line, (DWORD)sizeof(line));
        BufPutStr(&sb, "Complete all 3 gestures (any order). Esc/Close = FAIL");
        if (g_app.cfg.timeout_sec > 0) {
            DWORD elapsed_s = (DWORD)(GetTickCount() - g_app.start_tick) / 1000u;
            DWORD rem = (elapsed_s < g_app.cfg.timeout_sec)
                            ? (g_app.cfg.timeout_sec - elapsed_s)
                            : 0u;
            BufPutStr(&sb, " [");
            BufPutU32(&sb, rem);
            BufPutStr(&sb, "s]");
        }
        FillSolidRect(hdc, &g_footer_rect, RGB(255, 255, 255));
        FrameSolidRect(hdc, &g_footer_rect, RGB(128, 128, 128));
        SetTextColor(hdc, RGB(0, 0, 0));
        DrawTextA(hdc, sb.data, -1, &g_footer_rect,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    /* Close button */
    FillSolidRect(hdc, &g_close_rect,
                  g_app.close_armed ? RGB(128, 128, 128) : RGB(255, 255, 255));
    FrameSolidRect(hdc, &g_close_rect, RGB(0, 0, 0));
    SetTextColor(hdc, g_app.close_armed ? RGB(255, 255, 255) : RGB(0, 0, 0));
    DrawTextA(hdc, "Close", -1, &g_close_rect,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    if (oldFont) {
        SelectObject(hdc, oldFont);
    }
    EndPaint(hwnd, &ps);
}

/* ------------------------------------------------------------------------- */
/* Window procedure (focused window messages only; zero global hooks)        */
/* ------------------------------------------------------------------------- */

static LRESULT CALLBACK
MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
        case WM_CREATE:
            if (g_app.cfg.timeout_sec > 0) {
                SetTimer(hwnd, TIMER_ID_TIMEOUT, 250u, NULL);
            }
            return 0;

        case WM_PAINT:
            PaintWindow(hwnd);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                PostMessageA(hwnd, WM_CLOSE, 0, 0);
                return 0;
            }
            if (wParam == VK_TAB && !g_app.finished) {
                /* Ignore Alt+Tab / Ctrl+Tab and auto-repeat */
                if ((GetKeyState(VK_MENU) & 0x8000) == 0 &&
                    (GetKeyState(VK_CONTROL) & 0x8000) == 0 &&
                    ((lParam & 0x40000000L) == 0)) {
                    g_app.tab_down_count = SatAddCap(g_app.tab_down_count, 1u, COUNTER_CAP);
                    g_app.focus_on_target = !g_app.focus_on_target;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
            /* All other keys are intentionally ignored without recording. */
            return 0;

        case WM_KEYUP:
            if (wParam == VK_TAB && !g_app.finished) {
                if (g_app.tab_down_count > g_app.tab_up_count) {
                    g_app.tab_up_count = SatAddCap(g_app.tab_up_count, 1u, COUNTER_CAP);
                    if (!g_app.tab_pass && g_app.tab_down_count >= 1u && g_app.tab_up_count >= 1u) {
                        g_app.tab_pass = 1;
                    }
                    EvaluateCompletion(hwnd);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
            return 0;

        case WM_MOUSEMOVE:
        {
            int x = (int)(short)(lParam & 0xFFFF);
            int y = (int)(short)((lParam >> 16) & 0xFFFF);

            if (g_app.finished) {
                return 0;
            }

            if (!g_app.move_anchored) {
                g_app.move_anchored = 1;
                g_app.move_anchor_x = x;
                g_app.move_anchor_y = y;
                g_app.move_prev_x = x;
                g_app.move_prev_y = y;
                return 0;
            }

            if (x != g_app.move_prev_x || y != g_app.move_prev_y) {
                DWORD step = AbsDiffInt(x, g_app.move_prev_x) +
                             AbsDiffInt(y, g_app.move_prev_y);
                DWORD sx = AbsDiffInt(x, g_app.move_anchor_x);
                DWORD sy = AbsDiffInt(y, g_app.move_anchor_y);
                DWORD span = (sx > sy) ? sx : sy;

                g_app.move_prev_x = x;
                g_app.move_prev_y = y;
                g_app.move_events = SatAddCap(g_app.move_events, 1u, COUNTER_CAP);
                g_app.move_travel_px = SatAddCap(g_app.move_travel_px, step, COUNTER_CAP);
                if (span > g_app.move_span_px) {
                    g_app.move_span_px = (span > COUNTER_CAP) ? COUNTER_CAP : span;
                }

                if (!g_app.move_pass &&
                    g_app.move_events >= MOVE_REQ_EVENTS &&
                    g_app.move_travel_px >= MOVE_REQ_TRAVEL &&
                    g_app.move_span_px >= MOVE_REQ_SPAN) {
                    g_app.move_pass = 1;
                    EvaluateCompletion(hwnd);
                }
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDOWN:
        {
            POINT pt;
            pt.x = (LONG)(short)(lParam & 0xFFFF);
            pt.y = (LONG)(short)((lParam >> 16) & 0xFFFF);

            SetFocus(hwnd);
            if (!g_app.finished && PtInRect(&g_target_rect, pt)) {
                g_app.target_armed = 1;
                g_app.close_armed = 0;
                g_app.click_down_count = SatAddCap(g_app.click_down_count, 1u, COUNTER_CAP);
                SetCapture(hwnd);
                InvalidateRect(hwnd, NULL, FALSE);
            } else if (PtInRect(&g_close_rect, pt)) {
                g_app.close_armed = 1;
                g_app.target_armed = 0;
                SetCapture(hwnd);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP:
        {
            POINT pt;
            int was_target = g_app.target_armed;
            int was_close = g_app.close_armed;

            pt.x = (LONG)(short)(lParam & 0xFFFF);
            pt.y = (LONG)(short)((lParam >> 16) & 0xFFFF);

            g_app.target_armed = 0;
            g_app.close_armed = 0;
            if (was_target || was_close) {
                ReleaseCapture();
            }

            if (was_target && !g_app.finished && PtInRect(&g_target_rect, pt)) {
                g_app.click_up_count = SatAddCap(g_app.click_up_count, 1u, COUNTER_CAP);
                if (!g_app.click_pass && g_app.click_down_count >= 1u && g_app.click_up_count >= 1u) {
                    g_app.click_pass = 1;
                }
                EvaluateCompletion(hwnd);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }

            if (was_close && PtInRect(&g_close_rect, pt)) {
                PostMessageA(hwnd, WM_CLOSE, 0, 0);
                return 0;
            }

            if (was_target || was_close) {
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_CANCELMODE:
        case WM_CAPTURECHANGED:
            if (g_app.target_armed || g_app.close_armed) {
                g_app.target_armed = 0;
                g_app.close_armed = 0;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_ID_TIMEOUT && !g_app.finished && g_app.cfg.timeout_sec > 0) {
                DWORD elapsed_ms = (DWORD)(GetTickCount() - g_app.start_tick);
                DWORD limit_ms = g_app.cfg.timeout_sec * 1000u;
                if (elapsed_ms >= limit_ms) {
                    FinalizeRun(hwnd, 0,
                                DriverCapsReady(&g_app) ? "TIMEOUT" : "DRIVER_CAP_MISSING");
                    DestroyWindow(hwnd);
                } else {
                    InvalidateRect(hwnd, &g_footer_rect, FALSE);
                }
            } else if (wParam == TIMER_ID_AUTOEXIT) {
                KillTimer(hwnd, TIMER_ID_AUTOEXIT);
                DestroyWindow(hwnd);
            }
            return 0;

        case WM_CLOSE:
            if (!g_app.finished) {
                FinalizeRun(hwnd, 0,
                            DriverCapsReady(&g_app) ? "CANCELLED" : "DRIVER_CAP_MISSING");
            }
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_ID_TIMEOUT);
            KillTimer(hwnd, TIMER_ID_AUTOEXIT);
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcA(hwnd, msg, wParam, lParam);
    }
}

/* ------------------------------------------------------------------------- */
/* Zero-CRT Win32 entry point                                                */
/* ------------------------------------------------------------------------- */

void __attribute__((noreturn))
WinMainCRTStartup(void)
{
    HINSTANCE hInst;
    WNDCLASSA wc;
    RECT wr;
    DWORD style;
    int win_w;
    int win_h;
    int pos_x;
    int pos_y;
    HWND hwnd;
    MSG msg;
    UINT exit_code;

    ZeroBytes(&g_app, (DWORD)sizeof(g_app));
    ParseCommandLine(&g_app.cfg);

    if (g_app.cfg.show_help) {
        MessageBoxA(
            NULL,
            "Glass9x Win95 PS/2 Input Exercise\r\n\r\n"
            "Usage: G9XINPT.EXE [/out:<file>] [/timeout:<sec>] [/autoexit]\r\n\r\n"
            "Tests Win95 keyboard and trackpad/mouse drivers via non-sensitive\r\n"
            "gestures (Tab, pointer move, target left-click) and writes a\r\n"
            "minimal pass/fail artifact (default: G9XINPT.TXT).\r\n"
            "Exit codes: 0=PASS, 1=FAIL, 2=ERROR.",
            APP_WINDOW_TITLE,
            MB_OK | MB_ICONINFORMATION);
        ExitProcess(EXIT_CODE_PASS);
    }

    if (g_app.cfg.bad_args) {
        MessageBoxA(
            NULL,
            "Invalid arguments.\r\n"
            "Usage: G9XINPT.EXE [/out:<file>] [/timeout:<sec>] [/autoexit]",
            APP_WINDOW_TITLE,
            MB_OK | MB_ICONERROR);
        ExitProcess(EXIT_CODE_ERROR);
    }

    g_app.start_tick = GetTickCount();
    ProbeDrivers(&g_app);

    hInst = GetModuleHandleA(NULL);

    ZeroBytes(&wc, (DWORD)sizeof(wc));
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconA(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = APP_CLASS_NAME;

    if (!RegisterClassA(&wc)) {
        g_app.final_pass = 0;
        g_app.reason = "REGISTER_CLASS_FAILED";
        WriteArtifact(&g_app);
        ExitProcess(EXIT_CODE_ERROR);
    }

    style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    wr.left = 0;
    wr.top = 0;
    wr.right = CLIENT_W;
    wr.bottom = CLIENT_H;
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    win_w = wr.right - wr.left;
    win_h = wr.bottom - wr.top;

    pos_x = (g_app.screen_w > win_w) ? ((g_app.screen_w - win_w) / 2) : 0;
    pos_y = (g_app.screen_h > win_h) ? ((g_app.screen_h - win_h) / 2) : 0;

    hwnd = CreateWindowExA(
        0,
        APP_CLASS_NAME,
        APP_WINDOW_TITLE,
        style,
        pos_x,
        pos_y,
        win_w,
        win_h,
        NULL,
        NULL,
        hInst,
        NULL);

    if (!hwnd) {
        g_app.final_pass = 0;
        g_app.reason = "CREATE_WINDOW_FAILED";
        WriteArtifact(&g_app);
        ExitProcess(EXIT_CODE_ERROR);
    }

    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);

    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    if (!g_app.artifact_written) {
        g_app.final_pass = 0;
        g_app.reason = DriverCapsReady(&g_app) ? "CANCELLED" : "DRIVER_CAP_MISSING";
        WriteArtifact(&g_app);
    }

    if (!g_app.artifact_write_ok) {
        exit_code = EXIT_CODE_ERROR;
    } else if (g_app.final_pass) {
        exit_code = EXIT_CODE_PASS;
    } else {
        exit_code = EXIT_CODE_FAIL;
    }

    ExitProcess(exit_code);
}
