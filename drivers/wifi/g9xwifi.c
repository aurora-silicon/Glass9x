/*
 * Native Windows 95 (i486, no-CRT) Win32 Wi-Fi Network Picker UI.
 * Uses the AuroraCsm G9WB transport via bridge.c.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "bridge.h"
#include "tray.h"

/* Bridge operations */
#define OP_NONE       0
#define OP_SCAN       4
#define OP_JOIN       5
#define OP_STATUS     6
#define OP_DISCONNECT 7

/* Timers */
#define TIMER_POLL        1
#define TIMER_STATUS      2
#define POLL_INTERVAL_MS  100u
#define STATUS_FAST_MS    3000u
#define STATUS_IDLE_MS    5000u

/* Child control IDs */
#define IDC_STATUS         101
#define IDC_LIST_LABEL     102
#define IDC_BTN_REFRESH    103
#define IDC_HDR_SEC        104
#define IDC_HDR_SIG        105
#define IDC_HDR_SSID       106
#define IDC_NETLIST        107
#define IDC_HINT           108
#define IDC_PASS_LABEL     109
#define IDC_PASS_EDIT      110
#define IDC_BTN_JOIN       111
#define IDC_BTN_DISCONNECT 112
#define IDC_BTN_CLOSE      113

/* Security types */
#define SEC_UNSUPPORTED 0
#define SEC_WPA2        1
#define SEC_OPEN        2
#define SEC_WPA3        3
#define SEC_OTHER       4

/* Capacity & geometry */
#define MAX_NETWORKS  512
#define MAX_SSID_BUF  128
#define MAX_SEC_BUF   20
#define MAX_PASS_LEN  63
#define MIN_PASS_LEN  8

#define COL_SEC_X     6
#define COL_SEC_W     104
#define COL_SIG_X     114
#define COL_SIG_W     100
#define COL_SSID_X    218

#define DEFAULT_WIN_W 580
#define DEFAULT_WIN_H 410
#define MIN_WIN_W     480
#define MIN_WIN_H     340

typedef struct {
    int row_index;
    int sec;
    int has_rssi;
    int rssi_dbm;
    char sec_text[MAX_SEC_BUF];
    char ssid[MAX_SSID_BUF];
} NetEntry;

/* Static bridge I/O buffers (kept in .bss to keep stack frames tiny and avoid _chkstk) */
static char g_generation_buf[2048];
static char g_status_buf[256];
static char g_networks_buf[4096];

/* Parsed scan state */
static NetEntry g_nets[MAX_NETWORKS];
static int g_net_count;
static int g_scan_gen;
static int g_last_sel = -1;

/* Bridge/async state */
static int g_bridge_ready;
static int g_active_op;
static int g_queued_op;
static int g_queued_row;
static int g_queued_gen;
static int g_queued_sec;
static char g_queued_ssid[MAX_SSID_BUF];
static int g_startup_scan_pending;
static int g_fast_status_ticks;
static int g_confirming_open;
static int g_ignore_pass_change;
static int g_custom_hint_active;

/* Cached display text to prevent flicker */
static char g_disp_status[300];
static char g_disp_hint[300];
static char g_disp_list_label[96];

/* UI handles */
static HINSTANCE g_hinst;
static HWND g_hwnd;
static HWND g_hwnd_status;
static HWND g_hwnd_list_label;
static HWND g_hwnd_refresh;
static HWND g_hwnd_hdr_sec;
static HWND g_hwnd_hdr_sig;
static HWND g_hwnd_hdr_ssid;
static HWND g_hwnd_list;
static HWND g_hwnd_hint;
static HWND g_hwnd_pass_label;
static HWND g_hwnd_pass;
static HWND g_hwnd_join;
static HWND g_hwnd_disconnect;
static HWND g_hwnd_close;
static HWND g_saved_focus;
static HFONT g_font;
static int g_font_height = 14;
static int g_item_height = 18;

static void secure_zero(void *ptr, unsigned len) {
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    while (len--) *p++ = 0;
}

static void set_window_text_cached(HWND hwnd, char *cache, int cache_cap, const char *text) {
    if (!hwnd || !text) return;
    if (lstrcmpA(cache, text) == 0) return;
    lstrcpynA(cache, text, cache_cap);
    SetWindowTextA(hwnd, cache);
}

static void set_status_text(const char *text) {
    char prefixed[300];
    if (!text) return;
    if (text[0] == 'S' && text[1] == 't' && text[2] == 'a' &&
        text[3] == 't' && text[4] == 'u' && text[5] == 's' && text[6] == ':') {
        lstrcpynA(prefixed, text, (int)sizeof(prefixed));
    } else {
        char body[280];
        lstrcpynA(body, text, (int)sizeof(body));
        wsprintfA(prefixed, "Status: %s", body);
    }
    set_window_text_cached(g_hwnd_status, g_disp_status, (int)sizeof(g_disp_status), prefixed);
}

static void set_hint_text(const char *text, int is_custom) {
    g_custom_hint_active = is_custom;
    set_window_text_cached(g_hwnd_hint, g_disp_hint, (int)sizeof(g_disp_hint), text);
}

static void enable_control_safe(HWND hwnd, int enable) {
    int cur;
    if (!hwnd) return;
    cur = IsWindowEnabled(hwnd) ? 1 : 0;
    if (cur == (enable ? 1 : 0)) return;
    if (!enable && GetFocus() == hwnd) {
        if (g_hwnd_list && g_hwnd_list != hwnd && IsWindowEnabled(g_hwnd_list)) {
            SetFocus(g_hwnd_list);
        } else if (g_hwnd_close && g_hwnd_close != hwnd) {
            SetFocus(g_hwnd_close);
        }
    }
    EnableWindow(hwnd, enable ? TRUE : FALSE);
}

static void clear_passphrase_edit(void) {
    char scrub[MAX_PASS_LEN + 1];
    int len;
    int i;
    if (!g_hwnd_pass) return;
    len = GetWindowTextLengthA(g_hwnd_pass);
    g_ignore_pass_change = 1;
    if (len > 0) {
        if (len > MAX_PASS_LEN) len = MAX_PASS_LEN;
        for (i = 0; i < len; ++i) scrub[i] = ' ';
        scrub[len] = '\0';
        SetWindowTextA(g_hwnd_pass, scrub);
        secure_zero(scrub, sizeof(scrub));
    }
    SetWindowTextA(g_hwnd_pass, "");
    g_ignore_pass_change = 0;
    SendMessageA(g_hwnd_pass, EM_EMPTYUNDOBUFFER, 0, 0);
}

