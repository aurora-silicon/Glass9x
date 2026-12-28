/*
 * Glass9x Win9x Trackpad Companion (G9XSCRL.EXE)
 *
 * Native Win32 i486 (PE subsystem 4.0, ANSI, zero CRT) companion for
 * Windows 95 OSR2, Windows 98 FE/SE, and Windows Me on AuroraCsm:
 *  - Polls the read-only AuroraCsm G9TP block at 0x000FD040 and sends
 *    WM_VSCROLL to the scrollable control under the pointer when 3-byte PS/2
 *    fallback is active and native OS wheel support is absent.
 *  - Automatically suppresses fallback scrolling whenever firmware clears
 *    G9TP bit 0 or the OS reports native wheel support (SM_MOUSEWHEELPRESENT
 *    on 98/Me or IntelliPoint MSH_WHEELSUPPORT_MSG on 95/98/Me).
 *  - Provides practical, persistent per-guest pointer speed and scroll
 *    behavior options (G9XSCRL.INI) via a Win9x tray icon, native Settings
 *    window, optional global keyboard shortcuts, and non-interactive CLI.
 *  - Preserves confirmed default one-finger pointer speed, default 1x natural
 *    two-finger scrolling, and silent background startup when unconfigured.
 */
#include <limits.h>
#include <stddef.h>
#ifndef G9XSCRL_HOST_TEST
#include <windows.h>
#include <shellapi.h>
#endif

#ifndef G9XSCRL_HOST_TEST
#define G9TP_ADDR  0x000FD040u
#endif
#define G9TP_MAGIC 0x50543947u /* ASCII "G9TP" little-endian */
#define BARRIER()  __asm__ __volatile__("" ::: "memory")

#ifndef SM_MOUSEWHEELPRESENT
#define SM_MOUSEWHEELPRESENT 75
#endif
#ifndef SPI_GETWHEELSCROLLLINES
#define SPI_GETWHEELSCROLLLINES 0x0068u
#endif
#ifndef SPI_SETWHEELSCROLLLINES
#define SPI_SETWHEELSCROLLLINES 0x0069u
#endif
#ifndef SPI_GETMOUSESPEED
#define SPI_GETMOUSESPEED 0x0070u
#endif
#ifndef SPI_SETMOUSESPEED
#define SPI_SETMOUSESPEED 0x0071u
#endif
#ifndef WHEEL_PAGESCROLL
#define WHEEL_PAGESCROLL 0xFFFFFFFFu
#endif
#ifndef VK_OEM_PLUS
#define VK_OEM_PLUS 0xBBu
#endif
#ifndef VK_OEM_MINUS
#define VK_OEM_MINUS 0xBDu
#endif
#ifndef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#endif

enum {
    G9TP_SIZE = 16,
    G9TP_VER = 1,
    G9TP_ENABLE = 1,
    TIMER_ID = 1,
    UI_TIMER_ID = 2,
    POLL_MS = 40,
    IDLE_POLL_MS = 500,
    UI_POLL_MS = 1000,
    SEND_TIMEOUT_MS = 100,
    IPC_TIMEOUT_MS = 500,
    TRAY_RETRY_MS = 2000,
    MAX_PLAUSIBLE = 64,
    MAX_BURST_DEFAULT = 12,
    MAX_BURST_SCALED = 18,
    MAX_BURST_PAGE = 4,
    MAX_DEPTH = 32,
    MAX_PATH_BUF = 260,
    STATUS_CAP = 2048
};

enum {
    PTR_SLOW = 0,
    PTR_GENTLE = 1,
    PTR_DEFAULT = 2,
    PTR_FAST = 3,
    PTR_FASTEST = 4,
    PTR_COUNT = 5
};

enum {
    SCROLL_SLOW = 0,
    SCROLL_DEFAULT = 1,
    SCROLL_MEDIUM = 2,
    SCROLL_FAST = 3,
    SCROLL_PAGE = 4,
    SCROLL_COUNT = 5
};

enum {
    DIR_NATURAL = 0,
    DIR_CLASSIC = 1
};

enum {
    WM_TRAY_ICON = WM_APP + 1
};

enum {
    HK_TOGGLE_UI = 1,
    HK_PTR_SLOWER = 2,
    HK_PTR_FASTER = 3,
    HK_SCRL_FASTER = 4,
    HK_SCRL_SLOWER = 5,
    HK_TOGGLE_DIR = 6,
    HK_RESET = 7,
    HK_TOTAL = 7
};

enum {
    IDM_OPEN_UI = 100,
    IDM_PTR_BASE = 110,
    IDM_SCRL_BASE = 120,
    IDM_TOGGLE_DIR = 130,
    IDM_TOGGLE_ENABLE = 131,
    IDM_TOGGLE_HOTKEYS = 132,
    IDM_RESET = 133,
    IDM_EXIT = 134
};

enum {
    IDC_STATUS_TXT = 201,
    IDC_PTR_COMBO = 202,
    IDC_SCRL_COMBO = 203,
    IDC_DIR_CHK = 204,
    IDC_EN_CHK = 205,
    IDC_HK_CHK = 206,
    IDC_SAVE_TXT = 207,
    IDC_RESET_BTN = 208,
    IDC_CLOSE_BTN = IDCANCEL
};

typedef struct {
    DWORD magic;    /* +0:  0x50543947 ("G9TP") */
    BYTE  version;  /* +4:  1 */
    BYTE  size;     /* +5:  16 */
    WORD  flags;    /* +6:  bit0=1 when fallback enabled */
    DWORD counter;  /* +8:  aligned volatile signed wraparound line counter */
    DWORD reserved; /* +12: 0 */
} G9tpBlock;

typedef char assert_tp_abi[(sizeof(G9tpBlock) == G9TP_SIZE &&
    offsetof(G9tpBlock, flags) == 6u && offsetof(G9tpBlock, counter) == 8u &&
    offsetof(G9tpBlock, reserved) == 12u) ? 1 : -1];

/* Enforce the original Windows 95 88-byte NOTIFYICONDATAA layout on PE32. */
#define NID_WIN95_SIZE ((DWORD)(offsetof(NOTIFYICONDATAA, szTip) + 64u))
#ifndef G9XSCRL_HOST_TEST
typedef char assert_nid_v1[(NID_WIN95_SIZE == 88u) ? 1 : -1];
#endif

typedef struct {
    int ptr_speed;       /* PTR_SLOW .. PTR_FASTEST (default PTR_DEFAULT) */
    int scroll_speed;    /* SCROLL_SLOW .. SCROLL_PAGE (default SCROLL_DEFAULT) */
    int scroll_dir;      /* DIR_NATURAL or DIR_CLASSIC */
    int scroll_enabled;  /* 1=enabled, 0=paused */
    int hotkeys_enabled; /* 1=enabled, 0=disabled */
} TrackpadConfig;

typedef struct {
    int  show_help;
    int  show_ui;
    int  do_exit;
    int  do_reset;
    int  bad_args;
    int  has_updates;
    int  set_ptr;
    int  val_ptr;
    int  set_scroll;
    int  val_scroll;
    int  set_dir;
    int  val_dir;
    int  set_enable;
    int  val_enable;
    int  set_hotkeys;
    int  val_hotkeys;
    int  has_custom_ini;
    char custom_ini[MAX_PATH_BUF];
    int  has_status_out;
    char status_out[MAX_PATH_BUF];
} CliArgs;

typedef struct {
    char *data;
    DWORD len;
    DWORD cap;
    int   overflow;
} StrBuf;

typedef struct {
    const char *key;
    const char *label;
    int         thresh1;
    int         thresh2;
    int         accel;
    UINT        speed98;
} PtrPreset;

typedef struct {
    const char *key;
    const char *label;
    UINT        wheel_lines;
} ScrollPreset;

static const PtrPreset g_ptr_presets[PTR_COUNT] = {
    { "slow",    "Slow (Linear, no accel)",      0,  0, 0,  6u },
    { "gentle",  "Gentle (Low accel)",          10,  0, 1,  8u },
    { "default", "Default (System baseline)",    0,  0, 0, 10u },
    { "fast",    "Fast (High accel)",            4, 12, 2, 14u },
    { "fastest", "Fastest (Max accel)",          2,  6, 2, 18u }
};

static const ScrollPreset g_scroll_presets[SCROLL_COUNT] = {
    { "slow",    "Slow (0.5x / 1 line)",  1u },
    { "default", "Default (1x / system)", 3u },
    { "medium",  "Medium (2x / 5 lines)", 5u },
    { "fast",    "Fast (3x / 8 lines)",   8u },
    { "page",    "Page (Screen step)",    WHEEL_PAGESCROLL }
};

/* Initialized writable globals ensure a valid non-zero PE32 BaseOfData. */
static char g_app[] = "Glass9xTrackpadScroll";
static char g_ui_class[] = "Glass9xTrackpadSettings";
static char g_ini_section[] = "Trackpad";

#ifdef G9XSCRL_HOST_TEST
extern const volatile G9tpBlock *g9xscrl_host_tp_block(void);
static const volatile G9tpBlock *GetTpBlock(void) { return g9xscrl_host_tp_block(); }
#else
static const volatile G9tpBlock *GetTpBlock(void) {
    return (const volatile G9tpBlock *)(UINT_PTR)G9TP_ADDR;
}
#endif

static HWND  g_hwnd;
static HWND  g_ui_hwnd;
static DWORD g_last;
static WORD  g_flags;
static UINT  g_msh_msg;
static UINT  g_msg_taskbar;
static UINT  g_msg_show_ui;
static UINT  g_msg_reload;
static UINT  g_msg_exit;

static int   g_check_sm_wheel;
static int   g_is_98_or_me;
static int   g_armed;
static int   g_idle;
static int   g_busy;
static int   g_scroll_rem;
static int   g_native_wheel_last;
static int   g_header_ok_last;
static int   g_ui_syncing;
static int   g_ending_session;

static DWORD g_os_major;
static DWORD g_os_minor;
static DWORD g_os_build;
static const char *g_os_edition = "UNKNOWN";

static TrackpadConfig g_cfg;
static char g_ini_primary[MAX_PATH_BUF];
static char g_ini_fallback[MAX_PATH_BUF];
static char g_ini_active[MAX_PATH_BUF];
static int  g_custom_ini;
static int  g_save_failed;

/* Captured OS mouse/wheel settings before first non-default override. */
static int  g_ptr_overridden;
static int  g_has_orig_mouse;
static int  g_orig_mouse[3];
static int  g_has_mousespeed;
static UINT g_orig_mousespeed;
static int  g_wheel_overridden;
static int  g_has_wheel_lines;
static UINT g_orig_wheel_lines;

/* Tray & hotkeys state. */
static NOTIFYICONDATAA g_tray;
static HICON g_icon_active;
static HICON g_icon_paused;
static int   g_tray_present;
static int   g_tray_icon_mode; /* -1 unset, 0 active, 1 paused/suppressed */
static char  g_tray_tip[64];
static DWORD g_last_tray_try;
static int   g_hotkeys_registered;
static int   g_hotkeys_ok;

