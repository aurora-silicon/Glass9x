/*
 * Glass9x Win9x APM Acceptance Probe (G9XAPM.EXE)
 * Read-only Win32 i486 (PE subsystem 4.0, ANSI, no CRT, windowless GUI) probe.
 * Compatible with Windows 95, 98, 98 SE and Me. Dynamically resolves
 * KERNEL32!GetSystemPowerStatus, polls 3 times spaced 3s apart without
 * disrupting the UI, cross-checks against the AuroraCsm G9SM record at
 * 0x000FD000 when present, and writes C:\G9X\APMWIN.TXT.
 * Performs no power actions and no hardware I/O.
 */
#include <windows.h>

#define POLL_COUNT       3u
#define POLL_INTERVAL_MS 3000u
#define REPORT_CAP       4096u

#define SMC_ADDR         0x000FD000u
#define SMC_SIZE         32u
#define SMC_MAGIC        0x4D533947u /* ASCII "G9SM" little-endian */
#define SMC_VERSION      1u
#define SMC_RETRIES      8u

enum {
    B_BATT = 0x0001u,
    B_EXT  = 0x0002u,
    B_CHG  = 0x0004u
};

enum {
    G9_OK = 0,
    G9_UNREADABLE,
    G9_NO_SIG,
    G9_BAD_VER,
    G9_BAD_SIZE,
    G9_BAD_VALID,
    G9_BAD_RSV,
    G9_SEQ_ZERO,
    G9_UNSTABLE
};

enum {
    CMP_NA = 0,
    CMP_MATCH,
    CMP_NEAR,
    CMP_PARTIAL,
    CMP_MISMATCH
};

typedef struct {
    BYTE  ac_line_status;
    BYTE  battery_flag;
    BYTE  battery_life_percent;
    BYTE  reserved1;
    DWORD battery_life_time;
    DWORD battery_full_life_time;
} G9xPowerStatus;

typedef char assert_sps_size[(sizeof(G9xPowerStatus) == 12u) ? 1 : -1];
typedef char assert_sps_match[(sizeof(G9xPowerStatus) == sizeof(SYSTEM_POWER_STATUS)) ? 1 : -1];

typedef BOOL (WINAPI *GetSystemPowerStatusFn)(G9xPowerStatus *);

typedef struct {
    int   status;
    DWORD seq;
    WORD  valid_raw;
    int   batt_state; /* 0=na, 1=ok, 2=invalid */
    int   ext_state;
    int   chg_state;
    BYTE  batt_pct;
    BYTE  ext_pwr;
    BYTE  charging;
} G9smSample;

typedef struct {
    char *buf;
    DWORD len;
    DWORD cap;
    int   truncated;
} StrBuf;

/* Initialized writable globals ensure a valid non-zero PE32 BaseOfData on Win95. */
static char g_dir_path[]    = "C:\\G9X";
static char g_report_path[] = "C:\\G9X\\APMWIN.TXT";
static char g_report_buf[REPORT_CAP];

static void ZeroBytes(void *p, DWORD n) {
    volatile unsigned char *b = (volatile unsigned char *)p;
    DWORD i;
    for (i = 0u; i < n; i++) b[i] = 0u;
}

static void BufInit(StrBuf *sb, char *mem, DWORD cap) {
    sb->buf = mem;
    sb->len = 0u;
    sb->cap = cap;
    sb->truncated = 0;
    if (cap > 0u) mem[0] = '\0';
}

static void BufCh(StrBuf *sb, char c) {
    if (sb->len + 1u < sb->cap) {
        sb->buf[sb->len++] = c;
        sb->buf[sb->len] = '\0';
    } else {
        sb->truncated = 1;
    }
}

static void BufStr(StrBuf *sb, const char *s) {
    while (*s) BufCh(sb, *s++);
}

static void BufCrlf(StrBuf *sb) {
    BufCh(sb, '\r');
    BufCh(sb, '\n');
}