static void sanitize_status(const char *src, char *dst, int cap) {
    int out = 0;
    int prev_space = 1;
    if (!dst || cap <= 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    while (*src && out < cap - 1) {
        unsigned char c = (unsigned char)*src++;
        if (c < 0x20u || c == 0x7Fu) {
            if (!prev_space) {
                dst[out++] = ' ';
                prev_space = 1;
            }
        } else if (c > 0x7Eu) {
            dst[out++] = '?';
            prev_space = 0;
        } else {
            if (c == ' ') {
                if (!prev_space) {
                    dst[out++] = ' ';
                    prev_space = 1;
                }
            } else {
                dst[out++] = (char)c;
                prev_space = 0;
            }
        }
    }
    while (out > 0 && dst[out - 1] == ' ') --out;
    dst[out] = '\0';
}

static int parse_generation(const char *s) {
    unsigned int val = 0;
    int saw_digit = 0;
    if (!s) return 0;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
    while (*s >= '0' && *s <= '9') {
        unsigned int digit = (unsigned int)(*s - '0');
        saw_digit = 1;
        if (val > (2147483647u - digit) / 10u) return 0;
        val = val * 10u + digit;
        ++s;
    }
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
    if (!saw_digit || *s != '\0' || val == 0u) return 0;
    return (int)val;
}

static int parse_signed_int_range(const char *start, const char *end, int *out_val) {
    int neg = 0;
    unsigned int val = 0;
    int digits = 0;
    const char *p = start;
    while (p < end && (*p == ' ' || *p == '\t')) ++p;
    while (end > p && (end[-1] == ' ' || end[-1] == '\t')) --end;
    if (p >= end) return 0;
    if (*p == '-') {
        neg = 1;
        ++p;
    } else if (*p == '+') {
        ++p;
    }
    while (p < end) {
        unsigned int d;
        if (*p < '0' || *p > '9') return 0;
        d = (unsigned int)(*p - '0');
        if (digits >= 5) return 0;
        val = val * 10u + d;
        ++digits;
        ++p;
    }
    if (digits == 0) return 0;
    *out_val = neg ? -(int)val : (int)val;
    return 1;
}

static int span_eq(const char *start, const char *end, const char *lit) {
    int n = lstrlenA(lit);
    int i;
    if ((int)(end - start) != n) return 0;
    for (i = 0; i < n; ++i) {
        if (start[i] != lit[i]) return 0;
    }
    return 1;
}

/* G9WB status is "connected SECURITY -NNdBm SSID". Never search the
 * network name for a number or use the selected scan row as the link. */
static void report_link(const char *s) {
    const char *end;
    int dbm;
    if (lstrlenA(s) < 10 || !span_eq(s, s + 10, "connected ")) {
        tray_update(WIFI_OFF, 0);
        return;
    }
    s += 10;
    end = s;
    while (*end && *end != ' ') ++end;
    if (*end && (span_eq(s, end, "WPA2") || span_eq(s, end, "OPEN"))) {
        s = end + 1;
        end = s;
        while (*end && *end != ' ') ++end;
        if (end - s >= 5 && span_eq(end - 3, end, "dBm") &&
            parse_signed_int_range(s, end - 3, &dbm)) {
            tray_update(wifi_bars(dbm), dbm);
            return;
        }
    }
    tray_update(WIFI_UNKNOWN, 0);
}

static int is_supported_sec(int sec) {
    return (sec == SEC_WPA2 || sec == SEC_OPEN);
}

static void parse_networks_buffer(const char *buf) {
    const char *p = buf;
    int line_idx = 0;
    g_net_count = 0;
    if (!p) return;

    while (*p != '\0') {
        const char *line_start = p;
        const char *line_end;
        const char *tab1 = NULL;
        const char *tab2 = NULL;
        const char *q;

        while (*p != '\0' && *p != '\n') ++p;
        line_end = p;
        if (*p == '\n') ++p;

        while (line_end > line_start && line_end[-1] == '\r') --line_end;

        if (line_start == line_end) {
            if (*p == '\0') break;
            ++line_idx;
            continue;
        }

        if (g_net_count >= MAX_NETWORKS) break;

        for (q = line_start; q < line_end; ++q) {
            if (*q == '\t') {
                if (!tab1) {
                    tab1 = q;
                } else if (!tab2) {
                    tab2 = q;
                    break;
                }
            }
        }

        {
            NetEntry *e = &g_nets[g_net_count];
            e->row_index = line_idx;
            e->sec = SEC_UNSUPPORTED;
            e->has_rssi = 0;
            e->rssi_dbm = 0;
            lstrcpynA(e->sec_text, "INVALID", MAX_SEC_BUF);
            lstrcpynA(e->ssid, "(malformed row)", MAX_SSID_BUF);

            if (tab1 && tab2) {
                int out = 0;
                const char *s_ptr;

                if (span_eq(line_start, tab1, "WPA2")) {
                    e->sec = SEC_WPA2;
                    lstrcpynA(e->sec_text, "WPA2", MAX_SEC_BUF);
                } else if (span_eq(line_start, tab1, "OPEN")) {
                    e->sec = SEC_OPEN;
                    lstrcpynA(e->sec_text, "OPEN", MAX_SEC_BUF);
                } else if (span_eq(line_start, tab1, "WPA3")) {
                    e->sec = SEC_WPA3;
                    lstrcpynA(e->sec_text, "WPA3 (unsup)", MAX_SEC_BUF);
                } else if (span_eq(line_start, tab1, "OTHER")) {
                    e->sec = SEC_OTHER;
                    lstrcpynA(e->sec_text, "OTHER (unsup)", MAX_SEC_BUF);
                } else {
                    e->sec = SEC_UNSUPPORTED;
                    lstrcpynA(e->sec_text, "UNSUP", MAX_SEC_BUF);
                }

                e->has_rssi = parse_signed_int_range(tab1 + 1, tab2, &e->rssi_dbm)
                              && wifi_bars(e->rssi_dbm) != WIFI_UNKNOWN;

                for (s_ptr = tab2 + 1; s_ptr < line_end && out < MAX_SSID_BUF - 1; ++s_ptr) {
                    unsigned char c = (unsigned char)*s_ptr;
                    if (c >= 0x20u && c <= 0x7Eu) {
                        e->ssid[out++] = (char)c;
                    } else {
                        e->ssid[out++] = '?';
                    }
                }
                e->ssid[out] = '\0';
                if (out == 0) {
                    lstrcpynA(e->ssid, "(hidden/empty)", MAX_SSID_BUF);
                    e->sec = SEC_UNSUPPORTED;
                    lstrcpynA(e->sec_text, "UNSUP", MAX_SEC_BUF);
                }
            }
            ++g_net_count;
        }
        ++line_idx;
    }
}

static void start_status_timer(int fast_ticks) {
    UINT interval;
    if (!g_hwnd || !g_bridge_ready) return;
    if (fast_ticks > g_fast_status_ticks) {
        g_fast_status_ticks = fast_ticks;
    }
    interval = (g_fast_status_ticks > 0) ? STATUS_FAST_MS : STATUS_IDLE_MS;
    SetTimer(g_hwnd, TIMER_STATUS, interval, NULL);
}

static void update_list_header(void) {
    char buf[96];
    if (g_active_op == OP_SCAN || g_queued_op == OP_SCAN) {
        lstrcpynA(buf, "Available Networks (Scanning...):", (int)sizeof(buf));
    } else if (g_scan_gen > 0) {
        wsprintfA(buf, "Available Networks (Scan #%d, %d found):", g_scan_gen, g_net_count);
    } else {
        lstrcpynA(buf, "Available Networks:", (int)sizeof(buf));
    }
    set_window_text_cached(g_hwnd_list_label, g_disp_list_label, (int)sizeof(g_disp_list_label), buf);
}

static void format_rssi(const NetEntry *e, char *buf, int cap) {
    if (e && e->has_rssi) {
        wsprintfA(buf, "%d dBm", e->rssi_dbm);
    } else {
        lstrcpynA(buf, "--", cap);
    }
}

static void update_controls_state(void) {
    int user_busy;
    int sel = -1;
    int enable_pass = 0;
    int enable_join = 0;
    char hint_buf[300];
    char rssi_buf[24];
    char short_ssid[68];

    user_busy = (g_active_op == OP_SCAN ||
                 g_active_op == OP_JOIN ||
                 g_active_op == OP_DISCONNECT ||
                 g_queued_op != OP_NONE);

    if (g_hwnd_list) {
        sel = (int)SendMessageA(g_hwnd_list, LB_GETCURSEL, 0, 0);
    }

    enable_control_safe(g_hwnd_refresh, !user_busy);
    enable_control_safe(g_hwnd_disconnect, g_bridge_ready && !user_busy);
    enable_control_safe(g_hwnd_list, g_queued_op != OP_JOIN && g_active_op != OP_JOIN);

    hint_buf[0] = '\0';

    if (!g_bridge_ready) {
        lstrcpynA(hint_buf, "Wi-Fi unavailable. Click Refresh to retry.", (int)sizeof(hint_buf));
    } else if (g_active_op == OP_JOIN || g_queued_op == OP_JOIN) {
        lstrcpynA(hint_buf, "Submitting Wi-Fi join request...", (int)sizeof(hint_buf));
    } else if (g_active_op == OP_DISCONNECT || g_queued_op == OP_DISCONNECT) {
        lstrcpynA(hint_buf, "Sending disconnect request...", (int)sizeof(hint_buf));
    } else if (g_scan_gen <= 0 || g_net_count == 0) {
        if (g_active_op == OP_SCAN || g_queued_op == OP_SCAN) {
            lstrcpynA(hint_buf, "Scanning nearby Wi-Fi networks...", (int)sizeof(hint_buf));
        } else if (g_net_count == 0) {
            lstrcpynA(hint_buf, "No Wi-Fi networks listed. Click Refresh to scan.", (int)sizeof(hint_buf));
        } else {
            lstrcpynA(hint_buf, "Invalid scan generation. Click Refresh to re-scan.", (int)sizeof(hint_buf));
        }
    } else if (sel < 0 || sel >= g_net_count) {
        lstrcpynA(hint_buf, "Select a WPA2 or OPEN network from the list above.", (int)sizeof(hint_buf));
    } else {
        const NetEntry *e = &g_nets[sel];
        lstrcpynA(short_ssid, e->ssid, (int)sizeof(short_ssid));
        format_rssi(e, rssi_buf, (int)sizeof(rssi_buf));

        if (e->sec == SEC_WPA2) {
            int pass_len = GetWindowTextLengthA(g_hwnd_pass);
            enable_pass = !user_busy;
            enable_join = (!user_busy && pass_len >= MIN_PASS_LEN && pass_len <= MAX_PASS_LEN);
            wsprintfA(hint_buf, "Selected: %s (WPA2, %s) - enter 8-63 printable ASCII passphrase.",
                      short_ssid, rssi_buf);
        } else if (e->sec == SEC_OPEN) {
            enable_pass = 0;
            enable_join = !user_busy;
            wsprintfA(hint_buf, "Selected: %s (OPEN, %s) - unencrypted; confirmation required.",
                      short_ssid, rssi_buf);
        } else if (e->sec == SEC_WPA3) {
            wsprintfA(hint_buf, "%s: WPA3 is not supported. Only WPA2 and OPEN networks can join.",
                      short_ssid);
        } else if (e->sec == SEC_OTHER) {
            wsprintfA(hint_buf, "%s: Security mode OTHER is not supported. Only WPA2 and OPEN can join.",
                      short_ssid);
        } else {
            lstrcpynA(hint_buf, "Selected entry is unsupported and cannot be joined.", (int)sizeof(hint_buf));
        }
    }

    enable_control_safe(g_hwnd_pass, enable_pass);
    enable_control_safe(g_hwnd_join, enable_join);

    if (!g_custom_hint_active && hint_buf[0] != '\0') {
        set_hint_text(hint_buf, 0);
    }
}

static void apply_network_list(int new_gen, const char *raw_networks) {
    int old_sel = -1;
    int had_old = 0;
    int old_sec = SEC_UNSUPPORTED;
    char old_ssid[MAX_SSID_BUF];
    int new_sel = -1;
    int i;

    old_ssid[0] = '\0';
    if (g_hwnd_list) {
        old_sel = (int)SendMessageA(g_hwnd_list, LB_GETCURSEL, 0, 0);
        if (old_sel >= 0 && old_sel < g_net_count) {
            had_old = 1;
            old_sec = g_nets[old_sel].sec;
            lstrcpynA(old_ssid, g_nets[old_sel].ssid, MAX_SSID_BUF);
        }
    }

    g_scan_gen = new_gen;
    parse_networks_buffer(raw_networks);

    if (had_old && g_net_count > 0) {
        if (old_sel >= 0 && old_sel < g_net_count &&
            g_nets[old_sel].sec == old_sec &&
            lstrcmpA(g_nets[old_sel].ssid, old_ssid) == 0) {
            new_sel = old_sel;
        } else {
            for (i = 0; i < g_net_count; ++i) {
                if (g_nets[i].sec == old_sec && lstrcmpA(g_nets[i].ssid, old_ssid) == 0) {
                    new_sel = i;
                    break;
                }
            }
        }
    }

    if (g_hwnd_list) {
        SendMessageA(g_hwnd_list, WM_SETREDRAW, FALSE, 0);
        SendMessageA(g_hwnd_list, LB_RESETCONTENT, 0, 0);
        for (i = 0; i < g_net_count; ++i) {
            SendMessageA(g_hwnd_list, LB_ADDSTRING, 0, (LPARAM)g_nets[i].ssid);
        }
        if (new_sel >= 0) {
            SendMessageA(g_hwnd_list, LB_SETCURSEL, (WPARAM)new_sel, 0);
        }
        SendMessageA(g_hwnd_list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(g_hwnd_list, NULL, TRUE);
    }

    if (had_old && new_sel < 0) {
        clear_passphrase_edit();
    }
    g_last_sel = new_sel;
    g_custom_hint_active = 0;
}

static int start_bridge_op(int op, int x, int y, const char *text) {
    if (!g_bridge_ready || g_active_op != OP_NONE) return 0;
    if (!bridge_send(op, x, y, text)) return 0;
    g_active_op = op;
    SetTimer(g_hwnd, TIMER_POLL, POLL_INTERVAL_MS, NULL);
    return 1;
}

static int validate_and_send_wpa2_join(int row_index, int gen) {
    char pass[MAX_PASS_LEN + 4];
    int len;
    int got;
    int i;
    int sent;

    secure_zero(pass, sizeof(pass));
    len = GetWindowTextLengthA(g_hwnd_pass);
    if (len < MIN_PASS_LEN || len > MAX_PASS_LEN) {
        set_hint_text("WPA2 passphrase must be 8 to 63 printable ASCII characters.", 1);
        SetFocus(g_hwnd_pass);
        return 0;
    }

    got = GetWindowTextA(g_hwnd_pass, pass, MAX_PASS_LEN + 2);
    if (got != len || got < MIN_PASS_LEN || got > MAX_PASS_LEN) {
        secure_zero(pass, sizeof(pass));
        set_hint_text("WPA2 passphrase must be 8 to 63 printable ASCII characters.", 1);
        SetFocus(g_hwnd_pass);
        return 0;
    }

    for (i = 0; i < got; ++i) {
        unsigned char c = (unsigned char)pass[i];
        if (c < 0x20u || c > 0x7Eu) {
            secure_zero(pass, sizeof(pass));
            set_hint_text("Passphrase must contain printable ASCII only (characters 0x20-0x7E).", 1);
            SetFocus(g_hwnd_pass);
            return 0;
        }
    }

    sent = start_bridge_op(OP_JOIN, row_index, gen, pass);
    secure_zero(pass, sizeof(pass));
    clear_passphrase_edit();

    if (!sent) {
        set_status_text("Failed to send join request to Wi-Fi bridge.");
        return 0;
    }

    g_custom_hint_active = 0;
    set_status_text("Sending WPA2 join request...");
    start_status_timer(20);
    return 1;
}

static int row_still_matches(int row_index, int expected_sec, const char *expected_ssid) {
    int i;
    for (i = 0; i < g_net_count; ++i) {
        if (g_nets[i].row_index == row_index) {
            return (g_nets[i].sec == expected_sec &&
                    lstrcmpA(g_nets[i].ssid, expected_ssid) == 0);
        }
    }
    return 0;
}

static void clear_queued_op(void) {
    g_queued_op = OP_NONE;
    g_queued_row = -1;
    g_queued_gen = 0;
    g_queued_sec = SEC_UNSUPPORTED;
    g_queued_ssid[0] = '\0';
}

static void dispatch_queued_op(void) {
    int op = g_queued_op;
    int row = g_queued_row;
    int gen = g_queued_gen;
    int sec = g_queued_sec;
    char ssid_copy[MAX_SSID_BUF];

    lstrcpynA(ssid_copy, g_queued_ssid, MAX_SSID_BUF);
    clear_queued_op();

    if (!g_bridge_ready || op == OP_NONE) return;

    if (op == OP_SCAN) {
        if (!start_bridge_op(OP_SCAN, 0, 0, "")) {
            set_status_text("Failed to start Wi-Fi scan.");
        }
    } else if (op == OP_DISCONNECT) {
        if (start_bridge_op(OP_DISCONNECT, 0, 0, "")) {
            set_status_text("Disconnecting from Wi-Fi...");
            start_status_timer(6);
        } else {
            set_status_text("Failed to send disconnect request.");
        }
    } else if (op == OP_JOIN) {
        if (gen <= 0 || gen != g_scan_gen || !row_still_matches(row, sec, ssid_copy)) {
            clear_passphrase_edit();
            set_status_text("Network list changed before join; please re-select and try again.");
            return;
        }
        if (sec == SEC_WPA2) {
            validate_and_send_wpa2_join(row, gen);
        } else if (sec == SEC_OPEN) {
            clear_passphrase_edit();
            if (start_bridge_op(OP_JOIN, row, gen, "")) {
                set_status_text("Sending open network join request...");
                start_status_timer(20);
            } else {
                set_status_text("Failed to send open network join request.");
            }
        }
    }
}

static void on_refresh_clicked(void) {
    g_custom_hint_active = 0;
    clear_passphrase_edit();

    if (!g_bridge_ready) {
        if (bridge_open()) {
            g_bridge_ready = 1;
            set_status_text("Wi-Fi bridge connected. Scanning...");
            start_status_timer(0);
        } else {
            set_status_text("Built-in Wi-Fi needs AuroraCSM radio support.");
            update_list_header();
            update_controls_state();
            return;
        }
    }

    if (g_active_op == OP_STATUS) {
        g_queued_op = OP_SCAN;
    } else if (g_active_op == OP_NONE) {
        if (!start_bridge_op(OP_SCAN, 0, 0, "")) {
            set_status_text("Failed to start Wi-Fi scan.");
        }
    }
    update_list_header();
    update_controls_state();
}

static void on_disconnect_clicked(void) {
    g_custom_hint_active = 0;
    clear_passphrase_edit();

    if (!g_bridge_ready) return;

    if (g_active_op == OP_STATUS) {
        g_queued_op = OP_DISCONNECT;
        set_status_text("Waiting to disconnect...");
    } else if (g_active_op == OP_NONE) {
        if (start_bridge_op(OP_DISCONNECT, 0, 0, "")) {
            set_status_text("Disconnecting from Wi-Fi...");
            start_status_timer(6);
        } else {
            set_status_text("Failed to send disconnect request.");
        }
    }
    update_list_header();
    update_controls_state();
}

static void on_join_clicked(void) {
    int sel;
    const NetEntry *e;
    int row_idx;
    int gen;
    int sec;
    char ssid_copy[MAX_SSID_BUF];

    if (!g_bridge_ready) return;
    if (g_active_op != OP_NONE && g_active_op != OP_STATUS) return;
    if (g_queued_op != OP_NONE) return;
    if (g_scan_gen <= 0) {
        set_hint_text("Invalid scan generation. Click Refresh before joining.", 1);
        return;
    }

    sel = (int)SendMessageA(g_hwnd_list, LB_GETCURSEL, 0, 0);
    if (sel < 0 || sel >= g_net_count) {
        set_hint_text("Select a WPA2 or OPEN network first.", 1);
        return;
    }

    e = &g_nets[sel];
    if (!is_supported_sec(e->sec)) {
        set_hint_text("Unsupported security type. Only WPA2 and OPEN networks can be joined.", 1);
        return;
    }

    row_idx = e->row_index;
    gen = g_scan_gen;
    sec = e->sec;
    lstrcpynA(ssid_copy, e->ssid, MAX_SSID_BUF);

    if (sec == SEC_WPA2) {
        /* Validate length and ASCII printability before queuing or sending */
        char probe[MAX_PASS_LEN + 4];
        int len = GetWindowTextLengthA(g_hwnd_pass);
        int got;
        int i;

        if (len < MIN_PASS_LEN || len > MAX_PASS_LEN) {
            set_hint_text("WPA2 passphrase must be 8 to 63 printable ASCII characters.", 1);
            SetFocus(g_hwnd_pass);
            return;
        }
        secure_zero(probe, sizeof(probe));
        got = GetWindowTextA(g_hwnd_pass, probe, MAX_PASS_LEN + 2);
        if (got != len) {
            secure_zero(probe, sizeof(probe));
            set_hint_text("WPA2 passphrase must be 8 to 63 printable ASCII characters.", 1);
            SetFocus(g_hwnd_pass);
            return;
        }
        for (i = 0; i < got; ++i) {
            unsigned char c = (unsigned char)probe[i];
            if (c < 0x20u || c > 0x7Eu) {
                secure_zero(probe, sizeof(probe));
                set_hint_text("Passphrase must contain printable ASCII only (characters 0x20-0x7E).", 1);
                SetFocus(g_hwnd_pass);
                return;
            }
        }
        secure_zero(probe, sizeof(probe));

        if (g_active_op == OP_STATUS) {
            /* Do NOT retain passphrase in global memory; read fresh when OP_STATUS finishes */
            g_queued_op = OP_JOIN;
            g_queued_row = row_idx;
            g_queued_gen = gen;
            g_queued_sec = SEC_WPA2;
            lstrcpynA(g_queued_ssid, ssid_copy, MAX_SSID_BUF);
            set_status_text("Waiting for status update before joining...");
        } else {
            validate_and_send_wpa2_join(row_idx, gen);
        }
    } else if (sec == SEC_OPEN) {
        char prompt[320];
        char short_ssid[68];
        int ans;

        clear_passphrase_edit();
        lstrcpynA(short_ssid, ssid_copy, (int)sizeof(short_ssid));
        wsprintfA(prompt,
                  "Join open (unencrypted) Wi-Fi network \"%s\"?\r\n\r\n"
                  "Traffic sent over an open network is not encrypted.\r\n"
                  "Click Yes only if you explicitly want to join without a passphrase.",
                  short_ssid);

        g_confirming_open = 1;
        ans = MessageBoxA(g_hwnd, prompt, "Confirm Open Wi-Fi Network",
                          MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
        g_confirming_open = 0;

        if (!IsWindow(g_hwnd)) return;

        if (ans != IDYES) {
            set_hint_text("Open network join cancelled.", 1);
            return;
        }

        if (!g_bridge_ready || g_scan_gen != gen || !row_still_matches(row_idx, SEC_OPEN, ssid_copy)) {
            set_status_text("Network list changed; please re-select and try again.");
            update_controls_state();
            return;
        }

        if (g_active_op == OP_STATUS) {
            g_queued_op = OP_JOIN;
            g_queued_row = row_idx;
            g_queued_gen = gen;
            g_queued_sec = SEC_OPEN;
            lstrcpynA(g_queued_ssid, ssid_copy, MAX_SSID_BUF);
            set_status_text("Waiting for status update before joining open network...");
        } else if (g_active_op == OP_NONE) {
            if (start_bridge_op(OP_JOIN, row_idx, gen, "")) {
                g_custom_hint_active = 0;
                set_status_text("Sending open network join request...");
                start_status_timer(20);
            } else {
                set_status_text("Failed to send open network join request.");
            }
        }
    }

    update_list_header();
    update_controls_state();
}

static void on_poll_timer(void) {
    int r;
    int finished_op;
    char clean_status[256];

    if (g_active_op == OP_NONE) {
        KillTimer(g_hwnd, TIMER_POLL);
        return;
    }

    r = bridge_poll(g_generation_buf, g_status_buf, g_networks_buf);
    if (r == 0) return;

    finished_op = g_active_op;
    g_active_op = OP_NONE;
    KillTimer(g_hwnd, TIMER_POLL);

    if (r < 0) {
        tray_update(WIFI_UNKNOWN, 0);
        g_startup_scan_pending = 0;
        if (g_queued_op == OP_JOIN) {
            clear_passphrase_edit();
        }
        clear_queued_op();

        if (finished_op == OP_SCAN) {
            set_status_text("Wi-Fi scan timed out or bridge error. Click Refresh to retry.");
        } else if (finished_op == OP_JOIN) {
            set_status_text("Join request timed out or bridge error.");
        } else if (finished_op == OP_DISCONNECT) {
            set_status_text("Disconnect timed out or bridge error.");
        } else {
            set_status_text("Status poll timed out or bridge error.");
        }
    } else if (r == 2) {
        int new_gen = parse_generation(g_generation_buf);
        g_startup_scan_pending = 0;
        sanitize_status(g_status_buf, clean_status, (int)sizeof(clean_status));
        apply_network_list(new_gen, g_networks_buf);

        if (new_gen <= 0) {
            if (clean_status[0]) {
                char msg[300];
                char trunc[220];
                lstrcpynA(trunc, clean_status, (int)sizeof(trunc));
                wsprintfA(msg, "Invalid scan generation. Host: %s", trunc);
                set_status_text(msg);
            } else {
                set_status_text("Invalid scan generation received; click Refresh to retry.");
            }
        } else if (clean_status[0]) {
            set_status_text(clean_status);
        } else if (g_net_count == 0) {
            set_status_text("No Wi-Fi networks found.");
        } else {
            set_status_text("Wi-Fi network scan complete.");
        }
    } else if (r == 3) {
        if (finished_op == OP_STATUS) report_link(g_status_buf);
        else if (finished_op == OP_DISCONNECT) tray_update(WIFI_UNKNOWN, 0);
        sanitize_status(g_status_buf, clean_status, (int)sizeof(clean_status));
        if (clean_status[0]) {
            set_status_text(clean_status);
        } else if (finished_op == OP_JOIN) {
            set_status_text("Join request accepted; checking connection status...");
        } else if (finished_op == OP_DISCONNECT) {
            set_status_text("Disconnect request acknowledged.");
        }

        if (finished_op == OP_JOIN) {
            start_status_timer(20);
        } else if (finished_op == OP_DISCONNECT) {
            start_status_timer(6);
        } else if (finished_op == OP_STATUS && g_startup_scan_pending) {
            g_startup_scan_pending = 0;
            if (g_queued_op == OP_NONE) {
                g_queued_op = OP_SCAN;
            }
        }
    }

    if (g_queued_op != OP_NONE) {
        dispatch_queued_op();
    }

    update_list_header();
    update_controls_state();
}

static void on_status_timer(void) {
    if (!g_bridge_ready || g_confirming_open) return;
    if (g_active_op != OP_NONE || g_queued_op != OP_NONE) return;

    if (g_fast_status_ticks > 0) {
        --g_fast_status_ticks;
        if (g_fast_status_ticks == 0) {
            SetTimer(g_hwnd, TIMER_STATUS, STATUS_IDLE_MS, NULL);
        }
    }

    start_bridge_op(OP_STATUS, 0, 0, "");
}

static void layout_controls(HWND hwnd) {
    RECT rc;
    int w, h;
    int m = 10;
    int y;
    int btn_h = 24;
    int refresh_w = 88;
    int list_top;
    int list_h;
    int bottom_block_h;
    int pass_label_w = 112;
    int join_w = 112;
    int disc_w = 96;
    int close_w = 80;

    GetClientRect(hwnd, &rc);
    w = rc.right - rc.left;
    h = rc.bottom - rc.top;
    if (w < 300) w = 300;
    if (h < 260) h = 260;

    y = m;
    MoveWindow(g_hwnd_status, m, y, w - 2 * m, 34, TRUE);
    y += 34 + 8;

    MoveWindow(g_hwnd_list_label, m, y + 4, w - 2 * m - refresh_w - 8, 18, TRUE);
    MoveWindow(g_hwnd_refresh, w - m - refresh_w, y, refresh_w, btn_h, TRUE);
    y += btn_h + 6;

    MoveWindow(g_hwnd_hdr_sec, m + 2 + COL_SEC_X, y, COL_SEC_W, 16, TRUE);
    MoveWindow(g_hwnd_hdr_sig, m + 2 + COL_SIG_X, y, COL_SIG_W, 16, TRUE);
    MoveWindow(g_hwnd_hdr_ssid, m + 2 + COL_SSID_X, y,
               (w - 2 * m - COL_SSID_X - 6 > 40) ? (w - 2 * m - COL_SSID_X - 6) : 40, 16, TRUE);
    y += 18;

    /* Bottom block: gap(8) + hint(18) + gap(8) + pass(22) + gap(12) + buttons(26) + margin(10) = 104 */
    bottom_block_h = 8 + 18 + 8 + 22 + 12 + 26 + m;
    list_top = y;
    list_h = h - list_top - bottom_block_h;
    if (list_h < 72) list_h = 72;

    MoveWindow(g_hwnd_list, m, list_top, w - 2 * m, list_h, TRUE);
    y = list_top + list_h + 8;

    MoveWindow(g_hwnd_hint, m, y, w - 2 * m, 18, TRUE);
    y += 18 + 8;

    MoveWindow(g_hwnd_pass_label, m, y + 3, pass_label_w, 18, TRUE);
    MoveWindow(g_hwnd_pass, m + pass_label_w + 6, y, w - 2 * m - pass_label_w - 6, 22, TRUE);
    y += 22 + 12;

    MoveWindow(g_hwnd_join, m, y, join_w, 26, TRUE);
    MoveWindow(g_hwnd_disconnect, m + join_w + 10, y, disc_w, 26, TRUE);
    MoveWindow(g_hwnd_close, w - m - close_w, y, close_w, 26, TRUE);
}

static void draw_network_item(const DRAWITEMSTRUCT *dis) {
    RECT clip;
    HFONT old_font;
    COLORREF bg, fg;
    HBRUSH br;
    const NetEntry *e;
    char rssi_buf[24];
    int supported;
    int selected;
    int item_h;
    int ty;

    if (!dis || dis->CtlID != IDC_NETLIST) return;
    if (dis->itemID == (UINT)-1 || dis->itemID >= (UINT)g_net_count) return;

    e = &g_nets[dis->itemID];
    supported = is_supported_sec(e->sec);
    selected = (dis->itemState & ODS_SELECTED) ? 1 : 0;

    if (selected) {
        bg = GetSysColor(COLOR_HIGHLIGHT);
        fg = supported ? GetSysColor(COLOR_HIGHLIGHTTEXT) : GetSysColor(COLOR_BTNFACE);
        br = GetSysColorBrush(COLOR_HIGHLIGHT);
    } else {
        bg = GetSysColor(COLOR_WINDOW);
        fg = supported ? GetSysColor(COLOR_WINDOWTEXT) : GetSysColor(COLOR_GRAYTEXT);
        br = GetSysColorBrush(COLOR_WINDOW);
    }

    FillRect(dis->hDC, &dis->rcItem, br);
    old_font = (HFONT)SelectObject(dis->hDC, g_font);
    SetBkColor(dis->hDC, bg);
    SetTextColor(dis->hDC, fg);

    item_h = dis->rcItem.bottom - dis->rcItem.top;
    ty = dis->rcItem.top + ((item_h > g_font_height) ? ((item_h - g_font_height) / 2) : 0);

    clip = dis->rcItem;
    clip.left = dis->rcItem.left + COL_SEC_X;
    clip.right = dis->rcItem.left + COL_SEC_X + COL_SEC_W;
    if (clip.right > dis->rcItem.right) clip.right = dis->rcItem.right;
    ExtTextOutA(dis->hDC, clip.left, ty, ETO_CLIPPED, &clip,
                e->sec_text, lstrlenA(e->sec_text), NULL);

    format_rssi(e, rssi_buf, (int)sizeof(rssi_buf));
    clip.left = dis->rcItem.left + COL_SIG_X;
    clip.right = dis->rcItem.left + COL_SIG_X + COL_SIG_W;
    if (clip.right > dis->rcItem.right) clip.right = dis->rcItem.right;
    if (e->has_rssi)
        wifi_draw_bars(dis->hDC, clip.left, dis->rcItem.top + (item_h + 13) / 2,
                       wifi_bars(e->rssi_dbm), fg);
    ExtTextOutA(dis->hDC, clip.left + 24, ty, ETO_CLIPPED, &clip,
                rssi_buf, lstrlenA(rssi_buf), NULL);

    clip.left = dis->rcItem.left + COL_SSID_X;
    clip.right = dis->rcItem.right - 4;
    if (clip.right > clip.left) {
        ExtTextOutA(dis->hDC, clip.left, ty, ETO_CLIPPED, &clip,
                    e->ssid, lstrlenA(e->ssid), NULL);
    }

    SelectObject(dis->hDC, old_font);

    if (dis->itemState & ODS_FOCUS) {
        DrawFocusRect(dis->hDC, &dis->rcItem);
    }
}

static void set_child_font(HWND hwnd) {
    if (hwnd && g_font) {
        SendMessageA(hwnd, WM_SETFONT, (WPARAM)g_font, FALSE);
    }
}

static void hide_picker(HWND hwnd) {
    if (g_queued_op == OP_JOIN) clear_queued_op();
    clear_passphrase_edit();
    update_controls_state();
    ShowWindow(hwnd, SW_HIDE);
}

static LRESULT CALLBACK picker_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (tray_message(hwnd, msg, lParam)) return 0;
    switch (msg) {
    case WM_CREATE: {
        HDC hdc;
        HFONT old_font;
        TEXTMETRICA tm;

        g_hwnd = hwnd;
        g_font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        if (!g_font) g_font = (HFONT)GetStockObject(SYSTEM_FONT);

        hdc = GetDC(hwnd);
        if (hdc) {
            old_font = (HFONT)SelectObject(hdc, g_font);
            if (GetTextMetricsA(hdc, &tm)) {
                g_font_height = tm.tmHeight;
                g_item_height = tm.tmHeight + 4;
                if (g_item_height < 16) g_item_height = 16;
            }
            SelectObject(hdc, old_font);
            ReleaseDC(hwnd, hdc);
        }

        g_hwnd_status = CreateWindowExA(
            WS_EX_STATICEDGE, "STATIC", "Initializing Wi-Fi bridge...",
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
            0, 0, 10, 10, hwnd, (HMENU)IDC_STATUS, g_hinst, NULL);

        g_hwnd_list_label = CreateWindowExA(
            0, "STATIC", "Available Networks:",
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
            0, 0, 10, 10, hwnd, (HMENU)IDC_LIST_LABEL, g_hinst, NULL);

        g_hwnd_refresh = CreateWindowExA(
            0, "BUTTON", "&Refresh",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 10, 10, hwnd, (HMENU)IDC_BTN_REFRESH, g_hinst, NULL);

        g_hwnd_hdr_sec = CreateWindowExA(
            0, "STATIC", "Security",
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
            0, 0, 10, 10, hwnd, (HMENU)IDC_HDR_SEC, g_hinst, NULL);

        g_hwnd_hdr_sig = CreateWindowExA(
            0, "STATIC", "Signal",
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
            0, 0, 10, 10, hwnd, (HMENU)IDC_HDR_SIG, g_hinst, NULL);

        g_hwnd_hdr_ssid = CreateWindowExA(
            0, "STATIC", "Network Name (SSID)",
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
            0, 0, 10, 10, hwnd, (HMENU)IDC_HDR_SSID, g_hinst, NULL);

        g_hwnd_list = CreateWindowExA(
            WS_EX_CLIENTEDGE, "LISTBOX", "",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP |
            LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
            0, 0, 10, 10, hwnd, (HMENU)IDC_NETLIST, g_hinst, NULL);

        g_hwnd_hint = CreateWindowExA(
            0, "STATIC", "",
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
            0, 0, 10, 10, hwnd, (HMENU)IDC_HINT, g_hinst, NULL);

        g_hwnd_pass_label = CreateWindowExA(
            0, "STATIC", "WPA2 &Passphrase:",
            WS_CHILD | WS_VISIBLE | SS_LEFT,
            0, 0, 10, 10, hwnd, (HMENU)IDC_PASS_LABEL, g_hinst, NULL);

        g_hwnd_pass = CreateWindowExA(
            WS_EX_CLIENTEDGE, "EDIT", "",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL,
            0, 0, 10, 10, hwnd, (HMENU)IDC_PASS_EDIT, g_hinst, NULL);

        g_hwnd_join = CreateWindowExA(
            0, "BUTTON", "&Join Network",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            0, 0, 10, 10, hwnd, (HMENU)IDC_BTN_JOIN, g_hinst, NULL);

        g_hwnd_disconnect = CreateWindowExA(
            0, "BUTTON", "&Disconnect",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 10, 10, hwnd, (HMENU)IDC_BTN_DISCONNECT, g_hinst, NULL);

        g_hwnd_close = CreateWindowExA(
            0, "BUTTON", "&Close",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 10, 10, hwnd, (HMENU)IDC_BTN_CLOSE, g_hinst, NULL);

        set_child_font(g_hwnd_status);
        set_child_font(g_hwnd_list_label);
        set_child_font(g_hwnd_refresh);
        set_child_font(g_hwnd_hdr_sec);
        set_child_font(g_hwnd_hdr_sig);
        set_child_font(g_hwnd_hdr_ssid);
        set_child_font(g_hwnd_list);
        set_child_font(g_hwnd_hint);
        set_child_font(g_hwnd_pass_label);
        set_child_font(g_hwnd_pass);
        set_child_font(g_hwnd_join);
        set_child_font(g_hwnd_disconnect);
        set_child_font(g_hwnd_close);

        SendMessageA(g_hwnd_list, LB_SETITEMHEIGHT, 0, MAKELPARAM(g_item_height, 0));
        SendMessageA(g_hwnd_pass, EM_SETLIMITTEXT, MAX_PASS_LEN, 0);

        layout_controls(hwnd);

        tray_start(hwnd);
        if (bridge_open()) {
            g_bridge_ready = 1;
            g_startup_scan_pending = 1;
            set_status_text("Checking built-in Wi-Fi status...");
            start_status_timer(0);
            if (!start_bridge_op(OP_STATUS, 0, 0, "")) {
                g_startup_scan_pending = 0;
                set_status_text("Wi-Fi bridge busy; click Refresh to scan.");
            }
        } else {
            g_bridge_ready = 0;
            set_status_text("Built-in Wi-Fi needs AuroraCSM radio support.");
        }

        update_list_header();
        update_controls_state();
        SetFocus(g_hwnd_list);
        return 0;
    }

    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *mis = (MEASUREITEMSTRUCT *)lParam;
        if (mis && mis->CtlID == IDC_NETLIST) {
            mis->itemHeight = (UINT)g_item_height;
            return TRUE;
        }
        break;
    }

    case WM_DRAWITEM:
        draw_network_item((const DRAWITEMSTRUCT *)lParam);
        return TRUE;

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        if (mmi) {
            mmi->ptMinTrackSize.x = MIN_WIN_W;
            mmi->ptMinTrackSize.y = MIN_WIN_H;
        }
        return 0;
    }

    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED && tray_available()) hide_picker(hwnd);
        if (wParam != SIZE_MINIMIZED) {
            layout_controls(hwnd);
        }
        return 0;

    case WM_TIMER:
        if (wParam == TIMER_POLL) {
            on_poll_timer();
            return 0;
        }
        if (wParam == TIMER_STATUS) {
            on_status_timer();
            return 0;
        }
        break;

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);

        if (id == IDC_BTN_REFRESH && code == BN_CLICKED) {
            on_refresh_clicked();
            return 0;
        }
        if (id == IDC_BTN_DISCONNECT && code == BN_CLICKED) {
            on_disconnect_clicked();
            return 0;
        }
        if (id == IDC_BTN_JOIN && code == BN_CLICKED) {
            on_join_clicked();
            return 0;
        }
        if ((id == IDC_BTN_CLOSE && code == BN_CLICKED) || id == IDCANCEL) {
            SendMessageA(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        if (id == IDOK) {
            HWND focus = GetFocus();
            int sel = (int)SendMessageA(g_hwnd_list, LB_GETCURSEL, 0, 0);
            if (focus == g_hwnd_list && sel >= 0 && sel < g_net_count &&
                g_nets[sel].sec == SEC_WPA2 &&
                GetWindowTextLengthA(g_hwnd_pass) < MIN_PASS_LEN &&
                IsWindowEnabled(g_hwnd_pass)) {
                SetFocus(g_hwnd_pass);
            } else {
                on_join_clicked();
            }
            return 0;
        }
        if (id == IDC_NETLIST && code == LBN_SELCHANGE) {
            int sel = (int)SendMessageA(g_hwnd_list, LB_GETCURSEL, 0, 0);
            if (sel != g_last_sel) {
                clear_passphrase_edit();
                g_last_sel = sel;
            }
            g_custom_hint_active = 0;
            update_controls_state();
            return 0;
        }
        if (id == IDC_NETLIST && code == LBN_DBLCLK) {
            int sel = (int)SendMessageA(g_hwnd_list, LB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < g_net_count) {
                if (g_nets[sel].sec == SEC_WPA2 && IsWindowEnabled(g_hwnd_pass)) {
                    SetFocus(g_hwnd_pass);
                } else if (g_nets[sel].sec == SEC_OPEN && IsWindowEnabled(g_hwnd_join)) {
                    on_join_clicked();
                }
            }
            return 0;
        }
        if (id == IDC_PASS_EDIT && code == EN_CHANGE) {
            if (!g_ignore_pass_change) {
                g_custom_hint_active = 0;
                update_controls_state();
            }
            return 0;
        }
        break;
    }

    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            HWND f = GetFocus();
            if (f && IsChild(hwnd, f)) {
                g_saved_focus = f;
            }
        } else {
            if (g_saved_focus && IsWindow(g_saved_focus) && IsWindowEnabled(g_saved_focus)) {
                SetFocus(g_saved_focus);
            } else if (g_hwnd_list && IsWindowEnabled(g_hwnd_list)) {
                SetFocus(g_hwnd_list);
            }
        }
        return 0;

    case WM_CLOSE:
        if (tray_available()) hide_picker(hwnd);
        else DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        tray_stop();
        KillTimer(hwnd, TIMER_POLL);
        KillTimer(hwnd, TIMER_STATUS);
        clear_passphrase_edit();
        clear_queued_op();
        if (g_bridge_ready) {
            bridge_close();
            g_bridge_ready = 0;
        }
        g_active_op = OP_NONE;
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

