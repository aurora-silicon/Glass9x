/*
 * Glass9x Win9x SMC Telemetry Viewer (G9XSMC.EXE)
 * Read-only Win32 i486 (PE subsystem 4.0, ANSI, no CRT) display for the
 * AuroraCsm 32-byte SMC block at linear 0x000FD000 (BIOS ROM + 0xD000).
 * Compatible with Windows 95, 98, 98 SE and Me; no writes to disk/registry/SMC,
 * no fan overrides, no audio, no automatic shutdown and no fake sleep.
 * On verified Win9x AuroraCsm hosts only (suppressible via /nomarkers), emits
 * fixed ASCII transition markers on COM1 (0x3F8) for lab evidence.
 */
#ifndef G9_SMC_HOST_TEST
#include <windows.h>
#include <shellapi.h>
#endif

#ifndef WM_POWERBROADCAST
#define WM_POWERBROADCAST           0x0218u
#endif
#ifndef PBT_APMQUERYSUSPEND
#define PBT_APMQUERYSUSPEND         0x0000u
#endif
#ifndef PBT_APMQUERYSTANDBY
#define PBT_APMQUERYSTANDBY         0x0001u
#endif
#ifndef PBT_APMQUERYSUSPENDFAILED
#define PBT_APMQUERYSUSPENDFAILED   0x0002u
#endif
#ifndef PBT_APMQUERYSTANDBYFAILED
#define PBT_APMQUERYSTANDBYFAILED   0x0003u
#endif
#ifndef PBT_APMSUSPEND
#define PBT_APMSUSPEND              0x0004u
#endif
#ifndef PBT_APMSTANDBY
#define PBT_APMSTANDBY              0x0005u
#endif
#ifndef PBT_APMRESUMECRITICAL
#define PBT_APMRESUMECRITICAL       0x0006u
#endif
#ifndef PBT_APMRESUMESUSPEND
#define PBT_APMRESUMESUSPEND        0x0007u
#endif
#ifndef PBT_APMRESUMESTANDBY
#define PBT_APMRESUMESTANDBY        0x0008u
#endif
#ifndef PBT_APMBATTERYLOW
#define PBT_APMBATTERYLOW           0x0009u
#endif
#ifndef PBT_APMPOWERSTATUSCHANGE
#define PBT_APMPOWERSTATUSCHANGE    0x000Au
#endif
#ifndef PBT_APMRESUMEAUTOMATIC
#define PBT_APMRESUMEAUTOMATIC      0x0012u
#endif

#define APP_CLASS      "Glass9xSmcMonitor"
#define APP_TITLE      "Glass9x SMC Monitor"
#define CLIENT_W       420
#define CLIENT_H       332
#define TIMER_POLL     1u
#define POLL_MS        2000u
#define STALE_MS       10000u
#define SMC_ADDR       0x000FD000u
#define SMC_SIZE       32u
#define SMC_MAGIC      0x4D533947u /* ASCII "G9SM" little-endian */
#define SMC_VERSION    1u
#define SMC_VALID_MASK 0x03FFu
#define SMC_RETRIES    8u
#define BIOS_RSDP_ADDR 0x000E0000u
#define BIOS_RSDP_LEN  36u
#define BIOS_BNR_ADDR  0x000FE000u
#define BIOS_BNR_LEN   32u

#define BATT_LOW_PCT   15u
#define BATT_CRIT_PCT  5u

enum {
    B_BATT = 0x0001u, B_EXT = 0x0002u, B_CHG = 0x0004u, B_POL = 0x0008u,
    B_SOC  = 0x0010u, B_BTMP = 0x0020u, B_F0 = 0x0040u, B_F1 = 0x0080u,
    B_F0M  = 0x0100u, B_F1M = 0x0200u
};
enum {
    ST_OK = 0, ST_INACCESSIBLE, ST_NO_SIG, ST_BAD_VER, ST_BAD_SIZE,
    ST_BAD_VALID, ST_BAD_RSV, ST_SEQ_ZERO, ST_UNSTABLE
};
enum {
    TG_NA = 0, TG_OFF, TG_UNCERTAIN, TG_HIGH, TG_VERY_HIGH, TG_HELD_HIGH, TG_HELD_VERY_HIGH
};
enum {
    TG_HOLD_HYST = 0, TG_HOLD_NOSENSOR, TG_HOLD_STALE
};
enum {
    BATT_NA = 0, BATT_OK, BATT_LOW, BATT_CRIT
};
enum {
    EVT_NONE = 0, EVT_STATUS, EVT_SUSPENDING, EVT_RESUMED, EVT_SUSPEND_DENIED, EVT_BATT_LOW
};
enum {
    MSTATE_UNAVAIL = 0, MSTATE_WAITING, MSTATE_RESUMED_WAIT, MSTATE_LIVE,
    MSTATE_PARTIAL, MSTATE_STALE, MSTATE_RANGE_ERR
};
enum {
    MTRAY_OFF = 0, MTRAY_NATIVE, MTRAY_FALLBACK
};

typedef struct {
    int   status, has_seq, seen_advance, stale, resumed_wait, suspended, ending_session;
    DWORD seq, last_seq, last_tick, age_sec;
    WORD  valid_raw, ok_mask, bad_mask;
    BYTE  batt_pct, ext_pwr, charging, fan_policy;
    int   soc_dc, batt_dc;
    WORD  fan0_rpm, fan1_rpm, fan0_max, fan1_max;

    /* Derived thermal guard and battery-warning state */
    int   tg_state, tg_hold_reason, fans_zero_hot;
    int   batt_alert, pbt_batt_low;
    int   ac_track_active, ac_draining;
    BYTE  ac_track_peak, ac_last_pct;

    /* Last Win32 GetSystemPowerStatus snapshot (read-only) */
    int   win32_ok, win32_has_batt, win32_no_batt;
    BYTE  win32_ac, win32_flag, win32_pct;

    /* Win9x WM_POWERBROADCAST tracking */
    int   last_evt;
    DWORD status_evt_cnt, resume_cnt, suspend_denied_cnt, low_evt_cnt;
} SmcState;

typedef struct { char *buf; DWORD len, cap; } StrBuf;

