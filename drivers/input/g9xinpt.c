/*
 * Glass9x Win9x PS/2 Input Exercise & Probe (G9XINPT.EXE)
 *
 * Native Win32 x86 (PE subsystem 4.0, i486, ANSI, zero CRT) baseline validator
 * for Windows 95, 98 FE, 98 SE and Me keyboard and trackpad/mouse drivers on
 * J516c via AuroraCsm's i8042 PS/2 interface (ports 0x60/0x64, IRQ 1 / IRQ 12).
 *
 * Security & privacy invariants:
 * - No global hooks (no SetWindowsHookEx / GetAsyncKeyState polling).
 * - No raw key logging (only VK_TAB and VK_ESCAPE are inspected when focused;
 *   all other key messages are ignored without recording codes or characters).
 * - No coordinate traces or machine/user identifiers in the output artifact.
 * - Read-only registry/INI inspection only; zero hardware I/O ports accessed.
 */

#include <limits.h>
#include <windows.h>

#define APP_CLASS_NAME     "Glass9xWin95InputExercise"
#define APP_WINDOW_TITLE   "Glass9x Win9x PS/2 Input Exercise"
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
#define REPORT_CAP         3072u

#define G9TP_ADDR          0x000FD040u
#define G9TP_MAGIC         0x50543947u
#define G9TP_SIZE          16u
#define G9TP_VER           1u
#define G9TP_ENABLE        1u

#ifndef SM_CLEANBOOT
#define SM_CLEANBOOT       67
#endif
#ifndef SM_MOUSEWHEELPRESENT
#define SM_MOUSEWHEELPRESENT 75
#endif
#ifndef WM_MOUSEWHEEL
#define WM_MOUSEWHEEL      0x020Au
#endif
#ifndef SPI_GETWHEELSCROLLLINES
#define SPI_GETWHEELSCROLLLINES 0x0068u
#endif
#ifndef SPI_GETMOUSESPEED
#define SPI_GETMOUSESPEED  0x0070u
#endif
#ifndef WHEEL_PAGESCROLL
#define WHEEL_PAGESCROLL   0xFFFFFFFFu
#endif

#define DN_STARTED         0x00000008u
#define DN_HAS_PROBLEM     0x00000400u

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
    int    probe_only;
    int    show_help;
    int    bad_args;
} AppConfig;

typedef struct {
    /* Startup OS and driver capability snapshot */
    DWORD       os_major;
    DWORD       os_minor;
    DWORD       os_build;
    DWORD       os_platform;
    const char *os_edition;
    const char *target_tag;
    int         is_98_or_me;
    int         safe_mode;

    int         screen_w;
    int         screen_h;
    int         kbd_type;
    int         kbd_subtype;
    int         kbd_fnkeys;
    int         mouse_present;
    int         mouse_buttons;
    int         mouse_swap;
    int         mouse_wheel_present;
    int         mouse_spi_ok;
    int         mouse_thresh1;
    int         mouse_thresh2;
    int         mouse_accel;
    int         mouse_speed_98;
    int         wheel_scroll_lines;
    const char *g9tp_state;
    int         g9xscrl_running;

    /* Sanitized SYSTEM.INI driver binding classification */
    const char *ini_kbd_drv;
    const char *ini_kbd_vxd;
    const char *ini_mouse_drv;
    const char *ini_mouse_vxd;

    /* Live Win9x PnP (HKEY_DYN_DATA\Config Manager\Enum) input state */
    int         pnp_kbd_found;
    DWORD       pnp_kbd_status;
    DWORD       pnp_kbd_problem;
    const char *pnp_kbd_bus;
    const char *pnp_kbd_state;
    const char *pnp_kbd_inf;
    const char *pnp_kbd_vxd;

    int         pnp_mouse_found;
    DWORD       pnp_mouse_status;
    DWORD       pnp_mouse_problem;
    const char *pnp_mouse_bus;
    const char *pnp_mouse_state;
    const char *pnp_mouse_inf;
    const char *pnp_mouse_vxd;

    const char *pci_uhci_state;
    const char *pci_xhci_state;

    /* Interactive gesture state (non-sensitive aggregates only) */
    int         tab_pass;
    DWORD       tab_down_count;
    DWORD       tab_up_count;
    int         focus_on_target;

    int         move_pass;
    int         move_anchored;
    int         move_anchor_x;
    int         move_anchor_y;
    int         move_prev_x;
    int         move_prev_y;
    DWORD       move_events;
    DWORD       move_travel_px;
    DWORD       move_span_px;

    int         click_pass;
    int         target_armed;
    int         close_armed;
    DWORD       click_down_count;
    DWORD       click_up_count;
    DWORD       wheel_events;

    /* Timing and completion state */
    DWORD       start_tick;
    DWORD       elapsed_ms;
    int         finished;
    int         final_pass;
    int         artifact_written;
    int         artifact_write_ok;
    const char *reason;

    /* Config */
    AppConfig   cfg;
} AppState;

