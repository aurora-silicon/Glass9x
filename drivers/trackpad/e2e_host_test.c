/*
 * Host-automated E2E simulator for Glass9x Trackpad Companion (g9xscrl.c).
 *
 * Compiles g9xscrl.c verbatim against a simulated Win95 OSR2 / Win98 SE / WinMe
 * Win32 desktop environment with real INI files on disk, simulated G9TP firmware
 * shared memory, SystemParametersInfoA state, scrollable/non-scrollable windows,
 * tray icon, global hotkeys, Settings UI controls, and multi-process IPC.
 */
#define _POSIX_C_SOURCE 200809L
#define G9XSCRL_HOST_TEST 1

#include <ctype.h>
#include <errno.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* ------------------------------------------------------------------------- */
/* Win32 ABI types and constants for host compilation of g9xscrl.c           */
/* ------------------------------------------------------------------------- */

typedef uint8_t   BYTE;
typedef uint16_t  WORD;
typedef uint32_t  DWORD;
typedef uint32_t  UINT;
typedef int32_t   LONG;
typedef int       BOOL;
typedef uintptr_t UINT_PTR;
typedef uintptr_t DWORD_PTR;
typedef uintptr_t WPARAM;
typedef intptr_t  LPARAM;
typedef intptr_t  LRESULT;
typedef void     *HANDLE;
typedef void     *HWND;
typedef void     *HINSTANCE;
typedef void     *HICON;
typedef void     *HCURSOR;
typedef void     *HBRUSH;
typedef void     *HMENU;
typedef void     *HFONT;
typedef void     *PVOID;
typedef const char *LPCSTR;

#define CALLBACK
#define TRUE  1
#define FALSE 0
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)

#define LOWORD(l) ((WORD)((DWORD_PTR)(l) & 0xFFFFu))
#define HIWORD(l) ((WORD)(((DWORD_PTR)(l) >> 16) & 0xFFFFu))
#define MAKEWPARAM(l, h) ((WPARAM)((DWORD)((WORD)(l)) | ((DWORD)((WORD)(h)) << 16)))

#define VER_PLATFORM_WIN32_WINDOWS 1u
#define VER_PLATFORM_WIN32_NT      2u

#define ERROR_ALREADY_EXISTS 183u
#define FILE_ATTRIBUTE_READONLY  0x00000001u
#define FILE_ATTRIBUTE_DIRECTORY 0x00000010u
#define FILE_ATTRIBUTE_NORMAL    0x00000080u
#define GENERIC_WRITE 0x40000000u
#define CREATE_ALWAYS 2u

#define WM_NULL         0x0000u
#define WM_CREATE       0x0001u
#define WM_DESTROY      0x0002u
#define WM_CLOSE        0x0010u
#define WM_ENDSESSION   0x0016u
#define WM_SETFONT      0x0030u
#define WM_COMMAND      0x0111u
#define WM_TIMER        0x0113u
#define WM_VSCROLL      0x0115u
#define WM_LBUTTONUP    0x0202u
#define WM_LBUTTONDBLCLK 0x0203u
#define WM_RBUTTONUP    0x0205u
#define WM_HOTKEY       0x0312u
#define WM_APP          0x8000u

#define SB_LINEUP   0
#define SB_LINEDOWN 1
#define SB_PAGEUP   2
#define SB_PAGEDOWN 3
#define SB_VERT     1
#define SIF_RANGE   0x0001u
#define SIF_PAGE    0x0002u

#define WS_OVERLAPPED  0x00000000L
#define WS_POPUP       0x80000000L
#define WS_CHILD       0x40000000L
#define WS_VISIBLE     0x10000000L
#define WS_VSCROLL     0x00200000L
#define WS_CAPTION     0x00C00000L
#define WS_SYSMENU     0x00080000L
#define WS_MINIMIZEBOX 0x00020000L
#define WS_TABSTOP     0x00010000L
#define WS_EX_TRANSPARENT 0x00000020L
#define WS_EX_TOOLWINDOW  0x00000080L

#define BS_PUSHBUTTON    0x0000L
#define BS_DEFPUSHBUTTON 0x0001L
#define BS_AUTOCHECKBOX  0x0003L
#define BS_GROUPBOX      0x0007L
#define BS_TYPEMASK      0x000FL
#define BM_GETCHECK      0x00F0u
#define BM_SETCHECK      0x00F1u
#define BST_UNCHECKED    0
#define BST_CHECKED      1
#define BN_CLICKED       0

#define CBS_DROPDOWNLIST 0x0003L
#define CB_ADDSTRING     0x0143u
#define CB_GETCURSEL     0x0147u
#define CB_SETCURSEL     0x014Eu
#define CBN_SELCHANGE    1

#define SS_LEFT          0x0000L
#define SBS_VERT         0x0001L
#define SBS_SIZEBOX      0x0008L
#define SBS_SIZEGRIP     0x0010L

#define GW_HWNDNEXT 2
#define GWL_STYLE   (-16)
#define GWL_EXSTYLE (-20)
#define PM_NOREMOVE 0x0000u
#define SMTO_ABORTIFHUNG 0x0002u

#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define SM_MOUSEWHEELPRESENT 75

#define SPI_GETMOUSE 0x0003u
#define SPI_SETMOUSE 0x0004u
#define SPIF_UPDATEINIFILE 0x0001u
#define SPIF_SENDCHANGE    0x0002u

#define MOD_ALT     0x0001u
#define MOD_CONTROL 0x0002u
#define VK_UP       0x26u
#define VK_DOWN     0x28u

#define SW_SHOWNORMAL 1
#define SW_SHOW       5
#define SW_RESTORE    9

#define MF_STRING    0x0000u
#define MF_GRAYED    0x0001u
#define MF_CHECKED   0x0008u
#define MF_POPUP     0x0010u
#define MF_SEPARATOR 0x0800u
#define TPM_RIGHTBUTTON 0x0002u
#define TPM_RETURNCMD   0x0100u

#define IDOK     1
#define IDCANCEL 2
#define MB_OK    0x0000u
#define MB_ICONINFORMATION 0x0040u
#define COLOR_BTNFACE 15
#define DEFAULT_GUI_FONT 17
#define SYSTEM_FONT      13
#define IDC_ARROW ((LPCSTR)(UINT_PTR)32512u)

#define NIM_ADD    0u
#define NIM_MODIFY 1u
#define NIM_DELETE 2u
#define NIF_MESSAGE 0x0001u
#define NIF_ICON    0x0002u
#define NIF_TIP     0x0004u

typedef struct { LONG x; LONG y; } POINT;
typedef struct { LONG left; LONG top; LONG right; LONG bottom; } RECT;
typedef struct {
    UINT cbSize;
    UINT fMask;
    int  nMin;
    int  nMax;
    UINT nPage;
    int  nPos;
    int  nTrackPos;
} SCROLLINFO;

typedef struct {
    DWORD dwOSVersionInfoSize;
    DWORD dwMajorVersion;
    DWORD dwMinorVersion;
    DWORD dwBuildNumber;
    DWORD dwPlatformId;
    char  szCSDVersion[128];
} OSVERSIONINFOA;

typedef LRESULT (CALLBACK *WNDPROC)(HWND, UINT, WPARAM, LPARAM);

typedef struct {
    UINT      style;
    WNDPROC   lpfnWndProc;
    int       cbClsExtra;
    int       cbWndExtra;
    HINSTANCE hInstance;
    HICON     hIcon;
    HCURSOR   hCursor;
    HBRUSH    hbrBackground;
    LPCSTR    lpszMenuName;
    LPCSTR    lpszClassName;
} WNDCLASSA;

typedef struct {
    HWND   hwnd;
    UINT   message;
    WPARAM wParam;
    LPARAM lParam;
    DWORD  time;
    POINT  pt;
} MSG;

typedef struct {
    DWORD cbSize;
    HWND  hWnd;
    UINT  uID;
    UINT  uFlags;
    UINT  uCallbackMessage;
    HICON hIcon;
    char  szTip[64];
} NOTIFYICONDATAA;