static char g_status_buf[STATUS_CAP];

/* ------------------------------------------------------------------------- */
/* Minimal zero-CRT helpers                                                  */
/* ------------------------------------------------------------------------- */

static void ZeroBytes(void *p, DWORD n) {
    volatile unsigned char *b = (volatile unsigned char *)p;
    DWORD i;
    for (i = 0u; i < n; i++) b[i] = 0u;
}

static char AsciiLower(char c) {
    if (c >= 'A' && c <= 'Z') return (char)(c + ('a' - 'A'));
    return c;
}

static DWORD StrLenA(const char *s) {
    DWORD n = 0u;
    if (!s) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static int StrEqIgnoreCaseA(const char *a, const char *b) {
    DWORD i = 0u;
    while (a[i] != '\0' && b[i] != '\0') {
        if (AsciiLower(a[i]) != AsciiLower(b[i])) return 0;
        i++;
    }
    return a[i] == '\0' && b[i] == '\0';
}

static int StrStartsWithIgnoreCaseA(const char *s, const char *prefix) {
    DWORD i = 0u;
    while (prefix[i] != '\0') {
        if (s[i] == '\0' || AsciiLower(s[i]) != AsciiLower(prefix[i])) return 0;
        i++;
    }
    return 1;
}

static int StrContainsIgnoreCaseA(const char *haystack, const char *needle) {
    DWORD i, nlen = StrLenA(needle);
    if (nlen == 0u) return 1;
    for (i = 0u; haystack[i] != '\0'; i++) {
        DWORD j = 0u;
        while (j < nlen && haystack[i + j] != '\0' &&
               AsciiLower(haystack[i + j]) == AsciiLower(needle[j])) {
            j++;
        }
        if (j == nlen) return 1;
    }
    return 0;
}

static int CopyStrSafe(char *dst, DWORD cap, const char *src) {
    DWORD i = 0u;
    if (cap == 0u) return 0;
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

static int AppendStrSafe(char *dst, DWORD cap, const char *src) {
    DWORD cur = StrLenA(dst);
    if (cur >= cap) return 0;
    return CopyStrSafe(dst + cur, cap - cur, src);
}

static void BufInit(StrBuf *b, char *mem, DWORD cap) {
    b->data = mem;
    b->len = 0u;
    b->cap = cap;
    b->overflow = 0;
    if (cap > 0u) b->data[0] = '\0';
}

static void BufCh(StrBuf *b, char c) {
    if (b->len + 1u >= b->cap) {
        b->overflow = 1;
        return;
    }
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

static void BufStr(StrBuf *b, const char *s) {
    if (!s) return;
    while (*s != '\0') BufCh(b, *s++);
}

static void BufU32(StrBuf *b, DWORD v) {
    char tmp[12];
    DWORD n = 0u;
    if (v == 0u) {
        BufCh(b, '0');
        return;
    }
    while (v > 0u && n < (DWORD)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) BufCh(b, tmp[--n]);
}

static void BufI32(StrBuf *b, int v) {
    DWORD mag;
    if (v < 0) {
        BufCh(b, '-');
        mag = (DWORD)(-(v + 1)) + 1u;
    } else {
        mag = (DWORD)v;
    }
    BufU32(b, mag);
}

static void BufKVStr(StrBuf *b, const char *k, const char *v) {
    BufStr(b, k); BufCh(b, '='); BufStr(b, v); BufStr(b, "\r\n");
}

static void BufKVU32(StrBuf *b, const char *k, DWORD v) {
    BufStr(b, k); BufCh(b, '='); BufU32(b, v); BufStr(b, "\r\n");
}

static void BufKVI32(StrBuf *b, const char *k, int v) {
    BufStr(b, k); BufCh(b, '='); BufI32(b, v); BufStr(b, "\r\n");
}

static int ClassIs(HWND hw, const char *name, int len) {
    char cls[16];
    int i;
    if (GetClassNameA(hw, cls, (int)sizeof(cls)) != len) return 0;
    for (i = 0; i < len; i++) {
        if (AsciiLower(cls[i]) != AsciiLower(name[i])) return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Option parsing and INI persistence                                        */
/* ------------------------------------------------------------------------- */

static void SetDefaultConfig(TrackpadConfig *cfg) {
    cfg->ptr_speed = PTR_DEFAULT;
    cfg->scroll_speed = SCROLL_DEFAULT;
    cfg->scroll_dir = DIR_NATURAL;
    cfg->scroll_enabled = 1;
    cfg->hotkeys_enabled = 1;
}

static int ParsePtrSpeed(const char *s, int *out) {
    int i;
    for (i = 0; i < PTR_COUNT; i++) {
        if (StrEqIgnoreCaseA(s, g_ptr_presets[i].key)) {
            *out = i;
            return 1;
        }
    }
    if (StrEqIgnoreCaseA(s, "0")) { *out = PTR_SLOW; return 1; }
    if (StrEqIgnoreCaseA(s, "1")) { *out = PTR_GENTLE; return 1; }
    if (StrEqIgnoreCaseA(s, "2")) { *out = PTR_DEFAULT; return 1; }
    if (StrEqIgnoreCaseA(s, "3")) { *out = PTR_FAST; return 1; }
    if (StrEqIgnoreCaseA(s, "4")) { *out = PTR_FASTEST; return 1; }
    return 0;
}

static int ParseScrollSpeed(const char *s, int *out) {
    int i;
    for (i = 0; i < SCROLL_COUNT; i++) {
        if (StrEqIgnoreCaseA(s, g_scroll_presets[i].key)) {
            *out = i;
            return 1;
        }
    }
    if (StrEqIgnoreCaseA(s, "0.5x") || StrEqIgnoreCaseA(s, "half")) { *out = SCROLL_SLOW; return 1; }
    if (StrEqIgnoreCaseA(s, "1x")) { *out = SCROLL_DEFAULT; return 1; }
    if (StrEqIgnoreCaseA(s, "2x")) { *out = SCROLL_MEDIUM; return 1; }
    if (StrEqIgnoreCaseA(s, "3x")) { *out = SCROLL_FAST; return 1; }
    return 0;
}

static int ParseScrollDir(const char *s, int *out) {
    if (StrEqIgnoreCaseA(s, "natural") || StrEqIgnoreCaseA(s, "0")) {
        *out = DIR_NATURAL;
        return 1;
    }
    if (StrEqIgnoreCaseA(s, "classic") || StrEqIgnoreCaseA(s, "reverse") ||
        StrEqIgnoreCaseA(s, "reversed") || StrEqIgnoreCaseA(s, "1")) {
        *out = DIR_CLASSIC;
        return 1;
    }
    return 0;
}

static int ParseBoolVal(const char *s, int *out) {
    if (StrEqIgnoreCaseA(s, "1") || StrEqIgnoreCaseA(s, "on") ||
        StrEqIgnoreCaseA(s, "true") || StrEqIgnoreCaseA(s, "yes")) {
        *out = 1;
        return 1;
    }
    if (StrEqIgnoreCaseA(s, "0") || StrEqIgnoreCaseA(s, "off") ||
        StrEqIgnoreCaseA(s, "false") || StrEqIgnoreCaseA(s, "no")) {
        *out = 0;
        return 1;
    }
    return 0;
}

static void InitIniPaths(const CliArgs *cli) {
    char mod[MAX_PATH_BUF];
    char win[MAX_PATH_BUF];
    DWORD len, i, slash = 0u;
    int has_slash = 0;

    g_ini_primary[0] = '\0';
    g_ini_fallback[0] = '\0';
    g_ini_active[0] = '\0';
    g_custom_ini = 0;

    if (cli && cli->has_custom_ini) {
        g_custom_ini = 1;
        CopyStrSafe(g_ini_primary, (DWORD)sizeof(g_ini_primary), cli->custom_ini);
        CopyStrSafe(g_ini_active, (DWORD)sizeof(g_ini_active), cli->custom_ini);
        return;
    }

    ZeroBytes(mod, (DWORD)sizeof(mod));
    len = GetModuleFileNameA(NULL, mod, (DWORD)sizeof(mod) - 1u);
    if (len > 0u && len < (DWORD)sizeof(mod) - 1u) {
        for (i = 0u; i < len; i++) {
            if (mod[i] == '\\' || mod[i] == '/') {
                slash = i;
                has_slash = 1;
            }
        }
        if (has_slash && slash + 1u < (DWORD)sizeof(mod)) {
            mod[slash + 1u] = '\0';
            if (CopyStrSafe(g_ini_primary, (DWORD)sizeof(g_ini_primary), mod) &&
                AppendStrSafe(g_ini_primary, (DWORD)sizeof(g_ini_primary), "G9XSCRL.INI")) {
                /* Primary INI next to G9XSCRL.EXE ready. */
            } else {
                g_ini_primary[0] = '\0';
            }
        }
    }

    ZeroBytes(win, (DWORD)sizeof(win));
    len = GetWindowsDirectoryA(win, (DWORD)sizeof(win) - 1u);
    if (len > 0u && len < (DWORD)sizeof(win) - 1u) {
        if (CopyStrSafe(g_ini_fallback, (DWORD)sizeof(g_ini_fallback), win)) {
            if (win[len - 1u] != '\\' && win[len - 1u] != '/') {
                AppendStrSafe(g_ini_fallback, (DWORD)sizeof(g_ini_fallback), "\\");
            }
            if (!AppendStrSafe(g_ini_fallback, (DWORD)sizeof(g_ini_fallback), "G9XSCRL.INI")) {
                g_ini_fallback[0] = '\0';
            }
        }
    }

    if (g_ini_primary[0] != '\0') {
        CopyStrSafe(g_ini_active, (DWORD)sizeof(g_ini_active), g_ini_primary);
    } else if (g_ini_fallback[0] != '\0') {
        CopyStrSafe(g_ini_active, (DWORD)sizeof(g_ini_active), g_ini_fallback);
    } else {
        CopyStrSafe(g_ini_active, (DWORD)sizeof(g_ini_active), "G9XSCRL.INI");
    }
}

static int FileExistsA(const char *path) {
    DWORD attr;
    if (!path || path[0] == '\0') return 0;
    attr = GetFileAttributesA(path);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0u;
}

static void LoadConfigFromFile(const char *path, TrackpadConfig *cfg) {
    char buf[32];
    int v;

    SetDefaultConfig(cfg);
    if (!FileExistsA(path)) return;

    ZeroBytes(buf, (DWORD)sizeof(buf));
    GetPrivateProfileStringA(g_ini_section, "PointerSpeed", "default", buf, (DWORD)sizeof(buf), path);
    if (ParsePtrSpeed(buf, &v)) cfg->ptr_speed = v;

    ZeroBytes(buf, (DWORD)sizeof(buf));
    GetPrivateProfileStringA(g_ini_section, "ScrollSpeed", "default", buf, (DWORD)sizeof(buf), path);
    if (ParseScrollSpeed(buf, &v)) cfg->scroll_speed = v;

    ZeroBytes(buf, (DWORD)sizeof(buf));
    GetPrivateProfileStringA(g_ini_section, "ScrollDirection", "natural", buf, (DWORD)sizeof(buf), path);
    if (ParseScrollDir(buf, &v)) cfg->scroll_dir = v;

    ZeroBytes(buf, (DWORD)sizeof(buf));
    GetPrivateProfileStringA(g_ini_section, "ScrollEnabled", "1", buf, (DWORD)sizeof(buf), path);
    if (ParseBoolVal(buf, &v)) cfg->scroll_enabled = v;

    ZeroBytes(buf, (DWORD)sizeof(buf));
    GetPrivateProfileStringA(g_ini_section, "HotkeysEnabled", "1", buf, (DWORD)sizeof(buf), path);
    if (ParseBoolVal(buf, &v)) cfg->hotkeys_enabled = v;
}

static void LoadConfig(TrackpadConfig *cfg) {
    SetDefaultConfig(cfg);
    if (g_custom_ini) {
        LoadConfigFromFile(g_ini_primary, cfg);
        return;
    }
    if (FileExistsA(g_ini_primary)) {
        DWORD attr = GetFileAttributesA(g_ini_primary);
        if (attr != INVALID_FILE_ATTRIBUTES &&
            (attr & FILE_ATTRIBUTE_READONLY) != 0u &&
            FileExistsA(g_ini_fallback)) {
            CopyStrSafe(g_ini_active, (DWORD)sizeof(g_ini_active), g_ini_fallback);
            LoadConfigFromFile(g_ini_fallback, cfg);
        } else {
            CopyStrSafe(g_ini_active, (DWORD)sizeof(g_ini_active), g_ini_primary);
            LoadConfigFromFile(g_ini_primary, cfg);
        }
    } else if (FileExistsA(g_ini_fallback)) {
        CopyStrSafe(g_ini_active, (DWORD)sizeof(g_ini_active), g_ini_fallback);
        LoadConfigFromFile(g_ini_fallback, cfg);
    }
}

static int WriteConfigToFile(const char *path, const TrackpadConfig *cfg) {
    if (!path || path[0] == '\0') return 0;
    if (!WritePrivateProfileStringA(g_ini_section, "Version", "1", path)) return 0;
    if (!WritePrivateProfileStringA(g_ini_section, "PointerSpeed", g_ptr_presets[cfg->ptr_speed].key, path)) return 0;
    if (!WritePrivateProfileStringA(g_ini_section, "ScrollSpeed", g_scroll_presets[cfg->scroll_speed].key, path)) return 0;
    if (!WritePrivateProfileStringA(g_ini_section, "ScrollDirection",
            cfg->scroll_dir == DIR_CLASSIC ? "classic" : "natural", path)) return 0;
    if (!WritePrivateProfileStringA(g_ini_section, "ScrollEnabled",
            cfg->scroll_enabled ? "1" : "0", path)) return 0;
    if (!WritePrivateProfileStringA(g_ini_section, "HotkeysEnabled",
            cfg->hotkeys_enabled ? "1" : "0", path)) return 0;
    /* Flush Win9x INI cache to disk so settings survive abrupt shutdown. */
    (void)WritePrivateProfileStringA(NULL, NULL, NULL, path);
    return 1;
}

static int SaveConfig(const TrackpadConfig *cfg) {
    if (g_ini_primary[0] != '\0' && WriteConfigToFile(g_ini_primary, cfg)) {
        CopyStrSafe(g_ini_active, (DWORD)sizeof(g_ini_active), g_ini_primary);
        g_save_failed = 0;
        return 1;
    }
    if (!g_custom_ini && g_ini_fallback[0] != '\0' && WriteConfigToFile(g_ini_fallback, cfg)) {
        CopyStrSafe(g_ini_active, (DWORD)sizeof(g_ini_active), g_ini_fallback);
        g_save_failed = 0;
        return 1;
    }
    g_save_failed = 1;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Command-line parsing (zero CRT, supports quoted paths)                    */
/* ------------------------------------------------------------------------- */

static const char *SkipSpaces(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

static const char *NextToken(const char *p, char *out, DWORD cap, int *truncated) {
    DWORD len = 0u;
    int in_quotes = 0;
    *truncated = 0;
    p = SkipSpaces(p);
    if (*p == '\0') {
        if (cap > 0u) out[0] = '\0';
        return p;
    }
    while (*p != '\0') {
        if (*p == '"') {
            in_quotes = !in_quotes;
            p++;
            continue;
        }
        if (!in_quotes && (*p == ' ' || *p == '\t')) break;
        if (len + 1u < cap) out[len++] = *p;
        else *truncated = 1;
        p++;
    }
    if (cap > 0u) out[len] = '\0';
    return p;
}

static void ParseCli(CliArgs *cli) {
    const char *p = GetCommandLineA();
    char tok[MAX_PATH_BUF + 24u];
    int truncated = 0;

    ZeroBytes(cli, (DWORD)sizeof(*cli));
    if (!p) return;

    p = NextToken(p, tok, (DWORD)sizeof(tok), &truncated);
    while (*(p = SkipSpaces(p)) != '\0') {
        const char *arg;
        p = NextToken(p, tok, (DWORD)sizeof(tok), &truncated);
        if (truncated || (tok[0] != '/' && tok[0] != '-')) {
            cli->bad_args = 1;
            return;
        }
        arg = tok + 1;
        if (StrEqIgnoreCaseA(arg, "?") || StrEqIgnoreCaseA(arg, "h") ||
            StrEqIgnoreCaseA(arg, "help")) {
            cli->show_help = 1;
            return;
        }
        if (StrEqIgnoreCaseA(arg, "settings") || StrEqIgnoreCaseA(arg, "ui") ||
            StrEqIgnoreCaseA(arg, "config")) {
            cli->show_ui = 1;
            continue;
        }
        if (StrEqIgnoreCaseA(arg, "exit") || StrEqIgnoreCaseA(arg, "stop")) {
            cli->do_exit = 1;
            continue;
        }
        if (StrEqIgnoreCaseA(arg, "reset")) {
            cli->do_reset = 1;
            cli->has_updates = 1;
            continue;
        }
        if (StrStartsWithIgnoreCaseA(arg, "ptr:")) {
            if (!ParsePtrSpeed(arg + 4, &cli->val_ptr)) { cli->bad_args = 1; return; }
            cli->set_ptr = 1;
            cli->has_updates = 1;
            continue;
        }
        if (StrStartsWithIgnoreCaseA(arg, "scroll:")) {
            if (!ParseScrollSpeed(arg + 7, &cli->val_scroll)) { cli->bad_args = 1; return; }
            cli->set_scroll = 1;
            cli->has_updates = 1;
            continue;
        }
        if (StrStartsWithIgnoreCaseA(arg, "dir:")) {
            if (!ParseScrollDir(arg + 4, &cli->val_dir)) { cli->bad_args = 1; return; }
            cli->set_dir = 1;
            cli->has_updates = 1;
            continue;
        }
        if (StrStartsWithIgnoreCaseA(arg, "enable:")) {
            if (!ParseBoolVal(arg + 7, &cli->val_enable)) { cli->bad_args = 1; return; }
            cli->set_enable = 1;
            cli->has_updates = 1;
            continue;
        }
        if (StrStartsWithIgnoreCaseA(arg, "hotkeys:")) {
            if (!ParseBoolVal(arg + 8, &cli->val_hotkeys)) { cli->bad_args = 1; return; }
            cli->set_hotkeys = 1;
            cli->has_updates = 1;
            continue;
        }
        if (StrStartsWithIgnoreCaseA(arg, "ini:")) {
            const char *path = arg + 4;
            if (path[0] == '\0' || !CopyStrSafe(cli->custom_ini, (DWORD)sizeof(cli->custom_ini), path)) {
                cli->bad_args = 1;
                return;
            }
            cli->has_custom_ini = 1;
            continue;
        }
        if (StrStartsWithIgnoreCaseA(arg, "status:")) {
            const char *path = arg + 7;
            if (path[0] == '\0' || !CopyStrSafe(cli->status_out, (DWORD)sizeof(cli->status_out), path)) {
                cli->bad_args = 1;
                return;
            }
            cli->has_status_out = 1;
            continue;
        }
        cli->bad_args = 1;
        return;
    }
}

/* ------------------------------------------------------------------------- */
/* OS, firmware header, and native wheel detection                           */
/* ------------------------------------------------------------------------- */

static int HeaderValid(void) {
    const volatile G9tpBlock *tp = GetTpBlock();
    return tp != NULL &&
           !IsBadReadPtr((const void *)tp, (UINT_PTR)G9TP_SIZE) &&
           tp->magic == G9TP_MAGIC && tp->version == G9TP_VER &&
           tp->size == G9TP_SIZE && tp->reserved == 0u;
}

static void InitOsAndWheelDetect(void) {
    OSVERSIONINFOA osvi;
    ZeroBytes(&osvi, (DWORD)sizeof(osvi));
    osvi.dwOSVersionInfoSize = (DWORD)sizeof(osvi);
    g_check_sm_wheel = 0;
    g_is_98_or_me = 0;
    g_os_major = 0u;
    g_os_minor = 0u;
    g_os_build = 0u;
    g_os_edition = "UNKNOWN";

    if (GetVersionExA(&osvi)) {
        g_os_major = osvi.dwMajorVersion;
        g_os_minor = osvi.dwMinorVersion;
        g_os_build = osvi.dwBuildNumber & 0xFFFFu;
        if (osvi.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS) {
            if (g_os_major == 4u && g_os_minor == 0u) {
                g_os_edition = (g_os_build >= 1111u || StrContainsIgnoreCaseA(osvi.szCSDVersion, "B") ||
                                StrContainsIgnoreCaseA(osvi.szCSDVersion, "C"))
                                   ? "WIN95_OSR2" : "WIN95";
            } else if (g_os_major == 4u && g_os_minor == 10u) {
                g_os_edition = (g_os_build >= 2222u) ? "WIN98_SE" : "WIN98_FE";
                g_check_sm_wheel = 1;
                g_is_98_or_me = 1;
            } else if (g_os_major == 4u && g_os_minor == 90u) {
                g_os_edition = "WINME";
                g_check_sm_wheel = 1;
                g_is_98_or_me = 1;
            } else if (g_os_major > 4u) {
                g_os_edition = "WIN9X_OTHER";
                g_check_sm_wheel = 1;
                g_is_98_or_me = 1;
            }
        } else if (osvi.dwPlatformId == VER_PLATFORM_WIN32_NT && g_os_major >= 4u) {
            g_os_edition = "WINNT";
            g_check_sm_wheel = 1;
            g_is_98_or_me = 1;
        }
    }
    g_msh_msg = RegisterWindowMessageA("MSH_WHEELSUPPORT_MSG");
    g_msg_taskbar = RegisterWindowMessageA("TaskbarCreated");
    g_msg_show_ui = RegisterWindowMessageA("Glass9xTrackpadShowUI");
    g_msg_reload = RegisterWindowMessageA("Glass9xTrackpadReload");
    g_msg_exit = RegisterWindowMessageA("Glass9xTrackpadExit");
}

static int HasNativeWheel(void) {
    HWND msw;
    DWORD_PTR res = 0;
    if (g_check_sm_wheel && GetSystemMetrics(SM_MOUSEWHEELPRESENT) != 0) return 1;
    if (g_msh_msg != 0u) {
        msw = FindWindowA("MouseZ", "Magellan MSWHEEL");
        if (msw &&
            SendMessageTimeoutA(msw, g_msh_msg, 0u, 0,
                                SMTO_ABORTIFHUNG, SEND_TIMEOUT_MS, &res) &&
            res != 0u) {
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* System pointer speed and native wheel line application                    */
/* ------------------------------------------------------------------------- */

static void ApplyPointerAndWheelOptions(void) {
    /*
     * Preserve confirmed default one-finger speed:
     * Never call SPI_SETMOUSE / SPI_SETMOUSESPEED when ptr_speed == PTR_DEFAULT
     * unless restoring previously captured boot-time parameters.
     */
    if (g_cfg.ptr_speed == PTR_DEFAULT) {
        if (g_ptr_overridden) {
            if (g_has_orig_mouse) {
                (void)SystemParametersInfoA(SPI_SETMOUSE, 0u, g_orig_mouse, SPIF_SENDCHANGE);
            }
            if (g_has_mousespeed) {
                (void)SystemParametersInfoA(SPI_SETMOUSESPEED, 0u,
                                            (PVOID)(UINT_PTR)g_orig_mousespeed, SPIF_SENDCHANGE);
            }
            g_ptr_overridden = 0;
        }
    } else {
        int params[3];
        if (!g_ptr_overridden) {
            g_has_orig_mouse = SystemParametersInfoA(SPI_GETMOUSE, 0u, g_orig_mouse, 0u) ? 1 : 0;
            g_has_mousespeed = 0;
            if (g_is_98_or_me) {
                UINT sp = 0u;
                if (SystemParametersInfoA(SPI_GETMOUSESPEED, 0u, &sp, 0u) &&
                    sp >= 1u && sp <= 20u) {
                    g_has_mousespeed = 1;
                    g_orig_mousespeed = sp;
                }
            }
            g_ptr_overridden = 1;
        }
        params[0] = g_ptr_presets[g_cfg.ptr_speed].thresh1;
        params[1] = g_ptr_presets[g_cfg.ptr_speed].thresh2;
        params[2] = g_ptr_presets[g_cfg.ptr_speed].accel;
        (void)SystemParametersInfoA(SPI_SETMOUSE, 0u, params, SPIF_SENDCHANGE);
        if (g_has_mousespeed) {
            (void)SystemParametersInfoA(SPI_SETMOUSESPEED, 0u,
                                        (PVOID)(UINT_PTR)g_ptr_presets[g_cfg.ptr_speed].speed98,
                                        SPIF_SENDCHANGE);
        }
    }

    /*
     * On Windows 98/Me, also synchronize native wheel scroll lines when a
     * non-default scroll speed is chosen, leaving boot-time default untouched
     * when SCROLL_DEFAULT is selected.
     */
    if (g_cfg.scroll_speed == SCROLL_DEFAULT) {
        if (g_wheel_overridden) {
            if (g_has_wheel_lines) {
                (void)SystemParametersInfoA(SPI_SETWHEELSCROLLLINES, g_orig_wheel_lines,
                                            NULL, SPIF_SENDCHANGE);
            }
            g_wheel_overridden = 0;
        }
    } else if (g_is_98_or_me) {
        if (!g_wheel_overridden) {
            UINT wl = 0u;
            g_has_wheel_lines = 0;
            if (SystemParametersInfoA(SPI_GETWHEELSCROLLLINES, 0u, &wl, 0u) &&
                (wl <= 100u || wl == WHEEL_PAGESCROLL)) {
                g_has_wheel_lines = 1;
                g_orig_wheel_lines = wl;
            }
            g_wheel_overridden = 1;
        }
        if (g_has_wheel_lines) {
            (void)SystemParametersInfoA(SPI_SETWHEELSCROLLLINES,
                                        g_scroll_presets[g_cfg.scroll_speed].wheel_lines,
                                        NULL, SPIF_SENDCHANGE);
        }
    }
}

static void RestoreSystemOverrides(void) {
    if (g_ptr_overridden) {
        if (g_has_orig_mouse) {
            (void)SystemParametersInfoA(SPI_SETMOUSE, 0u, g_orig_mouse, SPIF_SENDCHANGE);
        }
        if (g_has_mousespeed) {
            (void)SystemParametersInfoA(SPI_SETMOUSESPEED, 0u,
                                        (PVOID)(UINT_PTR)g_orig_mousespeed, SPIF_SENDCHANGE);
        }
        g_ptr_overridden = 0;
    }
    if (g_wheel_overridden) {
        if (g_has_wheel_lines) {
            (void)SystemParametersInfoA(SPI_SETWHEELSCROLLLINES, g_orig_wheel_lines,
                                        NULL, SPIF_SENDCHANGE);
        }
        g_wheel_overridden = 0;
    }
}

/* ------------------------------------------------------------------------- */
/* Scroll targeting and G9TP polling                                         */
/* ------------------------------------------------------------------------- */

static int IsTransparentChild(HWND hw, LONG st) {
    return (st & WS_CHILD) != 0L &&
           (((GetWindowLongA(hw, GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0L) ||
            ((st & BS_TYPEMASK) == BS_GROUPBOX && ClassIs(hw, "Button", 6)));
}

static int IsScrollableVert(HWND hw, LONG st, POINT pt) {
    SCROLLINFO si;
    RECT rc;
    POINT tl = { 0, 0 };
    if ((st & WS_VSCROLL) == 0L) return 0;
    if (!GetClientRect(hw, &rc) || rc.right <= rc.left || rc.bottom <= rc.top) return 0;
    if (!ClientToScreen(hw, &tl) || pt.y < tl.y || pt.y >= tl.y + rc.bottom) return 0;
    ZeroBytes(&si, (DWORD)sizeof(si));
    si.cbSize = (UINT)sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE;
    return GetScrollInfo(hw, SB_VERT, &si) &&
           si.nMax > si.nMin && ((DWORD)si.nMax - (DWORD)si.nMin) >= (DWORD)si.nPage;
}

static HWND FindTarget(POINT pt, LPARAM *sb_lp) {
    HWND hw = WindowFromPoint(pt), w, target = NULL;
    LONG st;
    int d;
    *sb_lp = 0;
    if (!hw) return NULL;
    if (IsTransparentChild(hw, GetWindowLongA(hw, GWL_STYLE))) {
        for (w = GetWindow(hw, GW_HWNDNEXT); w; w = GetWindow(w, GW_HWNDNEXT)) {
            RECT rc;
            if (!IsWindowVisible(w) || !IsWindowEnabled(w) || !GetWindowRect(w, &rc)) continue;
            if (pt.x < rc.left || pt.x >= rc.right || pt.y < rc.top || pt.y >= rc.bottom) continue;
            if (!IsTransparentChild(w, GetWindowLongA(w, GWL_STYLE))) { hw = w; break; }
        }
    }
    for (w = hw, d = 0; w && d < MAX_DEPTH; d++) {
        if (w == g_hwnd || !IsWindowVisible(w) || !IsWindowEnabled(w)) return NULL;
        st = GetWindowLongA(w, GWL_STYLE);
        if (!target) {
            if ((st & WS_CHILD) != 0L && (st & (SBS_VERT | SBS_SIZEBOX | SBS_SIZEGRIP)) == SBS_VERT &&
                ClassIs(w, "ScrollBar", 9)) {
                HWND par = GetParent(w);
                if (par) { *sb_lp = (LPARAM)w; target = par; }
            } else if (IsScrollableVert(w, st, pt)) {
                target = w;
            }
        }
        if ((st & WS_CHILD) == 0L) return target;
        w = GetParent(w);
    }
    return NULL;
}

static void SetPollCadence(int idle) {
    if (idle == g_idle) return;
    if (!g_hwnd || SetTimer(g_hwnd, TIMER_ID, (UINT)(idle ? IDLE_POLL_MS : POLL_MS), NULL))
        g_idle = idle;
}

static void DisarmScroll(void) {
    g_armed = 0;
    g_scroll_rem = 0;
}

static void UpdateTray(int force);
static void SyncUiControls(void);
static void UpdateUiStatusText(void);

static void PollScroll(void) {
    const volatile G9tpBlock *tp;
    WORD f1, f2;
    DWORD c, udiff, raw_steps, steps, i;
    DWORD_PTR res = 0;
    POINT pt;
    LPARAM sb_lp = 0;
    HWND target;
    int native_wheel, hdr_ok, dir_sign;
    UINT cmd;

    if (g_busy) return;
    g_busy = 1;

    hdr_ok = HeaderValid();
    native_wheel = HasNativeWheel();

    if (hdr_ok != g_header_ok_last || native_wheel != g_native_wheel_last) {
        g_header_ok_last = hdr_ok;
        g_native_wheel_last = native_wheel;
        if (g_hwnd) UpdateTray(0);
    }

    if (!hdr_ok) {
        DisarmScroll();
        SetPollCadence(1);
        if (g_hwnd && !g_tray_present) UpdateTray(0);
        g_busy = 0;
        return;
    }

    tp = GetTpBlock();
    f1 = tp->flags; BARRIER(); c = tp->counter; BARRIER(); f2 = tp->flags;
    if (f1 != f2) {
        g_flags = f2;
        g_last = c;
        DisarmScroll();
        g_busy = 0;
        return;
    }

    if (!g_cfg.scroll_enabled || (f1 & G9TP_ENABLE) == 0u || native_wheel) {
        WORD prev_flags = g_flags;
        g_flags = f1;
        g_last = c;
        DisarmScroll();
        SetPollCadence(1);
        if (g_hwnd && (!g_tray_present || f1 != prev_flags)) UpdateTray(0);
        g_busy = 0;
        return;
    }

    SetPollCadence(0);
    if (g_hwnd && (!g_tray_present || f1 != g_flags)) UpdateTray(0);

    if (!g_armed || f1 != g_flags) {
        g_flags = f1;
        g_last = c;
        g_scroll_rem = 0;
        g_armed = 1;
        g_busy = 0;
        return;
    }

    udiff = c - g_last;
    g_last = c;
    if (udiff != 0u) {
        if (udiff <= 0x7FFFFFFFu) {
            dir_sign = 1;
            raw_steps = udiff;
        } else {
            dir_sign = -1;
            raw_steps = (DWORD)(0u - udiff);
        }

        if (raw_steps > (DWORD)MAX_PLAUSIBLE) {
            g_scroll_rem = 0;
        } else {
            if (g_cfg.scroll_dir == DIR_CLASSIC) {
                dir_sign = -dir_sign;
            }

            steps = 0u;
            cmd = (dir_sign > 0) ? (UINT)SB_LINEDOWN : (UINT)SB_LINEUP;

            if (g_cfg.scroll_speed == SCROLL_SLOW || g_cfg.scroll_speed == SCROLL_PAGE) {
                int delta = (dir_sign > 0) ? (int)raw_steps : -(int)raw_steps;
                int total;
                if ((g_scroll_rem > 0 && delta < 0) || (g_scroll_rem < 0 && delta > 0)) {
                    g_scroll_rem = 0;
                }
                total = g_scroll_rem + delta;
                if (total >= 0) {
                    steps = (DWORD)(total / 2);
                    g_scroll_rem = total - (int)(steps * 2u);
                    dir_sign = 1;
                } else {
                    DWORD mag = (DWORD)(-total);
                    steps = mag / 2u;
                    g_scroll_rem = -(int)(mag - steps * 2u);
                    dir_sign = -1;
                }
                if (g_cfg.scroll_speed == SCROLL_PAGE) {
                    cmd = (dir_sign > 0) ? (UINT)SB_PAGEDOWN : (UINT)SB_PAGEUP;
                    if (steps > (DWORD)MAX_BURST_PAGE) steps = (DWORD)MAX_BURST_PAGE;
                } else {
                    cmd = (dir_sign > 0) ? (UINT)SB_LINEDOWN : (UINT)SB_LINEUP;
                    if (steps > (DWORD)MAX_BURST_DEFAULT) steps = (DWORD)MAX_BURST_DEFAULT;
                }
            } else if (g_cfg.scroll_speed == SCROLL_DEFAULT) {
                steps = raw_steps;
                if (steps > (DWORD)MAX_BURST_DEFAULT) steps = (DWORD)MAX_BURST_DEFAULT;
            } else if (g_cfg.scroll_speed == SCROLL_MEDIUM) {
                steps = raw_steps * 2u;
                if (steps > (DWORD)MAX_BURST_SCALED) steps = (DWORD)MAX_BURST_SCALED;
            } else {
                steps = raw_steps * 3u;
                if (steps > (DWORD)MAX_BURST_SCALED) steps = (DWORD)MAX_BURST_SCALED;
            }

            if (steps > 0u && GetCursorPos(&pt)) {
                target = FindTarget(pt, &sb_lp);
                for (i = 0u; target && i < steps; i++) {
                    if (!SendMessageTimeoutA(target, WM_VSCROLL, MAKEWPARAM(cmd, 0u), sb_lp,
                                             SMTO_ABORTIFHUNG, SEND_TIMEOUT_MS, &res)) {
                        break;
                    }
                }
            }
        }
    }
    g_busy = 0;
}

/* ------------------------------------------------------------------------- */
/* Tray icon (Win95 ANSI 1-bit monochrome, VGA Mode 12h legible)             */
/* ------------------------------------------------------------------------- */

static HICON MakeTrackpadIcon(int paused) {
    BYTE mask[32];
    BYTE pixels[32];
    unsigned int y;

    for (y = 0u; y < 16u; y++) {
        WORD body = 0u;
        WORD white = 0u;
        if (y >= 2u && y <= 13u) {
            body = 0x7FFEu;
            if (y >= 3u && y <= 12u) {
                white = 0x3FFCu;
            }
        }
        /* Two vertical scroll columns (or slash when paused) inside pad. */
        if (!paused) {
            if (y >= 5u && y <= 10u) {
                white &= (WORD)~0x0420u; /* dark two-finger scroll bars */
            }
            if (y == 4u || y == 11u) {
                white &= (WORD)~0x0180u; /* subtle center notch */
            }
        } else {
            if (y >= 4u && y <= 11u) {
                WORD diag = (WORD)(0x4000u >> y);
                white &= (WORD)~diag;
            }
        }
        mask[2u * y] = (BYTE)~(body >> 8);
        mask[2u * y + 1u] = (BYTE)~(body & 0xFFu);
        pixels[2u * y] = (BYTE)(white >> 8);
        pixels[2u * y + 1u] = (BYTE)(white & 0xFFu);
    }
    return CreateIcon(GetModuleHandleA(NULL), 16, 16, 1, 1, mask, pixels);
}

static void RemoveTray(void) {
    if (g_tray_present) {
        (void)Shell_NotifyIconA(NIM_DELETE, &g_tray);
        g_tray_present = 0;
    }
    if (g_icon_active) { DestroyIcon(g_icon_active); g_icon_active = NULL; }
    if (g_icon_paused) { DestroyIcon(g_icon_paused); g_icon_paused = NULL; }
    g_tray_icon_mode = -1;
    g_tray_tip[0] = '\0';
}

static void BuildTrayTip(char *out, DWORD cap) {
    StrBuf sb;
    const char *mode_s;
    BufInit(&sb, out, cap);
    BufStr(&sb, "Trackpad: ");
    BufStr(&sb, g_ptr_presets[g_cfg.ptr_speed].key);
    BufStr(&sb, " | Scr ");
    if (!g_cfg.scroll_enabled) {
        mode_s = "off";
    } else if (g_native_wheel_last) {
        mode_s = "native";
    } else if (!g_header_ok_last) {
        mode_s = "no-fw";
    } else if ((g_flags & G9TP_ENABLE) == 0u) {
        mode_s = "fw-off";
    } else {
        mode_s = (g_cfg.scroll_dir == DIR_CLASSIC) ? "cls" : "nat";
    }
    BufStr(&sb, g_scroll_presets[g_cfg.scroll_speed].key);
    BufCh(&sb, ' ');
    BufCh(&sb, '(');
    BufStr(&sb, mode_s);
    BufCh(&sb, ')');
}

static void UpdateTray(int force) {
    char tip[64];
    int paused_icon;
    HICON hi;
    DWORD now;

    if (!g_hwnd) return;
    if (!FindWindowA("Shell_TrayWnd", NULL)) return;

    now = GetTickCount();
    if (!force && !g_tray_present && g_last_tray_try != 0u &&
        (DWORD)(now - g_last_tray_try) < (DWORD)TRAY_RETRY_MS) {
        return;
    }

    if (!g_icon_active) g_icon_active = MakeTrackpadIcon(0);
    if (!g_icon_paused) g_icon_paused = MakeTrackpadIcon(1);
    paused_icon = (!g_cfg.scroll_enabled) ? 1 : 0;
    hi = paused_icon ? g_icon_paused : g_icon_active;
    if (!hi) return;

    BuildTrayTip(tip, (DWORD)sizeof(tip));
    if (!force && g_tray_present && g_tray_icon_mode == paused_icon &&
        StrEqIgnoreCaseA(g_tray_tip, tip)) {
        return;
    }

    g_last_tray_try = now;
    ZeroBytes(&g_tray, (DWORD)sizeof(g_tray));
    g_tray.cbSize = NID_WIN95_SIZE;
    g_tray.hWnd = g_hwnd;
    g_tray.uID = 1u;
    g_tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_tray.uCallbackMessage = WM_TRAY_ICON;
    g_tray.hIcon = hi;
    CopyStrSafe(g_tray.szTip, 64u, tip);

    if (g_tray_present) {
        if (!Shell_NotifyIconA(NIM_MODIFY, &g_tray)) {
            g_tray_present = Shell_NotifyIconA(NIM_ADD, &g_tray) ? 1 : 0;
        }
    } else {
        g_tray_present = Shell_NotifyIconA(NIM_ADD, &g_tray) ? 1 : 0;
    }

    if (g_tray_present) {
        g_tray_icon_mode = paused_icon;
        CopyStrSafe(g_tray_tip, (DWORD)sizeof(g_tray_tip), tip);
    }
}

/* ------------------------------------------------------------------------- */
/* Optional global keyboard shortcuts (Ctrl+Alt chords)                      */
/* ------------------------------------------------------------------------- */

static void UnregisterAppHotkeys(void) {
    int id;
    if (!g_hwnd || !g_hotkeys_registered) return;
    for (id = 1; id <= HK_TOTAL; id++) {
        (void)UnregisterHotKey(g_hwnd, id);
    }
    g_hotkeys_registered = 0;
    g_hotkeys_ok = 0;
}

static void SyncAppHotkeys(void) {
    static const struct { int id; UINT vk; } k_map[HK_TOTAL] = {
        { HK_TOGGLE_UI,   (UINT)'T' },
        { HK_PTR_SLOWER,  (UINT)VK_OEM_MINUS },
        { HK_PTR_FASTER,  (UINT)VK_OEM_PLUS },
        { HK_SCRL_FASTER, (UINT)VK_UP },
        { HK_SCRL_SLOWER, (UINT)VK_DOWN },
        { HK_TOGGLE_DIR,  (UINT)'D' },
        { HK_RESET,       (UINT)'0' }
    };
    int i;

    if (!g_hwnd) return;
    if (!g_cfg.hotkeys_enabled) {
        UnregisterAppHotkeys();
        return;
    }
    if (g_hotkeys_registered) return;

    g_hotkeys_ok = 0;
    for (i = 0; i < HK_TOTAL; i++) {
        if (RegisterHotKey(g_hwnd, k_map[i].id, MOD_CONTROL | MOD_ALT, k_map[i].vk)) {
            g_hotkeys_ok++;
        }
    }
    g_hotkeys_registered = 1;
}

/* ------------------------------------------------------------------------- */
/* Centralized option mutation (live apply + persist + UI/tray sync)         */
/* ------------------------------------------------------------------------- */

static void ApplyAllConfigLive(int persist) {
    DisarmScroll();
    ApplyPointerAndWheelOptions();
    SyncAppHotkeys();
    if (persist) {
        (void)SaveConfig(&g_cfg);
    }
    UpdateTray(1);
    SyncUiControls();
    UpdateUiStatusText();
    PollScroll();
}

static void ResetToDefaults(int persist) {
    SetDefaultConfig(&g_cfg);
    ApplyAllConfigLive(persist);
}

/* ------------------------------------------------------------------------- */
/* Native Win9x Settings Window (16-color VGA safe, keyboard navigable)      */
/* ------------------------------------------------------------------------- */

static void UpdateUiStatusText(void) {
    char buf[384];
    StrBuf sb;
    int m[3] = { 0, 0, 0 };
    int has_m;
    UINT sp98 = 0u, wl = 0u;
    int has_sp98 = 0, has_wl = 0;
    HWND ctl;

    if (!g_ui_hwnd) return;
    ctl = GetDlgItem(g_ui_hwnd, IDC_STATUS_TXT);
    if (!ctl) return;

    has_m = SystemParametersInfoA(SPI_GETMOUSE, 0u, m, 0u) ? 1 : 0;
    if (g_is_98_or_me) {
        if (SystemParametersInfoA(SPI_GETMOUSESPEED, 0u, &sp98, 0u) && sp98 >= 1u && sp98 <= 20u) {
            has_sp98 = 1;
        }
        if (SystemParametersInfoA(SPI_GETWHEELSCROLLLINES, 0u, &wl, 0u) &&
            (wl <= 100u || wl == WHEEL_PAGESCROLL)) {
            has_wl = 1;
        }
    }

    BufInit(&sb, buf, (DWORD)sizeof(buf));
    BufStr(&sb, "OS: ");
    BufStr(&sb, g_os_edition);
    BufStr(&sb, " | Scroll: ");
    if (g_native_wheel_last) {
        BufStr(&sb, "Native wheel (fallback suppressed)");
    } else if (!g_header_ok_last) {
        BufStr(&sb, "G9TP absent (pointer options only)");
    } else if (!g_cfg.scroll_enabled) {
        BufStr(&sb, "Paused by user");
    } else if ((g_flags & G9TP_ENABLE) == 0u) {
        BufStr(&sb, "Disabled by firmware");
    } else {
        BufStr(&sb, "Fallback active (40 ms)");
    }
    BufStr(&sb, "\r\nMouse SPI: ");
    if (has_m) {
        BufStr(&sb, "t1="); BufI32(&sb, m[0]);
        BufStr(&sb, " t2="); BufI32(&sb, m[1]);
        BufStr(&sb, " acc="); BufI32(&sb, m[2]);
    } else {
        BufStr(&sb, "n/a");
    }
    if (has_sp98) {
        BufStr(&sb, " spd="); BufU32(&sb, sp98);
    }
    if (has_wl) {
        BufStr(&sb, " | Wheel: ");
        if (wl == WHEEL_PAGESCROLL) BufStr(&sb, "Page");
        else BufU32(&sb, wl);
    }
    BufStr(&sb, "\r\nKeys: ");
    if (!g_cfg.hotkeys_enabled) {
        BufStr(&sb, "Off");
    } else {
        BufStr(&sb, "Ctrl+Alt+T UI | -/= Ptr | Up/Dn Scr | D Dir | 0 Rst (");
        BufI32(&sb, g_hotkeys_ok);
        BufCh(&sb, '/');
        BufI32(&sb, HK_TOTAL);
        BufCh(&sb, ')');
    }
    SetWindowTextA(ctl, sb.data);

    ctl = GetDlgItem(g_ui_hwnd, IDC_SAVE_TXT);
    if (ctl) {
        BufInit(&sb, buf, (DWORD)sizeof(buf));
        if (g_save_failed) {
            BufStr(&sb, "Warning: could not save INI (read-only path)");
        } else {
            BufStr(&sb, "Config: ");
            BufStr(&sb, g_ini_active);
        }
        SetWindowTextA(ctl, sb.data);
    }
}

static void UpdateUiFallbackEnable(void) {
    BOOL en;
    HWND ctl;
    if (!g_ui_hwnd) return;
    en = (g_header_ok_last && !g_native_wheel_last) ? TRUE : FALSE;
    ctl = GetDlgItem(g_ui_hwnd, IDC_DIR_CHK);
    if (ctl) EnableWindow(ctl, en);
    ctl = GetDlgItem(g_ui_hwnd, IDC_EN_CHK);
    if (ctl) EnableWindow(ctl, en);
}

static void SyncUiControls(void) {
    HWND ctl;
    if (!g_ui_hwnd) return;
    g_ui_syncing = 1;

    ctl = GetDlgItem(g_ui_hwnd, IDC_PTR_COMBO);
    if (ctl) (void)SendMessageA(ctl, CB_SETCURSEL, (WPARAM)g_cfg.ptr_speed, 0);

    ctl = GetDlgItem(g_ui_hwnd, IDC_SCRL_COMBO);
    if (ctl) (void)SendMessageA(ctl, CB_SETCURSEL, (WPARAM)g_cfg.scroll_speed, 0);

    ctl = GetDlgItem(g_ui_hwnd, IDC_DIR_CHK);
    if (ctl) {
        (void)SendMessageA(ctl, BM_SETCHECK,
                           (WPARAM)(g_cfg.scroll_dir == DIR_NATURAL ? BST_CHECKED : BST_UNCHECKED), 0);
    }

    ctl = GetDlgItem(g_ui_hwnd, IDC_EN_CHK);
    if (ctl) {
        (void)SendMessageA(ctl, BM_SETCHECK,
                           (WPARAM)(g_cfg.scroll_enabled ? BST_CHECKED : BST_UNCHECKED), 0);
    }

    ctl = GetDlgItem(g_ui_hwnd, IDC_HK_CHK);
    if (ctl) {
        (void)SendMessageA(ctl, BM_SETCHECK,
                           (WPARAM)(g_cfg.hotkeys_enabled ? BST_CHECKED : BST_UNCHECKED), 0);
    }

    UpdateUiFallbackEnable();
    g_ui_syncing = 0;
}

static HWND MakeCtl(HWND parent, HINSTANCE hi, HFONT fnt, const char *cls,
                    const char *text, DWORD style, int x, int y, int w, int h, int id) {
    HWND hw = CreateWindowExA(0u, cls, text, WS_CHILD | WS_VISIBLE | style,
                              x, y, w, h, parent, (HMENU)(UINT_PTR)(unsigned int)id, hi, NULL);
    if (hw && fnt) {
        (void)SendMessageA(hw, WM_SETFONT, (WPARAM)fnt, 0);
    }
    return hw;
}

static LRESULT CALLBACK UiWndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CREATE) {
        HINSTANCE hi = GetModuleHandleA(NULL);
        HFONT fnt = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        HWND cb;
        int i;
        if (!fnt) fnt = (HFONT)GetStockObject(SYSTEM_FONT);

        g_ui_hwnd = hw;
        (void)MakeCtl(hw, hi, fnt, "STATIC", "", SS_LEFT, 12, 10, 388, 58, IDC_STATUS_TXT);

        (void)MakeCtl(hw, hi, fnt, "STATIC", "&Pointer speed:", SS_LEFT, 12, 78, 122, 18, 0);
        cb = MakeCtl(hw, hi, fnt, "COMBOBOX", "",
                     CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 140, 74, 260, 140, IDC_PTR_COMBO);
        for (i = 0; cb && i < PTR_COUNT; i++) {
            (void)SendMessageA(cb, CB_ADDSTRING, 0u, (LPARAM)g_ptr_presets[i].label);
        }

        (void)MakeCtl(hw, hi, fnt, "STATIC", "&Scroll speed:", SS_LEFT, 12, 110, 122, 18, 0);
        cb = MakeCtl(hw, hi, fnt, "COMBOBOX", "",
                     CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 140, 106, 260, 140, IDC_SCRL_COMBO);
        for (i = 0; cb && i < SCROLL_COUNT; i++) {
            (void)SendMessageA(cb, CB_ADDSTRING, 0u, (LPARAM)g_scroll_presets[i].label);
        }

        (void)MakeCtl(hw, hi, fnt, "BUTTON", "&Natural scroll direction (fallback PS/2 mode)",
                      BS_AUTOCHECKBOX | WS_TABSTOP, 12, 142, 388, 20, IDC_DIR_CHK);
        (void)MakeCtl(hw, hi, fnt, "BUTTON", "&Enable two-finger fallback scrolling",
                      BS_AUTOCHECKBOX | WS_TABSTOP, 12, 168, 388, 20, IDC_EN_CHK);
        (void)MakeCtl(hw, hi, fnt, "BUTTON", "&Global keyboard shortcuts (Ctrl+Alt+...)",
                      BS_AUTOCHECKBOX | WS_TABSTOP, 12, 194, 388, 20, IDC_HK_CHK);

        (void)MakeCtl(hw, hi, fnt, "STATIC", "", SS_LEFT, 12, 226, 388, 20, IDC_SAVE_TXT);

        (void)MakeCtl(hw, hi, fnt, "BUTTON", "&Reset Defaults",
                      BS_PUSHBUTTON | WS_TABSTOP, 12, 258, 120, 26, IDC_RESET_BTN);
        (void)MakeCtl(hw, hi, fnt, "BUTTON", "&Close",
                      BS_DEFPUSHBUTTON | WS_TABSTOP, 310, 258, 90, 26, IDC_CLOSE_BTN);

        SyncUiControls();
        UpdateUiStatusText();
        (void)SetTimer(hw, UI_TIMER_ID, UI_POLL_MS, NULL);
        return 0;
    }

    if (msg == WM_TIMER && wp == UI_TIMER_ID) {
        UpdateUiFallbackEnable();
        UpdateUiStatusText();
        return 0;
    }

    if (msg == WM_COMMAND && !g_ui_syncing) {
        WORD id = LOWORD(wp);
        WORD code = HIWORD(wp);

        if (id == IDC_PTR_COMBO && code == CBN_SELCHANGE) {
            LRESULT sel = SendMessageA((HWND)lp, CB_GETCURSEL, 0u, 0);
            if (sel >= 0 && sel < PTR_COUNT && (int)sel != g_cfg.ptr_speed) {
                g_cfg.ptr_speed = (int)sel;
                ApplyAllConfigLive(1);
            }
            return 0;
        }
        if (id == IDC_SCRL_COMBO && code == CBN_SELCHANGE) {
            LRESULT sel = SendMessageA((HWND)lp, CB_GETCURSEL, 0u, 0);
            if (sel >= 0 && sel < SCROLL_COUNT && (int)sel != g_cfg.scroll_speed) {
                g_cfg.scroll_speed = (int)sel;
                ApplyAllConfigLive(1);
            }
            return 0;
        }
        if (id == IDC_DIR_CHK && code == BN_CLICKED) {
            LRESULT chk = SendMessageA((HWND)lp, BM_GETCHECK, 0u, 0);
            g_cfg.scroll_dir = (chk == BST_CHECKED) ? DIR_NATURAL : DIR_CLASSIC;
            ApplyAllConfigLive(1);
            return 0;
        }
        if (id == IDC_EN_CHK && code == BN_CLICKED) {
            LRESULT chk = SendMessageA((HWND)lp, BM_GETCHECK, 0u, 0);
            g_cfg.scroll_enabled = (chk == BST_CHECKED) ? 1 : 0;
            ApplyAllConfigLive(1);
            return 0;
        }
        if (id == IDC_HK_CHK && code == BN_CLICKED) {
            LRESULT chk = SendMessageA((HWND)lp, BM_GETCHECK, 0u, 0);
            g_cfg.hotkeys_enabled = (chk == BST_CHECKED) ? 1 : 0;
            ApplyAllConfigLive(1);
            return 0;
        }
        if (id == IDC_RESET_BTN && code == BN_CLICKED) {
            ResetToDefaults(1);
            return 0;
        }
        if ((id == IDC_CLOSE_BTN || id == IDOK) && code == BN_CLICKED) {
            DestroyWindow(hw);
            return 0;
        }
    }

    if (msg == WM_CLOSE) {
        DestroyWindow(hw);
        return 0;
    }

    if (msg == WM_DESTROY) {
        KillTimer(hw, UI_TIMER_ID);
        if (g_ui_hwnd == hw) g_ui_hwnd = NULL;
        return 0;
    }

    return DefWindowProcA(hw, msg, wp, lp);
}

static void ShowSettingsWindow(void) {
    HINSTANCE hi;
    RECT wr;
    DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    int ww, wh, sw, sh, px, py;

    if (g_ui_hwnd) {
        ShowWindow(g_ui_hwnd, IsIconic(g_ui_hwnd) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(g_ui_hwnd);
        SyncUiControls();
        UpdateUiStatusText();
        return;
    }

    hi = GetModuleHandleA(NULL);
    wr.left = 0; wr.top = 0; wr.right = 412; wr.bottom = 296;
    AdjustWindowRectEx(&wr, st, FALSE, 0u);
    ww = wr.right - wr.left;
    wh = wr.bottom - wr.top;
    sw = GetSystemMetrics(SM_CXSCREEN);
    sh = GetSystemMetrics(SM_CYSCREEN);
    px = (sw > ww) ? ((sw - ww) / 2) : 0;
    py = (sh > wh) ? ((sh - wh) / 2) : 0;

    g_ui_hwnd = CreateWindowExA(0u, g_ui_class, "Glass9x Trackpad Settings", st,
                                px, py, ww, wh, NULL, NULL, hi, NULL);
    if (g_ui_hwnd) {
        HWND focus_ctl = GetDlgItem(g_ui_hwnd, IDC_PTR_COMBO);
        ShowWindow(g_ui_hwnd, SW_SHOWNORMAL);
        UpdateWindow(g_ui_hwnd);
        SetForegroundWindow(g_ui_hwnd);
        if (focus_ctl) SetFocus(focus_ctl);
    }
}

static void ShowTrayMenu(void) {
    HMENU menu, ptr_sub, scrl_sub;
    POINT pt;
    int i, choice;
    UINT fl;

    menu = CreatePopupMenu();
    ptr_sub = CreatePopupMenu();
    scrl_sub = CreatePopupMenu();
    if (!menu || !ptr_sub || !scrl_sub) {
        if (menu) DestroyMenu(menu);
        if (ptr_sub) DestroyMenu(ptr_sub);
        if (scrl_sub) DestroyMenu(scrl_sub);
        return;
    }

    for (i = 0; i < PTR_COUNT; i++) {
        fl = MF_STRING | ((g_cfg.ptr_speed == i) ? MF_CHECKED : 0u);
        AppendMenuA(ptr_sub, fl, (UINT_PTR)(IDM_PTR_BASE + i), g_ptr_presets[i].label);
    }
    for (i = 0; i < SCROLL_COUNT; i++) {
        fl = MF_STRING | ((g_cfg.scroll_speed == i) ? MF_CHECKED : 0u);
        AppendMenuA(scrl_sub, fl, (UINT_PTR)(IDM_SCRL_BASE + i), g_scroll_presets[i].label);
    }

    AppendMenuA(menu, MF_STRING, IDM_OPEN_UI, "&Settings...");
    AppendMenuA(menu, MF_SEPARATOR, 0u, NULL);
    AppendMenuA(menu, MF_POPUP, (UINT_PTR)ptr_sub, "&Pointer Speed");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR)scrl_sub, "&Scroll Speed");
    AppendMenuA(menu, MF_STRING | ((g_cfg.scroll_dir == DIR_NATURAL) ? MF_CHECKED : 0u) |
                      ((!g_header_ok_last || g_native_wheel_last) ? MF_GRAYED : 0u),
                IDM_TOGGLE_DIR, "&Natural Scroll (Fallback)");
    AppendMenuA(menu, MF_STRING | (g_cfg.scroll_enabled ? MF_CHECKED : 0u) |
                      ((!g_header_ok_last || g_native_wheel_last) ? MF_GRAYED : 0u),
                IDM_TOGGLE_ENABLE, "&Enable Fallback Scroll");
    AppendMenuA(menu, MF_STRING | (g_cfg.hotkeys_enabled ? MF_CHECKED : 0u),
                IDM_TOGGLE_HOTKEYS, "Global &Shortcuts (Ctrl+Alt)");
    AppendMenuA(menu, MF_SEPARATOR, 0u, NULL);
    AppendMenuA(menu, MF_STRING, IDM_RESET, "&Reset to Defaults");
    AppendMenuA(menu, MF_STRING, IDM_EXIT, "E&xit Trackpad Helper");

    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    choice = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                 pt.x, pt.y, 0, g_hwnd, NULL);
    DestroyMenu(menu);
    PostMessageA(g_hwnd, WM_NULL, 0u, 0);

    if (choice == IDM_OPEN_UI) {
        ShowSettingsWindow();
    } else if (choice >= IDM_PTR_BASE && choice < IDM_PTR_BASE + PTR_COUNT) {
        g_cfg.ptr_speed = choice - IDM_PTR_BASE;
        ApplyAllConfigLive(1);
    } else if (choice >= IDM_SCRL_BASE && choice < IDM_SCRL_BASE + SCROLL_COUNT) {
        g_cfg.scroll_speed = choice - IDM_SCRL_BASE;
        ApplyAllConfigLive(1);
    } else if (choice == IDM_TOGGLE_DIR) {
        g_cfg.scroll_dir = (g_cfg.scroll_dir == DIR_NATURAL) ? DIR_CLASSIC : DIR_NATURAL;
        ApplyAllConfigLive(1);
    } else if (choice == IDM_TOGGLE_ENABLE) {
        g_cfg.scroll_enabled = !g_cfg.scroll_enabled;
        ApplyAllConfigLive(1);
    } else if (choice == IDM_TOGGLE_HOTKEYS) {
        g_cfg.hotkeys_enabled = !g_cfg.hotkeys_enabled;
        ApplyAllConfigLive(1);
    } else if (choice == IDM_RESET) {
        ResetToDefaults(1);
    } else if (choice == IDM_EXIT) {
        if (g_ui_hwnd) DestroyWindow(g_ui_hwnd);
        DestroyWindow(g_hwnd);
    }
}

/* ------------------------------------------------------------------------- */
/* Non-interactive /status:<file> diagnostic artifact writer                 */
/* ------------------------------------------------------------------------- */

static int WriteStatusReport(const char *out_path) {
    StrBuf sb;
    TrackpadConfig cfg;
    int m[3] = { 0, 0, 0 };
    int has_m, has_sp98 = 0, has_wl = 0;
    UINT sp98 = 0u, wl = 0u;
    int hdr_ok = HeaderValid();
    int native_wheel = HasNativeWheel();
    WORD flags = 0u;
    DWORD counter = 0u;
    HWND running = FindWindowA(g_app, NULL);
    HANDLE hf;
    DWORD written = 0u;
    BOOL ok;

    LoadConfig(&cfg);
    has_m = SystemParametersInfoA(SPI_GETMOUSE, 0u, m, 0u) ? 1 : 0;
    if (g_is_98_or_me) {
        if (SystemParametersInfoA(SPI_GETMOUSESPEED, 0u, &sp98, 0u) && sp98 >= 1u && sp98 <= 20u) {
            has_sp98 = 1;
        }
        if (SystemParametersInfoA(SPI_GETWHEELSCROLLLINES, 0u, &wl, 0u) &&
            (wl <= 100u || wl == WHEEL_PAGESCROLL)) {
            has_wl = 1;
        }
    }
    if (hdr_ok) {
        const volatile G9tpBlock *tp = GetTpBlock();
        flags = tp->flags;
        BARRIER();
        counter = tp->counter;
    }

    BufInit(&sb, g_status_buf, (DWORD)sizeof(g_status_buf));
    BufKVStr(&sb, "GLASS9X_TRACKPAD_STATUS", "1");
    BufKVStr(&sb, "OS_EDITION", g_os_edition);
    BufKVU32(&sb, "OS_MAJOR", g_os_major);
    BufKVU32(&sb, "OS_MINOR", g_os_minor);
    BufKVU32(&sb, "OS_BUILD", g_os_build);
    BufKVI32(&sb, "HELPER_RUNNING", running ? 1 : 0);
    BufKVI32(&sb, "G9TP_VALID", hdr_ok);
    BufKVU32(&sb, "G9TP_FLAGS", (DWORD)flags);
    BufKVU32(&sb, "G9TP_COUNTER", counter);
    BufKVI32(&sb, "NATIVE_WHEEL", native_wheel);
    BufKVStr(&sb, "SCROLL_MODE",
             native_wheel ? "NATIVE_SUPPRESSED"
             : (!hdr_ok ? "NO_FIRMWARE"
             : (!cfg.scroll_enabled ? "PAUSED"
             : ((flags & G9TP_ENABLE) == 0u ? "FW_DISABLED" : "FALLBACK_ACTIVE"))));
    BufKVI32(&sb, "INI_EXISTS", FileExistsA(g_ini_active) ? 1 : 0);
    BufKVStr(&sb, "INI_PATH", g_ini_active);
    BufKVStr(&sb, "CFG_POINTER_SPEED", g_ptr_presets[cfg.ptr_speed].key);
    BufKVStr(&sb, "CFG_SCROLL_SPEED", g_scroll_presets[cfg.scroll_speed].key);
    BufKVStr(&sb, "CFG_SCROLL_DIR", cfg.scroll_dir == DIR_CLASSIC ? "classic" : "natural");
    BufKVI32(&sb, "CFG_SCROLL_ENABLED", cfg.scroll_enabled);
    BufKVI32(&sb, "CFG_HOTKEYS_ENABLED", cfg.hotkeys_enabled);
    BufKVI32(&sb, "SPI_MOUSE_OK", has_m);
    BufKVI32(&sb, "SPI_MOUSE_T1", has_m ? m[0] : -1);
    BufKVI32(&sb, "SPI_MOUSE_T2", has_m ? m[1] : -1);
    BufKVI32(&sb, "SPI_MOUSE_ACCEL", has_m ? m[2] : -1);
    BufKVI32(&sb, "SPI_MOUSESPEED_98", has_sp98 ? (int)sp98 : -1);
    if (has_wl && wl == WHEEL_PAGESCROLL) {
        BufKVStr(&sb, "SPI_WHEEL_LINES", "PAGE");
    } else {
        BufKVI32(&sb, "SPI_WHEEL_LINES", has_wl ? (int)wl : -1);
    }

    if (sb.overflow) return 0;
    hf = CreateFileA(out_path, GENERIC_WRITE, 0u, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return 0;
    ok = WriteFile(hf, sb.data, sb.len, &written, NULL);
    CloseHandle(hf);
    return (ok && written == sb.len) ? 1 : 0;
}

/* ------------------------------------------------------------------------- */
/* Hidden owner window procedure (timers, tray, hotkeys, IPC)                */
/* ------------------------------------------------------------------------- */

static LRESULT CALLBACK WndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_TIMER && wp == TIMER_ID) {
        PollScroll();
        return 0;
    }
    if (g_msg_taskbar && msg == g_msg_taskbar) {
        g_tray_present = 0;
        g_last_tray_try = 0u;
        UpdateTray(1);
        return 0;
    }
    if (g_msg_show_ui && msg == g_msg_show_ui) {
        ShowSettingsWindow();
        return 1;
    }
    if (g_msg_reload && msg == g_msg_reload) {
        LoadConfig(&g_cfg);
        ApplyAllConfigLive(0);
        return 1;
    }
    if (g_msg_exit && msg == g_msg_exit) {
        if (g_ui_hwnd) DestroyWindow(g_ui_hwnd);
        DestroyWindow(hw);
        return 1;
    }
    if (msg == WM_TRAY_ICON) {
        if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
            ShowSettingsWindow();
            return 0;
        }
        if (lp == WM_RBUTTONUP) {
            ShowTrayMenu();
            return 0;
        }
        return 0;
    }
    if (msg == WM_HOTKEY) {
        if (wp == HK_TOGGLE_UI) {
            if (g_ui_hwnd) DestroyWindow(g_ui_hwnd);
            else ShowSettingsWindow();
            return 0;
        }
        if (wp == HK_PTR_SLOWER && g_cfg.ptr_speed > 0) {
            g_cfg.ptr_speed--;
            ApplyAllConfigLive(1);
            return 0;
        }
        if (wp == HK_PTR_FASTER && g_cfg.ptr_speed + 1 < PTR_COUNT) {
            g_cfg.ptr_speed++;
            ApplyAllConfigLive(1);
            return 0;
        }
        if (wp == HK_SCRL_SLOWER && g_cfg.scroll_speed > 0) {
            g_cfg.scroll_speed--;
            ApplyAllConfigLive(1);
            return 0;
        }
        if (wp == HK_SCRL_FASTER && g_cfg.scroll_speed + 1 < SCROLL_COUNT) {
            g_cfg.scroll_speed++;
            ApplyAllConfigLive(1);
            return 0;
        }
        if (wp == HK_TOGGLE_DIR && g_header_ok_last && !g_native_wheel_last) {
            g_cfg.scroll_dir = (g_cfg.scroll_dir == DIR_NATURAL) ? DIR_CLASSIC : DIR_NATURAL;
            ApplyAllConfigLive(1);
            return 0;
        }
        if (wp == HK_RESET) {
            ResetToDefaults(1);
            return 0;
        }
        return 0;
    }
    if (msg == WM_ENDSESSION) {
        if (wp) {
            g_ending_session = 1;
            if (g_ui_hwnd) DestroyWindow(g_ui_hwnd);
            DestroyWindow(hw);
        }
        return 0;
    }
    if (msg == WM_DESTROY) {
        KillTimer(hw, TIMER_ID);
        UnregisterAppHotkeys();
        RemoveTray();
        if (!g_ending_session) {
            RestoreSystemOverrides();
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hw, msg, wp, lp);
}

static void ApplyCliUpdatesToConfig(const CliArgs *cli, TrackpadConfig *cfg) {
    if (cli->do_reset) SetDefaultConfig(cfg);
    if (cli->set_ptr) cfg->ptr_speed = cli->val_ptr;
    if (cli->set_scroll) cfg->scroll_speed = cli->val_scroll;
    if (cli->set_dir) cfg->scroll_dir = cli->val_dir;
    if (cli->set_enable) cfg->scroll_enabled = cli->val_enable;
    if (cli->set_hotkeys) cfg->hotkeys_enabled = cli->val_hotkeys;
}

static void ResetGlobals(void) {
    g_hwnd = NULL;
    g_ui_hwnd = NULL;
    g_last = 0u;
    g_flags = 0u;
    g_msh_msg = 0u;
    g_msg_taskbar = 0u;
    g_msg_show_ui = 0u;
    g_msg_reload = 0u;
    g_msg_exit = 0u;
    g_check_sm_wheel = 0;
    g_is_98_or_me = 0;
    g_armed = 0;
    g_idle = 0;
    g_busy = 0;
    g_scroll_rem = 0;
    g_native_wheel_last = -1;
    g_header_ok_last = -1;
    g_ui_syncing = 0;
    g_ending_session = 0;
    g_ptr_overridden = 0;
    g_has_orig_mouse = 0;
    g_has_mousespeed = 0;
    g_orig_mousespeed = 10u;
    g_wheel_overridden = 0;
    g_has_wheel_lines = 0;
    g_orig_wheel_lines = 3u;
    g_icon_active = NULL;
    g_icon_paused = NULL;
    g_tray_present = 0;
    g_tray_icon_mode = -1;
    g_tray_tip[0] = '\0';
    g_last_tray_try = 0u;
    g_hotkeys_registered = 0;
    g_hotkeys_ok = 0;
    g_save_failed = 0;
    ZeroBytes(&g_tray, (DWORD)sizeof(g_tray));
    ZeroBytes(g_orig_mouse, (DWORD)sizeof(g_orig_mouse));
    SetDefaultConfig(&g_cfg);
}

void __attribute__((noreturn)) WinMainCRTStartup(void) {
    MSG msg;
    HANDLE mtx;
    HINSTANCE hi;
    WNDCLASSA wc;
    CliArgs cli;
    HWND existing;
    DWORD_PTR ipc_res = 0;

    ResetGlobals();
    ZeroBytes(&msg, (DWORD)sizeof(msg));
    (void)PeekMessageA(&msg, NULL, 0u, 0u, PM_NOREMOVE);

    InitOsAndWheelDetect();
    ParseCli(&cli);
    InitIniPaths(&cli);

    if (cli.show_help) {
        MessageBoxA(
            NULL,
            "Glass9x Win9x Trackpad Companion (G9XSCRL.EXE)\r\n\r\n"
            "Usage: G9XSCRL.EXE [/settings] [/ptr:slow|gentle|default|fast|fastest]\r\n"
            "  [/scroll:slow|default|medium|fast|page] [/dir:natural|classic]\r\n"
            "  [/enable:1|0] [/hotkeys:1|0] [/reset] [/ini:<file>]\r\n"
            "  [/status:<file>] [/exit]\r\n\r\n"
            "Shortcuts (when enabled): Ctrl+Alt+T Settings, -/= Pointer speed,\r\n"
            "Up/Down Scroll speed, D Scroll direction, 0 Reset defaults.",
            "Glass9x Trackpad Companion",
            MB_OK | MB_ICONINFORMATION);
        ExitProcess(0u);
    }

    if (cli.bad_args) {
        ExitProcess(2u);
    }

    existing = FindWindowA(g_app, NULL);

    if (cli.do_exit) {
        if (existing && g_msg_exit) {
            (void)SendMessageTimeoutA(existing, g_msg_exit, 0u, 0,
                                      SMTO_ABORTIFHUNG, IPC_TIMEOUT_MS, &ipc_res);
        }
        ExitProcess(0u);
    }

    if (cli.has_updates) {
        LoadConfig(&g_cfg);
        ApplyCliUpdatesToConfig(&cli, &g_cfg);
        if (!SaveConfig(&g_cfg)) {
            ExitProcess(1u);
        }
        if (existing && g_msg_reload) {
            (void)SendMessageTimeoutA(existing, g_msg_reload, 0u, 0,
                                      SMTO_ABORTIFHUNG, IPC_TIMEOUT_MS, &ipc_res);
        }
        if (cli.has_status_out) {
            ExitProcess(WriteStatusReport(cli.status_out) ? 0u : 1u);
        }
        if (!cli.show_ui) {
            ExitProcess(0u);
        }
    }

    if (cli.has_status_out) {
        ExitProcess(WriteStatusReport(cli.status_out) ? 0u : 1u);
    }

    if (cli.show_ui && existing && g_msg_show_ui) {
        (void)SendMessageTimeoutA(existing, g_msg_show_ui, 0u, 0,
                                  SMTO_ABORTIFHUNG, IPC_TIMEOUT_MS, &ipc_res);
        ExitProcess(0u);
    }

    /* Bare launch requires valid G9TP firmware block, matching baseline contract. */
    if (!cli.show_ui && !HeaderValid()) {
        ExitProcess(0u);
    }

    if (!(mtx = CreateMutexA(NULL, FALSE, g_app))) ExitProcess(1u);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (cli.show_ui) {
            existing = FindWindowA(g_app, NULL);
            if (existing && g_msg_show_ui) {
                (void)SendMessageTimeoutA(existing, g_msg_show_ui, 0u, 0,
                                          SMTO_ABORTIFHUNG, IPC_TIMEOUT_MS, &ipc_res);
            }
        }
        CloseHandle(mtx);
        ExitProcess(0u);
    }

    LoadConfig(&g_cfg);
    ApplyPointerAndWheelOptions();
    PollScroll();

    hi = GetModuleHandleA(NULL);
    ZeroBytes(&wc, (DWORD)sizeof(wc));
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.lpszClassName = g_app;
    if (!RegisterClassA(&wc)) {
        RestoreSystemOverrides();
        CloseHandle(mtx);
        ExitProcess(1u);
    }

    ZeroBytes(&wc, (DWORD)sizeof(wc));
    wc.lpfnWndProc = UiWndProc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(UINT_PTR)(COLOR_BTNFACE + 1);
    wc.lpszClassName = g_ui_class;
    if (!RegisterClassA(&wc)) {
        RestoreSystemOverrides();
        CloseHandle(mtx);
        ExitProcess(1u);
    }

    g_hwnd = CreateWindowExA(WS_EX_TOOLWINDOW, g_app, "", WS_POPUP,
                             0, 0, 0, 0, NULL, NULL, hi, NULL);
    if (!g_hwnd || !SetTimer(g_hwnd, TIMER_ID, (UINT)(g_idle ? IDLE_POLL_MS : POLL_MS), NULL)) {
        if (g_hwnd) DestroyWindow(g_hwnd);
        else RestoreSystemOverrides();
        CloseHandle(mtx);
        ExitProcess(1u);
    }

    SyncAppHotkeys();
    UpdateTray(1);
    if (cli.show_ui) {
        ShowSettingsWindow();
    }

    while (GetMessageA(&msg, NULL, 0u, 0u) > 0) {
        if (!g_ui_hwnd || !IsDialogMessageA(g_ui_hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    CloseHandle(mtx);
    ExitProcess(0u);
}
