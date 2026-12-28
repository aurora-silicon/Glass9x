/*
 * Real-game GLQuake timedemo launcher for Windows 95 OSR2, 98 SE and Me
 * on Glass9x (J516c). Built as a freestanding i486 Win95 PE32 binary
 * (no CRT, subsystem 4.0) staged as C:\G9X\SMCTEST.EXE on disposable guests.
 *
 * Emits only fixed allowlisted ASCII markers and bounded decimal digits
 * to COM1 (0x3F8) on genuine Win9x guests. Never executes Ring-3 port I/O
 * on Windows NT/Wine, never echoes raw log text or user data, and never
 * fabricates benchmark numbers.
 */

#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0400
#define _WIN32_WINNT 0x0400
#include <windows.h>
#ifdef G9_Q2TEST
#include <winsock.h>
#endif

#ifndef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES ((DWORD)0xFFFFFFFFu)
#endif
#ifndef INVALID_FILE_SIZE
#define INVALID_FILE_SIZE ((DWORD)0xFFFFFFFFu)
#endif
#ifndef BM_CLICK
#define BM_CLICK 0x00F5u
#endif

#define DEFAULT_TIMEOUT_SEC   900u
#define MIN_TIMEOUT_SEC       10u
#define MAX_TIMEOUT_SEC       3600u
#define SHELL_WAIT_POLLS      360u   /* 360 * 250ms = 90s */
#define POLL_INTERVAL_MS      500u
#define HEARTBEAT_INTERVAL_MS 30000u
#define DIALOG_PERSIST_MS     5000u
#define GRACE_EXIT_MS         5000u
#define TIMEOUT_GRACE_MS      3000u
#define KILL_WAIT_MS          5000u
#define MAX_LOG_SCAN_BYTES    (4u * 1024u * 1024u)

#define LOG_NONE 0
#define LOG_ID1  1
#define LOG_ROOT 2

#if defined(G9_UTENTRY) && defined(G9_Q2TEST)
#error Select only one game profile
#endif

#ifdef G9_UTENTRY
/* Front end only. An Entry map is never a gameplay benchmark. */
#define TD_DIR           "C:\\UT\\System"
#define TD_GAME          "utentry"
#define TD_DATA          "system"
#define TD_LAUNCH        " map=Entry timeout="
#define TD_SCORE         0
#define TD_EXE           TD_DIR "\\UnrealTournament.exe"
#define TD_LOG_ID1       TD_DIR "\\UT_GL.LOG"
#define TD_LOG_ROOT      TD_LOG_ID1
#define TD_CMD \
    TD_EXE " Entry.unr -log -nosplash -windowed -nosound -nojoy -nommx -nokni " \
    "-nok6 ini=UT_GL.INI log=UT_GL.LOG"
#else
#define TD_DIR           "C:\\Q"
#define TD_LOG_ROOT      TD_DIR "\\QCONSOLE.LOG"
#define TD_LAUNCH        " demo=demo1 w=320 h=240 timeout="

#ifdef G9_Q2TEST
/* Demo playback only. Never treat output from a demomap as a timedemo. */
#define TD_GAME          "q2test"
#define TD_DATA          "baseq2"
#define TD_SCORE         0
#define TD_EXE      "C:\\Q\\Q2TEST.EXE"
#define TD_PAK0     "C:\\Q\\BASEQ2\\PAK0.PAK"
#define TD_LOG_ID1  "C:\\Q\\BASEQ2\\QCONSOLE.LOG"
#define TD_CMD \
    TD_EXE " +set logfile 2 +set cl_timeout 3600 +set timeout 3600 " \
    "+set gl_picmip 1 +set gl_max_size 256 +set gl_texturemode GL_NEAREST " \
    "+set vid_ref gl +set gl_driver opengl32 +set gl_mode 0 +set vid_fullscreen 0 " \
    "+set s_initsound 0 +set cd_volume 0 +set nocdaudio 1 " \
    "+set gl_ext_multitexture 0 +demomap demo1.dm2"
#else
#define TD_GAME          "glquake"
#define TD_DATA          "id1"
#define TD_SCORE         1
#define TD_EXE      "C:\\Q\\GLQUAKE.EXE"
#define TD_PAK0     "C:\\Q\\ID1\\PAK0.PAK"
#define TD_GFXWAD   "C:\\Q\\ID1\\GFX.WAD"
#define TD_LOG_ID1  "C:\\Q\\ID1\\QCONSOLE.LOG"
#define TD_CMD \
    "C:\\Q\\GLQUAKE.EXE -window -gamma 0.5 -nosound -nocdaudio -noipx -noudp " \
    "-nomouse -nojoy -width 320 -height 240 -condebug +gl_max_size 256 " \
    "+gl_texturemode GL_NEAREST +timedemo demo1"
#endif
#endif
#define TD_LOCAL_GL TD_DIR "\\OPENGL32.DLL"


typedef struct {
    DWORD frames;
    DWORD sec_int;
    DWORD sec_frac_len;
    char  sec_frac[4];
    DWORD fps_int;
    DWORD fps_frac_len;
    char  fps_frac[4];
    int   has_fps;
} timedemo_result_t;

typedef struct {
    DWORD w;
    DWORD h;
    DWORD bpp;
    int   valid;
} display_mode_t;

typedef struct {
    DWORD pid;
    int   visible_only;
    int   posted;
} close_enum_t;

typedef struct {
    DWORD pid;
    int   want_yes; /* 1: Confirm Exit (IDYES), 0: Error dialog (IDOK && !IDYES) */
    HWND  found;
} dialog_enum_t;

/* Static BSS buffers keep per-function stack frames tiny (no __chkstk_ms). */
static char g_read_buf[4096];
static char g_line_buf[512];
static char g_cmd_buf[512];
static char g_orig_dir[MAX_PATH];
static char g_win_dir[MAX_PATH];
static char g_tmp_path[MAX_PATH + 64];
static char g_ini_buf[MAX_PATH];
static int  g_allow_com1;