/* Forward declarations for mocked Win32 APIs used by g9xscrl.c */
static BOOL CloseHandle(HANDLE h);
static HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, void *sa, DWORD disp, DWORD flags, HANDLE tmpl);
static HANDLE CreateMutexA(void *sa, BOOL owner, LPCSTR name);
static void __attribute__((noreturn)) ExitProcess(UINT code);
static LPCSTR GetCommandLineA(void);
static DWORD GetFileAttributesA(LPCSTR path);
static DWORD GetLastError(void);
static DWORD GetModuleFileNameA(HINSTANCE hi, char *buf, DWORD sz);
static HINSTANCE GetModuleHandleA(LPCSTR name);
static DWORD GetPrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR def, char *buf, DWORD sz, LPCSTR path);
static DWORD GetTickCount(void);
static BOOL GetVersionExA(OSVERSIONINFOA *osvi);
static UINT GetWindowsDirectoryA(char *buf, UINT sz);
static BOOL IsBadReadPtr(const void *p, UINT_PTR sz);
static BOOL WriteFile(HANDLE h, const void *buf, DWORD len, DWORD *written, void *ov);
static BOOL WritePrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR val, LPCSTR path);
static BOOL AdjustWindowRectEx(RECT *r, DWORD st, BOOL menu, DWORD ex);
static BOOL AppendMenuA(HMENU m, UINT fl, UINT_PTR id, LPCSTR text);
static BOOL ClientToScreen(HWND hw, POINT *pt);
static HICON CreateIcon(HINSTANCE hi, int w, int h, BYTE planes, BYTE bpp, const BYTE *andb, const BYTE *xorb);
static HMENU CreatePopupMenu(void);
static HWND CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR txt, DWORD st, int x, int y, int w, int h, HWND par, HMENU menu, HINSTANCE hi, void *param);
static LRESULT DefWindowProcA(HWND hw, UINT msg, WPARAM wp, LPARAM lp);
static BOOL DestroyIcon(HICON hi);
static BOOL DestroyMenu(HMENU m);
static BOOL DestroyWindow(HWND hw);
static LRESULT DispatchMessageA(const MSG *m);
static BOOL EnableWindow(HWND hw, BOOL en);
static HWND FindWindowA(LPCSTR cls, LPCSTR title);
static int GetClassNameA(HWND hw, char *buf, int maxc);
static BOOL GetClientRect(HWND hw, RECT *r);
static BOOL GetCursorPos(POINT *pt);
static HWND GetDlgItem(HWND parent, int id);
static BOOL GetMessageA(MSG *m, HWND hw, UINT lo, UINT hi);
static HWND GetParent(HWND hw);
static BOOL GetScrollInfo(HWND hw, int bar, SCROLLINFO *si);
static int GetSystemMetrics(int idx);
static HWND GetWindow(HWND hw, UINT cmd);
static LONG GetWindowLongA(HWND hw, int idx);
static BOOL GetWindowRect(HWND hw, RECT *r);
static BOOL IsDialogMessageA(HWND dlg, MSG *m);
static BOOL IsIconic(HWND hw);
static BOOL IsWindowEnabled(HWND hw);
static BOOL IsWindowVisible(HWND hw);
static BOOL KillTimer(HWND hw, UINT_PTR id);
static HCURSOR LoadCursorA(HINSTANCE hi, LPCSTR name);
static int MessageBoxA(HWND hw, LPCSTR text, LPCSTR cap, UINT type);
static BOOL PeekMessageA(MSG *m, HWND hw, UINT lo, UINT hi, UINT rm);
static BOOL PostMessageA(HWND hw, UINT msg, WPARAM wp, LPARAM lp);
static void PostQuitMessage(int code);
static WORD RegisterClassA(const WNDCLASSA *wc);
static BOOL RegisterHotKey(HWND hw, int id, UINT mod, UINT vk);
static UINT RegisterWindowMessageA(LPCSTR name);
static LRESULT SendMessageA(HWND hw, UINT msg, WPARAM wp, LPARAM lp);
static LRESULT SendMessageTimeoutA(HWND hw, UINT msg, WPARAM wp, LPARAM lp, UINT flags, UINT timeout, DWORD_PTR *res);
static HWND SetFocus(HWND hw);
static BOOL SetForegroundWindow(HWND hw);
static UINT_PTR SetTimer(HWND hw, UINT_PTR id, UINT ms, void *proc);
static BOOL SetWindowTextA(HWND hw, LPCSTR txt);
static BOOL ShowWindow(HWND hw, int cmd);
static BOOL SystemParametersInfoA(UINT act, UINT up, PVOID pv, UINT fwi);
static BOOL TrackPopupMenu(HMENU m, UINT fl, int x, int y, int rsv, HWND hw, const RECT *rc);
static BOOL TranslateMessage(const MSG *m);
static BOOL UnregisterHotKey(HWND hw, int id);
static BOOL UpdateWindow(HWND hw);
static HWND WindowFromPoint(POINT pt);
static void *GetStockObject(int id);
static BOOL Shell_NotifyIconA(DWORD msg, NOTIFYICONDATAA *nid);

/* Include the exact production source under test! */
#include "g9xscrl.c"

/* ------------------------------------------------------------------------- */
/* Simulated Win95 / Win98 SE / WinMe desktop environment                    */
/* ------------------------------------------------------------------------- */

typedef struct MockWnd {
    int   used;
    char  cls[64];
    char  text[512];
    DWORD style;
    DWORD exstyle;
    RECT  rect;
    int   visible;
    int   enabled;
    int   id;
    int   checked;
    int   cursel;
    int   item_count;
    int   scrollable;
    int   scroll_min, scroll_max;
    UINT  scroll_page;
    struct MockWnd *parent;
    struct MockWnd *next;
    WNDPROC wndproc;
} MockWnd;

typedef struct {
    HWND   target;
    UINT   cmd;
    LPARAM sb_lp;
} VScrollRec;

typedef struct {
    int  used;
    HWND hw;
    int  id;
    UINT mod;
    UINT vk;
} HotkeyRec;

typedef struct {
    char name[64];
    WNDPROC proc;
} WndClassRec;

typedef struct {
    /* OS identity */
    DWORD os_major, os_minor, os_build, os_platform;
    char  os_csd[32];
    int   allow_98_spi; /* 0 on Win95, 1 on Win98/Me */

    /* Paths */
    char  exe_path[260];
    char  win_dir[260];
    char  cmdline[512];

    /* Firmware G9TP shared memory */
    int       tp_readable;
    G9tpBlock tp_block;

    /* Native wheel simulation */
    int   sm_mousewheelpresent;
    int   intellipoint_active;
    int   shell_tray_present;

    /* SPI state + call counters */
    int   mouse_spi[3];
    UINT  mousespeed_98;
    UINT  wheel_lines;
    int   spi_setmouse_calls;
    int   spi_setmousespeed_calls;
    int   spi_setwheellines_calls;
    int   spi_forbidden_win95_calls;
    int   spi_update_inifile_calls;

    /* Process / mutex / timer / tray / hotkey tracking */
    DWORD last_error;
    DWORD tick;
    int   mutex_held;
    int   timer_active;
    UINT  timer_ms;
    int   tray_added;
    int   tray_add_calls;
    int   tray_mod_calls;
    int   tray_del_calls;
    char  tray_tip[64];
    int   tray_bad_cbsize;
    int   menu_next_choice;
    int   hotkey_fail_id;
    HotkeyRec hotkeys[16];
    int   ini_flushes;

    /* Windows */
    WndClassRec classes[16];
    int         class_count;
    MockWnd     wnds[64];
    MockWnd    *cursor_wnd;
    POINT       cursor_pt;
    MockWnd    *w_tray;
    MockWnd    *w_mousez;
    MockWnd    *w_notepad;
    MockWnd    *w_groupbox;
    MockWnd    *w_scrollbar;
    MockWnd    *w_sb_parent;
    MockWnd    *w_dialog;

    /* Scroll log */
    VScrollRec  scrolls[256];
    int         scroll_count;

    /* Registered messages */
    char  reg_msgs[16][64];
    int   reg_msg_count;

    /* Process lifecycle */
    jmp_buf exit_jmp;
    int     exited;
    UINT    exit_code;
    int     quit_posted;
    int     running_daemon_mode;
    void  (*on_message_loop_enter)(void);
} SimEnv;

static SimEnv g_env;

const volatile G9tpBlock *g9xscrl_host_tp_block(void) {
    return &g_env.tp_block;
}

static void SimResetScrollLog(void) { g_env.scroll_count = 0; }

static MockWnd *AllocWnd(const char *cls, DWORD style, DWORD exstyle, MockWnd *parent) {
    int i;
    for (i = 0; i < 64; i++) {
        if (!g_env.wnds[i].used) {
            MockWnd *w = &g_env.wnds[i];
            memset(w, 0, sizeof(*w));
            w->used = 1;
            snprintf(w->cls, sizeof(w->cls), "%s", cls);
            w->style = style;
            w->exstyle = exstyle;
            w->visible = (style & WS_VISIBLE) ? 1 : 0;
            w->enabled = 1;
            w->parent = parent;
            w->rect.left = 0; w->rect.top = 0; w->rect.right = 400; w->rect.bottom = 300;
            return w;
        }
    }
    return NULL;
}

static void SimSetupDesktopWindows(void) {
    g_env.w_tray = AllocWnd("Shell_TrayWnd", WS_POPUP | WS_VISIBLE, 0, NULL);
    g_env.w_mousez = AllocWnd("MouseZ", WS_POPUP, 0, NULL);
    snprintf(g_env.w_mousez->text, sizeof(g_env.w_mousez->text), "Magellan MSWHEEL");

    g_env.w_notepad = AllocWnd("Edit", WS_OVERLAPPED | WS_VISIBLE | WS_VSCROLL, 0, NULL);
    g_env.w_notepad->scrollable = 1;
    g_env.w_notepad->scroll_min = 0;
    g_env.w_notepad->scroll_max = 100;
    g_env.w_notepad->scroll_page = 20;

    g_env.w_groupbox = AllocWnd("Button", WS_CHILD | WS_VISIBLE | BS_GROUPBOX, 0, g_env.w_notepad);
    g_env.w_groupbox->next = g_env.w_notepad;

    g_env.w_sb_parent = AllocWnd("CustomView", WS_OVERLAPPED | WS_VISIBLE, 0, NULL);
    g_env.w_scrollbar = AllocWnd("ScrollBar", WS_CHILD | WS_VISIBLE | SBS_VERT, 0, g_env.w_sb_parent);

    g_env.w_dialog = AllocWnd("#32770", WS_OVERLAPPED | WS_VISIBLE, 0, NULL);

    g_env.cursor_wnd = g_env.w_notepad;
    g_env.cursor_pt.x = 50;
    g_env.cursor_pt.y = 50;
}

static void SimInitEnv(const char *root_dir, DWORD maj, DWORD min, DWORD bld, const char *csd, int allow98) {
    memset(&g_env, 0, sizeof(g_env));
    g_env.os_major = maj;
    g_env.os_minor = min;
    g_env.os_build = bld;
    g_env.os_platform = VER_PLATFORM_WIN32_WINDOWS;
    snprintf(g_env.os_csd, sizeof(g_env.os_csd), "%s", csd);
    g_env.allow_98_spi = allow98;

    snprintf(g_env.exe_path, sizeof(g_env.exe_path), "%s/g9x/G9XSCRL.EXE", root_dir);
    snprintf(g_env.win_dir, sizeof(g_env.win_dir), "%s/windows", root_dir);
    snprintf(g_env.cmdline, sizeof(g_env.cmdline), "\"%s\"", g_env.exe_path);

    g_env.tp_readable = 1;
    g_env.tp_block.magic = G9TP_MAGIC;
    g_env.tp_block.version = G9TP_VER;
    g_env.tp_block.size = G9TP_SIZE;
    g_env.tp_block.flags = G9TP_ENABLE;
    g_env.tp_block.counter = 100u;
    g_env.tp_block.reserved = 0u;

    g_env.shell_tray_present = 1;
    g_env.mouse_spi[0] = 6;
    g_env.mouse_spi[1] = 10;
    g_env.mouse_spi[2] = 1;
    g_env.mousespeed_98 = 10u;
    g_env.wheel_lines = 3u;
    g_env.tick = 1000u;

    SimSetupDesktopWindows();
}

/* Simple POSIX INI file parser/writer backing Win9x Get/WritePrivateProfileStringA */
static DWORD GetPrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR def, char *buf, DWORD sz, LPCSTR path) {
    FILE *f;
    char line[512];
    int in_sec = 0;
    size_t klen = strlen(key);
    snprintf(buf, sz, "%s", def ? def : "");
    f = fopen(path, "r");
    if (!f) return (DWORD)strlen(buf);
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        size_t l = strlen(p);
        while (l > 0 && (p[l - 1] == '\r' || p[l - 1] == '\n')) p[--l] = '\0';
        if (p[0] == '[') {
            char *end = strchr(p, ']');
            if (end) {
                *end = '\0';
                in_sec = (strcasecmp(p + 1, sec) == 0);
            }
            continue;
        }
        if (in_sec && strncasecmp(p, key, klen) == 0 && p[klen] == '=') {
            snprintf(buf, sz, "%s", p + klen + 1);
            break;
        }
    }
    fclose(f);
    return (DWORD)strlen(buf);
}