static SmcState g_s;
/* Initialized writable global ensures a valid non-zero PE32 BaseOfData. */
static RECT g_banner_rc = { 0, 0, CLIENT_W, 30 };
static char g_title_cache[96];

/* Transition-only COM1 fixed marker state (gated to Win9x AuroraCsm hosts) */
static int g_markers_enabled;
static int g_m_state = -1;
static int g_m_ac = -1;
static int g_m_chg = -1;
static int g_m_batt = -1;
static int g_m_guard = -1;
static int g_m_fans_hot = 0;
static int g_m_tray = -1;

static void ZeroBytes(void *p, DWORD n) {
    volatile unsigned char *b = (volatile unsigned char *)p;
    DWORD i; for (i = 0u; i < n; i++) b[i] = 0u;
}
static void BufInit(StrBuf *sb, char *m, DWORD cap) {
    sb->buf = m; sb->len = 0u; sb->cap = cap; if (cap > 0u) m[0] = '\0';
}
static void BufCh(StrBuf *sb, char c) {
    if (sb->len + 1u < sb->cap) { sb->buf[sb->len++] = c; sb->buf[sb->len] = '\0'; }
}
static void BufStr(StrBuf *sb, const char *s) { while (*s) BufCh(sb, *s++); }
static void BufU32(StrBuf *sb, DWORD v) {
    char t[10]; DWORD n = 0u;
    do { t[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v != 0u);
    while (n > 0u) BufCh(sb, t[--n]);
}
static void BufHex16(StrBuf *sb, WORD v) {
    static const char hx[] = "0123456789ABCDEF";
    int sh; BufStr(sb, "0x");
    for (sh = 12; sh >= 0; sh -= 4) BufCh(sb, hx[(v >> (unsigned int)sh) & 0xFu]);
}
static void BufDeciC(StrBuf *sb, int dc) {
    DWORD a = (dc < 0) ? (BufCh(sb, '-'), (DWORD)(-dc)) : (DWORD)dc;
    BufU32(sb, a / 10u); BufCh(sb, '.'); BufCh(sb, (char)('0' + (a % 10u))); BufStr(sb, " C");
}
static int StrEq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static void StrCopyBounded(char *dst, DWORD cap, const char *src) {
    DWORD i = 0u;
    if (cap == 0u) return;
    while (src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}
static char AsciiLower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}
static int MemEqLit(const BYTE *buf, const char *lit, DWORD len) {
    DWORD i;
    for (i = 0u; i < len; i++) {
        if (buf[i] != (BYTE)lit[i]) return 0;
    }
    return 1;
}
static BYTE SumBytes(const BYTE *p, DWORD n) {
    BYTE s = 0u; DWORD i;
    for (i = 0u; i < n; i++) s = (BYTE)(s + p[i]);
    return s;
}

static WORD  RdU16(const BYTE *p) { return (WORD)((unsigned int)p[0] | ((unsigned int)p[1] << 8)); }
static DWORD RdU32(const BYTE *p) { return (DWORD)p[0] | ((DWORD)p[1] << 8) | ((DWORD)p[2] << 16) | ((DWORD)p[3] << 24); }
static int   RdI16(const BYTE *p) { unsigned int u = RdU16(p); return (u & 0x8000u) ? ((int)u - 65536) : (int)u; }

/* Safe read-only BIOS probe helper (zero writes, zero port I/O). */
static int ReadBiosBytes(DWORD addr, BYTE *dst, DWORD len) {
#ifdef G9_SMC_HOST_TEST
    return g9_smc_host_read_phys(addr, dst, len);
#else
    const volatile BYTE *src;
    DWORD i;
    if (len == 0u || addr < 0x000C0000u || len > 0x00040000u || addr + len > 0x00100000u)
        return 0;
    if (IsBadReadPtr((const void *)(UINT_PTR)addr, (UINT_PTR)len))
        return 0;
    src = (const volatile BYTE *)(UINT_PTR)addr;
    for (i = 0u; i < len; i++) dst[i] = src[i];
    return 1;
#endif
}

static int CmdHasFlag(const char *cmd, const char *flag) {
    DWORD flen = 0u;
    if (!cmd) return 0;
    while (flag[flen]) flen++;
    while (*cmd) {
        while (*cmd == ' ' || *cmd == '\t') cmd++;
        if (*cmd == '/' || *cmd == '-') {
            DWORD i = 0u;
            const char *tok = cmd + 1;
            while (i < flen && tok[i] && AsciiLower(tok[i]) == AsciiLower(flag[i])) i++;
            if (i == flen && (tok[i] == '\0' || tok[i] == ' ' || tok[i] == '\t')) return 1;
        }
        while (*cmd && *cmd != ' ' && *cmd != '\t') cmd++;
    }
    return 0;
}

static void EmitMarker(const char *lit) {
    if (!g_markers_enabled || !lit) return;
    for (; *lit; lit++) {
#ifdef G9_SMC_HOST_TEST
        g9_smc_host_serial_byte((BYTE)*lit);
#else
        __asm__ __volatile__("outb %%al,%%dx" : : "a"((BYTE)*lit), "d"((WORD)0x3F8u));
#endif
    }
}

/* Gate COM1 0x3F8 fixed markers strictly to Win9x on AuroraCsm. */
static void InitMarkers(void) {
    OSVERSIONINFOA osvi;
    BYTE buf[BIOS_RSDP_LEN];
    int aurora = 0;

    g_markers_enabled = 0;
    if (CmdHasFlag(GetCommandLineA(), "nomarkers")) return;

    ZeroBytes(&osvi, (DWORD)sizeof(osvi));
    osvi.dwOSVersionInfoSize = (DWORD)sizeof(osvi);
    if (!GetVersionExA(&osvi)) return;
    if (osvi.dwPlatformId != VER_PLATFORM_WIN32_WINDOWS || osvi.dwMajorVersion != 4u) return;

    if (ReadBiosBytes(BIOS_BNR_ADDR, buf, BIOS_BNR_LEN) && MemEqLit(buf, "Aurora CSM", 10u)) {
        aurora = 1;
    } else if (ReadBiosBytes(BIOS_RSDP_ADDR, buf, BIOS_RSDP_LEN) &&
               MemEqLit(buf, "RSD PTR ", 8u) &&
               MemEqLit(buf + 9, "AURORA", 6u) &&
               SumBytes(buf, 20u) == 0u &&
               (buf[15] < 2u || (RdU32(buf + 20) == BIOS_RSDP_LEN && SumBytes(buf, BIOS_RSDP_LEN) == 0u))) {
        aurora = 1;
    }
    g_markers_enabled = aurora;
}

static void ResetTrack(int st) {
    g_s.status = st; g_s.has_seq = 0; g_s.seen_advance = 0; g_s.stale = 0; g_s.resumed_wait = 0;
    g_s.seq = 0u; g_s.age_sec = 0u; g_s.valid_raw = 0u; g_s.ok_mask = 0u; g_s.bad_mask = 0u;
    g_s.ac_track_active = 0; g_s.ac_draining = 0; g_s.fans_zero_hot = 0;
    if (st == ST_UNSTABLE) {
        if (g_s.tg_state == TG_VERY_HIGH || g_s.tg_state == TG_HELD_VERY_HIGH) {
            g_s.tg_state = TG_HELD_VERY_HIGH; g_s.tg_hold_reason = TG_HOLD_NOSENSOR;
        } else if (g_s.tg_state == TG_HIGH || g_s.tg_state == TG_HELD_HIGH) {
            g_s.tg_state = TG_HELD_HIGH; g_s.tg_hold_reason = TG_HOLD_NOSENSOR;
        } else {
            g_s.tg_state = TG_NA;
        }
    } else {
        g_s.tg_state = TG_NA;
    }
}

static void CheckRange(WORD bit, int ok) {
    if ((g_s.valid_raw & bit) == 0u) return;
    if (ok) g_s.ok_mask = (WORD)(g_s.ok_mask | bit);
    else    g_s.bad_mask = (WORD)(g_s.bad_mask | bit);
}

/* G9SM v1 has no firmware delay field. Report temperature bands only. */
static void UpdateThermalGuard(void) {
    if (g_s.status != ST_OK) return;

    if (g_s.stale) {
        if (g_s.tg_state == TG_VERY_HIGH || g_s.tg_state == TG_HELD_VERY_HIGH) {
            g_s.tg_state = TG_HELD_VERY_HIGH; g_s.tg_hold_reason = TG_HOLD_STALE;
        } else if (g_s.tg_state == TG_HIGH || g_s.tg_state == TG_HELD_HIGH) {
            g_s.tg_state = TG_HELD_HIGH; g_s.tg_hold_reason = TG_HOLD_STALE;
        } else {
            g_s.tg_state = TG_NA;
        }
        g_s.fans_zero_hot = 0;
        return;
    }

    if ((g_s.ok_mask & B_SOC) && g_s.soc_dc >= 150 && g_s.soc_dc <= 1450) {
        if (g_s.soc_dc >= 950) {
            g_s.tg_state = TG_VERY_HIGH;
        } else if (g_s.soc_dc >= 850) {
            g_s.tg_state = TG_HIGH;
        } else if (g_s.soc_dc <= 800) {
            g_s.tg_state = TG_OFF;
        } else {
            /* 80.1..84.9 C hysteresis band */
            if (g_s.tg_state == TG_VERY_HIGH || g_s.tg_state == TG_HELD_VERY_HIGH) {
                g_s.tg_state = TG_HELD_VERY_HIGH; g_s.tg_hold_reason = TG_HOLD_HYST;
            } else if (g_s.tg_state == TG_HIGH || g_s.tg_state == TG_HELD_HIGH) {
                g_s.tg_state = TG_HELD_HIGH; g_s.tg_hold_reason = TG_HOLD_HYST;
            } else if (g_s.tg_state != TG_OFF) {
                g_s.tg_state = TG_UNCERTAIN;
            }
        }
    } else {
        /* Firmware retains any active delay on loss of SoC telemetry. */
        if (g_s.tg_state == TG_VERY_HIGH || g_s.tg_state == TG_HELD_VERY_HIGH) {
            g_s.tg_state = TG_HELD_VERY_HIGH; g_s.tg_hold_reason = TG_HOLD_NOSENSOR;
        } else if (g_s.tg_state == TG_HIGH || g_s.tg_state == TG_HELD_HIGH) {
            g_s.tg_state = TG_HELD_HIGH; g_s.tg_hold_reason = TG_HOLD_NOSENSOR;
        } else {
            g_s.tg_state = TG_NA;
        }
    }

    g_s.fans_zero_hot = (g_s.tg_state >= TG_HIGH &&
                         (g_s.ok_mask & (B_F0 | B_F1)) == (B_F0 | B_F1) &&
                         g_s.fan0_rpm == 0u && g_s.fan1_rpm == 0u) ? 1 : 0;
}

static void PollWin32Power(void) {
    SYSTEM_POWER_STATUS st = {0};
    st.ACLineStatus = 0xFFu;
    st.BatteryFlag = 0xFFu;
    st.BatteryLifePercent = 0xFFu;
    st.BatteryLifeTime = 0xFFFFFFFFu;
    st.BatteryFullLifeTime = 0xFFFFFFFFu;
    if (GetSystemPowerStatus(&st)) {
        g_s.win32_ok = 1;
        g_s.win32_ac = st.ACLineStatus;
        g_s.win32_flag = st.BatteryFlag;
        g_s.win32_pct = st.BatteryLifePercent;
        g_s.win32_no_batt = (st.BatteryFlag != 0xFFu && (st.BatteryFlag & 0x80u) != 0u) ? 1 : 0;
        g_s.win32_has_batt = (st.BatteryLifePercent <= 100u && !g_s.win32_no_batt) ? 1 : 0;
    } else {
        g_s.win32_ok = 0;
        g_s.win32_has_batt = 0;
        g_s.win32_no_batt = 0;
        g_s.win32_ac = 0xFFu;
        g_s.win32_flag = 0xFFu;
        g_s.win32_pct = 0xFFu;
    }
}

static void UpdateBatteryAlert(void) {
    if (g_s.status == ST_OK && !g_s.stale && (g_s.ok_mask & B_BATT)) {
        int on_ac_chg = ((g_s.ok_mask & B_EXT) && g_s.ext_pwr == 1u &&
                         (g_s.ok_mask & B_CHG) && g_s.charging == 1u);
        if (on_ac_chg) {
            if (!g_s.ac_track_active) {
                g_s.ac_track_active = 1;
                g_s.ac_track_peak = g_s.batt_pct;
                g_s.ac_last_pct = g_s.batt_pct;
                g_s.ac_draining = 0;
            } else if (g_s.batt_pct >= g_s.ac_track_peak || g_s.batt_pct > g_s.ac_last_pct) {
                g_s.ac_track_peak = g_s.batt_pct;
                g_s.ac_draining = 0;
            } else if (g_s.batt_pct < g_s.ac_track_peak) {
                g_s.ac_draining = 1;
            }
            g_s.ac_last_pct = g_s.batt_pct;
        } else {
            g_s.ac_track_active = 0;
            g_s.ac_draining = 0;
        }

        if (on_ac_chg && !g_s.ac_draining) {
            g_s.pbt_batt_low = 0;
            g_s.batt_alert = BATT_OK;
        } else if (g_s.batt_pct <= BATT_CRIT_PCT) {
            g_s.batt_alert = BATT_CRIT;
        } else if (g_s.batt_pct <= BATT_LOW_PCT) {
            g_s.batt_alert = BATT_LOW;
        } else {
            g_s.pbt_batt_low = 0;
            g_s.batt_alert = BATT_OK;
        }
        return;
    }

    g_s.ac_track_active = 0;
    g_s.ac_draining = 0;

    if (g_s.win32_ok && g_s.win32_ac == 1u && !g_s.win32_no_batt &&
        g_s.win32_flag != 0xFFu && (g_s.win32_flag & 0x08u)) {
        g_s.pbt_batt_low = 0;
        g_s.batt_alert = BATT_OK;
    } else if (g_s.win32_ok && !g_s.win32_no_batt &&
               ((g_s.win32_flag != 0xFFu && (g_s.win32_flag & 0x04u)) ||
                g_s.win32_pct <= BATT_CRIT_PCT)) {
        g_s.batt_alert = BATT_CRIT;
    } else if (g_s.pbt_batt_low ||
               (g_s.win32_ok && !g_s.win32_no_batt &&
                ((g_s.win32_flag != 0xFFu && (g_s.win32_flag & 0x02u)) ||
                 g_s.win32_pct <= BATT_LOW_PCT))) {
        g_s.batt_alert = BATT_LOW;
    } else if (g_s.win32_has_batt) {
        g_s.batt_alert = BATT_OK;
    } else {
        g_s.batt_alert = BATT_NA;
    }
}

static void PollSmc(void) {
    BYTE raw[SMC_SIZE];
    DWORD seq1 = 0u, seq2 = 0u, seqm = 0u, now, t;
    WORD valid;
    int stable = 0;

    PollWin32Power();

#ifdef G9_SMC_HOST_TEST
    if (!ReadBiosBytes(SMC_ADDR, raw, SMC_SIZE)) {
        ResetTrack(ST_INACCESSIBLE);
        UpdateBatteryAlert();
        return;
    }
    for (t = 0u; t < SMC_RETRIES; t++) {
        BYTE s1[4], s2[4];
        if (!ReadBiosBytes(SMC_ADDR + 8u, s1, 4u) ||
            !ReadBiosBytes(SMC_ADDR, raw, SMC_SIZE) ||
            !ReadBiosBytes(SMC_ADDR + 8u, s2, 4u)) {
            ResetTrack(ST_INACCESSIBLE);
            UpdateBatteryAlert();
            return;
        }
        seq1 = RdU32(s1);
        seq2 = RdU32(s2);
        seqm = RdU32(raw + 8u);
        if (seq1 != 0u && (seq1 & 1u) == 0u && seq1 == seq2 && seq1 == seqm) { stable = 1; break; }
    }
#else
    {
        const volatile BYTE  *base = (const volatile BYTE  *)(UINT_PTR)SMC_ADDR;
        const volatile DWORD *seqp = (const volatile DWORD *)(UINT_PTR)(SMC_ADDR + 8u);
        DWORD i;
        if (IsBadReadPtr((const void *)(UINT_PTR)SMC_ADDR, SMC_SIZE)) {
            ResetTrack(ST_INACCESSIBLE);
            UpdateBatteryAlert();
            return;
        }
        for (t = 0u; t < SMC_RETRIES; t++) {
            seq1 = *seqp;
            __asm__ __volatile__("" ::: "memory");
            for (i = 0u; i < SMC_SIZE; i++) raw[i] = base[i];
            __asm__ __volatile__("" ::: "memory");
            seq2 = *seqp;
            seqm = RdU32(raw + 8u);
            if (seq1 != 0u && (seq1 & 1u) == 0u && seq1 == seq2 && seq1 == seqm) { stable = 1; break; }
        }
    }
#endif

    if (RdU32(raw + 0u) != SMC_MAGIC) { ResetTrack(ST_NO_SIG); UpdateBatteryAlert(); return; }
    if (raw[4] != SMC_VERSION)        { ResetTrack(ST_BAD_VER); UpdateBatteryAlert(); return; }
    if (raw[5] != SMC_SIZE)           { ResetTrack(ST_BAD_SIZE); UpdateBatteryAlert(); return; }
    if (!stable) {
        ResetTrack((seq1 == 0u && seq2 == 0u && seqm == 0u) ? ST_SEQ_ZERO : ST_UNSTABLE);
        UpdateBatteryAlert();
        return;
    }
    valid = RdU16(raw + 6u);
    if ((valid & 0xFC00u) != 0u) { ResetTrack(ST_BAD_VALID); UpdateBatteryAlert(); return; }
    if (RdU32(raw + 28u) != 0u)  { ResetTrack(ST_BAD_RSV); UpdateBatteryAlert(); return; }

    g_s.status = ST_OK; g_s.seq = seq1; g_s.valid_raw = valid;
    g_s.ok_mask = 0u;   g_s.bad_mask = 0u;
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
        g_s.last_tick = now; g_s.stale = 0; g_s.age_sec = 0u;
        if (g_s.seen_advance) g_s.resumed_wait = 0;
    } else {
        DWORD el = (DWORD)(now - g_s.last_tick);
        if (!g_s.stale && el >= STALE_MS) {
            g_s.stale = 1;
            g_s.resumed_wait = 0;
        }
        if (g_s.age_sec < 9999u) {
            DWORD s = el / 1000u;
            g_s.age_sec = (g_s.stale && el < STALE_MS) ? 9999u : ((s > 9999u) ? 9999u : s);
        }
    }

    UpdateThermalGuard();
    UpdateBatteryAlert();
}