static AppState g_app;
static char g_report_buf[REPORT_CAP];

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
    for (i = 0u; i < count; i++) {
        p[i] = 0u;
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
    DWORD n = 0u;
    if (!s) {
        return 0u;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int
StrEqIgnoreCaseA(const char *a, const char *b)
{
    DWORD i = 0u;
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
    DWORD i = 0u;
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
    if (nlen == 0u) {
        return 1;
    }
    for (i = 0u; haystack[i] != '\0'; i++) {
        DWORD j = 0u;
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
    DWORD i = 0u;
    if (cap == 0u) {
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
AppendStrSafe(char *dst, DWORD cap, const char *src)
{
    DWORD cur = StrLenA(dst);
    if (cur >= cap) {
        return 0;
    }
    return CopyStrSafe(dst + cur, cap - cur, src);
}

static int
ParseU32(const char *s, DWORD *out_val)
{
    DWORD val = 0u;
    DWORD i = 0u;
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
    b->len = 0u;
    b->cap = cap;
    b->overflow = 0;
    if (cap > 0u) {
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
    DWORD i = 0u;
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
    DWORD n = 0u;
    if (v == 0u) {
        BufPutChar(b, '0');
        return;
    }
    while (v > 0u && n < (DWORD)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) {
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
/* Command-line parsing (zero CRT, handles quoted Win9x paths)               */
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
    DWORD len = 0u;
    int in_quotes = 0;

    *truncated = 0;
    p = SkipSpaces(p);
    if (*p == '\0') {
        if (cap > 0u) {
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
    if (cap > 0u) {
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
            if (StrEqIgnoreCaseA(arg, "probe")) {
                cfg->probe_only = 1;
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
                DWORD secs = 0u;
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
/* Win95/98/Me driver capability, SYSTEM.INI & live PnP inspection           */
/* ------------------------------------------------------------------------- */

static const char *
ClassifyOsEdition(DWORD platform, DWORD major, DWORD minor, DWORD build, const char *csd)
{
    if (platform != VER_PLATFORM_WIN32_WINDOWS) {
        return "NON_WIN9X";
    }
    if (major == 4u && minor == 0u) {
        if (build >= 1111u || StrContainsIgnoreCaseA(csd, "B") ||
            StrContainsIgnoreCaseA(csd, "C")) {
            return "WIN95_OSR2";
        }
        return "WIN95";
    }
    if (major == 4u && minor == 10u) {
        if (build >= 2222u) {
            return "WIN98_SE";
        }
        if (build >= 1998u) {
            return "WIN98_FE";
        }
        return "WIN98_OTHER";
    }
    if (major == 4u && minor == 90u) {
        return "WINME";
    }
    return "WIN9X_OTHER";
}

static const char *
ClassifyTargetTag(const char *edition)
{
    if (StrEqIgnoreCaseA(edition, "WIN95") || StrEqIgnoreCaseA(edition, "WIN95_OSR2")) {
        return "J516C_WIN95_PS2";
    }
    if (StrEqIgnoreCaseA(edition, "WIN98_FE")) {
        return "J516C_WIN98FE_PS2";
    }
    if (StrEqIgnoreCaseA(edition, "WIN98_SE")) {
        return "J516C_WIN98SE_PS2";
    }
    if (StrEqIgnoreCaseA(edition, "WINME")) {
        return "J516C_WINME_PS2";
    }
    return "J516C_WIN9X_PS2";
}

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

static int
ReadRegStr(HKEY key, const char *name, char *buf, DWORD cap)
{
    DWORD type = 0u;
    DWORD sz = cap;
    if (cap == 0u) {
        return 0;
    }
    buf[0] = '\0';
    if (RegQueryValueExA(key, name, NULL, &type, (LPBYTE)buf, &sz) != ERROR_SUCCESS) {
        return 0;
    }
    if (type != REG_SZ || sz == 0u || sz > cap) {
        buf[0] = '\0';
        return 0;
    }
    buf[sz - 1u] = '\0';
    return 1;
}

static int
ReadRegDwordOrBin4(HKEY key, const char *name, DWORD *out_val)
{
    DWORD type = 0u;
    BYTE raw[4];
    DWORD sz = (DWORD)sizeof(raw);
    if (RegQueryValueExA(key, name, NULL, &type, raw, &sz) != ERROR_SUCCESS) {
        return 0;
    }
    if ((type == REG_DWORD || type == REG_BINARY) && sz == 4u) {
        *out_val = (DWORD)raw[0] | ((DWORD)raw[1] << 8) |
                   ((DWORD)raw[2] << 16) | ((DWORD)raw[3] << 24);
        return 1;
    }
    return 0;
}

static const char *
ClassifyBus(const char *hwkey)
{
    if (StrStartsWithIgnoreCaseA(hwkey, "ACPI\\")) {
        return "ACPI";
    }
    if (StrStartsWithIgnoreCaseA(hwkey, "ROOT\\")) {
        return "ROOT";
    }
    if (StrStartsWithIgnoreCaseA(hwkey, "BIOS\\")) {
        return "BIOS";
    }
    if (StrStartsWithIgnoreCaseA(hwkey, "HID\\") || StrStartsWithIgnoreCaseA(hwkey, "USB\\")) {
        return "HID";
    }
    return "OTHER";
}

static const char *
ClassifyDevState(int found, DWORD status, DWORD problem)
{
    if (!found) {
        return "NONE";
    }
    if ((status & DN_HAS_PROBLEM) != 0u || problem != 0u) {
        return "PROBLEM";
    }
    if ((status & DN_STARTED) != 0u) {
        return "STARTED";
    }
    return "STOPPED";
}

static const char *
ClassifyUsbState(DWORD status, DWORD problem)
{
    if ((status & DN_HAS_PROBLEM) != 0u || problem != 0u) {
        return (problem == 28u) ? "PROBLEM_28" : "PROBLEM";
    }
    if ((status & DN_STARTED) != 0u) {
        return "STARTED";
    }
    return "STOPPED";
}

static void
InspectKbdClass(const char *driver_rel, AppState *st)
{
    char path[256];
    char val[128];
    HKEY cls = NULL;

    if (!CopyStrSafe(path, (DWORD)sizeof(path), "System\\CurrentControlSet\\Services\\Class\\") ||
        !AppendStrSafe(path, (DWORD)sizeof(path), driver_rel)) {
        return;
    }
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0u, KEY_READ, &cls) != ERROR_SUCCESS) {
        return;
    }
    if (ReadRegStr(cls, "InfPath", val, (DWORD)sizeof(val))) {
        st->pnp_kbd_inf = StrContainsIgnoreCaseA(val, "keyboard.inf") ? "KEYBOARD" : "CUSTOM";
    }
    if (ReadRegStr(cls, "DevLoader", val, (DWORD)sizeof(val))) {
        st->pnp_kbd_vxd = ClassifyIniKbdVxd(val);
    }
    RegCloseKey(cls);
}

static void
InspectMouseClass(const char *driver_rel, AppState *st)
{
    char path[256];
    char val[128];
    char devl[64];
    char mdrv[64];
    HKEY cls = NULL;

    if (!CopyStrSafe(path, (DWORD)sizeof(path), "System\\CurrentControlSet\\Services\\Class\\") ||
        !AppendStrSafe(path, (DWORD)sizeof(path), driver_rel)) {
        return;
    }
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0u, KEY_READ, &cls) != ERROR_SUCCESS) {
        return;
    }
    if (ReadRegStr(cls, "InfPath", val, (DWORD)sizeof(val))) {
        st->pnp_mouse_inf = StrContainsIgnoreCaseA(val, "msmouse.inf") ? "MSMOUSE" : "CUSTOM";
    }
    devl[0] = '\0';
    mdrv[0] = '\0';
    ReadRegStr(cls, "DevLoader", devl, (DWORD)sizeof(devl));
    ReadRegStr(cls, "MouseDriver", mdrv, (DWORD)sizeof(mdrv));
    if (StrContainsIgnoreCaseA(devl, "*vmouse") || StrContainsIgnoreCaseA(devl, "vmouse.vxd")) {
        if (StrContainsIgnoreCaseA(mdrv, "msmouse.vxd") || StrContainsIgnoreCaseA(mdrv, "lmouse.vxd")) {
            st->pnp_mouse_vxd = "OK";
        } else if (mdrv[0] == '\0') {
            st->pnp_mouse_vxd = "VMOUSE_ONLY";
        } else {
            st->pnp_mouse_vxd = "CUSTOM";
        }
    } else if (devl[0] != '\0') {
        st->pnp_mouse_vxd = "CUSTOM";
    }
    RegCloseKey(cls);
}

static void
ProbeLiveInputPnp(AppState *st)
{
    HKEY dyn = NULL;
    DWORD idx;
    char sub[64];

    st->pnp_kbd_bus = "NONE";
    st->pnp_kbd_state = "NONE";
    st->pnp_kbd_inf = "MISSING";
    st->pnp_kbd_vxd = "MISSING";
    st->pnp_mouse_bus = "NONE";
    st->pnp_mouse_state = "NONE";
    st->pnp_mouse_inf = "MISSING";
    st->pnp_mouse_vxd = "MISSING";
    st->pci_uhci_state = "ABSENT";
    st->pci_xhci_state = "ABSENT";

    if (RegOpenKeyExA(HKEY_DYN_DATA, "Config Manager\\Enum", 0u, KEY_READ, &dyn) != ERROR_SUCCESS) {
        return;
    }

    for (idx = 0u; ; idx++) {
        DWORD sub_len = (DWORD)sizeof(sub);
        HKEY node = NULL;
        char hwkey[256];
        char enum_path[280];
        char cls[64];
        char drv_rel[64];
        DWORD status = 0u;
        DWORD problem = 0u;
        int is_kbd;
        int is_mouse;

        if (RegEnumKeyExA(dyn, idx, sub, &sub_len, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
            break;
        }
        if (RegOpenKeyExA(dyn, sub, 0u, KEY_READ, &node) != ERROR_SUCCESS) {
            continue;
        }
        if (!ReadRegStr(node, "HardWareKey", hwkey, (DWORD)sizeof(hwkey))) {
            RegCloseKey(node);
            continue;
        }
        ReadRegDwordOrBin4(node, "Status", &status);
        ReadRegDwordOrBin4(node, "Problem", &problem);
        RegCloseKey(node);

        if (StrStartsWithIgnoreCaseA(hwkey, "PCI\\VEN_8086&DEV_7020")) {
            st->pci_uhci_state = ClassifyUsbState(status, problem);
            continue;
        }
        if (StrStartsWithIgnoreCaseA(hwkey, "PCI\\VEN_1B36&DEV_000D")) {
            st->pci_xhci_state = ClassifyUsbState(status, problem);
            continue;
        }

        cls[0] = '\0';
        drv_rel[0] = '\0';
        if (CopyStrSafe(enum_path, (DWORD)sizeof(enum_path), "Enum\\") &&
            AppendStrSafe(enum_path, (DWORD)sizeof(enum_path), hwkey)) {
            HKEY ek = NULL;
            if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, enum_path, 0u, KEY_READ, &ek) == ERROR_SUCCESS) {
                ReadRegStr(ek, "Class", cls, (DWORD)sizeof(cls));
                ReadRegStr(ek, "Driver", drv_rel, (DWORD)sizeof(drv_rel));
                RegCloseKey(ek);
            }
        }

        is_kbd = StrContainsIgnoreCaseA(hwkey, "PNP0303") || StrEqIgnoreCaseA(cls, "Keyboard");
        is_mouse = StrContainsIgnoreCaseA(hwkey, "PNP0F13") ||
                   StrContainsIgnoreCaseA(hwkey, "PNP0F0E") ||
                   StrEqIgnoreCaseA(cls, "Mouse");

        if (is_kbd && (!st->pnp_kbd_found || (status & DN_STARTED) != 0u)) {
            st->pnp_kbd_found = 1;
            st->pnp_kbd_status = status;
            st->pnp_kbd_problem = problem;
            st->pnp_kbd_bus = ClassifyBus(hwkey);
            st->pnp_kbd_state = ClassifyDevState(1, status, problem);
            if (drv_rel[0] != '\0') {
                InspectKbdClass(drv_rel, st);
            }
        }
        if (is_mouse && (!st->pnp_mouse_found || (status & DN_STARTED) != 0u)) {
            st->pnp_mouse_found = 1;
            st->pnp_mouse_status = status;
            st->pnp_mouse_problem = problem;
            st->pnp_mouse_bus = ClassifyBus(hwkey);
            st->pnp_mouse_state = ClassifyDevState(1, status, problem);
            if (drv_rel[0] != '\0') {
                InspectMouseClass(drv_rel, st);
            }
        }
    }

    RegCloseKey(dyn);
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
        st->os_edition = ClassifyOsEdition(
            st->os_platform, st->os_major, st->os_minor, st->os_build, osvi.szCSDVersion);
    } else {
        st->os_edition = "UNKNOWN";
    }
    st->target_tag = ClassifyTargetTag(st->os_edition);
    st->is_98_or_me = (st->os_platform == VER_PLATFORM_WIN32_WINDOWS &&
                       st->os_major == 4u && st->os_minor >= 10u) ? 1 : 0;
    st->safe_mode = GetSystemMetrics(SM_CLEANBOOT);

    st->screen_w = GetSystemMetrics(SM_CXSCREEN);
    st->screen_h = GetSystemMetrics(SM_CYSCREEN);

    st->kbd_type = GetKeyboardType(0);
    st->kbd_subtype = GetKeyboardType(1);
    st->kbd_fnkeys = GetKeyboardType(2);

    st->mouse_present = GetSystemMetrics(SM_MOUSEPRESENT) ? 1 : 0;
    st->mouse_buttons = GetSystemMetrics(SM_CMOUSEBUTTONS);
    st->mouse_swap = GetSystemMetrics(SM_SWAPBUTTON) ? 1 : 0;
    st->mouse_wheel_present = GetSystemMetrics(SM_MOUSEWHEELPRESENT) ? 1 : 0;

    {
        int mparams[3] = { 0, 0, 0 };
        st->mouse_spi_ok = SystemParametersInfoA(SPI_GETMOUSE, 0u, mparams, 0u) ? 1 : 0;
        st->mouse_thresh1 = st->mouse_spi_ok ? mparams[0] : -1;
        st->mouse_thresh2 = st->mouse_spi_ok ? mparams[1] : -1;
        st->mouse_accel = st->mouse_spi_ok ? mparams[2] : -1;
        st->mouse_speed_98 = -1;
        st->wheel_scroll_lines = -1;
        if (st->is_98_or_me) {
            UINT sp98 = 0u;
            UINT wl = 0u;
            if (SystemParametersInfoA(SPI_GETMOUSESPEED, 0u, &sp98, 0u) &&
                sp98 >= 1u && sp98 <= 20u) {
                st->mouse_speed_98 = (int)sp98;
            }
            if (SystemParametersInfoA(SPI_GETWHEELSCROLLLINES, 0u, &wl, 0u)) {
                if (wl == WHEEL_PAGESCROLL) {
                    st->wheel_scroll_lines = -2;
                } else if (wl <= 100u) {
                    st->wheel_scroll_lines = (int)wl;
                }
            }
        }
    }

    st->g9tp_state = "ABSENT";
    if (!IsBadReadPtr((const void *)(UINT_PTR)G9TP_ADDR, (UINT_PTR)G9TP_SIZE)) {
        const volatile BYTE *tp = (const volatile BYTE *)(UINT_PTR)G9TP_ADDR;
        DWORD magic = (DWORD)tp[0] | ((DWORD)tp[1] << 8) |
                      ((DWORD)tp[2] << 16) | ((DWORD)tp[3] << 24);
        DWORD rsv = (DWORD)tp[12] | ((DWORD)tp[13] << 8) |
                    ((DWORD)tp[14] << 16) | ((DWORD)tp[15] << 24);
        if (magic == G9TP_MAGIC && tp[4] == G9TP_VER &&
            tp[5] == G9TP_SIZE && rsv == 0u) {
            WORD flags = (WORD)((unsigned int)tp[6] | ((unsigned int)tp[7] << 8));
            st->g9tp_state = ((flags & G9TP_ENABLE) != 0u) ? "FALLBACK_ON" : "FALLBACK_OFF";
        }
    }
    st->g9xscrl_running = FindWindowA("Glass9xTrackpadScroll", NULL) ? 1 : 0;

    ProbeLiveInputPnp(st);

    ZeroBytes(ini_val, (DWORD)sizeof(ini_val));
    GetPrivateProfileStringA("boot", "keyboard.drv", "", ini_val, (DWORD)sizeof(ini_val), "system.ini");
    st->ini_kbd_drv = ClassifyIniKbdDrv(ini_val);

    ZeroBytes(ini_val, (DWORD)sizeof(ini_val));
    GetPrivateProfileStringA("386Enh", "keyboard", "", ini_val, (DWORD)sizeof(ini_val), "system.ini");
    if (ini_val[0] == '\0' && st->is_98_or_me && StrEqIgnoreCaseA(st->pnp_kbd_state, "STARTED")) {
        st->ini_kbd_vxd = "PNP_OMITTED";
    } else {
        st->ini_kbd_vxd = ClassifyIniKbdVxd(ini_val);
    }

    ZeroBytes(ini_val, (DWORD)sizeof(ini_val));
    GetPrivateProfileStringA("boot", "mouse.drv", "", ini_val, (DWORD)sizeof(ini_val), "system.ini");
    st->ini_mouse_drv = ClassifyIniMouseDrv(ini_val);

    ZeroBytes(ini_val, (DWORD)sizeof(ini_val));
    GetPrivateProfileStringA("386Enh", "mouse", "", ini_val, (DWORD)sizeof(ini_val), "system.ini");
    if (ini_val[0] == '\0' && st->is_98_or_me && StrEqIgnoreCaseA(st->pnp_mouse_state, "STARTED")) {
        st->ini_mouse_vxd = "PNP_OMITTED";
    } else {
        st->ini_mouse_vxd = ClassifyIniMouseVxd(ini_val);
    }
}

static int
DriverCapsReady(const AppState *st)
{
    return (st->kbd_type > 0) && (st->mouse_present != 0) && (st->mouse_buttons >= 1);
}

static int
PnpInputHealthy(const AppState *st)
{
    if (st->pnp_kbd_found && StrEqIgnoreCaseA(st->pnp_kbd_state, "PROBLEM")) {
        return 0;
    }
    if (st->pnp_mouse_found && StrEqIgnoreCaseA(st->pnp_mouse_state, "PROBLEM")) {
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Minimal repeatable pass/fail artifact writer                              */
/* ------------------------------------------------------------------------- */

static int
WriteArtifact(AppState *st)
{
    StrBuf sb;
    HANDLE hFile;
    DWORD written = 0u;
    BOOL ok;

    st->elapsed_ms = (DWORD)(GetTickCount() - st->start_tick);

    BufInit(&sb, g_report_buf, (DWORD)sizeof(g_report_buf));
    BufPutKVStr(&sb, "GLASS9X_INPUT_EXERCISE", "1");
    BufPutKVStr(&sb, "MODE", st->cfg.probe_only ? "PROBE" : "INTERACTIVE");
    BufPutKVStr(&sb, "TARGET", st->target_tag ? st->target_tag : "J516C_WIN9X_PS2");
    BufPutKVStr(&sb, "RESULT", st->final_pass ? "PASS" : "FAIL");
    BufPutKVStr(&sb, "REASON", st->reason ? st->reason : "UNKNOWN");

    BufPutKVStr(&sb, "OS_EDITION", st->os_edition ? st->os_edition : "UNKNOWN");
    BufPutKVU32(&sb, "OS_MAJOR", st->os_major);
    BufPutKVU32(&sb, "OS_MINOR", st->os_minor);
    BufPutKVU32(&sb, "OS_BUILD", st->os_build);
    BufPutKVU32(&sb, "OS_PLATFORM", st->os_platform);
    BufPutKVI32(&sb, "SAFE_MODE", st->safe_mode);
    BufPutKVI32(&sb, "SCREEN_W", st->screen_w);
    BufPutKVI32(&sb, "SCREEN_H", st->screen_h);

    BufPutKVI32(&sb, "KBD_TYPE", st->kbd_type);
    BufPutKVI32(&sb, "KBD_SUBTYPE", st->kbd_subtype);
    BufPutKVI32(&sb, "KBD_FNKEYS", st->kbd_fnkeys);
    BufPutKVI32(&sb, "MOUSE_PRESENT", st->mouse_present);
    BufPutKVI32(&sb, "MOUSE_BUTTONS", st->mouse_buttons);
    BufPutKVI32(&sb, "MOUSE_SWAP", st->mouse_swap);
    BufPutKVI32(&sb, "MOUSE_WHEEL_PRESENT", st->mouse_wheel_present);
    BufPutKVI32(&sb, "MOUSE_THRESH1", st->mouse_thresh1);
    BufPutKVI32(&sb, "MOUSE_THRESH2", st->mouse_thresh2);
    BufPutKVI32(&sb, "MOUSE_ACCEL", st->mouse_accel);
    BufPutKVI32(&sb, "MOUSE_SPEED_98", st->mouse_speed_98);
    if (st->wheel_scroll_lines == -2) {
        BufPutKVStr(&sb, "WHEEL_SCROLL_LINES", "PAGE");
    } else {
        BufPutKVI32(&sb, "WHEEL_SCROLL_LINES", st->wheel_scroll_lines);
    }
    BufPutKVStr(&sb, "G9TP_STATE", st->g9tp_state ? st->g9tp_state : "ABSENT");
    BufPutKVI32(&sb, "G9XSCRL_RUNNING", st->g9xscrl_running);

    BufPutKVStr(&sb, "INI_KBD_DRV", st->ini_kbd_drv ? st->ini_kbd_drv : "UNKNOWN");
    BufPutKVStr(&sb, "INI_KBD_VXD", st->ini_kbd_vxd ? st->ini_kbd_vxd : "UNKNOWN");
    BufPutKVStr(&sb, "INI_MOUSE_DRV", st->ini_mouse_drv ? st->ini_mouse_drv : "UNKNOWN");
    BufPutKVStr(&sb, "INI_MOUSE_VXD", st->ini_mouse_vxd ? st->ini_mouse_vxd : "UNKNOWN");

    BufPutKVStr(&sb, "PNP_KBD_BUS", st->pnp_kbd_bus ? st->pnp_kbd_bus : "NONE");
    BufPutKVStr(&sb, "PNP_KBD_STATE", st->pnp_kbd_state ? st->pnp_kbd_state : "NONE");
    BufPutKVU32(&sb, "PNP_KBD_PROBLEM", st->pnp_kbd_problem);
    BufPutKVStr(&sb, "PNP_KBD_INF", st->pnp_kbd_inf ? st->pnp_kbd_inf : "MISSING");
    BufPutKVStr(&sb, "PNP_KBD_VXD", st->pnp_kbd_vxd ? st->pnp_kbd_vxd : "MISSING");

    BufPutKVStr(&sb, "PNP_MOUSE_BUS", st->pnp_mouse_bus ? st->pnp_mouse_bus : "NONE");
    BufPutKVStr(&sb, "PNP_MOUSE_STATE", st->pnp_mouse_state ? st->pnp_mouse_state : "NONE");
    BufPutKVU32(&sb, "PNP_MOUSE_PROBLEM", st->pnp_mouse_problem);
    BufPutKVStr(&sb, "PNP_MOUSE_INF", st->pnp_mouse_inf ? st->pnp_mouse_inf : "MISSING");
    BufPutKVStr(&sb, "PNP_MOUSE_VXD", st->pnp_mouse_vxd ? st->pnp_mouse_vxd : "MISSING");

    BufPutKVStr(&sb, "PCI_UHCI_7020", st->pci_uhci_state ? st->pci_uhci_state : "ABSENT");
    BufPutKVStr(&sb, "PCI_XHCI_000D", st->pci_xhci_state ? st->pci_xhci_state : "ABSENT");

    BufPutKVStr(&sb, "GESTURE_TAB", st->cfg.probe_only ? "SKIPPED" : (st->tab_pass ? "PASS" : "FAIL"));
    BufPutKVU32(&sb, "TAB_DOWN_COUNT", st->tab_down_count);
    BufPutKVU32(&sb, "TAB_UP_COUNT", st->tab_up_count);

    BufPutKVStr(&sb, "GESTURE_MOVE", st->cfg.probe_only ? "SKIPPED" : (st->move_pass ? "PASS" : "FAIL"));
    BufPutKVU32(&sb, "MOVE_EVENTS", st->move_events);
    BufPutKVU32(&sb, "MOVE_TRAVEL_PX", st->move_travel_px);
    BufPutKVU32(&sb, "MOVE_SPAN_PX", st->move_span_px);

    BufPutKVStr(&sb, "GESTURE_CLICK", st->cfg.probe_only ? "SKIPPED" : (st->click_pass ? "PASS" : "FAIL"));
    BufPutKVU32(&sb, "CLICK_DOWN_COUNT", st->click_down_count);
    BufPutKVU32(&sb, "CLICK_UP_COUNT", st->click_up_count);
    BufPutKVU32(&sb, "WHEEL_EVENTS", st->wheel_events);

    BufPutKVU32(&sb, "ELAPSED_MS", st->elapsed_ms);

    st->artifact_written = 1;
    st->artifact_write_ok = 0;

    if (sb.overflow) {
        return 0;
    }

    hFile = CreateFileA(
        st->cfg.out_path,
        GENERIC_WRITE,
        0u,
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
    if (g_app.cfg.timeout_sec > 0u) {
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
        if (!DriverCapsReady(&g_app)) {
            FinalizeRun(hwnd, 0, "DRIVER_CAP_MISSING");
        } else if (!PnpInputHealthy(&g_app)) {
            FinalizeRun(hwnd, 0, "PNP_DEVICE_PROBLEM");
        } else {
            FinalizeRun(hwnd, 1, "ALL_GESTURES_VERIFIED");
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
    DrawTextA(hdc, "Glass9x Win9x Input Baseline (PS/2 Keyboard + Trackpad)",
              -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* Driver & PnP summary box */
    rc.left = 16;
    rc.top = 40;
    rc.right = CLIENT_W - 16;
    rc.bottom = 84;
    FillSolidRect(hdc, &rc, RGB(255, 255, 255));
    FrameSolidRect(hdc, &rc, RGB(128, 128, 128));
    SetTextColor(hdc, RGB(0, 0, 0));

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, g_app.os_edition ? g_app.os_edition : "OS");
    BufPutChar(&sb, ' ');
    BufPutU32(&sb, g_app.os_major);
    BufPutChar(&sb, '.');
    BufPutU32(&sb, g_app.os_minor);
    BufPutChar(&sb, '.');
    BufPutU32(&sb, g_app.os_build);
    BufPutStr(&sb, " | Kbd:");
    BufPutI32(&sb, g_app.kbd_type);
    BufPutStr(&sb, " | Mouse:");
    BufPutStr(&sb, g_app.mouse_present ? "Yes" : "NO");
    BufPutStr(&sb, " B:");
    BufPutI32(&sb, g_app.mouse_buttons);
    BufPutStr(&sb, " W:");
    BufPutI32(&sb, g_app.mouse_wheel_present);
    rc.left = 24;
    rc.top = 44;
    rc.right = CLIENT_W - 24;
    rc.bottom = 62;
    DrawTextA(hdc, sb.data, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    BufInit(&sb, line, (DWORD)sizeof(line));
    BufPutStr(&sb, "PnP: kbd=");
    BufPutStr(&sb, g_app.pnp_kbd_bus ? g_app.pnp_kbd_bus : "?");
    BufPutChar(&sb, '/');
    BufPutStr(&sb, g_app.pnp_kbd_state ? g_app.pnp_kbd_state : "?");
    BufPutStr(&sb, " mouse=");
    BufPutStr(&sb, g_app.pnp_mouse_bus ? g_app.pnp_mouse_bus : "?");
    BufPutChar(&sb, '/');
    BufPutStr(&sb, g_app.pnp_mouse_state ? g_app.pnp_mouse_state : "?");
    BufPutStr(&sb, " | INI=");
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
        if (g_app.cfg.timeout_sec > 0u) {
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
            if (g_app.cfg.timeout_sec > 0u) {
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
                PostMessageA(hwnd, WM_CLOSE, 0u, 0L);
                return 0;
            }
            if (wParam == VK_TAB && !g_app.finished) {
                /* Ignore Alt+Tab / Ctrl+Tab and auto-repeat */
                if ((GetKeyState(VK_MENU) & 0x8000) == 0 &&
                    (GetKeyState(VK_CONTROL) & 0x8000) == 0 &&
                    ((lParam & 0x40000000L) == 0L)) {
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

        case WM_MOUSEWHEEL:
            if (!g_app.finished) {
                g_app.wheel_events = SatAddCap(g_app.wheel_events, 1u, COUNTER_CAP);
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
                PostMessageA(hwnd, WM_CLOSE, 0u, 0L);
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
            if (wParam == TIMER_ID_TIMEOUT && !g_app.finished && g_app.cfg.timeout_sec > 0u) {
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
            "Glass9x Win9x PS/2 Input Exercise & Probe\r\n\r\n"
            "Usage: G9XINPT.EXE [/out:<file>] [/timeout:<sec>] [/autoexit] [/probe]\r\n\r\n"
            "Tests Win95/98/Me keyboard and trackpad/mouse drivers via non-sensitive\r\n"
            "gestures (Tab, pointer move, target left-click) or writes a read-only\r\n"
            "capability and live PnP snapshot with /probe (default: G9XINPT.TXT).\r\n"
            "Exit codes: 0=PASS, 1=FAIL, 2=ERROR.",
            APP_WINDOW_TITLE,
            MB_OK | MB_ICONINFORMATION);
        ExitProcess(EXIT_CODE_PASS);
    }

    if (g_app.cfg.bad_args) {
        MessageBoxA(
            NULL,
            "Invalid arguments.\r\n"
            "Usage: G9XINPT.EXE [/out:<file>] [/timeout:<sec>] [/autoexit] [/probe]",
            APP_WINDOW_TITLE,
            MB_OK | MB_ICONERROR);
        ExitProcess(EXIT_CODE_ERROR);
    }

    g_app.start_tick = GetTickCount();
    ProbeDrivers(&g_app);

    if (g_app.cfg.probe_only) {
        if (!DriverCapsReady(&g_app)) {
            g_app.final_pass = 0;
            g_app.reason = "DRIVER_CAP_MISSING";
        } else if (!PnpInputHealthy(&g_app)) {
            g_app.final_pass = 0;
            g_app.reason = "PNP_DEVICE_PROBLEM";
        } else {
            g_app.final_pass = 1;
            g_app.reason = "PROBE_OK";
        }
        if (!WriteArtifact(&g_app)) {
            ExitProcess(EXIT_CODE_ERROR);
        }
        ExitProcess(g_app.final_pass ? EXIT_CODE_PASS : EXIT_CODE_FAIL);
    }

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
    AdjustWindowRectEx(&wr, style, FALSE, 0u);
    win_w = wr.right - wr.left;
    win_h = wr.bottom - wr.top;

    pos_x = (g_app.screen_w > win_w) ? ((g_app.screen_w - win_w) / 2) : 0;
    pos_y = (g_app.screen_h > win_h) ? ((g_app.screen_h - win_h) / 2) : 0;

    hwnd = CreateWindowExA(
        0u,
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

    while (GetMessageA(&msg, NULL, 0u, 0u) > 0) {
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