static BOOL WritePrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR val, LPCSTR path) {
    FILE *f;
    char keys[32][64];
    char vals[32][128];
    int count = 0, found = 0, i, in_sec = 0;
    char line[512];

    if (!sec && !key && !val) {
        g_env.ini_flushes++;
        return TRUE;
    }

    f = fopen(path, "r");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            char *p = line;
            size_t l = strlen(p);
            while (l > 0 && (p[l - 1] == '\r' || p[l - 1] == '\n')) p[--l] = '\0';
            if (p[0] == '[') {
                char *end = strchr(p, ']');
                if (end) { *end = '\0'; in_sec = (strcasecmp(p + 1, sec) == 0); }
                continue;
            }
            if (in_sec) {
                char *eq = strchr(p, '=');
                if (eq && count < 32) {
                    *eq = '\0';
                    snprintf(keys[count], sizeof(keys[count]), "%s", p);
                    snprintf(vals[count], sizeof(vals[count]), "%s", eq + 1);
                    count++;
                }
            }
        }
        fclose(f);
    }

    for (i = 0; i < count; i++) {
        if (strcasecmp(keys[i], key) == 0) {
            snprintf(vals[i], sizeof(vals[i]), "%s", val);
            found = 1;
            break;
        }
    }
    if (!found && count < 32) {
        snprintf(keys[count], sizeof(keys[count]), "%s", key);
        snprintf(vals[count], sizeof(vals[count]), "%s", val);
        count++;
    }

    f = fopen(path, "w");
    if (!f) return FALSE;
    fprintf(f, "[%s]\r\n", sec);
    for (i = 0; i < count; i++) {
        fprintf(f, "%s=%s\r\n", keys[i], vals[i]);
    }
    fclose(f);
    return TRUE;
}

/* Mocked Win32 API implementations */
static BOOL CloseHandle(HANDLE h) {
    if (h == (HANDLE)(uintptr_t)0xCAFE0001u) {
        g_env.mutex_held = 0;
        return TRUE;
    }
    if (h == (HANDLE)(uintptr_t)0xCAFE0002u) {
        return TRUE;
    }
    if (h && h != INVALID_HANDLE_VALUE) {
        fclose((FILE *)h);
    }
    return TRUE;
}

static HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, void *sa, DWORD disp, DWORD flags, HANDLE tmpl) {
    FILE *f;
    (void)access; (void)share; (void)sa; (void)disp; (void)flags; (void)tmpl;
    f = fopen(path, "wb");
    return f ? (HANDLE)f : INVALID_HANDLE_VALUE;
}

static BOOL WriteFile(HANDLE h, const void *buf, DWORD len, DWORD *written, void *ov) {
    size_t n;
    (void)ov;
    if (!h || h == INVALID_HANDLE_VALUE) return FALSE;
    n = fwrite(buf, 1, len, (FILE *)h);
    if (written) *written = (DWORD)n;
    return n == len;
}

static HANDLE CreateMutexA(void *sa, BOOL owner, LPCSTR name) {
    (void)sa; (void)owner; (void)name;
    if (g_env.mutex_held) {
        g_env.last_error = ERROR_ALREADY_EXISTS;
        return (HANDLE)(uintptr_t)0xCAFE0002u;
    }
    g_env.mutex_held = 1;
    g_env.last_error = 0u;
    return (HANDLE)(uintptr_t)0xCAFE0001u;
}

static void __attribute__((noreturn)) ExitProcess(UINT code) {
    g_env.exited = 1;
    g_env.exit_code = code;
    longjmp(g_env.exit_jmp, 1);
}

static LPCSTR GetCommandLineA(void) { return g_env.cmdline; }

static DWORD GetFileAttributesA(LPCSTR path) {
    struct stat st;
    DWORD attr = FILE_ATTRIBUTE_NORMAL;
    if (stat(path, &st) != 0) return INVALID_FILE_ATTRIBUTES;
    if (S_ISDIR(st.st_mode)) attr |= FILE_ATTRIBUTE_DIRECTORY;
    if ((st.st_mode & 0222) == 0) attr |= FILE_ATTRIBUTE_READONLY;
    return attr;
}

static DWORD GetLastError(void) { return g_env.last_error; }

static DWORD GetModuleFileNameA(HINSTANCE hi, char *buf, DWORD sz) {
    (void)hi;
    snprintf(buf, sz, "%s", g_env.exe_path);
    return (DWORD)strlen(buf);
}

static HINSTANCE GetModuleHandleA(LPCSTR name) {
    (void)name;
    return (HINSTANCE)(uintptr_t)0x00400000u;
}

static DWORD GetTickCount(void) { g_env.tick += 50u; return g_env.tick; }

static BOOL GetVersionExA(OSVERSIONINFOA *osvi) {
    osvi->dwMajorVersion = g_env.os_major;
    osvi->dwMinorVersion = g_env.os_minor;
    osvi->dwBuildNumber = g_env.os_build;
    osvi->dwPlatformId = g_env.os_platform;
    snprintf(osvi->szCSDVersion, sizeof(osvi->szCSDVersion), "%s", g_env.os_csd);
    return TRUE;
}

static UINT GetWindowsDirectoryA(char *buf, UINT sz) {
    snprintf(buf, sz, "%s", g_env.win_dir);
    return (UINT)strlen(buf);
}

static BOOL IsBadReadPtr(const void *p, UINT_PTR sz) {
    (void)p; (void)sz;
    return g_env.tp_readable ? FALSE : TRUE;
}

static BOOL AdjustWindowRectEx(RECT *r, DWORD st, BOOL menu, DWORD ex) {
    (void)st; (void)menu; (void)ex;
    r->right += 10; r->bottom += 30;
    return TRUE;
}

static BOOL AppendMenuA(HMENU m, UINT fl, UINT_PTR id, LPCSTR text) {
    (void)m; (void)fl; (void)id; (void)text;
    return TRUE;
}

static BOOL ClientToScreen(HWND hw, POINT *pt) {
    MockWnd *w = (MockWnd *)hw;
    if (!w) return FALSE;
    pt->x += w->rect.left;
    pt->y += w->rect.top;
    return TRUE;
}

static HICON CreateIcon(HINSTANCE hi, int w, int h, BYTE planes, BYTE bpp, const BYTE *andb, const BYTE *xorb) {
    static uintptr_t next_id = 0x100u;
    (void)hi; (void)w; (void)h; (void)planes; (void)bpp; (void)andb; (void)xorb;
    return (HICON)(++next_id);
}

static HMENU CreatePopupMenu(void) { return (HMENU)(uintptr_t)0x200u; }

static WNDPROC LookupClassProc(const char *cls) {
    int i;
    for (i = 0; i < g_env.class_count; i++) {
        if (strcasecmp(g_env.classes[i].name, cls) == 0) return g_env.classes[i].proc;
    }
    return NULL;
}

static HWND CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR txt, DWORD st, int x, int y, int w, int h, HWND par, HMENU menu, HINSTANCE hi, void *param) {
    MockWnd *mw;
    (void)hi; (void)param;
    mw = AllocWnd(cls, st, ex, (MockWnd *)par);
    if (!mw) return NULL;
    if (txt) snprintf(mw->text, sizeof(mw->text), "%s", txt);
    mw->rect.left = x; mw->rect.top = y; mw->rect.right = x + w; mw->rect.bottom = y + h;
    mw->id = (int)(uintptr_t)menu;
    mw->wndproc = LookupClassProc(cls);
    if (mw->wndproc) {
        (void)mw->wndproc((HWND)mw, WM_CREATE, 0u, 0);
    }
    return (HWND)mw;
}

static LRESULT DefWindowProcA(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
    (void)hw; (void)msg; (void)wp; (void)lp;
    return 0;
}

static BOOL DestroyIcon(HICON hi) { (void)hi; return TRUE; }
static BOOL DestroyMenu(HMENU m) { (void)m; return TRUE; }

static BOOL DestroyWindow(HWND hw) {
    MockWnd *w = (MockWnd *)hw;
    int i;
    if (!w || !w->used) return FALSE;
    if (w->wndproc) (void)w->wndproc(hw, WM_DESTROY, 0u, 0);
    for (i = 0; i < 64; i++) {
        if (g_env.wnds[i].used && g_env.wnds[i].parent == w) {
            g_env.wnds[i].used = 0;
        }
    }
    w->used = 0;
    return TRUE;
}

static LRESULT DispatchMessageA(const MSG *m) {
    MockWnd *w = (MockWnd *)m->hwnd;
    if (w && w->used && w->wndproc) {
        return w->wndproc(m->hwnd, m->message, m->wParam, m->lParam);
    }
    return 0;
}

static BOOL EnableWindow(HWND hw, BOOL en) {
    MockWnd *w = (MockWnd *)hw;
    if (!w) return FALSE;
    w->enabled = en ? 1 : 0;
    return TRUE;
}

static HWND FindWindowA(LPCSTR cls, LPCSTR title) {
    int i;
    if (cls && strcasecmp(cls, "Shell_TrayWnd") == 0) {
        return g_env.shell_tray_present ? (HWND)g_env.w_tray : NULL;
    }
    if (cls && strcasecmp(cls, "MouseZ") == 0) {
        return g_env.intellipoint_active ? (HWND)g_env.w_mousez : NULL;
    }
    for (i = 0; i < 64; i++) {
        if (!g_env.wnds[i].used) continue;
        if (g_env.wnds[i].parent != NULL) continue;
        if (cls && strcasecmp(g_env.wnds[i].cls, cls) != 0) continue;
        if (title && strcasecmp(g_env.wnds[i].text, title) != 0) continue;
        return (HWND)&g_env.wnds[i];
    }
    return NULL;
}

static int GetClassNameA(HWND hw, char *buf, int maxc) {
    MockWnd *w = (MockWnd *)hw;
    if (!w || maxc <= 0) return 0;
    snprintf(buf, (size_t)maxc, "%s", w->cls);
    return (int)strlen(buf);
}

static BOOL GetClientRect(HWND hw, RECT *r) {
    MockWnd *w = (MockWnd *)hw;
    if (!w) return FALSE;
    r->left = 0; r->top = 0;
    r->right = w->rect.right - w->rect.left;
    r->bottom = w->rect.bottom - w->rect.top;
    return TRUE;
}