static void EmitStateMarkers(void) {
    static const char * const st_lit[] = {
        "[G9SMC] state=unavail\r\n",
        "[G9SMC] state=waiting\r\n",
        "[G9SMC] state=resumed_wait\r\n",
        "[G9SMC] state=live\r\n",
        "[G9SMC] state=partial\r\n",
        "[G9SMC] state=stale\r\n",
        "[G9SMC] state=range_err\r\n"
    };
    static const char * const ac_lit[] = {
        "[G9SMC] ac=na\r\n", "[G9SMC] ac=offline\r\n", "[G9SMC] ac=online\r\n"
    };
    static const char * const chg_lit[] = {
        "[G9SMC] chg=na\r\n", "[G9SMC] chg=no\r\n", "[G9SMC] chg=yes\r\n", "[G9SMC] chg=draining\r\n"
    };
    static const char * const batt_lit[] = {
        "[G9SMC] batt=na\r\n", "[G9SMC] batt=ok\r\n", "[G9SMC] batt=low\r\n", "[G9SMC] batt=critical\r\n"
    };
    static const char * const guard_lit[] = {
        "[G9SMC] thermal_band=na\r\n", "[G9SMC] thermal_band=off\r\n", "[G9SMC] thermal_band=uncertain\r\n",
        "[G9SMC] thermal_band=high\r\n", "[G9SMC] thermal_band=very_high\r\n",
        "[G9SMC] thermal_band=held_high\r\n", "[G9SMC] thermal_band=held_very_high\r\n"
    };
    int cur_st, cur_ac, cur_chg;

    if (!g_markers_enabled) return;

    if (g_s.status != ST_OK || (!g_s.ok_mask && !g_s.bad_mask && !g_s.stale))
        cur_st = MSTATE_UNAVAIL;
    else if (g_s.stale)
        cur_st = MSTATE_STALE;
    else if (g_s.bad_mask)
        cur_st = MSTATE_RANGE_ERR;
    else if (!g_s.seen_advance)
        cur_st = g_s.resumed_wait ? MSTATE_RESUMED_WAIT : MSTATE_WAITING;
    else if (g_s.ok_mask != SMC_VALID_MASK)
        cur_st = MSTATE_PARTIAL;
    else
        cur_st = MSTATE_LIVE;

    if (cur_st != g_m_state) { g_m_state = cur_st; EmitMarker(st_lit[cur_st]); }

    if (g_s.status == ST_OK && !g_s.stale && (g_s.ok_mask & B_EXT))
        cur_ac = g_s.ext_pwr ? 2 : 1;
    else
        cur_ac = 0;
    if (cur_ac != g_m_ac) { g_m_ac = cur_ac; EmitMarker(ac_lit[cur_ac]); }

    if (g_s.status == ST_OK && !g_s.stale && (g_s.ok_mask & B_CHG))
        cur_chg = g_s.charging ? (g_s.ac_draining ? 3 : 2) : 1;
    else
        cur_chg = 0;
    if (cur_chg != g_m_chg) { g_m_chg = cur_chg; EmitMarker(chg_lit[cur_chg]); }

    if (g_s.batt_alert != g_m_batt) { g_m_batt = g_s.batt_alert; EmitMarker(batt_lit[g_s.batt_alert]); }
    if (g_s.tg_state != g_m_guard)  { g_m_guard = g_s.tg_state; EmitMarker(guard_lit[g_s.tg_state]); }

    if (g_s.fans_zero_hot && !g_m_fans_hot) {
        g_m_fans_hot = 1;
        EmitMarker("[G9SMC] fans=zero_while_hot\r\n");
    } else if (!g_s.fans_zero_hot && g_m_fans_hot) {
        g_m_fans_hot = 0;
        EmitMarker("[G9SMC] fans=ok\r\n");
    }
}