/* --- Freestanding memory & ASCII helpers (no CRT) --- */

static void mem_zero(void *dst, DWORD len) {
    volatile unsigned char *p = (volatile unsigned char *)dst;
    while (len--) {
        *p++ = 0;
    }
}

static void mem_copy(void *dst, const void *src, DWORD len) {
    volatile unsigned char *d = (volatile unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (len--) {
        *d++ = *s++;
    }
}

static DWORD str_len(const char *s) {
    DWORD n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static int str_copy(char *dst, DWORD cap, const char *src) {
    DWORD i = 0;
    if (cap == 0) {
        return 0;
    }
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
    return src[i] == '\0';
}

static int str_cat(char *dst, DWORD cap, const char *src) {
    DWORD dlen = str_len(dst);
    if (dlen >= cap) {
        return 0;
    }
    return str_copy(dst + dlen, cap - dlen, src);
}

static char to_lower_ascii(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static int is_digit_ascii(char c) {
    return (c >= '0' && c <= '9');
}

static int is_alnum_ascii(char c) {
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z');
}

static int is_hspace(char c) {
    return (c == ' ' || c == '\t');
}

static int str_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (to_lower_ascii(*a) != to_lower_ascii(*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static int str_contains_ci(const char *haystack, const char *needle) {
    DWORD nlen = str_len(needle);
    DWORD i;
    if (nlen == 0) {
        return 1;
    }
    for (; *haystack; haystack++) {
        for (i = 0; i < nlen; i++) {
            if (haystack[i] == '\0' ||
                to_lower_ascii(haystack[i]) != to_lower_ascii(needle[i])) {
                break;
            }
        }
        if (i == nlen) {
            return 1;
        }
    }
    return 0;
}

/* --- Allowlisted COM1 output (guarded Win9x-only Ring-3 port I/O) --- */

static void log_bytes_raw(const char *buf, DWORD len) {
    DWORD i;
    if (len == 0) {
        return;
    }
    if (g_allow_com1) {
        for (i = 0; i < len; i++) {
            unsigned char b = (unsigned char)buf[i];
            __asm__ __volatile__("outb %%al,%%dx" : : "a"(b), "d"((WORD)0x3f8));
        }
        return;
    }
    {
        HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        if (hOut != NULL && hOut != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(hOut, buf, len, &written, NULL);
        }
    }
}

static void log_str(const char *lit) {
    log_bytes_raw(lit, str_len(lit));
}

static void log_u32(DWORD val) {
    char digits[12];
    DWORD n = 0;
    char out[12];
    DWORD i;

    if (val == 0) {
        log_bytes_raw("0", 1);
        return;
    }
    while (val > 0 && n < 10) {
        digits[n++] = (char)('0' + (val % 10u));
        val /= 10u;
    }
    for (i = 0; i < n; i++) {
        out[i] = digits[n - 1u - i];
    }
    log_bytes_raw(out, n);
}

static void log_dec(DWORD whole, const char *frac, DWORD frac_len) {
    DWORD i;
    char clean[4];
    DWORD clean_len = 0;

    log_u32(whole);
    if (frac_len > 3) {
        frac_len = 3;
    }
    for (i = 0; i < frac_len; i++) {
        if (is_digit_ascii(frac[i])) {
            clean[clean_len++] = frac[i];
        } else {
            break;
        }
    }
    if (clean_len > 0) {
        log_bytes_raw(".", 1);
        log_bytes_raw(clean, clean_len);
    }
}

/* --- Strict timedemo line parser (no CRT, no floating point, no fabrication) --- */

static int parse_uint_bounded(const char **pp, DWORD max_digits, DWORD *out_val) {
    const char *p = *pp;
    DWORD val = 0;
    DWORD digits = 0;

    if (!is_digit_ascii(*p)) {
        return 0;
    }
    while (is_digit_ascii(*p)) {
        if (digits >= max_digits) {
            return 0;
        }
        val = val * 10u + (DWORD)(*p - '0');
        digits++;
        p++;
    }
    *pp = p;
    *out_val = val;
    return 1;
}

static int parse_udec_positive(const char **pp,
                               DWORD max_int_digits,
                               DWORD *out_int,
                               char out_frac[4],
                               DWORD *out_frac_len) {
    const char *p = *pp;
    DWORD whole = 0;
    DWORD stored = 0;
    DWORD total_frac = 0;
    int nonzero_frac = 0;

    if (!parse_uint_bounded(&p, max_int_digits, &whole)) {
        return 0;
    }
    out_frac[0] = '\0';
    *out_frac_len = 0;

    if (*p == '.') {
        p++;
        if (!is_digit_ascii(*p)) {
            /* Rejects "1.#INF", "1.NaN", trailing dot without fractional digits. */
            return 0;
        }
        while (is_digit_ascii(*p)) {
            if (total_frac >= 9) {
                return 0;
            }
            if (stored < 3) {
                out_frac[stored++] = *p;
                if (*p != '0') {
                    nonzero_frac = 1;
                }
            }
            total_frac++;
            p++;
        }
        out_frac[stored] = '\0';
        *out_frac_len = stored;
    }

    /* Next character must be a delimiter or end-of-line (rejects "1e9", "1#INF", "1abc"). */
    if (*p != '\0' && !is_hspace(*p) && *p != ',' && *p != ':') {
        return 0;
    }

    /* Reject zero duration or zero FPS (strictly positive measured values only). */
    if (whole == 0 && !nonzero_frac) {
        return 0;
    }

    *pp = p;
    *out_int = whole;
    return 1;
}

static int match_word_ci(const char **pp, const char *word) {
    const char *p = *pp;
    DWORD i = 0;
    while (word[i]) {
        if (p[i] == '\0' || to_lower_ascii(p[i]) != to_lower_ascii(word[i])) {
            return 0;
        }
        i++;
    }
    if (is_alnum_ascii(p[i])) {
        return 0;
    }
    *pp = p + i;
    return 1;
}

static void skip_hspace(const char **pp) {
    while (is_hspace(**pp)) {
        (*pp)++;
    }
}

/*
 * Matches authentic GLQuake / Quake 1 timedemo output:
 *   "969 frames 12.3 seconds 78.8 fps"
 *   "969 frames   5.4 seconds 179.4 fps"
 * Also accepts minor spacing/comma/colon/sec variants and frames+duration-only
 * lines without fabricating FPS.
 */
static int parse_timedemo_line(const char *s, timedemo_result_t *out) {
    timedemo_result_t r;
    mem_zero(&r, sizeof(r));

    /* Skip leading horizontal whitespace and Quake console color prefixes (0x01/0x02). */
    while (is_hspace(*s) || (unsigned char)*s == 0x01u || (unsigned char)*s == 0x02u) {
        s++;
    }

    if (!parse_uint_bounded(&s, 7, &r.frames) || r.frames == 0) {
        return 0;
    }

    if (!is_hspace(*s)) {
        return 0;
    }
    skip_hspace(&s);

    if (!match_word_ci(&s, "frames") && !match_word_ci(&s, "frame")) {
        return 0;
    }

    skip_hspace(&s);
    if (*s == ',' || *s == ':') {
        s++;
        skip_hspace(&s);
    }

    if (!parse_udec_positive(&s, 6, &r.sec_int, r.sec_frac, &r.sec_frac_len)) {
        return 0;
    }

    if (!is_hspace(*s)) {
        return 0;
    }
    skip_hspace(&s);

    if (!match_word_ci(&s, "seconds") &&
        !match_word_ci(&s, "second") &&
        !match_word_ci(&s, "secs") &&
        !match_word_ci(&s, "sec")) {
        return 0;
    }

    skip_hspace(&s);
    if (*s == '\0') {
        r.has_fps = 0;
        mem_copy(out, &r, sizeof(r));
        return 1;
    }
    if (*s == '.') {
        const char *q = s + 1;
        skip_hspace(&q);
        if (*q == '\0') {
            r.has_fps = 0;
            mem_copy(out, &r, sizeof(r));
            return 1;
        }
        return 0;
    }

    if (*s == ',' || *s == ':') {
        s++;
        skip_hspace(&s);
    }

    if (!parse_udec_positive(&s, 6, &r.fps_int, r.fps_frac, &r.fps_frac_len)) {
        return 0;
    }

    if (!is_hspace(*s)) {
        return 0;
    }
    skip_hspace(&s);

    if (!match_word_ci(&s, "fps")) {
        return 0;
    }

    skip_hspace(&s);
    if (*s == '.') {
        s++;
        skip_hspace(&s);
    }
    if (*s != '\0') {
        return 0;
    }

    r.has_fps = 1;
    mem_copy(out, &r, sizeof(r));
    return 1;
}

/* --- File & QCONSOLE.LOG helpers --- */

static int file_exists(const char *path) {
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static int remove_if_exists(const char *path) {
    DWORD attr = GetFileAttributesA(path);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        return 1;
    }
    if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        return 0;
    }
    if (attr & FILE_ATTRIBUTE_READONLY) {
        SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL);
    }
    DeleteFileA(path);
    return GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES;
}

/*
 * Scans a single qconsole.log file in 4 KiB chunks.
 * Uses FILE_SHARE_READ | FILE_SHARE_WRITE only (FILE_SHARE_DELETE fails on Win9x).
 * When allow_unterminated_eof == 0 (while game is running), only complete lines
 * terminated by '\r' or '\n' are parsed so half-written lines are never accepted.
 */
static int scan_one_log(const char *path,
                        int allow_unterminated_eof,
                        timedemo_result_t *out_res,
                        DWORD *out_bytes,
                        int *out_exists) {
    HANDLE hFile;
    DWORD size_lo, size_hi = 0;
    DWORD total_read = 0;
    DWORD line_len = 0;
    int line_overflow = 0;
    int found = 0;
    timedemo_result_t cand;

    *out_bytes = 0;
    *out_exists = 0;

    hFile = CreateFileA(path,
                        GENERIC_READ,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL,
                        OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL,
                        NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        return 0;
    }

    *out_exists = 1;
    size_lo = GetFileSize(hFile, &size_hi);
    if (size_lo == INVALID_FILE_SIZE && GetLastError() != NO_ERROR) {
        CloseHandle(hFile);
        return 0;
    }
    if (size_hi != 0 || size_lo > MAX_LOG_SCAN_BYTES) {
        *out_bytes = MAX_LOG_SCAN_BYTES;
    } else {
        *out_bytes = size_lo;
    }

    while (total_read < MAX_LOG_SCAN_BYTES) {
        DWORD to_read = (DWORD)sizeof(g_read_buf);
        DWORD got = 0;
        DWORD i;

        if (MAX_LOG_SCAN_BYTES - total_read < to_read) {
            to_read = MAX_LOG_SCAN_BYTES - total_read;
        }
        if (!ReadFile(hFile, g_read_buf, to_read, &got, NULL) || got == 0) {
            break;
        }
        total_read += got;

        for (i = 0; i < got; i++) {
            char c = g_read_buf[i];
            if (c == '\n' || c == '\r') {
                if (line_len > 0 && !line_overflow) {
                    g_line_buf[line_len] = '\0';
                    if (TD_SCORE && parse_timedemo_line(g_line_buf, &cand)) {
                        mem_copy(out_res, &cand, sizeof(cand));
                        found = 1;
                    }
                }
                line_len = 0;
                line_overflow = 0;
            } else if (c == '\0') {
                line_overflow = 1;
            } else {
                if (line_len + 1u < (DWORD)sizeof(g_line_buf)) {
                    g_line_buf[line_len++] = c;
                } else {
                    line_overflow = 1;
                }
            }
        }
    }

    if (allow_unterminated_eof && line_len > 0 && !line_overflow) {
        g_line_buf[line_len] = '\0';
        if (TD_SCORE && parse_timedemo_line(g_line_buf, &cand)) {
            mem_copy(out_res, &cand, sizeof(cand));
            found = 1;
        }
    }

    CloseHandle(hFile);
    return found;
}

static int scan_logs(timedemo_result_t *out_res,
                     int allow_unterminated_eof,
                     int *out_src,
                     DWORD *out_bytes) {
    DWORD id1_bytes = 0, root_bytes = 0;
    int id1_exists = 0, root_exists = 0;

    if (scan_one_log(TD_LOG_ID1, allow_unterminated_eof, out_res, &id1_bytes, &id1_exists)) {
        *out_src = LOG_ID1;
        *out_bytes = id1_bytes;
        return 1;
    }
    if (scan_one_log(TD_LOG_ROOT, allow_unterminated_eof, out_res, &root_bytes, &root_exists)) {
        *out_src = LOG_ROOT;
        *out_bytes = root_bytes;
        return 1;
    }

    if (id1_exists && (!root_exists || id1_bytes >= root_bytes)) {
        *out_src = LOG_ID1;
        *out_bytes = id1_bytes;
    } else if (root_exists) {
        *out_src = LOG_ROOT;
        *out_bytes = root_bytes;
    } else {
        *out_src = LOG_NONE;
        *out_bytes = 0;
    }
    return 0;
}

/* --- Window enumeration, graceful shutdown & dialog handling --- */

static BOOL CALLBACK enum_close_proc(HWND hwnd, LPARAM lParam) {
    close_enum_t *ctx = (close_enum_t *)lParam;
    DWORD pid = 0;
    char cls[32];

    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) {
        return TRUE;
    }
    if (ctx->visible_only && !IsWindowVisible(hwnd)) {
        return TRUE;
    }
    cls[0] = '\0';
    GetClassNameA(hwnd, cls, (int)sizeof(cls));
    if (str_eq_ci(cls, "#32770")) {
        return TRUE;
    }
    PostMessageA(hwnd, WM_CLOSE, 0, 0);
    ctx->posted++;
    return TRUE;
}

static BOOL CALLBACK enum_dialog_proc(HWND hwnd, LPARAM lParam) {
    dialog_enum_t *ctx = (dialog_enum_t *)lParam;
    DWORD pid = 0;
    char cls[32];
    HWND btn_yes;
    HWND btn_ok;

    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) {
        return TRUE;
    }
    if (!IsWindowVisible(hwnd)) {
        return TRUE;
    }
    cls[0] = '\0';
    GetClassNameA(hwnd, cls, (int)sizeof(cls));
    if (!str_eq_ci(cls, "#32770")) {
        return TRUE;
    }
    btn_yes = GetDlgItem(hwnd, IDYES);
    btn_ok = GetDlgItem(hwnd, IDOK);
    if (ctx->want_yes) {
        if (btn_yes != NULL) {
            ctx->found = hwnd;
            return FALSE;
        }
    } else {
        if (btn_ok != NULL && btn_yes == NULL) {
            ctx->found = hwnd;
            return FALSE;
        }
    }
    return TRUE;
}

static HWND find_process_dialog(DWORD pid, int want_yes) {
    dialog_enum_t ctx;
    ctx.pid = pid;
    ctx.want_yes = want_yes;
    ctx.found = NULL;
    EnumWindows(enum_dialog_proc, (LPARAM)&ctx);
    return ctx.found;
}

static void post_close_to_process(DWORD pid) {
    close_enum_t ctx;
    ctx.pid = pid;
    ctx.visible_only = 1;
    ctx.posted = 0;
    EnumWindows(enum_close_proc, (LPARAM)&ctx);
    if (ctx.posted == 0) {
        ctx.visible_only = 0;
        EnumWindows(enum_close_proc, (LPARAM)&ctx);
    }
}

/*
 * Cleanly stops GLQuake:
 *   1. Posts WM_CLOSE to main window(s).
 *   2. Original GLQuake opens a "Confirm Exit" (#32770) MessageBox with IDYES;
 *      confirming IDYES triggers GLQuake's own Sys_Quit()/VID_Shutdown().
 *   3. Falls back to TerminateProcess after grace_ms so hung games never stall.
 */
static void stop_game_process(PROCESS_INFORMATION *pi,
                              DWORD grace_ms,
                              int *out_killed,
                              DWORD *out_rc) {
    DWORD stop_start = GetTickCount();
    HWND clicked_dlg = NULL;
    DWORD click_tick = 0;

    *out_killed = 0;
    *out_rc = 1;

    post_close_to_process(pi->dwProcessId);

    while ((DWORD)(GetTickCount() - stop_start) < grace_ms) {
        HWND dlg;
        if (WaitForSingleObject(pi->hProcess, 100) == WAIT_OBJECT_0) {
            GetExitCodeProcess(pi->hProcess, out_rc);
            *out_killed = 0;
            return;
        }
        dlg = find_process_dialog(pi->dwProcessId, 1);
        if (dlg != NULL) {
            HWND btn = GetDlgItem(dlg, IDYES);
            if (dlg != clicked_dlg) {
                PostMessageA(dlg, WM_COMMAND, (WPARAM)IDYES, (LPARAM)btn);
                clicked_dlg = dlg;
                click_tick = GetTickCount();
            } else if ((DWORD)(GetTickCount() - click_tick) >= 1000u) {
                if (btn != NULL) {
                    PostMessageA(btn, BM_CLICK, 0, 0);
                }
                click_tick = GetTickCount();
            }
        }
    }

    TerminateProcess(pi->hProcess, 1);
    WaitForSingleObject(pi->hProcess, KILL_WAIT_MS);
    *out_killed = 1;
    *out_rc = 1;
}

static void dismiss_error_dialog_and_stop(PROCESS_INFORMATION *pi,
                                          DWORD grace_ms,
                                          int *out_killed,
                                          DWORD *out_rc) {
    DWORD stop_start = GetTickCount();
    HWND clicked_dlg = NULL;
    DWORD click_tick = 0;

    *out_killed = 0;
    *out_rc = 1;

    while ((DWORD)(GetTickCount() - stop_start) < grace_ms) {
        HWND dlg = find_process_dialog(pi->dwProcessId, 0);
        if (dlg != NULL) {
            HWND btn = GetDlgItem(dlg, IDOK);
            if (dlg != clicked_dlg) {
                PostMessageA(dlg, WM_COMMAND, (WPARAM)IDOK, (LPARAM)btn);
                clicked_dlg = dlg;
                click_tick = GetTickCount();
            } else if ((DWORD)(GetTickCount() - click_tick) >= 1000u) {
                if (btn != NULL) {
                    PostMessageA(btn, BM_CLICK, 0, 0);
                }
                click_tick = GetTickCount();
            }
        }
        if (WaitForSingleObject(pi->hProcess, 100) == WAIT_OBJECT_0) {
            GetExitCodeProcess(pi->hProcess, out_rc);
            *out_killed = 0;
            return;
        }
    }

    TerminateProcess(pi->hProcess, 1);
    WaitForSingleObject(pi->hProcess, KILL_WAIT_MS);
    *out_killed = 1;
    *out_rc = 1;
}

/* --- Display capture & safe restoration --- */

static void capture_display_mode(display_mode_t *m) {
    HDC hdc;
    mem_zero(m, sizeof(*m));
    hdc = GetDC(NULL);
    if (hdc == NULL) {
        return;
    }
    m->w = (DWORD)GetDeviceCaps(hdc, HORZRES);
    m->h = (DWORD)GetDeviceCaps(hdc, VERTRES);
    m->bpp = (DWORD)GetDeviceCaps(hdc, BITSPIXEL);
    ReleaseDC(NULL, hdc);
    if (m->w > 0 && m->h > 0 && m->bpp > 0) {
        m->valid = 1;
    }
}

static void log_disp_change_status(LONG r) {
    if (r == DISP_CHANGE_SUCCESSFUL) {
        log_str("[TD] restore_display=ok\r\n");
    } else if (r == DISP_CHANGE_RESTART) {
        log_str("[TD] restore_display=restart\r\n");
    } else if (r == DISP_CHANGE_BADMODE) {
        log_str("[TD] restore_display=badmode\r\n");
    } else if (r == DISP_CHANGE_FAILED) {
        log_str("[TD] restore_display=failed\r\n");
    } else {
        log_str("[TD] restore_display=err\r\n");
    }
}

static void restore_display_and_desktop(const display_mode_t *before, int forced_kill) {
    display_mode_t after;
    int changed = 0;

    ClipCursor(NULL);
    capture_display_mode(&after);
    if (before->valid && after.valid &&
        (before->w != after.w || before->h != after.h || before->bpp != after.bpp)) {
        changed = 1;
    }

    if (changed || forced_kill) {
        LONG r = ChangeDisplaySettingsA(NULL, 0);
        capture_display_mode(&after);
        if (before->valid &&
            (r != DISP_CHANGE_SUCCESSFUL ||
             !after.valid ||
             before->w != after.w ||
             before->h != after.h ||
             before->bpp != after.bpp)) {
            DEVMODEA dm;
            mem_zero(&dm, sizeof(dm));
            dm.dmSize = (WORD)sizeof(dm);
            dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
            dm.dmPelsWidth = before->w;
            dm.dmPelsHeight = before->h;
            dm.dmBitsPerPel = before->bpp;
            r = ChangeDisplaySettingsA(&dm, 0);
        }
        log_disp_change_status(r);
        InvalidateRect(NULL, NULL, TRUE);
    }
}

/* --- Command-line option parsing (optional "-t <seconds>") --- */

static DWORD parse_timeout_arg(void) {
    const char *p = GetCommandLineA();
    DWORD timeout_sec = DEFAULT_TIMEOUT_SEC;

    if (p == NULL) {
        return timeout_sec;
    }

    /* Skip argv[0] (quoted or unquoted). */
    skip_hspace(&p);
    if (*p == '"') {
        p++;
        while (*p && *p != '"') {
            p++;
        }
        if (*p == '"') {
            p++;
        }
    } else {
        while (*p && !is_hspace(*p)) {
            p++;
        }
    }

    while (*p) {
        skip_hspace(&p);
        if (*p == '\0') {
            break;
        }
        if ((p[0] == '-' || p[0] == '/') &&
            to_lower_ascii(p[1]) == 't' &&
            (p[2] == '\0' || is_hspace(p[2]))) {
            DWORD val = 0;
            p += 2;
            skip_hspace(&p);
            if (parse_uint_bounded(&p, 5, &val)) {
                if (val < MIN_TIMEOUT_SEC) {
                    val = MIN_TIMEOUT_SEC;
                }
                if (val > MAX_TIMEOUT_SEC) {
                    val = MAX_TIMEOUT_SEC;
                }
                timeout_sec = val;
            }
        } else {
            while (*p && !is_hspace(*p)) {
                p++;
            }
        }
    }
    return timeout_sec;
}

/* --- Pre-flight OpenGL DLL check --- */

static int opengl32_available(void) {
    if (file_exists(TD_LOCAL_GL)) {
        return 1;
    }
    if (str_copy(g_tmp_path, sizeof(g_tmp_path), g_win_dir) &&
        str_cat(g_tmp_path, sizeof(g_tmp_path), "\\SYSTEM\\OPENGL32.DLL") &&
        file_exists(g_tmp_path)) {
        return 1;
    }
    if (SearchPathA(NULL, "OPENGL32.DLL", NULL, (DWORD)sizeof(g_tmp_path), g_tmp_path, NULL) != 0) {
        return 1;
    }
    return 0;
}

#ifdef G9_Q2TEST
/* The test release opens a UDP socket even during local demo playback.
 * With no TCP/IP binding it can leave a modal "UDP_OpenSocket: socket:"
 * error with no IDOK button. Probe only socket creation, never bind, resolve
 * a name, send traffic or dismiss a system dialog. Keep shell recovery
 * working when Winsock itself is missing. */
static int udp_available(void) {
    typedef int (WINAPI *startup_fn)(WORD, LPWSADATA);
    typedef SOCKET (WINAPI *socket_fn)(int, int, int);
    typedef int (WINAPI *close_fn)(SOCKET);
    typedef int (WINAPI *cleanup_fn)(void);
    WSADATA data;
    int ok = 0;
    if (!str_copy(g_tmp_path, sizeof(g_tmp_path), g_win_dir) ||
        !str_cat(g_tmp_path, sizeof(g_tmp_path), "\\SYSTEM\\WSOCK32.DLL") ||
        !file_exists(g_tmp_path)) return 0;
    HMODULE dll = LoadLibraryA(g_tmp_path);
    if (!dll) return 0;
    startup_fn startup = (startup_fn)(void *)GetProcAddress(dll, "WSAStartup");
    socket_fn create = (socket_fn)(void *)GetProcAddress(dll, "socket");
    close_fn release = (close_fn)(void *)GetProcAddress(dll, "closesocket");
    cleanup_fn cleanup = (cleanup_fn)(void *)GetProcAddress(dll, "WSACleanup");
    if (startup && create && release && cleanup &&
        startup(MAKEWORD(1, 1), &data) == 0) {
        SOCKET sock = create(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (sock != INVALID_SOCKET) ok = release(sock) == 0;
        cleanup();
    }
    FreeLibrary(dll);
    return ok;
}
#endif

/* --- Win95/98SE/Me shell bootstrap --- */

static int bootstrap_shell(int is_win95) {
    int tray_up;
    int shell_is_us;
    DWORD i;

    g_ini_buf[0] = '\0';
    GetPrivateProfileStringA("boot", "shell", "", g_ini_buf, (DWORD)sizeof(g_ini_buf), "system.ini");
    shell_is_us = str_contains_ci(g_ini_buf, "smctest") ||
                  str_contains_ci(g_ini_buf, "timedemo");
    tray_up = (FindWindowA("Shell_TrayWnd", NULL) != NULL);

    if (shell_is_us || (is_win95 && !tray_up)) {
        MSG msg;
        WritePrivateProfileStringA("boot", "shell", "Explorer.exe", "system.ini");
        log_str("[TD] shell=restored\r\n");
        PeekMessageA(&msg, NULL, 0, 0, PM_NOREMOVE);
    }

    if ((is_win95 || shell_is_us) && !tray_up) {
        if (str_copy(g_tmp_path, sizeof(g_tmp_path), g_win_dir) &&
            str_cat(g_tmp_path, sizeof(g_tmp_path), "\\EXPLORER.EXE")) {
            WinExec(g_tmp_path, SW_SHOWNORMAL);
        } else {
            WinExec("C:\\WINDOWS\\EXPLORER.EXE", SW_SHOWNORMAL);
        }
    }

    for (i = 0; i < SHELL_WAIT_POLLS && !FindWindowA("Shell_TrayWnd", NULL); i++) {
        Sleep(250);
    }
    if (!FindWindowA("Shell_TrayWnd", NULL)) {
        return 0;
    }

    if (is_win95 && !tray_up) {
        Sleep(3000);
        if (str_copy(g_tmp_path, sizeof(g_tmp_path), g_win_dir) &&
            str_cat(g_tmp_path, sizeof(g_tmp_path), "\\SYSTEM\\SYSTRAY.EXE 1")) {
            WinExec(g_tmp_path, SW_SHOWNORMAL);
        } else {
            WinExec("C:\\WINDOWS\\SYSTEM\\SYSTRAY.EXE 1", SW_SHOWNORMAL);
        }
        if (file_exists("C:\\G9X\\G9START.EXE")) {
            WinExec("C:\\G9X\\G9START.EXE", SW_SHOWNORMAL);
        }
    }

    log_str("[G9LAB] Explorer\r\n");
    return 1;
}

/* --- Entry point (no CRT) --- */

void WINAPI WinMainCRTStartup(void) {
    DWORD ver;
    OSVERSIONINFOA osvi;
    DWORD build;
    int is_win95 = 0;
    const char *os_tag = "9x";
    DWORD timeout_sec;
    DWORD timeout_ms;
    display_mode_t mode_before;
    DWORD orig_dir_len;
    UINT prev_err_mode;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD start_tick;
    DWORD next_hb_ms;
    DWORD elapsed_ms = 0;
    DWORD elapsed_sec = 0;
    DWORD exit_code = 1;
    DWORD log_bytes = 0;
    int log_src = LOG_NONE;
    int have_result = 0;
    int exited_self = 0;
    int forced_kill = 0;
    int timed_out = 0;
    int dialog_err = 0;
    int dialog_seen = 0;
    DWORD dialog_seen_tick = 0;
    timedemo_result_t result;

    /* 1. Verify genuine Windows 95/98/Me before any Ring-3 COM1 port I/O or side effects. */
    g_allow_com1 = 0;
    ver = GetVersion();
    mem_zero(&osvi, sizeof(osvi));
    osvi.dwOSVersionInfoSize = sizeof(osvi);

    if (GetModuleHandleA("ntdll.dll") != NULL ||
        (ver & 0x80000000u) == 0 ||
        LOBYTE(LOWORD(ver)) != 4 ||
        !GetVersionExA(&osvi) ||
        osvi.dwPlatformId != VER_PLATFORM_WIN32_WINDOWS ||
        osvi.dwMajorVersion != 4) {
        log_str("[TD] start os=non9x\r\n");
        log_str("[TD] status=fail reason=os\r\n");
        ExitProcess(10);
    }

    g_allow_com1 = 1;
    build = osvi.dwBuildNumber & 0xFFFFu;
    if (osvi.dwMinorVersion == 0) {
        is_win95 = 1;
        os_tag = "95";
    } else if (osvi.dwMinorVersion == 10) {
        os_tag = (build >= 2222u) ? "98se" : "98fe";
    } else if (osvi.dwMinorVersion == 90) {
        os_tag = "me";
    }

    log_str("[TD] start os=");
    log_str(os_tag);
    log_str(" build=");
    log_u32(build);
    log_str("\r\n");

    /* Resolve Windows directory (fallback C:\WINDOWS). */
    {
        UINT wlen = GetWindowsDirectoryA(g_win_dir, (UINT)sizeof(g_win_dir));
        if (wlen == 0 || wlen >= (UINT)sizeof(g_win_dir)) {
            str_copy(g_win_dir, sizeof(g_win_dir), "C:\\WINDOWS");
        } else if (wlen > 3 && g_win_dir[wlen - 1] == '\\') {
            g_win_dir[wlen - 1] = '\0';
        }
    }

    /* 2. Preserve Win95 one-shot shell restore and wait for Explorer on all Win9x editions. */
    if (!bootstrap_shell(is_win95)) {
        log_str("[TD] status=fail reason=shell\r\n");
        ExitProcess(3);
    }

    /* 3. Pre-flight verification (fail closed before launching game). */
    if (!file_exists(TD_EXE)) {
        log_str("[TD] status=fail reason=no_exe\r\n");
        ExitProcess(11);
    }
#ifdef G9_UTENTRY
    if (!file_exists(TD_DIR "\\UT_GL.INI") || !file_exists(TD_DIR "\\OpenGLDrv.dll") ||
        !file_exists("C:\\UT\\Maps\\Entry.unr")) {
        log_str("[TD] status=fail reason=no_module\r\n");
        ExitProcess(12);
    }
#else
#ifdef G9_Q2TEST
    if (!file_exists("C:\\Q\\REF_GL.DLL") || !file_exists("C:\\Q\\GAMEX86.DLL")) {
        log_str("[TD] status=fail reason=no_module\r\n");
        ExitProcess(12);
    }
    if (!file_exists(TD_PAK0)) {
#else
    if (!file_exists(TD_PAK0) && !file_exists(TD_GFXWAD)) {
#endif
        log_str("[TD] status=fail reason=no_pak\r\n");
        ExitProcess(12);
    }
#endif
    if (!opengl32_available()) {
        log_str("[TD] status=fail reason=no_gl\r\n");
        ExitProcess(13);
    }
#ifdef G9_Q2TEST
    if (!udp_available()) {
        log_str("[TD] status=fail reason=udp\r\n");
        ExitProcess(17);
    }
#endif
    if (!remove_if_exists(TD_LOG_ID1) || !remove_if_exists(TD_LOG_ROOT)) {
        log_str("[TD] status=fail reason=stale_log\r\n");
        ExitProcess(14);
    }

    orig_dir_len = GetCurrentDirectoryA((DWORD)sizeof(g_orig_dir), g_orig_dir);
    if (!SetCurrentDirectoryA(TD_DIR)) {
        log_str("[TD] status=fail reason=chdir\r\n");
        ExitProcess(15);
    }

    /* 4. Capture desktop mode and suppress blocking fault/missing-file dialogs in child. */
    timeout_sec = parse_timeout_arg();
    timeout_ms = timeout_sec * 1000u;

    capture_display_mode(&mode_before);
    if (mode_before.valid) {
        log_str("[TD] mode w=");
        log_u32(mode_before.w);
        log_str(" h=");
        log_u32(mode_before.h);
        log_str(" bpp=");
        log_u32(mode_before.bpp);
        log_str("\r\n");
    }

    prev_err_mode = SetErrorMode(SEM_FAILCRITICALERRORS |
                                 SEM_NOGPFAULTERRORBOX |
                                 SEM_NOOPENFILEERRORBOX);

    /* 5. Launch the selected local client. */
    mem_zero(&si, sizeof(si));
    mem_zero(&pi, sizeof(pi));
    mem_zero(&result, sizeof(result));
    si.cb = sizeof(si);
    str_copy(g_cmd_buf, sizeof(g_cmd_buf), TD_CMD);

    log_str("[TD] launch game=" TD_GAME TD_LAUNCH);
    log_u32(timeout_sec);
    log_str("\r\n");

    if (!CreateProcessA(NULL, g_cmd_buf, NULL, NULL, FALSE, 0, NULL, TD_DIR, &si, &pi)) {
        DWORD err = GetLastError();
        SetErrorMode(prev_err_mode);
        if (orig_dir_len > 0 && orig_dir_len < (DWORD)sizeof(g_orig_dir)) {
            SetCurrentDirectoryA(g_orig_dir);
        }
        log_str("[TD] launch_err=");
        log_u32(err);
        log_str("\r\n");
        log_str("[TD] status=fail reason=spawn\r\n");
        ExitProcess(16);
    }

    /* 6. Monitor process and QCONSOLE.LOG until timedemo finishes, errors, exits, or times out. */
    start_tick = GetTickCount();
    next_hb_ms = HEARTBEAT_INTERVAL_MS;

    for (;;) {
        DWORD wr = WaitForSingleObject(pi.hProcess, POLL_INTERVAL_MS);
        elapsed_ms = (DWORD)(GetTickCount() - start_tick);
        elapsed_sec = elapsed_ms / 1000u;

        if (wr == WAIT_OBJECT_0) {
            exited_self = 1;
            GetExitCodeProcess(pi.hProcess, &exit_code);
            break;
        }

        if (scan_logs(&result, 0, &log_src, &log_bytes)) {
            have_result = 1;
            log_str("[TD] parsed_live=1 elapsed=");
            log_u32(elapsed_sec);
            log_str("\r\n");
            /* Brief settle so GLQuake returns to its message loop (or exits on its own). */
            if (WaitForSingleObject(pi.hProcess, 250) == WAIT_OBJECT_0) {
                exited_self = 1;
                GetExitCodeProcess(pi.hProcess, &exit_code);
            } else {
                stop_game_process(&pi, GRACE_EXIT_MS, &forced_kill, &exit_code);
            }
            break;
        }

        /* Detect persistent modal error dialogs (e.g. Quake Sys_Error MessageBox). */
        if (find_process_dialog(pi.dwProcessId, 0) != NULL) {
            if (!dialog_seen) {
                dialog_seen = 1;
                dialog_seen_tick = GetTickCount();
            } else if ((DWORD)(GetTickCount() - dialog_seen_tick) >= DIALOG_PERSIST_MS) {
                if (scan_logs(&result, 0, &log_src, &log_bytes)) {
                    have_result = 1;
                } else {
                    dialog_err = 1;
                    log_str("[TD] dialog=error elapsed=");
                    log_u32(elapsed_sec);
                    log_str("\r\n");
                }
                dismiss_error_dialog_and_stop(&pi, GRACE_EXIT_MS, &forced_kill, &exit_code);
                break;
            }
        } else {
            dialog_seen = 0;
        }

        if (elapsed_ms >= timeout_ms) {
            timed_out = 1;
            log_str("[TD] timeout=1 elapsed=");
            log_u32(elapsed_sec);
            log_str("\r\n");
            stop_game_process(&pi, TIMEOUT_GRACE_MS, &forced_kill, &exit_code);
            break;
        }

        if (elapsed_ms >= next_hb_ms) {
            while (next_hb_ms <= elapsed_ms) {
                next_hb_ms += HEARTBEAT_INTERVAL_MS;
            }
            log_str("[TD] wait=");
            log_u32(elapsed_sec);
            log_str(" log_bytes=");
            log_u32(log_bytes);
            log_str("\r\n");
        }
    }

    if (exited_self) {
        log_str("[TD] stop=self elapsed=");
        log_u32(elapsed_sec);
        log_str(" rc=");
        log_u32(exit_code);
        log_str("\r\n");
    } else if (forced_kill) {
        log_str("[TD] stop=killed\r\n");
    } else {
        log_str("[TD] stop=graceful rc=");
        log_u32(exit_code);
        log_str("\r\n");
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    /* 7. Always restore process error mode, cwd, cursor clip and desktop display mode. */
    SetErrorMode(prev_err_mode);
    if (orig_dir_len > 0 && orig_dir_len < (DWORD)sizeof(g_orig_dir)) {
        SetCurrentDirectoryA(g_orig_dir);
    }
    restore_display_and_desktop(&mode_before, forced_kill);

    /* 8. Final log scan after process exit (now allowing unterminated final line). */
    if (!timed_out) {
        timedemo_result_t final_res;
        int final_src = LOG_NONE;
        DWORD final_bytes = 0;
        if (scan_logs(&final_res, 1, &final_src, &final_bytes)) {
            mem_copy(&result, &final_res, sizeof(result));
            have_result = 1;
        }
        log_src = final_src;
        log_bytes = final_bytes;
    } else {
        timedemo_result_t ignored;
        scan_logs(&ignored, 1, &log_src, &log_bytes);
    }

    log_str("[TD] log=");
    if (log_src == LOG_ID1) {
        log_str(TD_DATA);
    } else if (log_src == LOG_ROOT) {
        log_str("root");
    } else {
        log_str("none");
    }
    log_str(" bytes=");
    log_u32(log_bytes);
    log_str("\r\n");

    /* 9. Emit verified measured result or explicit failure reason (never fabricate). */
    if (timed_out) {
        log_str("[TD] status=fail reason=timeout\r\n");
        ExitProcess(20);
    }
    if (dialog_err && !have_result) {
        log_str("[TD] status=fail reason=dialog\r\n");
        ExitProcess(21);
    }
    if (!TD_SCORE) {
        log_str("[TD] status=unscored reason=playback\r\n");
        ExitProcess(15);
    }
    if (have_result) {
        log_str("[TD] result frames=");
        log_u32(result.frames);
        log_str(" sec=");
        log_dec(result.sec_int, result.sec_frac, result.sec_frac_len);
        if (result.has_fps) {
            log_str(" fps=");
            log_dec(result.fps_int, result.fps_frac, result.fps_frac_len);
        }
        log_str("\r\n");
        log_str("[TD] status=pass\r\n");
        ExitProcess(0);
    }
    if (log_src == LOG_NONE) {
        log_str("[TD] status=fail reason=no_log\r\n");
        ExitProcess(22);
    }
    if (log_bytes == 0) {
        log_str("[TD] status=fail reason=empty_log\r\n");
        ExitProcess(23);
    }

    log_str("[TD] status=fail reason=no_result\r\n");
    ExitProcess(24);
}