static BOOL GetCursorPos(POINT *pt) { *pt = g_env.cursor_pt; return TRUE; }

static HWND GetDlgItem(HWND parent, int id) {
    int i;
    for (i = 0; i < 64; i++) {
        if (g_env.wnds[i].used && g_env.wnds[i].parent == (MockWnd *)parent && g_env.wnds[i].id == id) {
            return (HWND)&g_env.wnds[i];
        }
    }
    return NULL;
}

static BOOL GetMessageA(MSG *m, HWND hw, UINT lo, UINT hi) {
    (void)m; (void)hw; (void)lo; (void)hi;
    if (g_env.on_message_loop_enter && !g_env.quit_posted) {
        void (*cb)(void) = g_env.on_message_loop_enter;
        g_env.on_message_loop_enter = NULL;
        cb();
    }
    return FALSE;
}

static HWND GetParent(HWND hw) {
    MockWnd *w = (MockWnd *)hw;
    return w ? (HWND)w->parent : NULL;
}

static BOOL GetScrollInfo(HWND hw, int bar, SCROLLINFO *si) {
    MockWnd *w = (MockWnd *)hw;
    (void)bar;
    if (!w || !w->scrollable) return FALSE;
    si->nMin = w->scroll_min;
    si->nMax = w->scroll_max;
    si->nPage = w->scroll_page;
    return TRUE;
}

static int GetSystemMetrics(int idx) {
    if (idx == SM_CXSCREEN) return 640;
    if (idx == SM_CYSCREEN) return 480;
    if (idx == SM_MOUSEWHEELPRESENT) {
        if (!g_env.allow_98_spi) g_env.spi_forbidden_win95_calls++;
        return g_env.sm_mousewheelpresent;
    }
    return 0;
}

static HWND GetWindow(HWND hw, UINT cmd) {
    MockWnd *w = (MockWnd *)hw;
    (void)cmd;
    return w ? (HWND)w->next : NULL;
}

static LONG GetWindowLongA(HWND hw, int idx) {
    MockWnd *w = (MockWnd *)hw;
    if (!w) return 0L;
    if (idx == GWL_STYLE) return (LONG)w->style;
    if (idx == GWL_EXSTYLE) return (LONG)w->exstyle;
    return 0L;
}

static BOOL GetWindowRect(HWND hw, RECT *r) {
    MockWnd *w = (MockWnd *)hw;
    if (!w) return FALSE;
    *r = w->rect;
    return TRUE;
}

static BOOL IsDialogMessageA(HWND dlg, MSG *m) { (void)dlg; (void)m; return FALSE; }
static BOOL IsIconic(HWND hw) { (void)hw; return FALSE; }
static BOOL IsWindowEnabled(HWND hw) { MockWnd *w = (MockWnd *)hw; return w && w->used && w->enabled; }
static BOOL IsWindowVisible(HWND hw) { MockWnd *w = (MockWnd *)hw; return w && w->used && w->visible; }

static BOOL KillTimer(HWND hw, UINT_PTR id) {
    (void)hw;
    if (id == TIMER_ID) g_env.timer_active = 0;
    return TRUE;
}

static HCURSOR LoadCursorA(HINSTANCE hi, LPCSTR name) { (void)hi; (void)name; return (HCURSOR)(uintptr_t)1u; }
static int MessageBoxA(HWND hw, LPCSTR text, LPCSTR cap, UINT type) { (void)hw; (void)text; (void)cap; (void)type; return IDOK; }
static BOOL PeekMessageA(MSG *m, HWND hw, UINT lo, UINT hi, UINT rm) { (void)m; (void)hw; (void)lo; (void)hi; (void)rm; return FALSE; }
static BOOL PostMessageA(HWND hw, UINT msg, WPARAM wp, LPARAM lp) { (void)hw; (void)msg; (void)wp; (void)lp; return TRUE; }
static void PostQuitMessage(int code) { (void)code; g_env.quit_posted = 1; }

static WORD RegisterClassA(const WNDCLASSA *wc) {
    int i;
    for (i = 0; i < g_env.class_count; i++) {
        if (strcasecmp(g_env.classes[i].name, wc->lpszClassName) == 0) {
            g_env.classes[i].proc = wc->lpfnWndProc;
            return (WORD)(i + 1);
        }
    }
    if (g_env.class_count < 16) {
        snprintf(g_env.classes[g_env.class_count].name, 64, "%s", wc->lpszClassName);
        g_env.classes[g_env.class_count].proc = wc->lpfnWndProc;
        g_env.class_count++;
        return (WORD)g_env.class_count;
    }
    return 0u;
}

static BOOL RegisterHotKey(HWND hw, int id, UINT mod, UINT vk) {
    int i;
    if (g_env.hotkey_fail_id == id) return FALSE;
    for (i = 0; i < 16; i++) {
        if (!g_env.hotkeys[i].used) {
            g_env.hotkeys[i].used = 1;
            g_env.hotkeys[i].hw = hw;
            g_env.hotkeys[i].id = id;
            g_env.hotkeys[i].mod = mod;
            g_env.hotkeys[i].vk = vk;
            return TRUE;
        }
    }
    return FALSE;
}

static BOOL UnregisterHotKey(HWND hw, int id) {
    int i;
    for (i = 0; i < 16; i++) {
        if (g_env.hotkeys[i].used && g_env.hotkeys[i].hw == hw && g_env.hotkeys[i].id == id) {
            g_env.hotkeys[i].used = 0;
            return TRUE;
        }
    }
    return FALSE;
}

static UINT RegisterWindowMessageA(LPCSTR name) {
    int i;
    for (i = 0; i < g_env.reg_msg_count; i++) {
        if (strcmp(g_env.reg_msgs[i], name) == 0) return (UINT)(0xC000u + (UINT)i);
    }
    if (g_env.reg_msg_count < 16) {
        snprintf(g_env.reg_msgs[g_env.reg_msg_count], 64, "%s", name);
        return (UINT)(0xC000u + (UINT)(g_env.reg_msg_count++));
    }
    return 0u;
}

static LRESULT SendMessageA(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
    MockWnd *w = (MockWnd *)hw;
    if (!w || !w->used) return 0;
    if (msg == CB_ADDSTRING) { return (LRESULT)(w->item_count++); }
    if (msg == CB_SETCURSEL) { w->cursel = (int)wp; return (LRESULT)w->cursel; }
    if (msg == CB_GETCURSEL) { return (LRESULT)w->cursel; }
    if (msg == BM_SETCHECK) { w->checked = (int)wp; return 0; }
    if (msg == BM_GETCHECK) { return (LRESULT)w->checked; }
    if (w->wndproc) return w->wndproc(hw, msg, wp, lp);
    return 0;
}

static LRESULT SendMessageTimeoutA(HWND hw, UINT msg, WPARAM wp, LPARAM lp, UINT flags, UINT timeout, DWORD_PTR *res) {
    MockWnd *w = (MockWnd *)hw;
    (void)flags; (void)timeout;
    if (!w || !w->used) return 0;
    if (w == g_env.w_mousez && msg == g_msh_msg) {
        if (res) *res = g_env.intellipoint_active ? 1u : 0u;
        return 1;
    }
    if (msg == WM_VSCROLL) {
        if (g_env.scroll_count < 256) {
            g_env.scrolls[g_env.scroll_count].target = hw;
            g_env.scrolls[g_env.scroll_count].cmd = LOWORD(wp);
            g_env.scrolls[g_env.scroll_count].sb_lp = lp;
            g_env.scroll_count++;
        }
        if (res) *res = 0u;
        return 1;
    }
    if (w->wndproc) {
        LRESULT r = w->wndproc(hw, msg, wp, lp);
        if (res) *res = (DWORD_PTR)r;
        return 1;
    }
    return 1;
}

static HWND SetFocus(HWND hw) { return hw; }
static BOOL SetForegroundWindow(HWND hw) { (void)hw; return TRUE; }

static UINT_PTR SetTimer(HWND hw, UINT_PTR id, UINT ms, void *proc) {
    (void)hw; (void)proc;
    if (id == TIMER_ID) {
        g_env.timer_active = 1;
        g_env.timer_ms = ms;
    }
    return id;
}

static BOOL SetWindowTextA(HWND hw, LPCSTR txt) {
    MockWnd *w = (MockWnd *)hw;
    if (!w) return FALSE;
    snprintf(w->text, sizeof(w->text), "%s", txt ? txt : "");
    return TRUE;
}

static BOOL ShowWindow(HWND hw, int cmd) {
    MockWnd *w = (MockWnd *)hw;
    (void)cmd;
    if (!w) return FALSE;
    w->visible = 1;
    return TRUE;
}

static BOOL SystemParametersInfoA(UINT act, UINT up, PVOID pv, UINT fwi) {
    if ((fwi & SPIF_UPDATEINIFILE) != 0u) g_env.spi_update_inifile_calls++;
    if (act == SPI_GETMOUSE) {
        int *p = (int *)pv;
        p[0] = g_env.mouse_spi[0];
        p[1] = g_env.mouse_spi[1];
        p[2] = g_env.mouse_spi[2];
        return TRUE;
    }
    if (act == SPI_SETMOUSE) {
        int *p = (int *)pv;
        g_env.mouse_spi[0] = p[0];
        g_env.mouse_spi[1] = p[1];
        g_env.mouse_spi[2] = p[2];
        g_env.spi_setmouse_calls++;
        return TRUE;
    }
    if (act == SPI_GETMOUSESPEED) {
        if (!g_env.allow_98_spi) { g_env.spi_forbidden_win95_calls++; return FALSE; }
        *(UINT *)pv = g_env.mousespeed_98;
        return TRUE;
    }
    if (act == SPI_SETMOUSESPEED) {
        if (!g_env.allow_98_spi) { g_env.spi_forbidden_win95_calls++; return FALSE; }
        g_env.mousespeed_98 = (UINT)(UINT_PTR)pv;
        g_env.spi_setmousespeed_calls++;
        return TRUE;
    }
    if (act == SPI_GETWHEELSCROLLLINES) {
        if (!g_env.allow_98_spi) { g_env.spi_forbidden_win95_calls++; return FALSE; }
        *(UINT *)pv = g_env.wheel_lines;
        return TRUE;
    }
    if (act == SPI_SETWHEELSCROLLLINES) {
        if (!g_env.allow_98_spi) { g_env.spi_forbidden_win95_calls++; return FALSE; }
        g_env.wheel_lines = up;
        g_env.spi_setwheellines_calls++;
        return TRUE;
    }
    return FALSE;
}