static void UpdateWindowTitle(HWND hwnd) {
    char buf[96];
    StrBuf sb;
    BufInit(&sb, buf, (DWORD)sizeof(buf));
    BufStr(&sb, APP_TITLE);

    if (g_s.status != ST_OK) {
        BufStr(&sb, " - UNAVAILABLE");
    } else if (g_s.stale) {
        BufStr(&sb, " - STALE");
    } else if (g_s.batt_alert == BATT_CRIT) {
        BufStr(&sb, " - CRITICAL ");
        if (g_s.ok_mask & B_BATT) { BufU32(&sb, g_s.batt_pct); BufCh(&sb, '%'); }
        else if (g_s.win32_has_batt) { BufU32(&sb, g_s.win32_pct); BufCh(&sb, '%'); }
        else BufStr(&sb, "BATTERY");
    } else if (g_s.batt_alert == BATT_LOW) {
        BufStr(&sb, " - LOW BATTERY ");
        if (g_s.ok_mask & B_BATT) { BufU32(&sb, g_s.batt_pct); BufCh(&sb, '%'); }
        else if (g_s.win32_has_batt) { BufU32(&sb, g_s.win32_pct); BufCh(&sb, '%'); }
    } else if (g_s.tg_state == TG_VERY_HIGH || g_s.tg_state == TG_HELD_VERY_HIGH) {
        BufStr(&sb, " - VERY HIGH TEMP");
    } else if (g_s.tg_state == TG_HIGH || g_s.tg_state == TG_HELD_HIGH) {
        BufStr(&sb, " - HIGH TEMP");
    }

    if (!StrEq(buf, g_title_cache)) {
        StrCopyBounded(g_title_cache, (DWORD)sizeof(g_title_cache), buf);
        SetWindowTextA(hwnd, buf);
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
    if (idx < 9) {
        RECT sep = { 20, y + 23, CLIENT_W - 20, y + 24 };
        PaintBox(hdc, &sep, RGB(192, 192, 192), 0);
    }
}

static void DrawScalar(HDC hdc, int idx, const char *lbl, WORD bit, int kind, int val) {
    static const char * const pol[3] = { "Unknown", "Automatic", "Boost" };
    char buf[64]; StrBuf sb; COLORREF vc = RGB(0, 0, 0);
    BufInit(&sb, buf, (DWORD)sizeof(buf));
    if (g_s.bad_mask & bit)        { BufStr(&sb, "Invalid"); vc = RGB(128, 0, 0); }
    else if (!(g_s.ok_mask & bit)) { BufStr(&sb, "Unavailable"); vc = RGB(128, 128, 128); }
    else {
        if (kind == 0) {
            BufU32(&sb, (DWORD)val); BufCh(&sb, '%');
            if (!g_s.stale) {
                if (g_s.batt_alert == BATT_CRIT)      { BufStr(&sb, " [CRITICAL]"); vc = RGB(128, 0, 0); }
                else if (g_s.batt_alert == BATT_LOW)  { BufStr(&sb, " [LOW]"); vc = RGB(128, 0, 0); }
                else if (val <= (int)BATT_LOW_PCT)    { BufStr(&sb, " (AC)"); }
            }
        } else if (kind == 1) {
            BufStr(&sb, val ? "Yes" : "No");
            if (bit == B_CHG && !g_s.stale && val && g_s.ac_draining) {
                BufStr(&sb, " (draining)"); vc = RGB(128, 0, 0);
            }
        } else if (kind == 2) {
            BufStr(&sb, pol[val]);
        } else {
            BufDeciC(&sb, val);
            if (bit == B_SOC && !g_s.stale && val >= 850) {
                if (val >= 950) BufStr(&sb, " [HOT]");
                vc = RGB(128, 0, 0);
            }
        }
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
        vc = (rs == 2 || ms == 2 || g_s.stale || (g_s.fans_zero_hot && rs == 1 && rpm == 0u))
             ? RGB(128, 0, 0) : ((rs == 1) ? RGB(0, 0, 0) : RGB(128, 128, 128));
    }
    DrawRow(hdc, idx, lbl, sb.buf, vc);
}

static void DrawThermalBandRow(HDC hdc, int idx) {
    char buf[64]; StrBuf sb; COLORREF vc = RGB(128, 128, 128);
    BufInit(&sb, buf, (DWORD)sizeof(buf));
    if (g_s.tg_state == TG_OFF) {
        BufStr(&sb, "Below 85 C"); vc = RGB(0, 0, 0);
    } else if (g_s.tg_state == TG_UNCERTAIN) {
        BufStr(&sb, "Hysteresis (80-85 C)"); vc = RGB(128, 128, 0);
    } else if (g_s.tg_state == TG_HIGH) {
        BufStr(&sb, g_s.fans_zero_hot ? "High (0 RPM!)" : "High (85-95 C)");
        vc = RGB(128, 0, 0);
    } else if (g_s.tg_state == TG_VERY_HIGH) {
        BufStr(&sb, g_s.fans_zero_hot ? "Very high (0 RPM!)" : "Very high (95+ C)");
        vc = RGB(128, 0, 0);
    } else if (g_s.tg_state == TG_HELD_HIGH || g_s.tg_state == TG_HELD_VERY_HIGH) {
        BufStr(&sb, (g_s.tg_state == TG_HELD_VERY_HIGH) ? "Held (very high, " : "Held (high, ");
        if (g_s.tg_hold_reason == TG_HOLD_STALE)          BufStr(&sb, "stale)");
        else if (g_s.tg_hold_reason == TG_HOLD_NOSENSOR)  BufStr(&sb, "no sensor)");
        else if (g_s.fans_zero_hot)                       BufStr(&sb, ">80 C, 0 RPM!)");
        else                                              BufStr(&sb, ">80 C)");
        vc = RGB(128, 0, 0);
    } else {
        BufStr(&sb, "Unavailable");
    }
    DrawRow(hdc, idx, "Temperature band", sb.buf, vc);
}

static void DrawPowerRow(HDC hdc, int idx) {
    char buf[64]; StrBuf sb; COLORREF vc = RGB(0, 0, 0);
    BufInit(&sb, buf, (DWORD)sizeof(buf));
    if (g_s.last_evt == EVT_SUSPENDING) {
        BufStr(&sb, "Suspending..."); vc = RGB(0, 0, 128);
    } else if (g_s.last_evt == EVT_RESUMED) {
        BufStr(&sb, "Resumed #"); BufU32(&sb, g_s.resume_cnt);
        BufStr(&sb, g_s.win32_has_batt ? " | Win32 ok" : (g_s.win32_no_batt ? " | Win32 no batt" : " | Win32 N/A"));
    } else if (g_s.last_evt == EVT_SUSPEND_DENIED) {
        BufStr(&sb, "Suspend denied #"); BufU32(&sb, g_s.suspend_denied_cnt);
        vc = RGB(128, 128, 0);
    } else if (g_s.last_evt == EVT_BATT_LOW) {
        BufStr(&sb, "Low batt evt #"); BufU32(&sb, g_s.low_evt_cnt);
        vc = RGB(128, 0, 0);
    } else if (g_s.last_evt == EVT_STATUS) {
        BufStr(&sb, "AC change #"); BufU32(&sb, g_s.status_evt_cnt);
        BufStr(&sb, g_s.win32_has_batt ? " | Win32 ok" : (g_s.win32_no_batt ? " | Win32 no batt" : " | Win32 N/A"));
    } else {
        if (g_s.win32_has_batt)      BufStr(&sb, "Win32 ok | Suspend N/A");
        else if (g_s.win32_no_batt)  { BufStr(&sb, "Win32 no batt | Suspend N/A"); vc = RGB(128, 128, 0); }
        else                         { BufStr(&sb, "Win32 N/A | Suspend N/A"); vc = RGB(128, 128, 128); }
    }
    DrawRow(hdc, idx, "Power / APM", sb.buf, vc);
}

static void PaintWindow(HWND hwnd) {
    static const char * const err_msg[] = {
        "", "Memory unreadable", "No signature", "Bad version", "Bad size",
        "Bad valid mask", "Nonzero reserved", "Sequence is zero", "Snapshot unstable"
    };
    PAINTSTRUCT ps; HDC hdc = BeginPaint(hwnd, &ps);
    HFONT fnt; HGDIOBJ oldf;
    RECT cli, card = { 12, 38, CLIENT_W - 12, 288 }, foot = { 12, 296, CLIENT_W - 12, 322 };
    COLORREF bg = RGB(128, 0, 0), fg = RGB(255, 255, 255);
    char txt[96]; StrBuf sb;
    int tg_high = (g_s.tg_state == TG_VERY_HIGH || g_s.tg_state == TG_HELD_VERY_HIGH);
    int tg_med  = (g_s.tg_state == TG_HIGH  || g_s.tg_state == TG_HELD_HIGH);
    if (!hdc) return;

    fnt = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!fnt) fnt = (HFONT)GetStockObject(SYSTEM_FONT);
    oldf = fnt ? SelectObject(hdc, fnt) : NULL;
    SetBkMode(hdc, TRANSPARENT);
    GetClientRect(hwnd, &cli);
    PaintBox(hdc, &cli, RGB(192, 192, 192), 0);

    BufInit(&sb, txt, (DWORD)sizeof(txt));
    if (g_s.status != ST_OK) {
        BufStr(&sb, "UNAVAILABLE: "); BufStr(&sb, err_msg[g_s.status]);
    } else if (!g_s.ok_mask && !g_s.bad_mask) {
        if (tg_high || tg_med)
            BufStr(&sb, g_s.stale ? "STALE: No fields (GUARD HELD)" : "NO FIELDS (THERMAL GUARD HELD)");
        else
            BufStr(&sb, g_s.stale ? "STALE: No valid fields" : "UNAVAILABLE: No valid fields");
    } else if (g_s.stale) {
        if (g_s.bad_mask) {
            BufStr(&sb, "STALE + RANGE ERROR ("); BufU32(&sb, g_s.age_sec); BufStr(&sb, "s)");
        } else if (tg_high || tg_med) {
            BufStr(&sb, "STALE ("); BufU32(&sb, g_s.age_sec); BufStr(&sb, "s) + THERMAL GUARD HELD");
        } else {
            BufStr(&sb, "STALE: Unchanged "); BufU32(&sb, g_s.age_sec); BufCh(&sb, 's');
        }
    } else if (g_s.bad_mask) {
        BufStr(&sb, "RANGE ERROR: Invalid field value");
    } else if (!g_s.seen_advance) {
        bg = RGB(0, 0, 128);
        BufStr(&sb, g_s.resumed_wait ? "WAITING: Resumed sample (" : "WAITING: Initial sample (");
        BufU32(&sb, g_s.age_sec); BufStr(&sb, "s)");
    } else if (g_s.batt_alert == BATT_CRIT) {
        BufStr(&sb, "CRITICAL BATTERY");
        if (g_s.ok_mask & B_BATT) { BufStr(&sb, " ("); BufU32(&sb, g_s.batt_pct); BufStr(&sb, "%)"); }
        BufStr(&sb, " - Plug in AC");
    } else if (tg_high) {
        if (g_s.batt_alert == BATT_LOW) BufStr(&sb, "VERY HIGH TEMP + LOW BATTERY");
        else if (g_s.fans_zero_hot)     BufStr(&sb, "VERY HIGH TEMP + 0 RPM FANS");
        else                            BufStr(&sb, "VERY HIGH TEMPERATURE");
    } else if (g_s.batt_alert == BATT_LOW) {
        bg = RGB(255, 255, 0); fg = RGB(0, 0, 0);
        if (tg_med) BufStr(&sb, "LOW BATTERY + HIGH TEMP");
        else {
            BufStr(&sb, "LOW BATTERY");
            if (g_s.ok_mask & B_BATT) { BufStr(&sb, " ("); BufU32(&sb, g_s.batt_pct); BufStr(&sb, "%)"); }
            BufStr(&sb, " - Plug in AC");
        }
    } else if (tg_med) {
        bg = RGB(255, 255, 0); fg = RGB(0, 0, 0);
        BufStr(&sb, g_s.fans_zero_hot ? "HIGH TEMP + 0 RPM FANS" : "HIGH TEMPERATURE");
    } else if (g_s.ok_mask != SMC_VALID_MASK) {
        bg = RGB(255, 255, 0); fg = RGB(0, 0, 0);
        BufStr(&sb, "LIVE (PARTIAL)");
    } else {
        bg = RGB(0, 128, 0);
        BufStr(&sb, "LIVE");
    }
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
    DrawThermalBandRow(hdc, 8);
    DrawPowerRow(hdc, 9);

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
    for (y = 0u; y < 16u; y++) {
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

static void EmitTrayMarker(int mode) {
    static const char * const lit[] = {
        "[G9SMC] tray=off\r\n", "[G9SMC] tray=native_ok\r\n", "[G9SMC] tray=fallback_on\r\n"
    };
    if (mode != g_m_tray) {
        g_m_tray = mode;
        EmitMarker(lit[mode]);
    }
}

static void UpdateBattery(HWND hwnd) {
    DWORD state;
    StrBuf sb;
    HICON icon;

    /* Preserve the native Windows SYSTRAY.EXE battery meter whenever working. */
    if (g_s.win32_has_batt) {
        RemoveBattery();
        EmitTrayMarker(MTRAY_NATIVE);
        return;
    }

    if (g_s.status != ST_OK || g_s.stale || !(g_s.ok_mask & B_BATT) ||
        !FindWindowA("Shell_TrayWnd", NULL)) {
        RemoveBattery();
        EmitTrayMarker(MTRAY_OFF);
        return;
    }

    state = g_s.batt_pct;
    if ((g_s.ok_mask & B_CHG) && g_s.charging) state |= 0x100u;
    if ((g_s.ok_mask & B_EXT) && g_s.ext_pwr)  state |= 0x200u;
    state |= ((DWORD)g_s.batt_alert & 0x3u) << 10;
    if (tray_present && state == last_state) {
        EmitTrayMarker(MTRAY_FALLBACK);
        return;
    }
    icon = BatteryIcon(g_s.batt_pct);
    if (!icon) { RemoveBattery(); EmitTrayMarker(MTRAY_OFF); return; }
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
    if (g_s.batt_alert == BATT_CRIT)      BufStr(&sb, " CRITICAL");
    else if (g_s.batt_alert == BATT_LOW)  BufStr(&sb, " LOW");
    else if (state & 0x100u)              BufStr(&sb, " charging");
    else if (state & 0x200u)              BufStr(&sb, " AC");
    if (!Shell_NotifyIconA(tray_present ? NIM_MODIFY : NIM_ADD, &tray)) {
        RemoveBattery();
        EmitTrayMarker(MTRAY_OFF);
        return;
    }
    last_state = state;
    tray_present = 1;
    EmitTrayMarker(MTRAY_FALLBACK);
}

static void RefreshAll(HWND hwnd) {
    PollSmc();
    UpdateBattery(hwnd);
    UpdateWindowTitle(hwnd);
    EmitStateMarkers();
}

static void HandlePowerBroadcast(HWND hwnd, WPARAM wp) {
    if (wp == PBT_APMQUERYSUSPEND) {
        EmitMarker("[G9SMC] pbt=query_suspend\r\n");
        return;
    }
    if (wp == PBT_APMQUERYSTANDBY) {
        EmitMarker("[G9SMC] pbt=query_standby\r\n");
        return;
    }
    if (wp == PBT_APMQUERYSUSPENDFAILED || wp == PBT_APMQUERYSTANDBYFAILED) {
        EmitMarker((wp == PBT_APMQUERYSUSPENDFAILED)
                   ? "[G9SMC] pbt=query_suspend_failed\r\n"
                   : "[G9SMC] pbt=query_standby_failed\r\n");
        g_s.suspended = 0;
        g_s.suspend_denied_cnt++;
        g_s.last_evt = EVT_SUSPEND_DENIED;
        SetTimer(hwnd, TIMER_POLL, POLL_MS, NULL);
        RefreshAll(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return;
    }
    if (wp == PBT_APMSUSPEND || wp == PBT_APMSTANDBY) {
        EmitMarker((wp == PBT_APMSUSPEND) ? "[G9SMC] pbt=suspend\r\n" : "[G9SMC] pbt=standby\r\n");
        g_s.suspended = 1;
        g_s.resumed_wait = 0;
        g_s.last_evt = EVT_SUSPENDING;
        InvalidateRect(hwnd, NULL, FALSE);
        return;
    }
    if (wp == PBT_APMRESUMECRITICAL || wp == PBT_APMRESUMESUSPEND ||
        wp == PBT_APMRESUMESTANDBY  || wp == PBT_APMRESUMEAUTOMATIC) {
        if (wp == PBT_APMRESUMECRITICAL)     EmitMarker("[G9SMC] pbt=resume_critical\r\n");
        else if (wp == PBT_APMRESUMESUSPEND) EmitMarker("[G9SMC] pbt=resume_suspend\r\n");
        else if (wp == PBT_APMRESUMESTANDBY) EmitMarker("[G9SMC] pbt=resume_standby\r\n");
        else                                 EmitMarker("[G9SMC] pbt=resume_auto\r\n");

        g_s.suspended = 0;
        g_s.resume_cnt++;
        g_s.last_evt = EVT_RESUMED;
        /* Re-arm poll timer in case Win9x paused timer delivery across suspend. */
        SetTimer(hwnd, TIMER_POLL, POLL_MS, NULL);
        /* Re-baseline staleness grace once per wake; do not reset on paired resume events. */
        if (g_s.has_seq && !g_s.resumed_wait) {
            g_s.last_tick = GetTickCount();
            g_s.stale = 0;
            g_s.age_sec = 0u;
            g_s.seen_advance = 0;
            g_s.resumed_wait = 1;
        }
        RefreshAll(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return;
    }
    if (wp == PBT_APMBATTERYLOW) {
        EmitMarker("[G9SMC] pbt=battery_low\r\n");
        g_s.pbt_batt_low = 1;
        g_s.low_evt_cnt++;
        g_s.last_evt = EVT_BATT_LOW;
        RefreshAll(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return;
    }
    if (wp == PBT_APMPOWERSTATUSCHANGE) {
        EmitMarker("[G9SMC] pbt=status\r\n");
        g_s.status_evt_cnt++;
        g_s.last_evt = EVT_STATUS;
        RefreshAll(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return;
    }
    EmitMarker("[G9SMC] pbt=other\r\n");
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CREATE) {
        taskbar_created = RegisterWindowMessageA("TaskbarCreated");
        RefreshAll(hwnd);
        SetTimer(hwnd, TIMER_POLL, POLL_MS, NULL);
        return 0;
    }
    if (taskbar_created && msg == taskbar_created) {
        tray_present = 0;
        RefreshAll(hwnd);
        return 0;
    }
    if (msg == WM_BATTERY && lp == WM_LBUTTONUP) {
        ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        return 0;
    }
    if (msg == WM_TIMER && wp == TIMER_POLL) {
        RefreshAll(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    if (msg == WM_POWERBROADCAST) {
        HandlePowerBroadcast(hwnd, wp);
        /* Always delegate to DefWindowProcA so Win9x power broadcasts are never vetoed. */
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
    if (msg == WM_PAINT)      { PaintWindow(hwnd); return 0; }
    if (msg == WM_ERASEBKGND) { return 1; }
    if (msg == WM_ENDSESSION) {
        if (wp) {
            g_s.ending_session = 1;
            DestroyWindow(hwnd);
        }
        return 0;
    }
    if (msg == WM_DESTROY) {
        EmitMarker(g_s.ending_session ? "[G9SMC] exit=endsession\r\n" : "[G9SMC] exit=close\r\n");
        KillTimer(hwnd, TIMER_POLL);
        RemoveBattery();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

#ifndef G9_SMC_HOST_TEST
void __attribute__((noreturn)) WinMainCRTStartup(void) {
    HINSTANCE hi = GetModuleHandleA(NULL);
    WNDCLASSA wc; RECT wr = { 0, 0, CLIENT_W, CLIENT_H }; MSG msg; HWND hw, existing;
    DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    int ww, wh, sw, sh;

    /* Avoid duplicate monitors contesting the fallback tray icon. */
    existing = FindWindowA(APP_CLASS, NULL);
    if (existing) {
        ShowWindow(existing, SW_RESTORE);
        SetForegroundWindow(existing);
        ExitProcess(0u);
    }

    ZeroBytes(&g_s, (DWORD)sizeof(g_s)); ZeroBytes(&wc, (DWORD)sizeof(wc));
    InitMarkers();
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
#endif
