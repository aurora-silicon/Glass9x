/*
 * Glass9x Win9x Trackpad Scroll Companion (G9XSCRL.EXE)
 * Windowless Win32 i486 (PE 4.0, no CRT): polls AuroraCsm BIOS 0x000FD040
 * and sends WM_VSCROLL SB_LINEUP/DOWN to the scrollable control under cursor
 * when 3-byte PS/2 fallback is active and native OS wheel support is absent.
 */
#include <stddef.h>
#include <windows.h>

#define G9TP_ADDR  0x000FD040u
#define G9TP_MAGIC 0x50543947u /* ASCII "G9TP" little-endian */
#define BARRIER()  __asm__ __volatile__("" ::: "memory")
#ifndef SM_MOUSEWHEELPRESENT
#define SM_MOUSEWHEELPRESENT 75
#endif
enum {
    G9TP_SIZE = 16, G9TP_VER = 1, G9TP_ENABLE = 1,
    TIMER_ID = 1, POLL_MS = 40, IDLE_POLL_MS = 500, SEND_TIMEOUT_MS = 100,
    MAX_PLAUSIBLE = 64, MAX_BURST = 12, MAX_DEPTH = 32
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

/* Initialized writable global ensures a valid non-zero PE32 BaseOfData. */
static char g_app[] = "Glass9xTrackpadScroll";
static const volatile G9tpBlock * const g_tp = (const volatile G9tpBlock *)(UINT_PTR)G9TP_ADDR;
static HWND  g_hwnd;
static DWORD g_last;
static WORD  g_flags;
static UINT  g_msh_msg;
static int   g_check_sm_wheel, g_armed, g_idle, g_busy;

static void ZeroBytes(void *p, DWORD n) {
    volatile unsigned char *b = (volatile unsigned char *)p;
    DWORD i; for (i = 0u; i < n; i++) b[i] = 0u;
}

static int ClassIs(HWND hw, const char *name, int len) {
    char cls[16]; int i;
    if (GetClassNameA(hw, cls, (int)sizeof(cls)) != len) return 0;
    for (i = 0; i < len; i++) {
        unsigned char a = (unsigned char)cls[i], b = (unsigned char)name[i];
        if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + 32u);
        if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + 32u);
        if (a != b) return 0;
    }
    return 1;
}

static int HeaderValid(void) {
    return !IsBadReadPtr((const void *)(UINT_PTR)G9TP_ADDR, (UINT_PTR)G9TP_SIZE) &&
           g_tp->magic == G9TP_MAGIC && g_tp->version == G9TP_VER &&
           g_tp->size == G9TP_SIZE && g_tp->reserved == 0u;
}

static int IsTransparentChild(HWND hw, LONG st) {
    return (st & WS_CHILD) != 0L &&
           (((GetWindowLongA(hw, GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0L) ||
            ((st & BS_TYPEMASK) == BS_GROUPBOX && ClassIs(hw, "Button", 6)));
}

static int IsScrollableVert(HWND hw, LONG st, POINT pt) {
    SCROLLINFO si; RECT rc; POINT tl = { 0, 0 };
    if ((st & WS_VSCROLL) == 0L) return 0;
    if (!GetClientRect(hw, &rc) || rc.right <= rc.left || rc.bottom <= rc.top) return 0;
    if (!ClientToScreen(hw, &tl) || pt.y < tl.y || pt.y >= tl.y + rc.bottom) return 0;
    ZeroBytes(&si, (DWORD)sizeof(si));
    si.cbSize = (UINT)sizeof(si); si.fMask = SIF_RANGE | SIF_PAGE;
    return GetScrollInfo(hw, SB_VERT, &si) &&
           si.nMax > si.nMin && ((DWORD)si.nMax - (DWORD)si.nMin) >= (DWORD)si.nPage;
}

static HWND FindTarget(POINT pt, LPARAM *sb_lp) {
    HWND hw = WindowFromPoint(pt), w, target = NULL;
    LONG st; int d;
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
            } else if (IsScrollableVert(w, st, pt)) target = w;
        }
        if ((st & WS_CHILD) == 0L) return target;
        w = GetParent(w);
    }
    return NULL;
}