static BOOL TrackPopupMenu(HMENU m, UINT fl, int x, int y, int rsv, HWND hw, const RECT *rc) {
    int c = g_env.menu_next_choice;
    (void)m; (void)fl; (void)x; (void)y; (void)rsv; (void)hw; (void)rc;
    g_env.menu_next_choice = 0;
    return c;
}

static BOOL TranslateMessage(const MSG *m) { (void)m; return TRUE; }
static BOOL UpdateWindow(HWND hw) { (void)hw; return TRUE; }
static HWND WindowFromPoint(POINT pt) { (void)pt; return (HWND)g_env.cursor_wnd; }
static void *GetStockObject(int id) { (void)id; return (void *)(uintptr_t)0x300u; }

static BOOL Shell_NotifyIconA(DWORD msg, NOTIFYICONDATAA *nid) {
    if (!g_env.shell_tray_present) return FALSE;
    if (nid->cbSize != NID_WIN95_SIZE) g_env.tray_bad_cbsize++;
    if (msg == NIM_ADD) {
        g_env.tray_added = 1;
        g_env.tray_add_calls++;
        snprintf(g_env.tray_tip, sizeof(g_env.tray_tip), "%s", nid->szTip);
        return TRUE;
    }
    if (msg == NIM_MODIFY) {
        if (!g_env.tray_added) return FALSE;
        g_env.tray_mod_calls++;
        snprintf(g_env.tray_tip, sizeof(g_env.tray_tip), "%s", nid->szTip);
        return TRUE;
    }
    if (msg == NIM_DELETE) {
        g_env.tray_added = 0;
        g_env.tray_del_calls++;
        return TRUE;
    }
    return FALSE;
}

/* ------------------------------------------------------------------------- */
/* Test harness helpers                                                      */
/* ------------------------------------------------------------------------- */

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, msg) do { \
    g_checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); \
        g_failures++; \
    } \
} while (0)

static UINT RunProcess(const char *args, void (*on_loop)(void)) {
    jmp_buf saved_jmp;
    int saved_exited = g_env.exited;
    UINT saved_code = g_env.exit_code;
    UINT rc;

    memcpy(&saved_jmp, &g_env.exit_jmp, sizeof(saved_jmp));
    if (args && args[0] != '\0') {
        snprintf(g_env.cmdline, sizeof(g_env.cmdline), "\"%s\" %s", g_env.exe_path, args);
    } else {
        snprintf(g_env.cmdline, sizeof(g_env.cmdline), "\"%s\"", g_env.exe_path);
    }
    g_env.exited = 0;
    g_env.exit_code = 99u;
    g_env.quit_posted = 0;
    g_env.on_message_loop_enter = on_loop;
    if (setjmp(g_env.exit_jmp) == 0) {
        WinMainCRTStartup();
    }
    rc = g_env.exit_code;
    memcpy(&g_env.exit_jmp, &saved_jmp, sizeof(saved_jmp));
    g_env.exited = saved_exited;
    g_env.exit_code = saved_code;
    return rc;
}

/* Save/restore resident daemon globals while executing a second CLI process! */
typedef struct {
    HWND h, ui;
    DWORD last;
    WORD flags;
    UINT msh, tb, show, reload, ex;
    int csm, i98, armed, idle, busy, rem, nw, ho, sync, end;
    DWORD omaj, omin, obld;
    const char *oed;
    TrackpadConfig cfg;
    char p1[MAX_PATH_BUF], p2[MAX_PATH_BUF], pa[MAX_PATH_BUF];
    int cini, sfail, po, hom, om[3], hms, wo, hwl;
    UINT oms, owl;
    NOTIFYICONDATAA tr;
    HICON ia, ip;
    int tp, tim, hkr, hko;
    char ttip[64];
    DWORD ltt;
} DaemonSnap;

static void SaveDaemon(DaemonSnap *s) {
    s->h = g_hwnd; s->ui = g_ui_hwnd; s->last = g_last; s->flags = g_flags;
    s->msh = g_msh_msg; s->tb = g_msg_taskbar; s->show = g_msg_show_ui;
    s->reload = g_msg_reload; s->ex = g_msg_exit;
    s->csm = g_check_sm_wheel; s->i98 = g_is_98_or_me; s->armed = g_armed;
    s->idle = g_idle; s->busy = g_busy; s->rem = g_scroll_rem;
    s->nw = g_native_wheel_last; s->ho = g_header_ok_last;
    s->sync = g_ui_syncing; s->end = g_ending_session;
    s->omaj = g_os_major; s->omin = g_os_minor; s->obld = g_os_build; s->oed = g_os_edition;
    s->cfg = g_cfg;
    memcpy(s->p1, g_ini_primary, sizeof(s->p1));
    memcpy(s->p2, g_ini_fallback, sizeof(s->p2));
    memcpy(s->pa, g_ini_active, sizeof(s->pa));
    s->cini = g_custom_ini; s->sfail = g_save_failed;
    s->po = g_ptr_overridden; s->hom = g_has_orig_mouse;
    memcpy(s->om, g_orig_mouse, sizeof(s->om));
    s->hms = g_has_mousespeed; s->oms = g_orig_mousespeed;
    s->wo = g_wheel_overridden; s->hwl = g_has_wheel_lines; s->owl = g_orig_wheel_lines;
    s->tr = g_tray; s->ia = g_icon_active; s->ip = g_icon_paused;
    s->tp = g_tray_present; s->tim = g_tray_icon_mode;
    memcpy(s->ttip, g_tray_tip, sizeof(s->ttip));
    s->ltt = g_last_tray_try; s->hkr = g_hotkeys_registered; s->hko = g_hotkeys_ok;
}

static void RestoreDaemon(const DaemonSnap *s) {
    g_hwnd = s->h; g_ui_hwnd = s->ui; g_last = s->last; g_flags = s->flags;
    g_msh_msg = s->msh; g_msg_taskbar = s->tb; g_msg_show_ui = s->show;
    g_msg_reload = s->reload; g_msg_exit = s->ex;
    g_check_sm_wheel = s->csm; g_is_98_or_me = s->i98; g_armed = s->armed;
    g_idle = s->idle; g_busy = s->busy; g_scroll_rem = s->rem;
    g_native_wheel_last = s->nw; g_header_ok_last = s->ho;
    g_ui_syncing = s->sync; g_ending_session = s->end;
    g_os_major = s->omaj; g_os_minor = s->omin; g_os_build = s->obld; g_os_edition = s->oed;
    g_cfg = s->cfg;
    memcpy(g_ini_primary, s->p1, sizeof(g_ini_primary));
    memcpy(g_ini_fallback, s->p2, sizeof(g_ini_fallback));
    memcpy(g_ini_active, s->pa, sizeof(g_ini_active));
    g_custom_ini = s->cini; g_save_failed = s->sfail;
    g_ptr_overridden = s->po; g_has_orig_mouse = s->hom;
    memcpy(g_orig_mouse, s->om, sizeof(g_orig_mouse));
    g_has_mousespeed = s->hms; g_orig_mousespeed = s->oms;
    g_wheel_overridden = s->wo; g_has_wheel_lines = s->hwl; g_orig_wheel_lines = s->owl;
    g_tray = s->tr; g_icon_active = s->ia; g_icon_paused = s->ip;
    g_tray_present = s->tp; g_tray_icon_mode = s->tim;
    memcpy(g_tray_tip, s->ttip, sizeof(g_tray_tip));
    g_last_tray_try = s->ltt; g_hotkeys_registered = s->hkr; g_hotkeys_ok = s->hko;
}

/* Simulate launching a child/second G9XSCRL.EXE process while daemon is live. */
static UINT RunSecondProcessWhileDaemonAlive(const char *args) {
    DaemonSnap snap;
    int had_mutex = g_env.mutex_held;
    UINT rc;
    int ipc_kind = 0;

    SaveDaemon(&snap);
    /* Temporarily inspect if child sends reload/show/exit to daemon; restore
     * daemon state around IPC dispatch cleanly by running CLI then re-invoking
     * the exact IPC message on restored daemon globals. */
    if (args && strstr(args, "/exit")) ipc_kind = 3;
    else if (args && (strstr(args, "/ptr:") || strstr(args, "/scroll:") ||
                      strstr(args, "/dir:") || strstr(args, "/enable:") ||
                      strstr(args, "/hotkeys:") || strstr(args, "/reset"))) ipc_kind = 2;
    else if (args && strstr(args, "/settings")) ipc_kind = 1;

    /* Temporarily detach daemon wndproc during child IPC so child doesn't stomp
     * daemon globals, then deliver the exact IPC message directly on daemon! */
    ((MockWnd *)snap.h)->wndproc = NULL;
    rc = RunProcess(args, NULL);
    ((MockWnd *)snap.h)->wndproc = WndProc;
    g_env.mutex_held = had_mutex;
    RestoreDaemon(&snap);

    if (rc == 0u && ipc_kind == 1) {
        (void)WndProc(g_hwnd, g_msg_show_ui, 0u, 0);
    } else if (rc == 0u && ipc_kind == 2) {
        (void)WndProc(g_hwnd, g_msg_reload, 0u, 0);
    } else if (rc == 0u && ipc_kind == 3) {
        (void)WndProc(g_hwnd, g_msg_exit, 0u, 0);
    }
    return rc;
}

static void FirePollTimer(void) {
    (void)WndProc(g_hwnd, WM_TIMER, TIMER_ID, 0);
}

static int FileContains(const char *path, const char *needle) {
    FILE *f = fopen(path, "rb");
    char buf[4096];
    size_t n;
    if (!f) return 0;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    return strstr(buf, needle) != NULL;
}

static int CountRegisteredHotkeys(void) {
    int i, n = 0;
    for (i = 0; i < 16; i++) if (g_env.hotkeys[i].used) n++;
    return n;
}

/* ------------------------------------------------------------------------- */
/* E2E Scenario Callbacks                                                    */
/* ------------------------------------------------------------------------- */

static char g_root[256];
static char g_status_path[320];