static void BufU32(StrBuf *sb, DWORD v) {
    char t[10];
    DWORD n = 0u;
    do {
        t[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u);
    while (n > 0u) BufCh(sb, t[--n]);
}

static void BufSignedDelta(StrBuf *sb, int v) {
    if (v > 0) {
        BufCh(sb, '+');
        BufU32(sb, (DWORD)v);
    } else if (v < 0) {
        BufCh(sb, '-');
        BufU32(sb, (DWORD)(-v));
    } else {
        BufCh(sb, '0');
    }
}

static void BufHexN(StrBuf *sb, DWORD v, int digits) {
    static const char hx[] = "0123456789ABCDEF";
    int sh;
    BufStr(sb, "0x");
    for (sh = (digits - 1) * 4; sh >= 0; sh -= 4) {
        BufCh(sb, hx[(v >> (unsigned int)sh) & 0xFu]);
    }
}

static WORD RdU16(const BYTE *p) {
    return (WORD)((unsigned int)p[0] | ((unsigned int)p[1] << 8));
}

static DWORD RdU32(const BYTE *p) {
    return (DWORD)p[0] |
           ((DWORD)p[1] << 8) |
           ((DWORD)p[2] << 16) |
           ((DWORD)p[3] << 24);
}

static void ReadG9sm(G9smSample *out) {
    const volatile BYTE  *base = (const volatile BYTE  *)(UINT_PTR)SMC_ADDR;
    const volatile DWORD *seqp = (const volatile DWORD *)(UINT_PTR)(SMC_ADDR + 8u);
    BYTE raw[SMC_SIZE];
    DWORD seq1 = 0u, seq2 = 0u, seqm = 0u, t, i;
    WORD valid;
    int stable = 0;

    ZeroBytes(out, (DWORD)sizeof(*out));
    if (IsBadReadPtr((const void *)(UINT_PTR)SMC_ADDR, SMC_SIZE)) {
        out->status = G9_UNREADABLE;
        return;
    }

    for (t = 0u; t < SMC_RETRIES; t++) {
        seq1 = *seqp;
        __asm__ __volatile__("" ::: "memory");
        for (i = 0u; i < SMC_SIZE; i++) raw[i] = base[i];
        __asm__ __volatile__("" ::: "memory");
        seq2 = *seqp;
        seqm = RdU32(raw + 8u);
        if (seq1 != 0u && (seq1 & 1u) == 0u && seq1 == seq2 && seq1 == seqm) {
            stable = 1;
            break;
        }
    }

    if (RdU32(raw + 0u) != SMC_MAGIC) { out->status = G9_NO_SIG;   return; }
    if (raw[4] != SMC_VERSION)        { out->status = G9_BAD_VER;  return; }
    if (raw[5] != SMC_SIZE)           { out->status = G9_BAD_SIZE; return; }
    if (!stable) {
        out->status = (seq1 == 0u && seq2 == 0u && seqm == 0u) ? G9_SEQ_ZERO : G9_UNSTABLE;
        return;
    }
    valid = RdU16(raw + 6u);
    if ((valid & 0xFC00u) != 0u)      { out->status = G9_BAD_VALID; return; }
    if (RdU32(raw + 28u) != 0u)       { out->status = G9_BAD_RSV;   return; }

    out->status = G9_OK;
    out->seq = seq1;
    out->valid_raw = valid;
    out->batt_pct = raw[12];
    out->ext_pwr  = raw[13];
    out->charging = raw[14];

    if (valid & B_BATT) out->batt_state = (out->batt_pct <= 100u) ? 1 : 2;
    if (valid & B_EXT)  out->ext_state  = (out->ext_pwr <= 1u)    ? 1 : 2;
    if (valid & B_CHG)  out->chg_state  = (out->charging <= 1u)   ? 1 : 2;
}

static void AppendAcLine(StrBuf *sb, BYTE ac) {
    BufStr(sb, "ac=");
    if (ac == 0u)       BufStr(sb, "offline(0)");
    else if (ac == 1u)  BufStr(sb, "online(1)");
    else if (ac == 255u) BufStr(sb, "unknown(255)");
    else {
        BufStr(sb, "other(");
        BufHexN(sb, ac, 2);
        BufCh(sb, ')');
    }
}

static void AppendPct(StrBuf *sb, BYTE pct) {
    BufStr(sb, "pct=");
    if (pct <= 100u) {
        BufU32(sb, pct);
        BufCh(sb, '%');
    } else if (pct == 255u) {
        BufStr(sb, "unknown(255)");
    } else {
        BufStr(sb, "invalid(");
        BufU32(sb, pct);
        BufCh(sb, ')');
    }
}

static void AppendFlagTok(StrBuf *sb, int *first, const char *tok) {
    if (!*first) BufCh(sb, '|');
    *first = 0;
    BufStr(sb, tok);
}

static void AppendBattFlags(StrBuf *sb, BYTE fl) {
    int first = 1;
    BufStr(sb, "flags=");
    BufHexN(sb, fl, 2);
    BufCh(sb, '(');
    if (fl == 0xFFu) {
        BufStr(sb, "unknown");
    } else if (fl == 0x00u) {
        BufStr(sb, "normal");
    } else {
        if (fl & 0x01u) AppendFlagTok(sb, &first, "high");
        if (fl & 0x02u) AppendFlagTok(sb, &first, "low");
        if (fl & 0x04u) AppendFlagTok(sb, &first, "critical");
        if (fl & 0x08u) AppendFlagTok(sb, &first, "charging");
        if (fl & 0x80u) AppendFlagTok(sb, &first, "no_battery");
        if (fl & 0x70u) AppendFlagTok(sb, &first, "rsv");
    }
    BufCh(sb, ')');
}

static void AppendLife(StrBuf *sb, const char *key, DWORD sec) {
    BufStr(sb, key);
    BufCh(sb, '=');
    if (sec == 0xFFFFFFFFu) {
        BufStr(sb, "unknown");
    } else {
        BufU32(sb, sec);
        BufCh(sb, 's');
    }
}

static int HasKnownPowerField(const G9xPowerStatus *sps) {
    if (sps->ac_line_status == 0u || sps->ac_line_status == 1u) return 1;
    if (sps->battery_life_percent <= 100u) return 1;
    if (sps->battery_flag != 0xFFu && (sps->battery_flag & 0x70u) == 0u) return 1;
    if (sps->battery_life_time != 0xFFFFFFFFu) return 1;
    if (sps->battery_full_life_time != 0xFFFFFFFFu) return 1;
    return 0;
}

static void AppendG9smLine(StrBuf *sb, const G9smSample *g9) {
    static const char * const err_tok[] = {
        "ok", "unreadable", "no_sig", "bad_ver", "bad_size",
        "bad_valid", "bad_rsv", "seq_zero", "unstable"
    };
    BufStr(sb, "  g9sm: ");
    if (g9->status != G9_OK) {
        BufStr(sb, "unavailable(");
        BufStr(sb, err_tok[g9->status]);
        BufCh(sb, ')');
        BufCrlf(sb);
        return;
    }

    BufStr(sb, "ok seq=");
    BufU32(sb, g9->seq);
    BufStr(sb, " valid=");
    BufHexN(sb, g9->valid_raw, 4);

    BufStr(sb, " pct=");
    if (g9->batt_state == 1)      { BufU32(sb, g9->batt_pct); BufCh(sb, '%'); }
    else if (g9->batt_state == 2) { BufStr(sb, "invalid("); BufU32(sb, g9->batt_pct); BufCh(sb, ')'); }
    else                          { BufStr(sb, "na"); }

    BufStr(sb, " ext=");
    if (g9->ext_state == 1)      { BufU32(sb, g9->ext_pwr); }
    else if (g9->ext_state == 2) { BufStr(sb, "invalid("); BufU32(sb, g9->ext_pwr); BufCh(sb, ')'); }
    else                         { BufStr(sb, "na"); }

    BufStr(sb, " chg=");
    if (g9->chg_state == 1)      { BufU32(sb, g9->charging); }
    else if (g9->chg_state == 2) { BufStr(sb, "invalid("); BufU32(sb, g9->charging); BufCh(sb, ')'); }
    else                         { BufStr(sb, "na"); }

    BufCrlf(sb);
}

static void AppendOsLine(StrBuf *sb) {
    OSVERSIONINFOA osvi;
    DWORD build;
    const char *tag = "other";

    ZeroBytes(&osvi, (DWORD)sizeof(osvi));
    osvi.dwOSVersionInfoSize = (DWORD)sizeof(osvi);
    BufStr(sb, "os: ");
    if (!GetVersionExA(&osvi)) {
        BufStr(sb, "unknown");
        BufCrlf(sb);
        return;
    }

    if (osvi.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS) {
        build = osvi.dwBuildNumber & 0xFFFFu;
        if (osvi.dwMajorVersion == 4u && osvi.dwMinorVersion == 0u) {
            tag = "win95";
        } else if (osvi.dwMajorVersion == 4u && osvi.dwMinorVersion == 10u) {
            tag = (build >= 2222u) ? "win98se" : "win98";
        } else if (osvi.dwMajorVersion == 4u && osvi.dwMinorVersion == 90u) {
            tag = "winme";
        } else {
            tag = "win9x";
        }
    } else if (osvi.dwPlatformId == VER_PLATFORM_WIN32_NT) {
        build = osvi.dwBuildNumber;
        tag = "winnt";
    } else {
        build = osvi.dwBuildNumber;
    }

    BufStr(sb, tag);
    BufCh(sb, ' ');
    BufU32(sb, osvi.dwMajorVersion);
    BufCh(sb, '.');
    BufU32(sb, osvi.dwMinorVersion);
    BufCh(sb, '.');
    BufU32(sb, build);
    BufStr(sb, " (platform=");
    BufU32(sb, osvi.dwPlatformId);
    BufCh(sb, ')');
    BufCrlf(sb);
}

static void AppendShellLine(StrBuf *sb) {
    int has_explorer = (FindWindowA("Shell_TrayWnd", NULL) != NULL);
    int has_systray  = (FindWindowA("SystemTray_Main", NULL) != NULL);
    BufStr(sb, "shell: explorer=");
    BufStr(sb, has_explorer ? "yes" : "no");
    BufStr(sb, " systray=");
    BufStr(sb, has_systray ? "yes" : "no");
    BufCrlf(sb);
}

static int AppendXcheckLine(StrBuf *sb, int api_present, int win32_ok,
                            int win32_known, const G9xPowerStatus *sps,
                            const G9smSample *g9) {
    int ac_c = CMP_NA, pct_c = CMP_NA, chg_c = CMP_NA, batt_c = CMP_NA;
    int win32_no_batt;
    int pct_diff = 0;
    int overall = CMP_NA;

    BufStr(sb, "  xcheck: ");
    if (!api_present) {
        BufStr(sb, "na(win32_unavailable)");
        BufCrlf(sb);
        return CMP_NA;
    }
    if (!win32_ok) {
        BufStr(sb, "na(win32_failed)");
        BufCrlf(sb);
        return CMP_NA;
    }
    if (g9->status != G9_OK) {
        BufStr(sb, "na(g9sm_unavailable)");
        BufCrlf(sb);
        return CMP_NA;
    }

    win32_no_batt = (sps->battery_flag != 0xFFu && (sps->battery_flag & 0x80u) != 0u);

    if (sps->ac_line_status <= 1u && g9->ext_state == 1) {
        ac_c = (sps->ac_line_status == g9->ext_pwr) ? CMP_MATCH : CMP_MISMATCH;
    }
    if (win32_no_batt && g9->batt_state == 1) {
        batt_c = CMP_MISMATCH;
    }
    if (!win32_no_batt && sps->battery_life_percent <= 100u && g9->batt_state == 1) {
        pct_diff = (int)sps->battery_life_percent - (int)g9->batt_pct;
        if (pct_diff == 0)                        pct_c = CMP_MATCH;
        else if (pct_diff >= -2 && pct_diff <= 2) pct_c = CMP_NEAR;
        else                                      pct_c = CMP_MISMATCH;
    }
    if (!win32_no_batt && sps->battery_flag != 0xFFu && g9->chg_state == 1) {
        BYTE wchg = (sps->battery_flag & 0x08u) ? 1u : 0u;
        chg_c = (wchg == g9->charging) ? CMP_MATCH : CMP_MISMATCH;
    }

    if (ac_c == CMP_NA && pct_c == CMP_NA && chg_c == CMP_NA && batt_c == CMP_NA) {
        BufStr(sb, win32_known ? "na(no_overlap)" : "na(win32_unknown)");
        BufCrlf(sb);
        return CMP_NA;
    }

    if (ac_c == CMP_MISMATCH || pct_c == CMP_MISMATCH ||
        chg_c == CMP_MISMATCH || batt_c == CMP_MISMATCH) {
        overall = CMP_MISMATCH;
        BufStr(sb, "mismatch");
    } else if (g9->batt_state == 1 && pct_c == CMP_NA && chg_c == CMP_NA) {
        overall = CMP_PARTIAL;
        BufStr(sb, "partial");
    } else if (pct_c == CMP_NEAR) {
        overall = CMP_NEAR;
        BufStr(sb, "near");
    } else {
        overall = CMP_MATCH;
        BufStr(sb, "match");
    }

    BufStr(sb, " (ac=");
    BufStr(sb, (ac_c == CMP_MATCH) ? "match" : ((ac_c == CMP_MISMATCH) ? "mismatch" : "na"));
    BufStr(sb, " pct_diff=");
    if (pct_c == CMP_NA) BufStr(sb, "na");
    else                 BufSignedDelta(sb, pct_diff);
    BufStr(sb, " chg=");
    BufStr(sb, (chg_c == CMP_MATCH) ? "match" : ((chg_c == CMP_MISMATCH) ? "mismatch" : "na"));
    if (batt_c == CMP_MISMATCH) BufStr(sb, " batt=no_battery");
    BufCh(sb, ')');
    BufCrlf(sb);
    return overall;
}

static int WriteReportFile(const char *data, DWORD len) {
    HANDLE h;
    DWORD written_total = 0u;

    (void)CreateDirectoryA(g_dir_path, NULL);
    h = CreateFileA(g_report_path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;

    while (written_total < len) {
        DWORD chunk = 0u;
        if (!WriteFile(h, data + written_total, len - written_total, &chunk, NULL) || chunk == 0u) {
            CloseHandle(h);
            return 0;
        }
        written_total += chunk;
    }

    if (!FlushFileBuffers(h)) {
        CloseHandle(h);
        return 0;
    }
    if (!CloseHandle(h)) return 0;
    return 1;
}

void __attribute__((noreturn)) WinMainCRTStartup(void) {
    MSG msg;
    StrBuf sb;
    HMODULE hKernel;
    union {
        FARPROC raw;
        GetSystemPowerStatusFn fn;
    } api_ptr;
    int api_present = 0;
    DWORD api_err = 0u;
    DWORD t0, p;
    DWORD win32_ok_polls = 0u;
    DWORD win32_known_polls = 0u;
    DWORD g9sm_ok_polls = 0u;
    int g9sm_has_seq = 0;
    DWORD g9sm_first_seq = 0u;
    int g9sm_seq_adv = 0;
    int xc_any = 0, xc_mismatch = 0, xc_partial = 0, xc_near = 0;
    const char *result_tok;
    UINT exit_code;

    /* Dismiss Explorer startup hourglass immediately without creating a window. */
    ZeroBytes(&msg, (DWORD)sizeof(msg));
    (void)PeekMessageA(&msg, NULL, 0u, 0u, PM_NOREMOVE);

    BufInit(&sb, g_report_buf, (DWORD)sizeof(g_report_buf));

    SetLastError(0u);
    hKernel = GetModuleHandleA("KERNEL32.DLL");
    api_ptr.raw = hKernel ? GetProcAddress(hKernel, "GetSystemPowerStatus") : NULL;
    if (api_ptr.raw != NULL) {
        api_present = 1;
    } else {
        api_err = GetLastError();
    }

    BufStr(&sb, "Glass9x APM Win9x Probe (G9XAPM.EXE)");
    BufCrlf(&sb);
    AppendOsLine(&sb);
    AppendShellLine(&sb);
    if (api_present) {
        BufStr(&sb, "api: present (KERNEL32!GetSystemPowerStatus)");
    } else {
        BufStr(&sb, "api: unavailable (KERNEL32!GetSystemPowerStatus err=");
        BufU32(&sb, api_err);
        BufCh(&sb, ')');
    }
    BufCrlf(&sb);
    BufStr(&sb, "config: polls=");
    BufU32(&sb, POLL_COUNT);
    BufStr(&sb, " interval_ms=");
    BufU32(&sb, POLL_INTERVAL_MS);
    BufStr(&sb, " g9sm_addr=");
    BufHexN(&sb, SMC_ADDR, 8);
    BufCrlf(&sb);

    t0 = GetTickCount();
    for (p = 0u; p < POLL_COUNT; p++) {
        G9xPowerStatus sps;
        G9smSample g9;
        DWORD dt_s = 0u;
        int win32_ok = 0;
        int win32_known = 0;
        DWORD call_err = 0u;
        int xc;

        if (p > 0u) {
            DWORD el;
            Sleep(POLL_INTERVAL_MS);
            el = (DWORD)(GetTickCount() - t0);
            dt_s = (el + 500u) / 1000u;
        }

        /* Pre-fill with unknown sentinels so untouched bytes never read as 0. */
        sps.ac_line_status         = 0xFFu;
        sps.battery_flag           = 0xFFu;
        sps.battery_life_percent   = 0xFFu;
        sps.reserved1              = 0x00u;
        sps.battery_life_time      = 0xFFFFFFFFu;
        sps.battery_full_life_time = 0xFFFFFFFFu;

        if (api_present) {
            SetLastError(0u);
            if (api_ptr.fn(&sps)) {
                win32_ok = 1;
                win32_ok_polls++;
                win32_known = HasKnownPowerField(&sps);
                if (win32_known) win32_known_polls++;
            } else {
                call_err = GetLastError();
            }
        }

        ReadG9sm(&g9);
        if (g9.status == G9_OK) {
            g9sm_ok_polls++;
            if (!g9sm_has_seq) {
                g9sm_has_seq = 1;
                g9sm_first_seq = g9.seq;
            } else if (g9.seq != g9sm_first_seq) {
                g9sm_seq_adv = 1;
            }
        }

        BufCrlf(&sb);
        BufStr(&sb, "poll ");
        BufU32(&sb, p + 1u);
        BufStr(&sb, " (t=");
        BufU32(&sb, dt_s);
        BufStr(&sb, "s):");
        BufCrlf(&sb);

        if (!api_present) {
            BufStr(&sb, "  win32: api_unavailable");
            BufCrlf(&sb);
        } else if (!win32_ok) {
            BufStr(&sb, "  win32: ret=0 err=");
            BufU32(&sb, call_err);
            BufCrlf(&sb);
        } else {
            BufStr(&sb, "  win32: ret=1 ");
            AppendAcLine(&sb, sps.ac_line_status);
            BufCh(&sb, ' ');
            AppendPct(&sb, sps.battery_life_percent);
            BufCh(&sb, ' ');
            AppendBattFlags(&sb, sps.battery_flag);
            BufCrlf(&sb);

            BufStr(&sb, "  win32_time: ");
            AppendLife(&sb, "life", sps.battery_life_time);
            BufCh(&sb, ' ');
            AppendLife(&sb, "full", sps.battery_full_life_time);
            BufStr(&sb, " rsv=");
            BufHexN(&sb, sps.reserved1, 2);
            BufCrlf(&sb);
        }

        AppendG9smLine(&sb, &g9);
        xc = AppendXcheckLine(&sb, api_present, win32_ok, win32_known, &sps, &g9);
        if (xc != CMP_NA) {
            xc_any = 1;
            if (xc == CMP_MISMATCH)     xc_mismatch = 1;
            else if (xc == CMP_PARTIAL) xc_partial = 1;
            else if (xc == CMP_NEAR)    xc_near = 1;
        }
    }

    BufCrlf(&sb);
    BufStr(&sb, "summary: win32_ok=");
    BufU32(&sb, win32_ok_polls);
    BufCh(&sb, '/');
    BufU32(&sb, POLL_COUNT);
    BufStr(&sb, " win32_known=");
    BufU32(&sb, win32_known_polls);
    BufCh(&sb, '/');
    BufU32(&sb, POLL_COUNT);
    BufStr(&sb, " g9sm_ok=");
    BufU32(&sb, g9sm_ok_polls);
    BufCh(&sb, '/');
    BufU32(&sb, POLL_COUNT);
    BufStr(&sb, " g9sm_seq_adv=");
    if (g9sm_ok_polls < 2u) BufStr(&sb, "na");
    else                    BufStr(&sb, g9sm_seq_adv ? "yes" : "no");
    BufStr(&sb, " xcheck=");
    if (!xc_any)          BufStr(&sb, "na");
    else if (xc_mismatch) BufStr(&sb, "mismatch");
    else if (xc_partial)  BufStr(&sb, "partial");
    else if (xc_near)     BufStr(&sb, "near");
    else                  BufStr(&sb, "match");
    BufCrlf(&sb);

    if (!api_present) {
        result_tok = "API_UNAVAILABLE";
        exit_code = 2u;
    } else if (win32_ok_polls < POLL_COUNT) {
        result_tok = "API_FAILED";
        exit_code = 3u;
    } else if (win32_known_polls == 0u) {
        result_tok = "ALL_UNKNOWN";
        exit_code = 4u;
    } else if (xc_mismatch || xc_partial) {
        result_tok = xc_mismatch ? "SMC_MISMATCH" : "SMC_PARTIAL";
        exit_code = 5u;
    } else {
        result_tok = "PASS";
        exit_code = 0u;
    }

    BufStr(&sb, "result: ");
    BufStr(&sb, result_tok);
    BufCrlf(&sb);

    if (sb.truncated) {
        /* Report buffer overflow should never happen with REPORT_CAP=4096. */
        ExitProcess(1u);
    }

    if (!WriteReportFile(sb.buf, sb.len)) {
        ExitProcess(1u);
    }

    ExitProcess(exit_code);
}