void WINAPI WinMainCRTStartup(void) {
    WNDCLASSA wc;
    RECT work;
    MSG msg;
    HWND hwnd;
    int work_w, work_h;
    int win_w, win_h;
    int win_x, win_y;

    /* A second picker would contend for the same firmware mailbox. */
    hwnd = FindWindowA("G9XWifiPickerWnd", NULL);
    if (hwnd) {
        PostMessageA(hwnd, WM_WIFI_SHOW, 0, 0);
        ExitProcess(0);
    }
    g_hinst = GetModuleHandleA(NULL);

    secure_zero(&wc, sizeof(wc));
    wc.lpfnWndProc = picker_wndproc;
    wc.hInstance = g_hinst;
    wc.hIcon = LoadIconA(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "G9XWifiPickerWnd";

    if (!RegisterClassA(&wc)) {
        ExitProcess(1);
    }

    if (!SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0)) {
        work.left = 0;
        work.top = 0;
        work.right = GetSystemMetrics(SM_CXSCREEN);
        work.bottom = GetSystemMetrics(SM_CYSCREEN);
    }

    work_w = work.right - work.left;
    work_h = work.bottom - work.top;
    if (work_w < MIN_WIN_W) work_w = 640;
    if (work_h < MIN_WIN_H) work_h = 452;

    win_w = DEFAULT_WIN_W;
    win_h = DEFAULT_WIN_H;
    if (win_w > work_w - 8) win_w = work_w - 8;
    if (win_h > work_h - 8) win_h = work_h - 8;
    if (win_w < MIN_WIN_W) win_w = MIN_WIN_W;
    if (win_h < MIN_WIN_H) win_h = MIN_WIN_H;

    win_x = work.left + (work_w - win_w) / 2;
    win_y = work.top + (work_h - win_h) / 2;
    if (win_x < work.left) win_x = work.left;
    if (win_y < work.top) win_y = work.top;

    hwnd = CreateWindowExA(
        0,
        "G9XWifiPickerWnd",
        "Wi-Fi Networks",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        win_x, win_y, win_w, win_h,
        NULL, NULL, g_hinst, NULL);

    if (!hwnd) {
        ExitProcess(1);
    }

    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);
    if (g_hwnd_list) {
        SetFocus(g_hwnd_list);
    }

    secure_zero(&msg, sizeof(msg));
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageA(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    ExitProcess((UINT)msg.wParam);
}