static void Scen1_Win95DefaultAndFallback(void) {
    UINT rc;
    /* 1. Fresh default startup invariants */
    CHECK(g_hwnd != NULL, "Win95: main hidden window created");
    CHECK(FindWindowA("Glass9xTrackpadScroll", NULL) == g_hwnd, "Win95: G9START class visible");
    CHECK(!IsWindowVisible(g_hwnd), "Win95: main window stays hidden");
    CHECK(g_ui_hwnd == NULL, "Win95: settings UI stays closed on bare startup");
    CHECK(g_env.spi_setmouse_calls == 0, "Win95: default pointer speed untouched (0 SPI_SETMOUSE)");
    CHECK(g_env.spi_forbidden_win95_calls == 0, "Win95: zero 98+ SPI/SM calls");
    CHECK(g_env.spi_update_inifile_calls == 0, "Win95: never clobbers Windows INI");
    CHECK(!FileExistsA(g_ini_primary), "Win95: zero INI writes on unconfigured boot");
    CHECK(g_env.timer_active && g_env.timer_ms == POLL_MS, "Win95: active 40ms cadence");
    CHECK(g_env.tray_added && g_env.tray_bad_cbsize == 0, "Win95: tray icon added with Win95 88-byte cbSize");
    CHECK(CountRegisteredHotkeys() == HK_TOTAL, "Win95: all 7 default hotkeys registered");

    /* 2. Duplicate bare launch must exit 0 quietly without doubling scroll */
    rc = RunSecondProcessWhileDaemonAlive("");
    CHECK(rc == 0u, "Win95: duplicate bare launch exits 0");
    CHECK(g_ui_hwnd == NULL, "Win95: duplicate bare launch does not pop settings UI");

    /* 3. Default 1x natural two-finger scroll over Notepad */
    SimResetScrollLog();
    g_env.tp_block.counter += 3u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 3, "Win95: +3 ticks sends 3 WM_VSCROLL");
    CHECK(g_env.scrolls[0].target == (HWND)g_env.w_notepad && g_env.scrolls[0].cmd == SB_LINEDOWN,
          "Win95: natural +3 sends SB_LINEDOWN to Notepad");

    SimResetScrollLog();
    g_env.tp_block.counter -= 2u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 2 && g_env.scrolls[0].cmd == SB_LINEUP,
          "Win95: natural -2 sends 2 SB_LINEUP");

    /* 4. Transparent groupbox, child vertical ScrollBar, and non-scrollable dialog */
    SimResetScrollLog();
    g_env.cursor_wnd = g_env.w_groupbox;
    g_env.tp_block.counter += 1u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 1 && g_env.scrolls[0].target == (HWND)g_env.w_notepad,
          "Win95: scrolls Notepad behind transparent GroupBox");

    SimResetScrollLog();
    g_env.cursor_wnd = g_env.w_scrollbar;
    g_env.tp_block.counter += 1u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 1 && g_env.scrolls[0].target == (HWND)g_env.w_sb_parent &&
          g_env.scrolls[0].sb_lp == (LPARAM)g_env.w_scrollbar,
          "Win95: vertical child ScrollBar targets parent with scrollbar lParam");

    SimResetScrollLog();
    g_env.cursor_wnd = g_env.w_dialog;
    g_env.tp_block.counter += 2u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 0, "Win95: non-scrollable dialog receives 0 WM_VSCROLL");
    g_env.cursor_wnd = g_env.w_notepad;

    /* 5. IntelliPoint MouseZ suppression + no stale delta replay */
    SimResetScrollLog();
    g_env.intellipoint_active = 1;
    g_env.tp_block.counter += 5u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 0 && g_env.timer_ms == IDLE_POLL_MS,
          "Win95: IntelliPoint MouseZ suppresses fallback and enters 500ms idle");
    g_env.tp_block.counter += 4u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 0, "Win95: IntelliPoint keeps sending 0 WM_VSCROLL");

    g_env.intellipoint_active = 0;
    g_env.tp_block.counter += 3u;
    FirePollTimer(); /* Re-arms on fresh baseline; must NOT replay old 3 ticks! */
    CHECK(g_env.scroll_count == 0 && g_env.timer_ms == POLL_MS,
          "Win95: disarm/rearm drops stale delta across IntelliPoint transition");
    g_env.tp_block.counter += 2u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 2, "Win95: active fallback resumes cleanly after baseline");

    /* 6. UI, hotkeys, tray menu, live SPI_SETMOUSE, INI persistence */
    (void)WndProc(g_hwnd, WM_TRAY_ICON, 1u, WM_LBUTTONUP);
    CHECK(g_ui_hwnd != NULL, "Win95: tray left-click opens Settings UI");
    CHECK(((MockWnd *)GetDlgItem(g_ui_hwnd, IDC_PTR_COMBO))->cursel == PTR_DEFAULT,
          "Win95: UI pointer combo initialized to Default");

    /* Select Slow pointer via Settings UI combo */
    {
        HWND cb = GetDlgItem(g_ui_hwnd, IDC_PTR_COMBO);
        ((MockWnd *)cb)->cursel = PTR_SLOW;
        (void)UiWndProc(g_ui_hwnd, WM_COMMAND, MAKEWPARAM(IDC_PTR_COMBO, CBN_SELCHANGE), (LPARAM)cb);
    }
    CHECK(g_env.mouse_spi[0] == 0 && g_env.mouse_spi[1] == 0 && g_env.mouse_spi[2] == 0,
          "Win95: UI Slow sets SPI_SETMOUSE {0,0,0}");
    CHECK(g_env.spi_update_inifile_calls == 0, "Win95: SPI_SETMOUSE omits SPIF_UPDATEINIFILE");
    CHECK(FileExistsA(g_ini_primary) && FileContains(g_ini_primary, "PointerSpeed=slow"),
          "Win95: G9XSCRL.INI persisted PointerSpeed=slow");
    CHECK(g_env.ini_flushes >= 1, "Win95: INI cache flushed to disk");

    /* Hotkey Ctrl+Alt+= twice: Slow -> Gentle -> Default (restores boot {6,10,1}) */
    (void)WndProc(g_hwnd, WM_HOTKEY, HK_PTR_FASTER, 0);
    CHECK(g_cfg.ptr_speed == PTR_GENTLE && g_env.mouse_spi[0] == 10 && g_env.mouse_spi[2] == 1,
          "Win95: hotkey Ctrl+Alt+= steps to Gentle {10,0,1}");
    (void)WndProc(g_hwnd, WM_HOTKEY, HK_PTR_FASTER, 0);
    CHECK(g_cfg.ptr_speed == PTR_DEFAULT &&
          g_env.mouse_spi[0] == 6 && g_env.mouse_spi[1] == 10 && g_env.mouse_spi[2] == 1,
          "Win95: stepping back to Default restores exact boot {6,10,1}");

    /* Step to Fast, Scroll Medium (2x), Direction Classic via hotkeys */
    (void)WndProc(g_hwnd, WM_HOTKEY, HK_PTR_FASTER, 0);
    (void)WndProc(g_hwnd, WM_HOTKEY, HK_SCRL_FASTER, 0);
    (void)WndProc(g_hwnd, WM_HOTKEY, HK_TOGGLE_DIR, 0);
    CHECK(g_cfg.ptr_speed == PTR_FAST && g_cfg.scroll_speed == SCROLL_MEDIUM &&
          g_cfg.scroll_dir == DIR_CLASSIC,
          "Win95: hotkeys configure Fast pointer, 2x scroll, Classic direction");
    CHECK(g_env.mouse_spi[0] == 4 && g_env.mouse_spi[1] == 12 && g_env.mouse_spi[2] == 2,
          "Win95: Fast sets SPI_SETMOUSE {4,12,2}");

    /* Verify 2x Classic scrolling */
    SimResetScrollLog();
    g_env.tp_block.counter += 2u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 4 && g_env.scrolls[0].cmd == SB_LINEUP,
          "Win95: 2x Classic turns +2 ticks into 4 SB_LINEUP");

    /* Close Settings UI -> daemon must stay alive! */
    (void)UiWndProc(g_ui_hwnd, WM_CLOSE, 0u, 0);
    CHECK(g_ui_hwnd == NULL && FindWindowA("Glass9xTrackpadScroll", NULL) == g_hwnd,
          "Win95: closing Settings window keeps background helper running");

    /* Clean shutdown via WM_ENDSESSION (simulates guest reboot, preserving INI) */
    (void)WndProc(g_hwnd, WM_ENDSESSION, 1u, 0);
    CHECK(g_env.quit_posted && !g_env.tray_added && CountRegisteredHotkeys() == 0,
          "Win95: WM_ENDSESSION cleans up tray and hotkeys");
}