static void InitWheelDetect(void) {
    OSVERSIONINFOA osvi;
    ZeroBytes(&osvi, (DWORD)sizeof(osvi));
    osvi.dwOSVersionInfoSize = (DWORD)sizeof(osvi);
    if (GetVersionExA(&osvi)) {
        if ((osvi.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS &&
             (osvi.dwMajorVersion > 4u || (osvi.dwMajorVersion == 4u && osvi.dwMinorVersion >= 10u))) ||
            (osvi.dwPlatformId == VER_PLATFORM_WIN32_NT && osvi.dwMajorVersion >= 4u)) {
            g_check_sm_wheel = 1;
        }
    }
    g_msh_msg = RegisterWindowMessageA("MSH_WHEELSUPPORT_MSG");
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

static void SetPollCadence(int idle) {
    if (idle == g_idle) return;
    if (!g_hwnd || SetTimer(g_hwnd, TIMER_ID, (UINT)(idle ? IDLE_POLL_MS : POLL_MS), NULL))
        g_idle = idle;
}

static void PollScroll(void) {
    WORD f1, f2; DWORD c, udiff, steps, i; DWORD_PTR res = 0;
    POINT pt; LPARAM sb_lp = 0; HWND target;
    if (g_busy) return;
    g_busy = 1;
    if (!HeaderValid()) { g_armed = 0; SetPollCadence(1); g_busy = 0; return; }
    f1 = g_tp->flags; BARRIER(); c = g_tp->counter; BARRIER(); f2 = g_tp->flags;
    if (f1 != f2) { g_flags = f2; g_last = c; g_armed = 0; g_busy = 0; return; }
    if ((f1 & G9TP_ENABLE) == 0u || HasNativeWheel()) {
        g_flags = f1; g_last = c; g_armed = 0; SetPollCadence(1); g_busy = 0; return;
    }
    SetPollCadence(0);
    if (!g_armed || f1 != g_flags) { g_flags = f1; g_last = c; g_armed = 1; g_busy = 0; return; }
    udiff = c - g_last; g_last = c;
    if (udiff != 0u) {
        UINT cmd = (udiff <= 0x7FFFFFFFu) ? (UINT)SB_LINEDOWN : (UINT)SB_LINEUP;
        steps = (udiff <= 0x7FFFFFFFu) ? udiff : (DWORD)(0u - udiff);
        if (steps <= (DWORD)MAX_PLAUSIBLE && GetCursorPos(&pt)) {
            if (steps > (DWORD)MAX_BURST) steps = (DWORD)MAX_BURST;
            target = FindTarget(pt, &sb_lp);
            for (i = 0u; target && i < steps; i++)
                if (!SendMessageTimeoutA(target, WM_VSCROLL, MAKEWPARAM(cmd, 0u), sb_lp,
                                         SMTO_ABORTIFHUNG, SEND_TIMEOUT_MS, &res)) break;
        }
    }
    g_busy = 0;
}

static LRESULT CALLBACK WndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_TIMER && wp == TIMER_ID) { PollScroll(); return 0; }
    if (msg == WM_ENDSESSION) { if (wp) DestroyWindow(hw); return 0; }
    if (msg == WM_DESTROY) { KillTimer(hw, TIMER_ID); PostQuitMessage(0); return 0; }
    return DefWindowProcA(hw, msg, wp, lp);
}

void __attribute__((noreturn)) WinMainCRTStartup(void) {
    MSG msg; HANDLE mtx; HINSTANCE hi; WNDCLASSA wc;
    ZeroBytes(&msg, (DWORD)sizeof(msg));
    (void)PeekMessageA(&msg, NULL, 0u, 0u, PM_NOREMOVE);
    if (!HeaderValid()) ExitProcess(0u);
    if (!(mtx = CreateMutexA(NULL, FALSE, g_app))) ExitProcess(1u);
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(mtx); ExitProcess(0u); }
    InitWheelDetect();
    PollScroll();
    hi = GetModuleHandleA(NULL);
    ZeroBytes(&wc, (DWORD)sizeof(wc));
    wc.lpfnWndProc = WndProc; wc.hInstance = hi; wc.lpszClassName = g_app;
    if (!RegisterClassA(&wc) ||
        !(g_hwnd = CreateWindowExA(WS_EX_TOOLWINDOW, g_app, "", WS_POPUP, 0, 0, 0, 0, NULL, NULL, hi, NULL)) ||
        !SetTimer(g_hwnd, TIMER_ID, (UINT)(g_idle ? IDLE_POLL_MS : POLL_MS), NULL)) {
        if (g_hwnd) DestroyWindow(g_hwnd);
        CloseHandle(mtx); ExitProcess(1u);
    }
    while (GetMessageA(&msg, NULL, 0u, 0u) > 0) DispatchMessageA(&msg);
    CloseHandle(mtx); ExitProcess(0u);
}