static void Scen2_Win95RebootAndCli(void) {
    char arg[384];
    UINT rc;

    /* Reboot reloaded persisted Fast + Medium + Classic automatically! */
    CHECK(g_cfg.ptr_speed == PTR_FAST && g_cfg.scroll_speed == SCROLL_MEDIUM &&
          g_cfg.scroll_dir == DIR_CLASSIC,
          "Win95 reboot: persisted options reloaded from G9XSCRL.INI");
    CHECK(g_env.mouse_spi[0] == 4 && g_env.mouse_spi[1] == 12 && g_env.mouse_spi[2] == 2,
          "Win95 reboot: persisted Fast pointer speed re-applied automatically");

    /* Status report verification */
    snprintf(arg, sizeof(arg), "/status:%s", g_status_path);
    rc = RunSecondProcessWhileDaemonAlive(arg);
    CHECK(rc == 0u, "Win95 reboot: /status exits 0");
    CHECK(FileContains(g_status_path, "OS_EDITION=WIN95_OSR2\r\n") &&
          FileContains(g_status_path, "HELPER_RUNNING=1\r\n") &&
          FileContains(g_status_path, "CFG_POINTER_SPEED=fast\r\n") &&
          FileContains(g_status_path, "CFG_SCROLL_SPEED=medium\r\n") &&
          FileContains(g_status_path, "CFG_SCROLL_DIR=classic\r\n") &&
          FileContains(g_status_path, "SPI_MOUSE_T1=4\r\n") &&
          FileContains(g_status_path, "SPI_MOUSESPEED_98=-1\r\n") &&
          FileContains(g_status_path, "SCROLL_MODE=FALLBACK_ACTIVE\r\n"),
          "Win95 reboot: /status artifact matches live persisted state");

    /* Live CLI update to Slow pointer + 0.5x Slow scroll + Natural */
    rc = RunSecondProcessWhileDaemonAlive("/ptr:slow /scroll:slow /dir:natural");
    CHECK(rc == 0u && g_cfg.ptr_speed == PTR_SLOW && g_cfg.scroll_speed == SCROLL_SLOW &&
          g_cfg.scroll_dir == DIR_NATURAL,
          "Win95 CLI: live IPC reload updated running daemon");
    CHECK(g_env.mouse_spi[0] == 0 && g_env.mouse_spi[2] == 0,
          "Win95 CLI: live SPI_SETMOUSE updated to Slow");

    /* Fractional 0.5x scroll accumulator + reversal reset */
    SimResetScrollLog();
    g_env.tp_block.counter += 1u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 0, "Win95 0.5x: 1st +1 tick buffers remainder");
    g_env.tp_block.counter += 1u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 1 && g_env.scrolls[0].cmd == SB_LINEDOWN,
          "Win95 0.5x: 2nd +1 tick emits 1 SB_LINEDOWN");

    SimResetScrollLog();
    g_env.tp_block.counter += 1u;
    FirePollTimer(); /* +1 buffered */
    g_env.tp_block.counter -= 1u;
    FirePollTimer(); /* direction reversed -> remainder cleared, now -1 buffered */
    CHECK(g_env.scroll_count == 0, "Win95 0.5x: direction reversal clears opposite remainder");
    g_env.tp_block.counter -= 1u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 1 && g_env.scrolls[0].cmd == SB_LINEUP,
          "Win95 0.5x: second -1 tick emits 1 SB_LINEUP");

    /* Tray menu -> Page mode */
    g_env.menu_next_choice = IDM_SCRL_BASE + SCROLL_PAGE;
    (void)WndProc(g_hwnd, WM_TRAY_ICON, 1u, WM_RBUTTONUP);
    CHECK(g_cfg.scroll_speed == SCROLL_PAGE, "Win95 tray menu: Page mode selected");
    SimResetScrollLog();
    g_env.tp_block.counter += 2u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 1 && g_env.scrolls[0].cmd == SB_PAGEDOWN,
          "Win95 Page: +2 ticks emits 1 SB_PAGEDOWN");
    SimResetScrollLog();
    g_env.tp_block.counter -= 2u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 1 && g_env.scrolls[0].cmd == SB_PAGEUP,
          "Win95 Page: -2 ticks emits 1 SB_PAGEUP");

    /* Pause / resume without stale delta replay */
    g_env.menu_next_choice = IDM_TOGGLE_ENABLE;
    (void)WndProc(g_hwnd, WM_TRAY_ICON, 1u, WM_RBUTTONUP);
    CHECK(!g_cfg.scroll_enabled && g_env.timer_ms == IDLE_POLL_MS,
          "Win95 pause: drops to 500ms idle");
    SimResetScrollLog();
    g_env.tp_block.counter += 10u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 0, "Win95 pause: sends 0 WM_VSCROLL while paused");
    g_env.menu_next_choice = IDM_TOGGLE_ENABLE;
    (void)WndProc(g_hwnd, WM_TRAY_ICON, 1u, WM_RBUTTONUP);
    CHECK(g_cfg.scroll_enabled && g_env.timer_ms == POLL_MS, "Win95 resume: active 40ms cadence");
    CHECK(g_env.scroll_count == 0, "Win95 resume: does not replay paused ticks");

    /* Counter 32-bit wraparound & implausible jump & burst caps */
    rc = RunSecondProcessWhileDaemonAlive("/reset");
    CHECK(rc == 0u && g_cfg.ptr_speed == PTR_DEFAULT && g_cfg.scroll_speed == SCROLL_DEFAULT,
          "Win95 /reset: restores Default config");
    CHECK(g_env.mouse_spi[0] == 6 && g_env.mouse_spi[1] == 10 && g_env.mouse_spi[2] == 1,
          "Win95 /reset: restores original boot {6,10,1}");

    g_env.tp_block.counter = 0xFFFFFFFEu;
    DisarmScroll();
    FirePollTimer(); /* baseline at 0xFFFFFFFE */
    SimResetScrollLog();
    g_env.tp_block.counter = 0x00000002u; /* +4 across 32-bit wrap */
    FirePollTimer();
    CHECK(g_env.scroll_count == 4 && g_env.scrolls[0].cmd == SB_LINEDOWN,
          "Win95 wraparound: 0xFFFFFFFE -> 0x00000002 emits 4 SB_LINEDOWN");

    SimResetScrollLog();
    g_env.tp_block.counter = 0xFFFFFFFEu; /* -4 across 32-bit wrap */
    FirePollTimer();
    CHECK(g_env.scroll_count == 4 && g_env.scrolls[0].cmd == SB_LINEUP,
          "Win95 wraparound: 0x00000002 -> 0xFFFFFFFE emits 4 SB_LINEUP");

    SimResetScrollLog();
    g_env.tp_block.counter += 200u; /* > MAX_PLAUSIBLE (64) */
    FirePollTimer();
    CHECK(g_env.scroll_count == 0, "Win95 guard: implausible jump >64 ignored");

    SimResetScrollLog();
    g_env.tp_block.counter += 30u; /* capped at MAX_BURST_DEFAULT (12) */
    FirePollTimer();
    CHECK(g_env.scroll_count == 12, "Win95 guard: 1x burst capped at 12");

    /* /exit IPC terminates cleanly */
    rc = RunSecondProcessWhileDaemonAlive("/exit");
    CHECK(rc == 0u && g_env.quit_posted && !g_env.tray_added, "Win95 /exit: clean shutdown");
}

static void Scen3_Win98SE_3ByteAndIntelliMouse(void) {
    UINT rc;
    /* Phase A: 3-byte PS/2 default untouched */
    CHECK(g_env.spi_setmouse_calls == 0 && g_env.spi_setmousespeed_calls == 0 &&
          g_env.spi_setwheellines_calls == 0,
          "Win98SE 3-byte: fresh boot touches zero SPI settings");
    CHECK(g_env.timer_ms == POLL_MS, "Win98SE 3-byte: 40ms active fallback");
    SimResetScrollLog();
    g_env.tp_block.counter += 2u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 2 && g_env.scrolls[0].cmd == SB_LINEDOWN,
          "Win98SE 3-byte: default 1x natural scroll works");

    /* Configure Fastest pointer + Fast scroll */
    rc = RunSecondProcessWhileDaemonAlive("/ptr:fastest /scroll:fast");
    CHECK(rc == 0u, "Win98SE: CLI update exits 0");
    CHECK(g_env.mouse_spi[0] == 2 && g_env.mouse_spi[1] == 6 && g_env.mouse_spi[2] == 2 &&
          g_env.mousespeed_98 == 18u && g_env.wheel_lines == 8u,
          "Win98SE: applies SPI_SETMOUSE, SPI_SETMOUSESPEED=18, SPI_SETWHEELSCROLLLINES=8");
    SimResetScrollLog();
    g_env.tp_block.counter += 2u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 6, "Win98SE 3-byte: Fast (3x) emits 6 lines for +2 ticks");

    /* Phase B: Native USB HID wheel / IntelliMouse appears while G9TP bit0 STILL=1! */
    g_env.sm_mousewheelpresent = 1;
    SimResetScrollLog();
    g_env.tp_block.counter += 6u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 0 && g_env.timer_ms == IDLE_POLL_MS,
          "Win98SE native wheel: suppresses fallback (0 WM_VSCROLL) even when G9TP bit0=1");

    /* Open Settings UI: fallback-only checkboxes disabled, pointer+scroll combos usable */
    (void)WndProc(g_hwnd, WM_TRAY_ICON, 1u, WM_LBUTTONUP);
    CHECK(g_ui_hwnd != NULL, "Win98SE native wheel: Settings UI opens");
    CHECK(!IsWindowEnabled(GetDlgItem(g_ui_hwnd, IDC_DIR_CHK)) &&
          !IsWindowEnabled(GetDlgItem(g_ui_hwnd, IDC_EN_CHK)),
          "Win98SE native wheel: fallback-only direction/enable checkboxes disabled");

    /* Page mode updates native SPI_SETWHEELSCROLLLINES to WHEEL_PAGESCROLL with 0 WM_VSCROLL */
    rc = RunSecondProcessWhileDaemonAlive("/scroll:page");
    CHECK(rc == 0u && g_env.wheel_lines == WHEEL_PAGESCROLL,
          "Win98SE native wheel: /scroll:page sets WHEEL_PAGESCROLL");
    SimResetScrollLog();
    g_env.tp_block.counter += 4u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 0, "Win98SE native wheel: Page mode still emits 0 WM_VSCROLL");

    /* Reset restores all three Win98 boot values */
    rc = RunSecondProcessWhileDaemonAlive("/reset");
    CHECK(rc == 0u && g_env.mouse_spi[0] == 6 && g_env.mouse_spi[1] == 10 &&
          g_env.mouse_spi[2] == 1 && g_env.mousespeed_98 == 10u && g_env.wheel_lines == 3u,
          "Win98SE /reset: restores boot SPI_MOUSE, SPI_MOUSESPEED=10, SPI_WHEEL_LINES=3");

    (void)WndProc(g_hwnd, g_msg_exit, 0u, 0);
}

static void Scen4_WinMeNativeWheel(void) {
    UINT rc;
    CHECK(FindWindowA("Glass9xTrackpadScroll", NULL) == g_hwnd,
          "WinMe: Glass9xTrackpadScroll window ready for G9START");
    CHECK(g_env.spi_setmouse_calls == 0 && g_env.spi_setmousespeed_calls == 0 &&
          g_env.spi_setwheellines_calls == 0,
          "WinMe: fresh boot preserves default speed and wheel lines");
    CHECK(g_env.timer_ms == IDLE_POLL_MS, "WinMe: starts in 500ms suppressed idle cadence");

    SimResetScrollLog();
    g_env.tp_block.counter += 10u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 0, "WinMe: sends 0 WM_VSCROLL under native IntelliMouse");

    rc = RunSecondProcessWhileDaemonAlive("/ptr:gentle /scroll:slow");
    CHECK(rc == 0u && g_env.mouse_spi[0] == 10 && g_env.mouse_spi[2] == 1 &&
          g_env.mousespeed_98 == 8u && g_env.wheel_lines == 1u,
          "WinMe: configures Gentle pointer (spd=8) and Slow native wheel (1 line)");
    SimResetScrollLog();
    g_env.tp_block.counter += 5u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 0, "WinMe: still 0 WM_VSCROLL after configuring speed");

    /* Simulate reboot via WM_ENDSESSION */
    (void)WndProc(g_hwnd, WM_ENDSESSION, 1u, 0);
}

static void Scen4b_WinMeAfterReboot(void) {
    CHECK(g_cfg.ptr_speed == PTR_GENTLE && g_cfg.scroll_speed == SCROLL_SLOW,
          "WinMe reboot: persisted Gentle + Slow options reloaded");
    CHECK(g_env.mouse_spi[0] == 10 && g_env.mousespeed_98 == 8u && g_env.wheel_lines == 1u,
          "WinMe reboot: persisted pointer and wheel lines re-applied");
    CHECK(g_env.timer_ms == IDLE_POLL_MS, "WinMe reboot: stays suppressed at 500ms idle");

    SimResetScrollLog();
    g_env.tp_block.counter += 8u;
    FirePollTimer();
    CHECK(g_env.scroll_count == 0, "WinMe reboot: zero duplicate scroll");

    /* Explicit /exit restores boot defaults cleanly */
    (void)WndProc(g_hwnd, g_msg_exit, 0u, 0);
    CHECK(g_env.mouse_spi[0] == 6 && g_env.mouse_spi[1] == 10 && g_env.mouse_spi[2] == 1 &&
          g_env.mousespeed_98 == 10u && g_env.wheel_lines == 3u,
          "WinMe /exit: restores boot pointer speed and native wheel lines");
}

static void Scen5_RobustnessSettingsWithoutG9tp(void) {
    UINT tb_msg = g_msg_taskbar;
    CHECK(g_ui_hwnd != NULL, "No-G9TP /settings: opens Settings UI cleanly");
    CHECK(g_env.timer_ms == IDLE_POLL_MS, "No-G9TP /settings: 500ms idle cadence");
    CHECK(strstr(((MockWnd *)GetDlgItem(g_ui_hwnd, IDC_STATUS_TXT))->text, "G9TP absent") != NULL,
          "No-G9TP /settings: status text clearly shows G9TP absent");
    CHECK(!IsWindowEnabled(GetDlgItem(g_ui_hwnd, IDC_DIR_CHK)),
          "No-G9TP /settings: fallback controls disabled when G9TP absent");

    /* Partial hotkey failure tolerance (hotkey #3 failed, 6/7 succeeded) */
    CHECK(g_hotkeys_ok == HK_TOTAL - 1 && CountRegisteredHotkeys() == HK_TOTAL - 1,
          "Robustness: tolerates single hotkey conflict (6/7 active)");

    /* Disabling hotkeys unregisters all remaining hotkeys */
    {
        HWND chk = GetDlgItem(g_ui_hwnd, IDC_HK_CHK);
        ((MockWnd *)chk)->checked = BST_UNCHECKED;
        (void)UiWndProc(g_ui_hwnd, WM_COMMAND, MAKEWPARAM(IDC_HK_CHK, BN_CLICKED), (LPARAM)chk);
    }
    CHECK(CountRegisteredHotkeys() == 0 && !g_cfg.hotkeys_enabled,
          "Robustness: unchecking hotkeys unregisters all hotkeys");

    /* TaskbarCreated + delayed Shell_TrayWnd registration (Win95 without IE4) */
    g_env.tray_added = 0;
    (void)WndProc(g_hwnd, tb_msg, 0u, 0);
    CHECK(g_env.tray_added, "Robustness: TaskbarCreated re-registers tray icon");

    g_env.tray_added = 0;
    g_tray_present = 0;
    g_env.shell_tray_present = 0;
    g_env.tick += 5000u;
    FirePollTimer();
    CHECK(!g_env.tray_added, "Robustness: no tray icon while Shell_TrayWnd absent");
    g_env.shell_tray_present = 1;
    g_env.tick += 5000u;
    FirePollTimer();
    CHECK(g_env.tray_added, "Robustness: delayed Shell_TrayWnd appearance registers tray icon");

    /* Read-only primary dir fallback -> saved into %WINDIR%\G9XSCRL.INI! */
    CHECK(FileExistsA(g_ini_fallback) && FileContains(g_ini_fallback, "HotkeysEnabled=0"),
          "Robustness: read-only EXE dir falls back cleanly to WINDIR\\G9XSCRL.INI");

    (void)WndProc(g_hwnd, g_msg_exit, 0u, 0);
}

static void Scen5b_CorruptIniSafeDefault(void) {
    CHECK(g_cfg.ptr_speed == PTR_DEFAULT && g_cfg.scroll_speed == SCROLL_DEFAULT &&
          g_cfg.scroll_dir == DIR_NATURAL && g_cfg.scroll_enabled == 1 &&
          g_cfg.hotkeys_enabled == 1,
          "Robustness: corrupt INI values safely fall back to defaults");
    CHECK(g_env.spi_setmouse_calls == 0,
          "Robustness: corrupt INI does not alter OS pointer speed");
    (void)WndProc(g_hwnd, g_msg_exit, 0u, 0);
}

static void MkDirP(const char *p) { (void)mkdir(p, 0700); }

int main(int argc, char **argv) {
    char d1[300], d2[300], ini_p[320];
    UINT rc;
    FILE *f;

    if (argc < 2) {
        fprintf(stderr, "Usage: %s <temp_dir>\n", argv[0]);
        return 2;
    }
    snprintf(g_root, sizeof(g_root), "%s", argv[1]);

    /* --- Scenario 1 & 2: Windows 95 OSR2 full E2E + reboot --- */
    snprintf(d1, sizeof(d1), "%s/win95", g_root);
    MkDirP(d1);
    snprintf(d2, sizeof(d2), "%s/g9x", d1); MkDirP(d2);
    snprintf(d2, sizeof(d2), "%s/windows", d1); MkDirP(d2);
    snprintf(g_status_path, sizeof(g_status_path), "%s/TP_STATUS.TXT", d1);

    SimInitEnv(d1, 4u, 0u, 1111u, " B", 0);
    rc = RunProcess("", Scen1_Win95DefaultAndFallback);
    CHECK(rc == 0u, "Win95 session 1 exited 0");

    /* Reboot Win95 (fresh OS mouse defaults, same disk with G9XSCRL.INI) */
    SimInitEnv(d1, 4u, 0u, 1111u, " B", 0);
    rc = RunProcess("", Scen2_Win95RebootAndCli);
    CHECK(rc == 0u, "Win95 session 2 (post-reboot) exited 0");

    /* --- Scenario 3: Windows 98 SE (3-byte PS/2 -> IntelliMouse/USB wheel) --- */
    snprintf(d1, sizeof(d1), "%s/win98se", g_root);
    MkDirP(d1);
    snprintf(d2, sizeof(d2), "%s/g9x", d1); MkDirP(d2);
    snprintf(d2, sizeof(d2), "%s/windows", d1); MkDirP(d2);

    SimInitEnv(d1, 4u, 10u, 2222u, " A", 1);
    g_env.sm_mousewheelpresent = 0;
    rc = RunProcess("", Scen3_Win98SE_3ByteAndIntelliMouse);
    CHECK(rc == 0u, "Win98SE session exited 0");

    /* --- Scenario 4: Windows Me (default native IntelliMouse + reboot) --- */
    snprintf(d1, sizeof(d1), "%s/winme", g_root);
    MkDirP(d1);
    snprintf(d2, sizeof(d2), "%s/g9x", d1); MkDirP(d2);
    snprintf(d2, sizeof(d2), "%s/windows", d1); MkDirP(d2);

    SimInitEnv(d1, 4u, 90u, 3000u, "", 1);
    g_env.sm_mousewheelpresent = 1;
    g_env.tp_block.flags = 0u; /* Firmware cleared G9TP bit0 after MouseId=0x03 */
    rc = RunProcess("", Scen4_WinMeNativeWheel);
    CHECK(rc == 0u, "WinMe session 1 exited 0");

    SimInitEnv(d1, 4u, 90u, 3000u, "", 1);
    g_env.sm_mousewheelpresent = 1;
    g_env.tp_block.flags = 0u;
    rc = RunProcess("", Scen4b_WinMeAfterReboot);
    CHECK(rc == 0u, "WinMe session 2 (post-reboot) exited 0");

    /* --- Scenario 5: Robustness (missing G9TP, RO dir fallback, corrupt INI) --- */
    snprintf(d1, sizeof(d1), "%s/robust", g_root);
    MkDirP(d1);
    snprintf(d2, sizeof(d2), "%s/g9x", d1); MkDirP(d2);
    snprintf(d2, sizeof(d2), "%s/windows", d1); MkDirP(d2);

    /* 5a: Bare launch without G9TP must exit 0 quietly */
    SimInitEnv(d1, 4u, 0u, 1111u, " B", 0);
    g_env.tp_readable = 0;
    rc = RunProcess("", NULL);
    CHECK(rc == 0u && g_hwnd == NULL && g_env.spi_setmouse_calls == 0,
          "Robustness: bare launch without G9TP exits 0 quietly");

    /* 5b: /settings without G9TP + read-only EXE dir + partial hotkey failure */
    snprintf(d2, sizeof(d2), "%s/g9x", d1);
    chmod(d2, 0500);
    SimInitEnv(d1, 4u, 0u, 1111u, " B", 0);
    g_env.tp_readable = 0;
    g_env.hotkey_fail_id = HK_PTR_FASTER;
    rc = RunProcess("/settings", Scen5_RobustnessSettingsWithoutG9tp);
    chmod(d2, 0700);
    CHECK(rc == 0u, "Robustness: /settings without G9TP exited 0");

    /* 5c: Corrupt INI values */
    snprintf(d1, sizeof(d1), "%s/corrupt", g_root);
    MkDirP(d1);
    snprintf(d2, sizeof(d2), "%s/g9x", d1); MkDirP(d2);
    snprintf(d2, sizeof(d2), "%s/windows", d1); MkDirP(d2);
    snprintf(ini_p, sizeof(ini_p), "%s/g9x/G9XSCRL.INI", d1);
    f = fopen(ini_p, "w");
    if (f) {
        fprintf(f, "[Trackpad]\r\nPointerSpeed=warp9\r\nScrollSpeed=999\r\n"
                   "ScrollDirection=sideways\r\nScrollEnabled=maybe\r\nHotkeysEnabled=banana\r\n");
        fclose(f);
    }
    SimInitEnv(d1, 4u, 0u, 1111u, " B", 0);
    rc = RunProcess("", Scen5b_CorruptIniSafeDefault);
    CHECK(rc == 0u, "Robustness: corrupt INI session exited 0");

    /* 5d: Bad CLI flag returns exit code 2 */
    rc = RunProcess("/ptr:invalid_preset", NULL);
    CHECK(rc == 2u, "Robustness: invalid CLI flag returns exit code 2");

    printf("{\"checks\": %d, \"failures\": %d, \"result\": \"%s\"}\n",
           g_checks, g_failures, g_failures == 0 ? "PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
