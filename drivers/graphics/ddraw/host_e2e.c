/*
 * host_e2e.c - Opt-in host ASan/UBSan E2E verification harness for ddraw.c.
 *
 * Compiles and executes the real drivers/graphics/ddraw/ddraw.c COM vtables
 * (IDirectDraw v1, IDirectDraw2, IDirectDraw7, IDirectDrawSurface v1..v4/v7,
 * IDirectDrawClipper, IDirect3D7/IDirect3DDevice7 bridge) against a faithful
 * in-memory Win32 window/focus/subclass/CDS and G9R1 scanout simulator.
 */
#define G9DD_HOST_E2E 1

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#include "ddraw_abi.h"
#include "../g9xgpu.h"

/* =========================================================================
 * Tracked allocator (verifies zero leaked GlobalAlloc blocks at exit)
 * ========================================================================= */

static size_t g_alloc_live = 0;

LPVOID GlobalAlloc(UINT flags, DWORD bytes) {
    void *p = (flags & GMEM_ZEROINIT) ? calloc(1u, bytes ? bytes : 1u)
                                      : malloc(bytes ? bytes : 1u);
    if (p) ++g_alloc_live;
    return p;
}

LPVOID GlobalFree(LPVOID ptr) {
    if (ptr) {
        assert(g_alloc_live > 0);
        --g_alloc_live;
        free(ptr);
    }
    return NULL;
}

/* =========================================================================
 * Simulated G9R1 backend matching drivers/graphics/render.h semantics
 * ========================================================================= */

typedef struct {
    int open;
    unsigned w, h;
    unsigned visible;
    unsigned *pixels;
    unsigned *front;
    unsigned tw, th;
    unsigned *tex;
    unsigned draw_count;
    unsigned fill_count;
    unsigned copy_count;
    unsigned read_count;
    unsigned show_count;
    unsigned open_count;
    unsigned close_count;
    unsigned present_hdc_count;
    unsigned timing_hz;
    unsigned timing_tick;
    int allow_show;
} HostG9State;

static HostG9State g_g9;

static void host_g9_reset(void) {
    free(g_g9.pixels);
    free(g_g9.front);
    free(g_g9.tex);
    memset(&g_g9, 0, sizeof(g_g9));
    g_g9.timing_hz = 60u;
    g_g9.allow_show = 1;
}

const char *g9_renderer(void) { return "Glass9x reference"; }

unsigned g9_timing(void) {
    if (g_g9.timing_hz == 0u) return 0u;
    g_g9.timing_tick++;
    unsigned vb = (g_g9.timing_tick & 1u) ? 65536u : 1024u;
    return (g_g9.timing_hz << 24) | vb;
}

int g9_begin(unsigned w, unsigned h) {
    if (g_g9.open || !w || !h || w > 1280u || h > 800u) return 0;
    g_g9.pixels = (unsigned *)calloc(w * h, sizeof(unsigned));
    g_g9.front  = (unsigned *)calloc(w * h, sizeof(unsigned));
    if (!g_g9.pixels || !g_g9.front) {
        free(g_g9.pixels); free(g_g9.front);
        g_g9.pixels = g_g9.front = NULL;
        return 0;
    }
    g_g9.open = 1;
    g_g9.w = w;
    g_g9.h = h;
    g_g9.visible = 0u;
    g_g9.tw = g_g9.th = 0u;
    free(g_g9.tex);
    g_g9.tex = NULL;
    g_g9.open_count++;
    return 1;
}

void g9_end(void) {
    if (!g_g9.open) return;
    free(g_g9.pixels);
    free(g_g9.front);
    free(g_g9.tex);
    g_g9.pixels = g_g9.front = g_g9.tex = NULL;
    g_g9.open = 0;
    g_g9.w = g_g9.h = 0u;
    g_g9.visible = 0u;
    g_g9.tw = g_g9.th = 0u;
    g_g9.close_count++;
}

int g9_clear(unsigned argb) {
    if (!g_g9.open) return 0;
    unsigned n = g_g9.w * g_g9.h;
    for (unsigned i = 0; i < n; ++i) g_g9.pixels[i] = argb | 0xFF000000u;
    return 1;
}

int g9_texture(unsigned w, unsigned h, const unsigned *argb) {
    if (!g_g9.open || !w || !h || w > 256u || h > 256u || !argb) return 0;
    free(g_g9.tex);
    g_g9.tex = (unsigned *)malloc(w * h * sizeof(unsigned));
    if (!g_g9.tex) return 0;
    memcpy(g_g9.tex, argb, w * h * sizeof(unsigned));
    g_g9.tw = w;
    g_g9.th = h;
    return 1;
}

int g9_blit(unsigned x, unsigned y, unsigned w, unsigned h, unsigned argb,
            const unsigned *src, unsigned pitch) {
    if (!g_g9.open || !w || !h || w > g_g9.w || h > g_g9.h ||
        x > g_g9.w - w || y > g_g9.h - h) return 0;
    if (src) {
        if (w > 256u || h > 256u || pitch < w) return 0;
        for (unsigned j = 0; j < h; ++j)
            for (unsigned i = 0; i < w; ++i)
                g_g9.pixels[(y + j) * g_g9.w + (x + i)] = src[j * pitch + i] | 0xFF000000u;
        g_g9.copy_count++;
    } else {
        for (unsigned j = 0; j < h; ++j)
            for (unsigned i = 0; i < w; ++i)
                g_g9.pixels[(y + j) * g_g9.w + (x + i)] = argb | 0xFF000000u;
        g_g9.fill_count++;
    }
    g_g9.draw_count++;
    return 1;
}

int g9_read(unsigned x, unsigned y, unsigned *argb) {
    if (!g_g9.open || !argb || x >= g_g9.w || y >= g_g9.h) return 0;
    *argb = g_g9.pixels[y * g_g9.w + x];
    g_g9.read_count++;
    return 1;
}

int g9_present(void *hdc, int x, int y) {
    if (!g_g9.open) return 0;
    if (!hdc) {
        if (x != 0 || y != 0 || !g_g9.allow_show) return 0;
        memcpy(g_g9.front, g_g9.pixels, g_g9.w * g_g9.h * sizeof(unsigned));
        g_g9.visible = 1u;
        g_g9.show_count++;
        return 1;
    }
    g_g9.present_hdc_count++;
    return 1;
}

int g9_depth_clear(float z) { (void)z; return g_g9.open; }
int g9_triangle(const G9Vertex *v) { (void)v; return g_g9.open; }
int g9_triangle_ex(const G9VertexEx *v, unsigned f) { (void)v; (void)f; return g_g9.open; }
int g9_triangle_fx(const G9VertexEx *v, unsigned f, const unsigned *fx) {
    (void)v; (void)f; (void)fx; return g_g9.open;
}

/* =========================================================================
 * Simulated Win32 window manager, subclassing, GDI DC, and CDS
 * ========================================================================= */

#define HOST_MAX_WNDS 32
typedef struct {
    int alive;
    int visible;
    int iconic;
    int topmost;
    LONG style;
    LONG exstyle;
    RECT rect;
    HWND owner;
    WNDPROC proc;
    DWORD pid;
} HostWnd;

static HostWnd g_wnds[HOST_MAX_WNDS];
static HWND g_fg_wnd = NULL;
static int g_desktop_w = 1024;
static int g_desktop_h = 768;
static int g_desktop_bpp = 32;
static int g_cds_driver_supports_modes = 0; /* 0 = VGA.DRV/G9PANEL.DRV, 1 = multi-mode */
static int g_cds_active = 0;
static int g_cds_calls = 0;
static int g_cds_restore_calls = 0;
static int g_saved_desktop_w = 1024;
static int g_saved_desktop_h = 768;
static DWORD g_tick_ms = 100u;
static DWORD g_cur_tid = 1u;
static DWORD g_cur_pid = 1000u;

static LRESULT CALLBACK host_def_wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    (void)h; (void)m; (void)w; (void)l;
    return 0;
}

static HostWnd *wnd_slot(HWND h) {
    uintptr_t idx = (uintptr_t)h;
    if (idx == 0 || idx > HOST_MAX_WNDS) return NULL;
    return g_wnds[idx - 1].alive ? &g_wnds[idx - 1] : NULL;
}

static LRESULT host_send_msg(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    HostWnd *w = wnd_slot(h);
    if (!w || !w->proc) return 0;
    return w->proc(h, msg, wp, lp);
}

static HWND host_create_wnd(DWORD style, int x, int y, int cx, int cy, HWND owner, int visible) {
    for (int i = 0; i < HOST_MAX_WNDS; ++i) {
        if (!g_wnds[i].alive) {
            memset(&g_wnds[i], 0, sizeof(g_wnds[i]));
            g_wnds[i].alive = 1;
            g_wnds[i].visible = visible ? 1 : 0;
            g_wnds[i].style = (LONG)(style | (visible ? WS_VISIBLE : 0u));
            g_wnds[i].rect.left = x;
            g_wnds[i].rect.top = y;
            g_wnds[i].rect.right = x + cx;
            g_wnds[i].rect.bottom = y + cy;
            g_wnds[i].owner = owner;
            g_wnds[i].proc = host_def_wndproc;
            g_wnds[i].pid = g_cur_pid;
            return (HWND)(uintptr_t)(i + 1);
        }
    }
    return NULL;
}

HWND CreateWindowExA(DWORD ex, const char *cls, const char *title, DWORD style,
                     int x, int y, int w, int h, HWND parent, void *menu,
                     HINSTANCE inst, void *param) {
    (void)ex; (void)cls; (void)title; (void)menu; (void)inst; (void)param;
    return host_create_wnd(style, x, y, w, h, parent, (style & WS_VISIBLE) != 0u);
}

BOOL DestroyWindow(HWND hwnd) {
    HostWnd *w = wnd_slot(hwnd);
    if (!w) return FALSE;
    host_send_msg(hwnd, WM_DESTROY, 0u, 0);
    host_send_msg(hwnd, WM_NCDESTROY, 0u, 0);
    w->alive = 0;
    if (g_fg_wnd == hwnd) g_fg_wnd = NULL;
    return TRUE;
}

BOOL IsWindow(HWND hwnd) { return wnd_slot(hwnd) != NULL; }
BOOL IsWindowVisible(HWND hwnd) { HostWnd *w = wnd_slot(hwnd); return w ? w->visible : FALSE; }
BOOL IsIconic(HWND hwnd) { HostWnd *w = wnd_slot(hwnd); return w ? w->iconic : FALSE; }

BOOL GetWindowRect(HWND hwnd, LPRECT rc) {
    HostWnd *w = wnd_slot(hwnd);
    if (!w || !rc) return FALSE;
    *rc = w->rect;
    return TRUE;
}

BOOL GetClientRect(HWND hwnd, LPRECT rc) {
    HostWnd *w = wnd_slot(hwnd);
    if (!w || !rc) return FALSE;
    rc->left = 0; rc->top = 0;
    rc->right = w->rect.right - w->rect.left;
    rc->bottom = w->rect.bottom - w->rect.top;
    return TRUE;
}

BOOL ClientToScreen(HWND hwnd, POINT *pt) {
    HostWnd *w = wnd_slot(hwnd);
    if (!w || !pt) return FALSE;
    pt->x += w->rect.left;
    pt->y += w->rect.top;
    return TRUE;
}

LONG GetWindowLongA(HWND hwnd, int idx) {
    HostWnd *w = wnd_slot(hwnd);
    if (!w) return 0;
    if (idx == GWL_STYLE) return w->style;
    if (idx == GWL_EXSTYLE) return w->exstyle;
    return 0;
}

LONG SetWindowLongA(HWND hwnd, int idx, LONG val) {
    HostWnd *w = wnd_slot(hwnd);
    if (!w) return 0;
    if (idx == GWL_STYLE) { LONG old = w->style; w->style = val; return old; }
    if (idx == GWL_EXSTYLE) { LONG old = w->exstyle; w->exstyle = val; return old; }
    return 0;
}

WNDPROC g9host_set_wndproc(HWND hwnd, WNDPROC proc) {
    HostWnd *w = wnd_slot(hwnd);
    if (!w) return NULL;
    WNDPROC old = w->proc;
    w->proc = proc;
    return old;
}

WNDPROC g9host_get_wndproc(HWND hwnd) {
    HostWnd *w = wnd_slot(hwnd);
    return w ? w->proc : NULL;
}

BOOL SetWindowPos(HWND hwnd, HWND after, int x, int y, int cx, int cy, UINT flags) {
    HostWnd *w = wnd_slot(hwnd);
    if (!w) return FALSE;
    if (!(flags & SWP_NOZORDER)) {
        if (after == HWND_TOPMOST) w->topmost = 1;
        else if (after == HWND_NOTOPMOST) w->topmost = 0;
    }
    if (!(flags & SWP_NOMOVE)) {
        int cur_w = w->rect.right - w->rect.left;
        int cur_h = w->rect.bottom - w->rect.top;
        w->rect.left = x;
        w->rect.top = y;
        if (flags & SWP_NOSIZE) {
            w->rect.right = x + cur_w;
            w->rect.bottom = y + cur_h;
        }
    }
    if (!(flags & SWP_NOSIZE)) {
        w->rect.right = w->rect.left + cx;
        w->rect.bottom = w->rect.top + cy;
    }
    if (flags & SWP_SHOWWINDOW) {
        w->visible = 1;
        w->style |= (LONG)WS_VISIBLE;
    }
    return TRUE;
}

BOOL ShowWindow(HWND hwnd, int cmd) {
    HostWnd *w = wnd_slot(hwnd);
    if (!w) return FALSE;
    if (cmd == SW_MINIMIZE) {
        w->iconic = 1;
        host_send_msg(hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
        if (g_fg_wnd == hwnd) {
            g_fg_wnd = NULL;
            host_send_msg(hwnd, WM_ACTIVATE, WA_INACTIVE, 0);
        }
    } else if (cmd == SW_RESTORE || cmd == SW_SHOWNORMAL) {
        int was_vis = w->visible;
        int was_ico = w->iconic;
        w->iconic = 0;
        w->visible = 1;
        w->style |= (LONG)WS_VISIBLE;
        if (!was_vis) host_send_msg(hwnd, WM_SHOWWINDOW, 1u, 0);
        if (was_ico) host_send_msg(hwnd, WM_SIZE, SIZE_RESTORED, 0);
    } else if (cmd == SW_HIDE) {
        w->visible = 0;
        w->style &= ~(LONG)WS_VISIBLE;
        host_send_msg(hwnd, WM_SHOWWINDOW, 0u, 0);
    }
    return TRUE;
}

BOOL SetForegroundWindow(HWND hwnd) {
    HostWnd *w = wnd_slot(hwnd);
    if (!w) return FALSE;
    HWND old_fg = g_fg_wnd;
    g_fg_wnd = hwnd;
    if (old_fg != NULL && old_fg != hwnd && IsWindow(old_fg)) {
        host_send_msg(old_fg, WM_ACTIVATE, WA_INACTIVE, (LPARAM)(intptr_t)hwnd);
    }
    host_send_msg(hwnd, WM_ACTIVATE, WA_ACTIVE, (LPARAM)(intptr_t)old_fg);
    return TRUE;
}

HWND GetForegroundWindow(void) { return g_fg_wnd; }
HWND GetWindow(HWND hwnd, UINT cmd) {
    HostWnd *w = wnd_slot(hwnd);
    return (w && cmd == GW_OWNER) ? w->owner : NULL;
}
DWORD GetWindowThreadProcessId(HWND hwnd, LPDWORD pid) {
    HostWnd *w = wnd_slot(hwnd);
    if (!w) return 0u;
    if (pid) *pid = w->pid;
    return g_cur_tid;
}
BOOL InvalidateRect(HWND hwnd, const RECT *rc, BOOL erase) {
    (void)hwnd; (void)rc; (void)erase; return TRUE;
}
LRESULT CallWindowProcA(WNDPROC proc, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return proc ? proc(hwnd, msg, wp, lp) : 0;
}

LONG ChangeDisplaySettingsA(DEVMODEA *dm, DWORD flags) {
    if (dm == NULL) {
        if (g_cds_active) {
            g_cds_active = 0;
            g_desktop_w = g_saved_desktop_w;
            g_desktop_h = g_saved_desktop_h;
            g_cds_restore_calls++;
        }
        return DISP_CHANGE_SUCCESSFUL;
    }
    if (!g_cds_driver_supports_modes) {
        return DISP_CHANGE_BADMODE;
    }
    if (dm->dmBitsPerPel != 32u || dm->dmPelsWidth > 1280u || dm->dmPelsHeight > 800u) {
        return DISP_CHANGE_BADMODE;
    }
    if (flags & CDS_TEST) {
        return DISP_CHANGE_SUCCESSFUL;
    }
    if (!g_cds_active) {
        g_saved_desktop_w = g_desktop_w;
        g_saved_desktop_h = g_desktop_h;
    }
    g_desktop_w = (int)dm->dmPelsWidth;
    g_desktop_h = (int)dm->dmPelsHeight;
    g_cds_active = 1;
    g_cds_calls++;
    return DISP_CHANGE_SUCCESSFUL;
}

int GetSystemMetrics(int idx) {
    if (idx == SM_CXSCREEN) return g_desktop_w;
    if (idx == SM_CYSCREEN) return g_desktop_h;
    return 0;
}

int GetDeviceCaps(HDC hdc, int idx) {
    (void)hdc;
    if (idx == BITSPIXEL) return g_desktop_bpp;
    if (idx == PLANES) return 1;
    return 0;
}

/* Minimal simulated GDI DC + DIBSection for surf_GetDC / present_primary_staging */
typedef struct {
    DWORD *bits;
    DWORD w, h;
} HostDIB;

static int g_dummy_dc_token = 1;
HDC GetDC(HWND hwnd) { (void)hwnd; return (HDC)&g_dummy_dc_token; }
int ReleaseDC(HWND hwnd, HDC hdc) { (void)hwnd; (void)hdc; return 1; }

HDC CreateCompatibleDC(HDC hdc) {
    (void)hdc;
    return (HDC)calloc(1u, sizeof(HostDIB *));
}
HBITMAP CreateDIBSection(HDC hdc, const BITMAPINFO *bmi, UINT usage, void **bits, HANDLE sec, DWORD off) {
    (void)hdc; (void)usage; (void)sec; (void)off;
    DWORD w = (DWORD)bmi->bmiHeader.biWidth;
    DWORD h = (DWORD)(bmi->bmiHeader.biHeight < 0 ? -bmi->bmiHeader.biHeight : bmi->bmiHeader.biHeight);
    HostDIB *d = (HostDIB *)calloc(1u, sizeof(HostDIB));
    d->w = w; d->h = h;
    d->bits = (DWORD *)calloc(w * h, sizeof(DWORD));
    *bits = d->bits;
    return (HBITMAP)d;
}
HGDIOBJ SelectObject(HDC hdc, HGDIOBJ obj) {
    HostDIB **slot = (HostDIB **)hdc;
    HostDIB *old = *slot;
    *slot = (HostDIB *)obj;
    return old ? (HGDIOBJ)old : (HGDIOBJ)&g_dummy_dc_token;
}
BOOL DeleteDC(HDC hdc) { free(hdc); return TRUE; }
BOOL DeleteObject(HGDIOBJ obj) {
    if (obj && obj != (HGDIOBJ)&g_dummy_dc_token) {
        HostDIB *d = (HostDIB *)obj;
        free(d->bits);
        free(d);
    }
    return TRUE;
}
int SetDIBitsToDevice(HDC hdc, int xd, int yd, DWORD w, DWORD h, int xs, int ys,
                      UINT start, UINT lines, const void *bits, const BITMAPINFO *bmi, UINT usage) {
    (void)hdc; (void)xd; (void)yd; (void)w; (void)xs; (void)ys; (void)start; (void)lines;
    (void)bits; (void)bmi; (void)usage;
    return (int)h;
}
BOOL GdiFlush(void) { return TRUE; }
BOOL DisableThreadLibraryCalls(HINSTANCE h) { (void)h; return TRUE; }
DWORD GetTickCount(void) { return g_tick_ms++; }
DWORD GetCurrentProcessId(void) { return g_cur_pid; }
DWORD GetCurrentThreadId(void) { return g_cur_tid; }

/* =========================================================================
 * Mock G9XD3D.DLL inner IDirect3DDevice7 (validates G9R1 open & tex upload)
 * ========================================================================= */

typedef struct {
    IDirect3DDevice7 iface;
    LONG refcount;
    DWORD active;
    DWORD in_scene;
    DWORD w, h;
    IDirectDrawSurface7 *tex0;
} MockD3DDev;

static MockD3DDev g_mock_d3d;
static int g_mock_d3d_mod_token = 1;

static HRESULT mock_qi(IDirect3DDevice7 *T, REFIID r, void **o) { (void)T; (void)r; *o = NULL; return E_NOINTERFACE; }
static ULONG mock_addref(IDirect3DDevice7 *T) { (void)T; return (ULONG)(++g_mock_d3d.refcount); }
static ULONG mock_release(IDirect3DDevice7 *T) {
    (void)T;
    LONG r = --g_mock_d3d.refcount;
    if (r == 0) {
        if (g_mock_d3d.tex0) { IDirectDrawSurface7_Release(g_mock_d3d.tex0); g_mock_d3d.tex0 = NULL; }
        g_mock_d3d.active = 0;
        g_mock_d3d.in_scene = 0;
        g9_end();
    }
    return (ULONG)r;
}
static HRESULT mock_getcaps(IDirect3DDevice7 *T, D3DDEVICEDESC7 *d) {
    (void)T;
    memset(d, 0, sizeof(*d));
    d->dwDevCaps = D3DDEVCAPS_DRAWPRIMTLVERTEX | D3DDEVCAPS_TEXTURESYSTEMMEMORY;
    d->dpcTriCaps.dwRasterCaps = D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX;
    d->dpcTriCaps.dwTextureCaps = D3DPTEXTURECAPS_PERSPECTIVE;
    d->dpcTriCaps.dwTextureFilterCaps = D3DPTFILTERCAPS_MAGFLINEAR;
    d->dwTextureOpCaps = D3DTEXOPCAPS_SELECTARG1 | D3DTEXOPCAPS_MODULATE;
    d->dwDeviceRenderBitDepth = DDBD_32;
    d->dwDeviceZBufferBitDepth = DDBD_16;
    return D3D_OK;
}
static HRESULT mock_begin(IDirect3DDevice7 *T) {
    (void)T;
    if (g_mock_d3d.in_scene) return D3DERR_SCENE_IN_SCENE;
    g_mock_d3d.in_scene = 1u;
    return D3D_OK;
}
static HRESULT mock_end(IDirect3DDevice7 *T) {
    (void)T;
    if (!g_mock_d3d.in_scene) return D3DERR_SCENE_NOT_IN_SCENE;
    g_mock_d3d.in_scene = 0u;
    return D3D_OK;
}
static HRESULT mock_clear(IDirect3DDevice7 *T, DWORD c, D3DRECT *r, DWORD f, D3DCOLOR col, D3DVALUE z, DWORD s) {
    (void)T; (void)c; (void)r; (void)z; (void)s;
    if (!g_g9.open) return DDERR_GENERIC;
    if (f & D3DCLEAR_TARGET) return g9_clear(col) ? D3D_OK : DDERR_GENERIC;
    return D3D_OK;
}
static HRESULT mock_drawprim(IDirect3DDevice7 *T, D3DPRIMITIVETYPE pt, DWORD fvf, void *v, DWORD cnt, DWORD fl) {
    (void)T; (void)pt; (void)fvf; (void)v; (void)cnt; (void)fl;
    if (!g_mock_d3d.in_scene || !g_g9.open) return DDERR_GENERIC;
    /* Sample the LIVE firmware texture slot! If RestoreAllSurfaces forgot to
     * re-upload the texture after G9_OPEN, g_g9.tex is NULL -> magenta error! */
    unsigned col = (g_mock_d3d.tex0 != NULL)
        ? ((g_g9.tex != NULL && g_g9.tw > 0 && g_g9.th > 0) ? g_g9.tex[0] : 0xFFFF00FFu)
        : 0xFFFFFFFFu;
    /* Paint center pixel region (80..240, 40..200) and count as 1 GPU draw. */
    unsigned x0 = g_g9.w / 4u, y0 = g_g9.h / 4u, bw = g_g9.w / 2u, bh = g_g9.h / 2u;
    for (unsigned y = y0; y < y0 + bh; ++y)
        for (unsigned x = x0; x < x0 + bw; ++x)
            g_g9.pixels[y * g_g9.w + x] = col | 0xFF000000u;
    g_g9.draw_count++;
    return D3D_OK;
}
static HRESULT mock_gettex(IDirect3DDevice7 *T, DWORD st, IDirectDrawSurface7 **s) {
    (void)T;
    if (st != 0u) return DDERR_UNSUPPORTED;
    *s = g_mock_d3d.tex0;
    if (*s) IDirectDrawSurface7_AddRef(*s);
    return D3D_OK;
}
static HRESULT mock_settex(IDirect3DDevice7 *T, DWORD st, IDirectDrawSurface7 *s) {
    (void)T;
    if (st != 0u) return DDERR_UNSUPPORTED;
    if (s == NULL) {
        if (g_mock_d3d.tex0) { IDirectDrawSurface7_Release(g_mock_d3d.tex0); g_mock_d3d.tex0 = NULL; }
        return D3D_OK;
    }
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof(d));
    d.dwSize = (DWORD)sizeof(d);
    HRESULT hr = IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_READONLY | DDLOCK_WAIT, NULL);
    if (FAILED(hr)) return hr;
    unsigned buf[64];
    unsigned w = d.dwWidth, h = d.dwHeight;
    assert(w * h <= 64u);
    for (unsigned y = 0; y < h; ++y) {
        const DWORD *row = (const DWORD *)((const BYTE *)d.lpSurface + y * (DWORD)d.lPitch);
        for (unsigned x = 0; x < w; ++x) buf[y * w + x] = row[x] | 0xFF000000u;
    }
    IDirectDrawSurface7_Unlock(s, NULL);
    if (!g9_texture(w, h, buf)) return DDERR_GENERIC;
    IDirectDrawSurface7_AddRef(s);
    IDirectDrawSurface7 *old = g_mock_d3d.tex0;
    g_mock_d3d.tex0 = s;
    if (old) IDirectDrawSurface7_Release(old);
    return D3D_OK;
}
static HRESULT mock_unsup(void) { return DDERR_UNSUPPORTED; }

static IDirect3DDevice7Vtbl g_mock_d3d_vtbl = {
    mock_qi, mock_addref, mock_release, mock_getcaps,
    (void *)mock_unsup, mock_begin, mock_end, (void *)mock_unsup,
    (void *)mock_unsup, (void *)mock_unsup, mock_clear,
    (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup,
    (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup,
    (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup,
    (void *)mock_unsup, (void *)mock_unsup, mock_drawprim, (void *)mock_unsup,
    (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup,
    (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup, mock_gettex,
    mock_settex, (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup,
    (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup,
    (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup, (void *)mock_unsup,
    (void *)mock_unsup, (void *)mock_unsup
};

HRESULT WINAPI G9D3DCreateDevice7(DWORD w, DWORD h, IDirect3DDevice7 **pp) {
    *pp = NULL;
    if (g_mock_d3d.active || !g9_begin(w, h)) return D3DERR_INITFAILED;
    memset(&g_mock_d3d, 0, sizeof(g_mock_d3d));
    g_mock_d3d.iface.lpVtbl = &g_mock_d3d_vtbl;
    g_mock_d3d.refcount = 1;
    g_mock_d3d.active = 1u;
    g_mock_d3d.w = w;
    g_mock_d3d.h = h;
    *pp = &g_mock_d3d.iface;
    return D3D_OK;
}
HRESULT WINAPI G9D3DPresent(IDirect3DDevice7 *d, HDC hdc, INT x, INT y) {
    (void)d; return g9_present(hdc, x, y) ? D3D_OK : DDERR_GENERIC;
}
HRESULT WINAPI G9D3DReadPixel(IDirect3DDevice7 *d, DWORD x, DWORD y, D3DCOLOR *c) {
    (void)d;
    unsigned px = 0u;
    if (!g9_read(x, y, &px)) return DDERR_GENERIC;
    *c = px;
    return D3D_OK;
}

HMODULE LoadLibraryA(const char *name) {
    return (name && strcmp(name, "G9XD3D.DLL") == 0) ? (HMODULE)&g_mock_d3d_mod_token : NULL;
}
BOOL FreeLibrary(HMODULE mod) { (void)mod; return TRUE; }
void *GetProcAddress(HMODULE mod, const char *name) {
    if (mod != (HMODULE)&g_mock_d3d_mod_token || !name) return NULL;
    if (strcmp(name, "G9D3DCreateDevice7") == 0) return (void *)&G9D3DCreateDevice7;
    if (strcmp(name, "G9D3DPresent") == 0) return (void *)&G9D3DPresent;
    if (strcmp(name, "G9D3DReadPixel") == 0) return (void *)&G9D3DReadPixel;
    return NULL;
}

/* =========================================================================
 * Include the REAL drivers/graphics/ddraw/ddraw.c directly!
 * ========================================================================= */
#include "ddraw.c"

/* =========================================================================
 * E2E Test Helpers & Suites
 * ========================================================================= */

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        exit(1); \
    } \
} while (0)

static int read_px(IDirectDrawSurface7 *s, DWORD x, DWORD y, DWORD *out) {
    RECT r = { (LONG)x, (LONG)y, (LONG)(x + 1u), (LONG)(y + 1u) };
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof(d));
    d.dwSize = (DWORD)sizeof(d);
    if (s->lpVtbl->Lock(s, &r, &d, DDLOCK_READONLY | DDLOCK_WAIT, NULL) != DD_OK) return 0;
    *out = (*(const DWORD *)d.lpSurface) & 0x00FFFFFFu;
    return s->lpVtbl->Unlock(s, NULL) == DD_OK;
}

static void fill_px(IDirectDrawSurface7 *s, DWORD color) {
    DDBLTFX fx;
    memset(&fx, 0, sizeof(fx));
    fx.dwSize = (DWORD)sizeof(fx);
    fx.dwFillColor = color;
    CHECK(s->lpVtbl->Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx) == DD_OK);
}

static void assert_zero_leaks(const char *after) {
    if (g_live_dds || g_live_surfaces || g_live_clippers || g_live_d3ddevs ||
        g_subclasses || g_gpu_dd || g_excl_dd || g_g9.open || g_g9.visible ||
        g_cds_active || g_alloc_live != 0) {
        fprintf(stderr, "LEAK after %s: dds=%p surfs=%p clips=%p d3d=%p sub=%p gpu=%p excl=%p g9open=%d g9vis=%u cds=%d allocs=%zu\n",
                after, (void*)g_live_dds, (void*)g_live_surfaces, (void*)g_live_clippers,
                (void*)g_live_d3ddevs, (void*)g_subclasses, (void*)g_gpu_dd, (void*)g_excl_dd,
                g_g9.open, g_g9.visible, g_cds_active, g_alloc_live);
        exit(1);
    }
}

/* Suite 1: Exact DDTEST.EXE 13-draw preservation */
static void test_suite1_ddtest_13_draws(void) {
    host_g9_reset();
    HWND hwnd = host_create_wnd(WS_OVERLAPPED | WS_CAPTION, 32, 32, 320, 240, NULL, 1);
    IDirectDraw7 *dd = NULL;
    IDirectDrawSurface7 *primary = NULL, *offscreen = NULL, *primary2 = NULL;
    IDirectDrawClipper *clip = NULL;
    DDBLTFX fx;
    DDSURFACEDESC2 d;
    DWORD px = 0u;

    CHECK(DirectDrawCreateEx(NULL, (void **)&dd, &g_iid_idirectdraw7, NULL) == DD_OK);
    CHECK(dd->lpVtbl->SetCooperativeLevel(dd, hwnd, DDSCL_NORMAL) == DD_OK);
    CHECK(dd->lpVtbl->TestCooperativeLevel(dd) == DD_OK);

    memset(&d, 0, sizeof(d)); d.dwSize = (DWORD)sizeof(d);
    d.dwFlags = DDSD_CAPS; d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    CHECK(dd->lpVtbl->CreateSurface(dd, &d, &primary, NULL) == DD_OK);

    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = 320u; d.dwHeight = 240u; d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    CHECK(dd->lpVtbl->CreateSurface(dd, &d, &offscreen, NULL) == DD_OK);

    /* 1-2: ColorFill full + sub */
    fill_px(primary, 0x00102030u);
    RECT sub = { 20, 20, 120, 90 };
    memset(&fx, 0, sizeof(fx)); fx.dwSize = (DWORD)sizeof(fx); fx.dwFillColor = 0x00CC2211u;
    CHECK(primary->lpVtbl->Blt(primary, &sub, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx) == DD_OK);
    CHECK(g_g9.draw_count == 2u);

    /* 3-4: 320x240 tiled Blt (2 tiles) */
    fill_px(offscreen, 0x00224466u);
    CHECK(primary->lpVtbl->Blt(primary, NULL, offscreen, NULL, DDBLT_WAIT, NULL) == DD_OK);
    CHECK(g_g9.draw_count == 4u);

    /* 5: BltFast 48x48 */
    RECT src48 = { 0, 0, 48, 48 };
    CHECK(primary->lpVtbl->BltFast(primary, 130u, 130u, offscreen, &src48, DDBLTFAST_NOCOLORKEY | DDBLTFAST_WAIT) == DD_OK);
    CHECK(g_g9.draw_count == 5u);

    /* 6-7: Clipper 2 ColorFills */
    CHECK(DirectDrawCreateClipper(0u, &clip, NULL) == DD_OK);
    CHECK(clip->lpVtbl->SetHWnd(clip, 0u, hwnd) == DD_OK);
    CHECK(primary->lpVtbl->SetClipper(primary, clip) == DD_OK);
    RECT cr1 = { 72, 227, 132, 257 }, cr2 = { 22, 227, 42, 247 };
    CHECK(primary->lpVtbl->Blt(primary, &cr1, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx) == DD_OK);
    CHECK(primary->lpVtbl->Blt(primary, &cr2, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx) == DD_OK);
    CHECK(primary->lpVtbl->SetClipper(primary, NULL) == DD_OK);
    clip->lpVtbl->Release(clip);
    CHECK(g_g9.draw_count == 7u);

    /* 8: Primary sub-rect Lock write + Unlock */
    RECT wr = { 180, 10, 220, 34 };
    memset(&d, 0, sizeof(d)); d.dwSize = (DWORD)sizeof(d);
    CHECK(primary->lpVtbl->Lock(primary, &wr, &d, DDLOCK_WRITEONLY | DDLOCK_WAIT, NULL) == DD_OK);
    *(DWORD *)d.lpSurface = 0x0044EEAAu;
    CHECK(primary->lpVtbl->Unlock(primary, NULL) == DD_OK);
    CHECK(g_g9.draw_count == 8u);

    /* 9: Lifecycle primary recreate + fill */
    CHECK(offscreen->lpVtbl->Release(offscreen) == 0u);
    CHECK(primary->lpVtbl->Release(primary) == 0u);
    memset(&d, 0, sizeof(d)); d.dwSize = (DWORD)sizeof(d);
    d.dwFlags = DDSD_CAPS; d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    CHECK(dd->lpVtbl->CreateSurface(dd, &d, &primary2, NULL) == DD_OK);
    fill_px(primary2, 0x00118822u);
    CHECK(primary2->lpVtbl->Release(primary2) == 0u);
    CHECK(g_g9.draw_count == 9u);

    /* 10-13: D3D7 1 draw + 2-tile restore on Release + 1 post-D3D ColorFill = 13 */
    IDirect3D7 *d3d = NULL;
    IDirectDrawSurface7 *p3d = NULL, *tex = NULL;
    IDirect3DDevice7 *dev = NULL;
    CHECK(dd->lpVtbl->QueryInterface(dd, &g_iid_idirect3d7, (void **)&d3d) == S_OK);
    memset(&d, 0, sizeof(d)); d.dwSize = (DWORD)sizeof(d);
    d.dwFlags = DDSD_CAPS; d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_3DDEVICE;
    CHECK(dd->lpVtbl->CreateSurface(dd, &d, &p3d, NULL) == DD_OK);
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT; d.dwWidth = 2u; d.dwHeight = 2u;
    d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
    CHECK(dd->lpVtbl->CreateSurface(dd, &d, &tex, NULL) == DD_OK);
    fill_px(tex, 0x00FF2020u);
    CHECK(d3d->lpVtbl->CreateDevice(d3d, &g_iid_idirect3dhal, p3d, &dev) == D3D_OK);
    CHECK(dev->lpVtbl->SetTexture(dev, 0u, tex) == D3D_OK);
    CHECK(dev->lpVtbl->Clear(dev, 0u, NULL, D3DCLEAR_TARGET, 0xFF102030u, 1.0f, 0u) == D3D_OK);
    CHECK(dev->lpVtbl->BeginScene(dev) == D3D_OK);
    CHECK(dev->lpVtbl->DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX, NULL, 3u, 0u) == D3D_OK);
    CHECK(dev->lpVtbl->EndScene(dev) == D3D_OK);
    CHECK(read_px(p3d, 160u, 120u, &px) && px == 0x00FF2020u);
    CHECK(dev->lpVtbl->SetTexture(dev, 0u, NULL) == D3D_OK);
    CHECK(dev->lpVtbl->Release(dev) == 0u);
    CHECK(tex->lpVtbl->Release(tex) == 0u);
    fill_px(p3d, 0x00336699u);
    CHECK(p3d->lpVtbl->Release(p3d) == 0u);
    d3d->lpVtbl->Release(d3d);
    CHECK(dd->lpVtbl->Release(dd) == 0u);
    CHECK(g_g9.draw_count == 13u);
    DestroyWindow(hwnd);
    assert_zero_leaks("suite1_ddtest_13_draws");
    printf("PASS suite1_ddtest_13_draws (draws=%u)\n", g_g9.draw_count);
}

/* Suite 2: Exact DXGAME.EXE probe_legacy_surfaces launcher handoff (1 draw) */
static void test_suite2_dxgame_launcher_handoff(void) {
    host_g9_reset();
    g_cds_driver_supports_modes = 1; /* Even on a multi-mode driver, hidden STATIC window must not trigger CDS */
    g_cds_calls = 0;
    HWND hwnd = host_create_wnd(WS_POPUP, 0, 0, 96, 64, NULL, 0); /* hidden, like DXGAME */
    IDirectDraw *dd = NULL;
    IDirectDraw2 *dd2 = NULL;
    IDirectDraw7 *game = NULL;
    IDirectDrawSurface *s1 = NULL;
    IDirectDrawSurface3 *s3 = NULL;
    IDirectDrawSurface4 *s4 = NULL;
    IDirectDrawSurface7 *front = NULL;
    GUID zero_guid;
    memset(&zero_guid, 0, sizeof(zero_guid));

    CHECK(DirectDrawCreate(&zero_guid, &dd, NULL) == DD_OK);
    CHECK(dd->lpVtbl->QueryInterface(dd, &g_iid_idirectdraw2, (void **)&dd2) == S_OK);
    CHECK(dd2->lpVtbl->SetCooperativeLevel(dd2, hwnd, DDSCL_NORMAL) == DD_OK);

    DDSURFACEDESC sd1; memset(&sd1, 0, sizeof(sd1)); sd1.dwSize = (DWORD)sizeof(sd1);
    sd1.dwFlags = DDSD_CAPS; sd1.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    CHECK(dd->lpVtbl->CreateSurface(dd, &sd1, &s1, NULL) == DD_OK);
    CHECK(s1->lpVtbl->QueryInterface(s1, &surf_iid3, (void **)&s3) == S_OK);
    CHECK(s3->lpVtbl->QueryInterface(s3, &surf_iid4, (void **)&s4) == S_OK);
    s1->lpVtbl->Release(s1);

    CHECK(DirectDrawCreateEx(NULL, (void **)&game, &g_iid_idirectdraw7, NULL) == DD_OK);
    CHECK(game->lpVtbl->SetCooperativeLevel(game, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == DD_OK);
    CHECK(game->lpVtbl->SetDisplayMode(game, 320u, 240u, 32u, 0u, 0u) == DD_OK);
    CHECK(g_cds_calls == 0); /* Hidden window must not call ChangeDisplaySettingsA */

    DDSURFACEDESC2 desc; memset(&desc, 0, sizeof(desc)); desc.dwSize = (DWORD)sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    desc.dwBackBufferCount = 1u;
    desc.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;

    RECT pixel = { 1, 1, 2, 2 };
    DDSURFACEDESC2 full; memset(&full, 0, sizeof(full)); full.dwSize = (DWORD)sizeof(full);
    CHECK(s4->lpVtbl->Lock(s4, &pixel, &full, DDLOCK_WRITEONLY, NULL) == DD_OK);
    *(DWORD *)full.lpSurface = 0xFF56789Au;
    CHECK(game->lpVtbl->CreateSurface(game, &desc, &front, NULL) == DDERR_SURFACEBUSY && front == NULL);
    CHECK(s4->lpVtbl->Unlock(s4, &pixel) == DD_OK);
    CHECK(game->lpVtbl->CreateSurface(game, &desc, &front, NULL) == DD_OK && front != NULL);
    CHECK(s4->lpVtbl->Lock(s4, &pixel, &full, DDLOCK_READONLY, NULL) == DD_OK);
    CHECK((*(DWORD *)full.lpSurface & 0x00FFFFFFu) == 0x56789Au);
    CHECK(s4->lpVtbl->Unlock(s4, &pixel) == DD_OK);

    s3->lpVtbl->Release(s3);
    s4->lpVtbl->Release(s4);
    CHECK(front->lpVtbl->GetSurfaceDesc(front, &full) == DD_OK);
    CHECK(full.dwWidth == 320u && full.dwHeight == 240u);
    CHECK(front->lpVtbl->Release(front) == 0u);
    CHECK(game->lpVtbl->RestoreDisplayMode(game) == DD_OK);
    CHECK(game->lpVtbl->Release(game) == 0u);
    dd2->lpVtbl->Release(dd2);
    CHECK(dd->lpVtbl->Release(dd) == 0u);

    /* Exactly 1 draw from s4->Unlock (1x1 blit), window still hidden & restored to 96x64 */
    CHECK(g_g9.draw_count == 1u);
    CHECK(!IsWindowVisible(hwnd));
    RECT rc; GetWindowRect(hwnd, &rc);
    CHECK(rc.right - rc.left == 96 && rc.bottom - rc.top == 64);

    DestroyWindow(hwnd);
    g_cds_driver_supports_modes = 0;
    assert_zero_leaks("suite2_dxgame_launcher_handoff");
    printf("PASS suite2_dxgame_launcher_handoff (draws=%u)\n", g_g9.draw_count);
}

static HRESULT CALLBACK enum_modes7_cb(LPDDSURFACEDESC2 d, LPVOID ctx) {
    DWORD *cnt = (DWORD *)ctx;
    CHECK(d->dwSize == sizeof(DDSURFACEDESC2));
    CHECK(d->ddpfPixelFormat.dwRGBBitCount == 32u);
    (*cnt)++;
    return DDENUMRET_OK;
}

static HRESULT CALLBACK enum_modes1_cb(LPDDSURFACEDESC d, LPVOID ctx) {
    DWORD *cnt = (DWORD *)ctx;
    CHECK(d->dwSize == sizeof(DDSURFACEDESC));
    (*cnt)++;
    return DDENUMRET_OK;
}

/* Suite 3 & 4: Cooperative level, mode switching, CDS supported vs rejected, window restore */
static void test_suite3_4_coop_modes_and_cds(void) {
    for (int cds_mode = 0; cds_mode <= 1; ++cds_mode) {
        host_g9_reset();
        g_cds_driver_supports_modes = cds_mode;
        g_cds_calls = 0;
        g_cds_restore_calls = 0;
        g_desktop_w = 1024;
        g_desktop_h = 768;

        HWND hw1 = host_create_wnd(WS_OVERLAPPED | WS_CAPTION | WS_THICKFRAME, 50, 60, 400, 300, NULL, 1);
        HWND hw2 = host_create_wnd(WS_OVERLAPPED | WS_CAPTION, 90, 90, 200, 150, NULL, 1);
        SetForegroundWindow(hw1);

        IDirectDraw *dd1 = NULL;
        IDirectDraw2 *dd2 = NULL;
        IDirectDraw7 *dd7 = NULL;
        IDirectDraw7 *other = NULL;
        CHECK(DirectDrawCreate(NULL, &dd1, NULL) == DD_OK);
        CHECK(dd1->lpVtbl->QueryInterface(dd1, &g_iid_idirectdraw2, (void **)&dd2) == S_OK);
        CHECK(dd2->lpVtbl->QueryInterface(dd2, &g_iid_idirectdraw7, (void **)&dd7) == S_OK);
        CHECK(DirectDrawCreateEx(NULL, (void **)&other, &g_iid_idirectdraw7, NULL) == DD_OK);

        /* Validation */
        CHECK(dd7->lpVtbl->SetCooperativeLevel(dd7, hw1, DDSCL_NORMAL | DDSCL_EXCLUSIVE) == DDERR_INVALIDPARAMS);
        CHECK(dd7->lpVtbl->SetCooperativeLevel(dd7, hw1, DDSCL_EXCLUSIVE) == DDERR_INVALIDPARAMS);
        CHECK(dd7->lpVtbl->SetCooperativeLevel(dd7, hw1, DDSCL_NORMAL | DDSCL_FPUSETUP | DDSCL_FPUPRESERVE) == DDERR_INVALIDPARAMS);
        CHECK(dd7->lpVtbl->SetCooperativeLevel(dd7, hw1, DDSCL_SETFOCUSWINDOW | DDSCL_SETDEVICEWINDOW) == DDERR_INVALIDPARAMS);
        CHECK(dd7->lpVtbl->SetCooperativeLevel(dd7, hw1, DDSCL_SETDEVICEWINDOW | DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == DDERR_NOFOCUSWINDOW);

        /* EnumDisplayModes on v7 (10 modes) and v1 (filtered) */
        DWORD cnt = 0u;
        CHECK(dd7->lpVtbl->EnumDisplayModes(dd7, DDEDM_REFRESHRATES, NULL, &cnt, enum_modes7_cb) == DD_OK);
        CHECK(cnt == 10u);
        DDSURFACEDESC flt1; memset(&flt1, 0, sizeof(flt1)); flt1.dwSize = (DWORD)sizeof(flt1);
        flt1.dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_REFRESHRATE;
        flt1.dwWidth = 800u; flt1.dwHeight = 600u; flt1.dwRefreshRate = 60u;
        cnt = 0u;
        CHECK(dd1->lpVtbl->EnumDisplayModes(dd1, DDEDM_REFRESHRATES, &flt1, &cnt, enum_modes1_cb) == DD_OK);
        CHECK(cnt == 1u);

        /* GetDisplayMode before fullscreen reports real desktop 1024x768 */
        DDSURFACEDESC2 dm7; memset(&dm7, 0, sizeof(dm7)); dm7.dwSize = (DWORD)sizeof(dm7);
        CHECK(dd7->lpVtbl->GetDisplayMode(dd7, &dm7) == DD_OK);
        CHECK(dm7.dwWidth == 1024u && dm7.dwHeight == 768u);

        /* Exclusive arbitration */
        CHECK(dd2->lpVtbl->SetCooperativeLevel(dd2, hw1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == DD_OK);
        CHECK(other->lpVtbl->SetCooperativeLevel(other, hw2, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == DDERR_EXCLUSIVEMODEALREADYSET);
        CHECK(other->lpVtbl->SetCooperativeLevel(other, hw2, DDSCL_NORMAL) == DD_OK);
        CHECK(other->lpVtbl->TestCooperativeLevel(other) == DDERR_EXCLUSIVEMODEALREADYSET);
        CHECK(dd7->lpVtbl->SetCooperativeLevel(dd7, hw2, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == DDERR_HWNDALREADYSET);

        /* SetDisplayMode via v1 -> 640x480x32 */
        CHECK(dd7->lpVtbl->SetDisplayMode(dd7, 640u, 480u, 16u, 0u, 0u) == DDERR_UNSUPPORTEDMODE);
        CHECK(dd7->lpVtbl->SetDisplayMode(dd7, 1600u, 900u, 32u, 0u, 0u) == DDERR_INVALIDMODE);
        CHECK(dd7->lpVtbl->SetDisplayMode(dd7, 640u, 480u, 32u, 75u, 0u) == DDERR_UNSUPPORTEDMODE);
        CHECK(dd1->lpVtbl->SetDisplayMode(dd1, 640u, 480u, 32u) == DD_OK);
        CHECK(dd7->lpVtbl->GetDisplayMode(dd7, &dm7) == DD_OK && dm7.dwWidth == 640u && dm7.dwHeight == 480u);
        if (cds_mode) {
            CHECK(g_cds_active == 1 && g_cds_calls == 1 && g_desktop_w == 640 && g_desktop_h == 480);
        } else {
            CHECK(g_cds_active == 0 && g_cds_calls == 0);
        }
        /* Window became borderless topmost at (0,0,640,480) */
        CHECK(wnd_slot(hw1)->topmost == 1);
        CHECK((GetWindowLongA(hw1, GWL_STYLE) & (LONG)WS_CAPTION) == 0);
        RECT rc; GetWindowRect(hw1, &rc);
        CHECK(rc.left == 0 && rc.top == 0 && rc.right == 640 && rc.bottom == 480);

        /* Locked surface blocks SetDisplayMode with DDERR_LOCKEDSURFACES */
        IDirectDrawSurface7 *prim = NULL;
        DDSURFACEDESC2 sd; memset(&sd, 0, sizeof(sd)); sd.dwSize = (DWORD)sizeof(sd);
        sd.dwFlags = DDSD_CAPS; sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
        CHECK(dd7->lpVtbl->CreateSurface(dd7, &sd, &prim, NULL) == DD_OK);
        fill_px(prim, 0x00112233u);
        CHECK(g_g9.visible == 1u); /* G9_SHOW active */
        CHECK(prim->lpVtbl->Lock(prim, NULL, &sd, DDLOCK_READONLY, NULL) == DD_OK);
        CHECK(dd7->lpVtbl->SetDisplayMode(dd7, 800u, 600u, 32u, 0u, 0u) == DDERR_LOCKEDSURFACES);
        CHECK(prim->lpVtbl->Unlock(prim, NULL) == DD_OK);

        /* RestoreDisplayMode immediately drops G9_SHOW, restores CDS, restores window rect/style */
        CHECK(dd7->lpVtbl->RestoreDisplayMode(dd7) == DD_OK);
        CHECK(g_g9.visible == 0u && !g_g9.open);
        if (cds_mode) {
            CHECK(g_cds_active == 0 && g_cds_restore_calls == 1 && g_desktop_w == 1024 && g_desktop_h == 768);
        }
        CHECK(wnd_slot(hw1)->topmost == 0);
        CHECK((GetWindowLongA(hw1, GWL_STYLE) & (LONG)WS_CAPTION) == (LONG)WS_CAPTION);
        GetWindowRect(hw1, &rc);
        CHECK(rc.left == 50 && rc.top == 60 && rc.right == 450 && rc.bottom == 360);
        /* Primary was marked lost and cannot restore without SetDisplayMode (DDERR_WRONGMODE) */
        CHECK(prim->lpVtbl->IsLost(prim) == DDERR_SURFACELOST);
        CHECK(prim->lpVtbl->Restore(prim) == DDERR_WRONGMODE);
        CHECK(prim->lpVtbl->Release(prim) == 0u);

        /* Transition EXCLUSIVE -> NORMAL releases g_excl_dd */
        CHECK(dd7->lpVtbl->SetCooperativeLevel(dd7, hw1, DDSCL_NORMAL) == DD_OK);
        CHECK(other->lpVtbl->TestCooperativeLevel(other) == DD_OK);

        /* Test DDSCL_SETFOCUSWINDOW + DDSCL_CREATEDEVICEWINDOW + DDSCL_NOWINDOWCHANGES */
        CHECK(other->lpVtbl->SetCooperativeLevel(other, hw2, DDSCL_SETFOCUSWINDOW) == DD_OK);
        CHECK(other->lpVtbl->SetCooperativeLevel(other, NULL,
              DDSCL_CREATEDEVICEWINDOW | DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_NOWINDOWCHANGES) == DD_OK);
        CHECK(other->lpVtbl->SetDisplayMode(other, 320u, 240u, 32u, 0u, 0u) == DD_OK);
        /* hw2 untouched because DDSCL_NOWINDOWCHANGES */
        GetWindowRect(hw2, &rc);
        CHECK(rc.left == 90 && rc.top == 90 && rc.right == 290 && rc.bottom == 240);
        CHECK(other->lpVtbl->Release(other) == 0u); /* Auto-destroys owned_device_hwnd & restores */

        dd7->lpVtbl->Release(dd7);
        dd2->lpVtbl->Release(dd2);
        CHECK(dd1->lpVtbl->Release(dd1) == 0u);
        DestroyWindow(hw1);
        DestroyWindow(hw2);
        assert_zero_leaks(cds_mode ? "suite3_4_cds_on" : "suite3_4_cds_off");
    }
    g_cds_driver_supports_modes = 0;
    printf("PASS suite3_4_coop_modes_and_cds\n");
}

static HRESULT CALLBACK count_surf7_cb(LPDIRECTDRAWSURFACE7 s, LPDDSURFACEDESC2 d, LPVOID ctx) {
    DWORD *p = (DWORD *)ctx;
    CHECK(s != NULL && d != NULL);
    (*p)++;
    s->lpVtbl->Release(s);
    return DDENUMRET_OK;
}
static HRESULT CALLBACK cancel_surf7_cb(LPDIRECTDRAWSURFACE7 s, LPDDSURFACEDESC2 d, LPVOID ctx) {
    DWORD *p = (DWORD *)ctx;
    CHECK(s != NULL && d != NULL);
    (*p)++;
    s->lpVtbl->Release(s);
    return DDENUMRET_CANCEL;
}
static HRESULT CALLBACK count_surf1_cb(LPDIRECTDRAWSURFACE s, LPDDSURFACEDESC d, LPVOID ctx) {
    DWORD *p = (DWORD *)ctx;
    CHECK(s != NULL && d != NULL && d->dwSize == sizeof(DDSURFACEDESC));
    (*p)++;
    s->lpVtbl->Release(s);
    return DDENUMRET_OK;
}

/* Suite 5 & 6: Triple/Quad Flip Chain, Override, GDI surface, FlipToGDISurface, GetDC, Enum */
static void test_suite5_6_flip_chain_gdi_enum(void) {
    host_g9_reset();
    HWND hw = host_create_wnd(WS_OVERLAPPED | WS_CAPTION, 20, 20, 320, 240, NULL, 1);
    SetForegroundWindow(hw);

    IDirectDraw *dd1 = NULL;
    IDirectDraw7 *dd7 = NULL;
    IDirectDrawSurface7 *prim = NULL, *bb1 = NULL, *bb2 = NULL, *wrap = NULL;
    IDirectDrawSurface *prim1 = NULL, *bb2_v1 = NULL, *gdi1 = NULL;
    IDirectDrawSurface7 *gdi7 = NULL, *from_dc = NULL;
    DDSURFACEDESC2 sd;
    DDSCAPS2 caps;
    DWORD px = 0u, cnt = 0u;

    CHECK(DirectDrawCreate(NULL, &dd1, NULL) == DD_OK);
    CHECK(dd1->lpVtbl->QueryInterface(dd1, &g_iid_idirectdraw7, (void **)&dd7) == S_OK);
    CHECK(dd7->lpVtbl->SetCooperativeLevel(dd7, hw, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == DD_OK);
    CHECK(dd7->lpVtbl->SetDisplayMode(dd7, 320u, 240u, 32u, 0u, 0u) == DD_OK);

    /* Reject 4 backbuffers (max is 3) */
    memset(&sd, 0, sizeof(sd)); sd.dwSize = (DWORD)sizeof(sd);
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 4u;
    CHECK(dd7->lpVtbl->CreateSurface(dd7, &sd, &prim, NULL) == DDERR_OUTOFVIDEOMEMORY);

    /* Create triple-buffered chain (Primary + Back1 + Back2) */
    sd.dwBackBufferCount = 2u;
    CHECK(dd7->lpVtbl->CreateSurface(dd7, &sd, &prim, NULL) == DD_OK);
    CHECK(prim->lpVtbl->GetSurfaceDesc(prim, &sd) == DD_OK && sd.dwBackBufferCount == 2u);

    memset(&caps, 0, sizeof(caps)); caps.dwCaps = DDSCAPS_BACKBUFFER;
    CHECK(prim->lpVtbl->GetAttachedSurface(prim, &caps, &bb1) == DD_OK && bb1 != NULL);
    CHECK(bb1->lpVtbl->GetAttachedSurface(bb1, &caps, &bb2) == DD_OK && bb2 != NULL && bb1 != bb2);
    CHECK(bb2->lpVtbl->GetAttachedSurface(bb2, &caps, &wrap) == DDERR_NOTFOUND);
    caps.dwCaps = DDSCAPS_FRONTBUFFER;
    CHECK(bb2->lpVtbl->GetAttachedSurface(bb2, &caps, &wrap) == DD_OK && wrap == prim);
    wrap->lpVtbl->Release(wrap);

    /* Implicit backbuffer checks */
    CHECK(prim->lpVtbl->DeleteAttachedSurface(prim, 0u, bb1) == DDERR_CANNOTDETACHSURFACE);
    CHECK(bb1->lpVtbl->Restore(bb1) == DDERR_IMPLICITLYCREATED);

    /* EnumAttachedSurfaces and EnumSurfaces (including DDENUMRET_CANCEL refcount check) */
    cnt = 0u; CHECK(prim->lpVtbl->EnumAttachedSurfaces(prim, &cnt, count_surf7_cb) == DD_OK && cnt == 1u);
    cnt = 0u; CHECK(dd7->lpVtbl->EnumSurfaces(dd7, DDENUMSURFACES_DOESEXIST | DDENUMSURFACES_ALL, NULL, &cnt, count_surf7_cb) == DD_OK && cnt == 3u);
    cnt = 0u; CHECK(dd7->lpVtbl->EnumSurfaces(dd7, DDENUMSURFACES_DOESEXIST | DDENUMSURFACES_ALL, NULL, &cnt, cancel_surf7_cb) == DD_OK && cnt == 1u);
    cnt = 0u; CHECK(dd1->lpVtbl->EnumSurfaces(dd1, DDENUMSURFACES_DOESEXIST | DDENUMSURFACES_ALL, NULL, &cnt, count_surf1_cb) == DD_OK && cnt == 3u);

    /* Paint distinct colors: Primary=Red, Back1=Green, Back2=Blue */
    fill_px(prim, 0x00CC1111u); /* sets staging_dirty=1 */
    fill_px(bb1, 0x0011CC11u);
    fill_px(bb2, 0x001111CCu);

    /* GetDC / GetSurfaceFromDC / ReleaseDC on Back1 */
    HDC hdc = NULL, hdc2 = (HDC)(intptr_t)0x1234;
    CHECK(bb1->lpVtbl->GetDC(bb1, &hdc) == DD_OK && hdc != NULL);
    CHECK(bb1->lpVtbl->GetDC(bb1, &hdc2) == DDERR_DCALREADYCREATED && hdc2 == NULL);
    CHECK(dd7->lpVtbl->GetSurfaceFromDC(dd7, hdc, &from_dc) == DD_OK && from_dc == bb1);
    from_dc->lpVtbl->Release(from_dc);
    CHECK(bb1->lpVtbl->ReleaseDC(bb1, hdc) == DD_OK);

    /* Flip #1: must sync dirty Primary (Red) into Back2, rotate Green -> Primary, Blue -> Back1 */
    CHECK(prim->lpVtbl->Flip(prim, NULL, DDFLIP_NOVSYNC) == DD_OK);
    CHECK(g_g9.visible == 1u && (g_g9.front[0] & 0x00FFFFFFu) == 0x0011CC11u);
    CHECK(read_px(prim, 5u, 5u, &px) && px == 0x0011CC11u);
    CHECK(read_px(bb1, 5u, 5u, &px) && px == 0x001111CCu);
    CHECK(read_px(bb2, 5u, 5u, &px) && px == 0x00CC1111u);

    /* Flip #2 without modifying Primary directly: MUST NOT invoke g9_read! */
    unsigned reads_before = g_g9.read_count;
    CHECK(prim->lpVtbl->Flip(prim, NULL, DDFLIP_NOVSYNC) == DD_OK);
    CHECK(g_g9.read_count == reads_before);
    CHECK(read_px(prim, 5u, 5u, &px) && px == 0x001111CCu);
    CHECK(read_px(bb1, 5u, 5u, &px) && px == 0x00CC1111u);
    CHECK(read_px(bb2, 5u, 5u, &px) && px == 0x0011CC11u);

    /* GDI surface is now Back1 (where original Primary rotated after 2 flips) */
    CHECK(dd7->lpVtbl->GetGDISurface(dd7, &gdi7) == DD_OK && gdi7 == bb1);
    gdi7->lpVtbl->Release(gdi7);
    CHECK(dd1->lpVtbl->GetGDISurface(dd1, &gdi1) == DD_OK && gdi1 != NULL);
    gdi1->lpVtbl->Release(gdi1);

    /* Override Flip via legacy v1 interface: flip Back2 (Green) directly to Primary */
    CHECK(prim->lpVtbl->QueryInterface(prim, &surf_iid1, (void **)&prim1) == S_OK);
    CHECK(bb2->lpVtbl->QueryInterface(bb2, &surf_iid1, (void **)&bb2_v1) == S_OK);
    CHECK(prim1->lpVtbl->Flip(prim1, bb2_v1, DDFLIP_NOVSYNC) == DD_OK);
    CHECK(read_px(prim, 5u, 5u, &px) && px == 0x0011CC11u);
    bb2_v1->lpVtbl->Release(bb2_v1);
    prim1->lpVtbl->Release(prim1);

    /* FlipToGDISurface drops G9_SHOW immediately, brings GDI surface to index 0, keeps surfaces un-lost */
    CHECK(dd7->lpVtbl->FlipToGDISurface(dd7) == DD_OK);
    CHECK(g_g9.visible == 0u && !g_g9.open);
    CHECK(wnd_slot(hw)->topmost == 0);
    CHECK(prim->lpVtbl->IsLost(prim) == DD_OK);
    CHECK(dd7->lpVtbl->GetGDISurface(dd7, &gdi7) == DD_OK && gdi7 == prim);
    gdi7->lpVtbl->Release(gdi7);
    /* Next Flip transparently resumes G9R1 and G9_SHOW */
    CHECK(prim->lpVtbl->Flip(prim, NULL, DDFLIP_NOVSYNC) == DD_OK);
    CHECK(g_g9.open && g_g9.visible == 1u);
    CHECK(wnd_slot(hw)->topmost == 1);

    /* Release Primary BEFORE Back1/Back2 to test dangling flip_primary safety */
    CHECK(prim->lpVtbl->Release(prim) == 0u);
    CHECK(bb1->lpVtbl->Release(bb1) == 0u);
    CHECK(bb2->lpVtbl->Release(bb2) == 0u);
    dd7->lpVtbl->Release(dd7);
    CHECK(dd1->lpVtbl->Release(dd1) == 0u);
    DestroyWindow(hw);
    assert_zero_leaks("suite5_6_flip_chain_gdi_enum");
    printf("PASS suite5_6_flip_chain_gdi_enum\n");
}

/* Suite 7, 8, 9: Focus loss, lost surfaces, mid-session resize, chained subclass, WM_DISPLAYCHANGE */
static LRESULT CALLBACK app_top_subclass(HWND h, UINT m, WPARAM w, LPARAM l) {
    WNDPROC next = (WNDPROC)(intptr_t)GetWindowLongA(h, GWL_EXSTYLE); /* unused */
    (void)next;
    return host_def_wndproc(h, m, w, l);
}
static WNDPROC g_app_saved_proc = NULL;
static LRESULT CALLBACK app_chain_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    return CallWindowProcA(g_app_saved_proc, h, m, w, l);
}

static void test_suite7_8_9_focus_loss_resize_subclass(void) {
    host_g9_reset();
    g_desktop_w = 1024; g_desktop_h = 768;
    HWND hw = host_create_wnd(WS_OVERLAPPED | WS_CAPTION, 30, 30, 320, 240, NULL, 1);
    HWND owned_dlg = host_create_wnd(WS_POPUP, 40, 40, 100, 80, hw, 1);
    HWND other = host_create_wnd(WS_OVERLAPPED | WS_CAPTION, 80, 80, 200, 150, NULL, 1);
    SetForegroundWindow(hw);

    IDirectDraw7 *dd = NULL;
    IDirectDrawSurface7 *prim = NULL, *bb = NULL, *vidoff = NULL, *sysoff = NULL;
    DDSURFACEDESC2 sd;
    DDSCAPS2 caps;
    DWORD px = 0u;

    CHECK(DirectDrawCreateEx(NULL, (void **)&dd, &g_iid_idirectdraw7, NULL) == DD_OK);
    CHECK(dd->lpVtbl->SetCooperativeLevel(dd, hw, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == DD_OK);
    CHECK(dd->lpVtbl->SetDisplayMode(dd, 320u, 240u, 32u, 0u, 0u) == DD_OK);

    /* App subclasses on top of DDRAW's subclass to test safe chaining */
    g_app_saved_proc = g9host_set_wndproc(hw, app_chain_proc);

    memset(&sd, 0, sizeof(sd)); sd.dwSize = (DWORD)sizeof(sd);
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 1u;
    CHECK(dd->lpVtbl->CreateSurface(dd, &sd, &prim, NULL) == DD_OK);
    memset(&caps, 0, sizeof(caps)); caps.dwCaps = DDSCAPS_BACKBUFFER;
    CHECK(prim->lpVtbl->GetAttachedSurface(prim, &caps, &bb) == DD_OK);

    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT; sd.dwWidth = 64u; sd.dwHeight = 64u;
    sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    CHECK(dd->lpVtbl->CreateSurface(dd, &sd, &vidoff, NULL) == DD_OK);
    sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    CHECK(dd->lpVtbl->CreateSurface(dd, &sd, &sysoff, NULL) == DD_OK);
    fill_px(sysoff, 0x0042A5F5u);
    fill_px(bb, 0x00208040u);
    CHECK(prim->lpVtbl->Flip(prim, NULL, DDFLIP_NOVSYNC) == DD_OK);
    CHECK(g_g9.visible == 1u);

    /* Owned dialog taking focus must NOT lose surfaces */
    SetForegroundWindow(owned_dlg);
    CHECK(dd->lpVtbl->TestCooperativeLevel(dd) == DD_OK);
    CHECK(prim->lpVtbl->IsLost(prim) == DD_OK);
    SetForegroundWindow(hw);

    /* Alt-Tab (WM_ACTIVATEAPP FALSE) must auto-minimize, drop G9_SHOW, mark vidmem lost */
    host_send_msg(hw, WM_ACTIVATEAPP, 0u, 0);
    CHECK(g_g9.visible == 0u && !g_g9.open);
    CHECK(IsIconic(hw));
    CHECK(dd->lpVtbl->TestCooperativeLevel(dd) == DDERR_NOEXCLUSIVEMODE);
    CHECK(prim->lpVtbl->IsLost(prim) == DDERR_SURFACELOST);
    CHECK(bb->lpVtbl->IsLost(bb) == DDERR_SURFACELOST);
    CHECK(vidoff->lpVtbl->IsLost(vidoff) == DDERR_SURFACELOST);
    CHECK(sysoff->lpVtbl->IsLost(sysoff) == DD_OK);
    CHECK(read_px(sysoff, 4u, 4u, &px) && px == 0x0042A5F5u);
    CHECK(prim->lpVtbl->Flip(prim, NULL, DDFLIP_NOVSYNC) == DDERR_SURFACELOST);
    CHECK(prim->lpVtbl->Restore(prim) == DDERR_NOEXCLUSIVEMODE);
    CHECK(dd->lpVtbl->RestoreAllSurfaces(dd) == DDERR_NOEXCLUSIVEMODE);

    /* Alt-Tab back (SW_RESTORE + SetForegroundWindow + WM_ACTIVATEAPP TRUE) */
    ShowWindow(hw, SW_RESTORE);
    SetForegroundWindow(hw);
    host_send_msg(hw, WM_ACTIVATEAPP, 1u, 0);
    CHECK(dd->lpVtbl->TestCooperativeLevel(dd) == DD_OK);
    CHECK(prim->lpVtbl->IsLost(prim) == DDERR_SURFACELOST); /* Still lost until restored */
    CHECK(prim->lpVtbl->Restore(prim) == DD_OK);
    CHECK(prim->lpVtbl->IsLost(prim) == DD_OK && bb->lpVtbl->IsLost(bb) == DD_OK);
    CHECK(vidoff->lpVtbl->IsLost(vidoff) == DDERR_SURFACELOST);
    CHECK(dd->lpVtbl->RestoreAllSurfaces(dd) == DD_OK);
    CHECK(vidoff->lpVtbl->IsLost(vidoff) == DD_OK);

    /* Mid-session resolution change 320x240 -> 640x480 while primary alive -> Restore resizes */
    CHECK(dd->lpVtbl->SetDisplayMode(dd, 640u, 480u, 32u, 0u, 0u) == DD_OK);
    CHECK(prim->lpVtbl->IsLost(prim) == DDERR_SURFACELOST);
    CHECK(dd->lpVtbl->RestoreAllSurfaces(dd) == DD_OK);
    CHECK(prim->lpVtbl->GetSurfaceDesc(prim, &sd) == DD_OK && sd.dwWidth == 640u && sd.dwHeight == 480u);
    CHECK(g_g9.open && g_g9.w == 640u && g_g9.h == 480u);
    fill_px(bb, 0x00123456u);
    CHECK(prim->lpVtbl->Flip(prim, NULL, DDFLIP_NOVSYNC) == DD_OK);
    CHECK(read_px(prim, 600u, 440u, &px) && px == 0x00123456u);

    /* Unowned window activation loses focus */
    SetForegroundWindow(other);
    CHECK(dd->lpVtbl->TestCooperativeLevel(dd) == DDERR_NOEXCLUSIVEMODE);
    CHECK(prim->lpVtbl->IsLost(prim) == DDERR_SURFACELOST);

    /* Release DD while app subclass is still on top of DDRAW subclass */
    sysoff->lpVtbl->Release(sysoff);
    vidoff->lpVtbl->Release(vidoff);
    bb->lpVtbl->Release(bb);
    prim->lpVtbl->Release(prim);
    CHECK(dd->lpVtbl->Release(dd) == 0u);
    /* Forwarding node stays alive until WM_NCDESTROY, then frees cleanly */
    DestroyWindow(owned_dlg);
    DestroyWindow(hw);
    DestroyWindow(other);
    assert_zero_leaks("suite7_8_9_after_chained_subclass");

    /* Windowed WM_DISPLAYCHANGE -> DDERR_WRONGMODE */
    HWND hw_win = host_create_wnd(WS_OVERLAPPED, 10, 10, 160, 120, NULL, 1);
    IDirectDraw7 *ddw = NULL;
    IDirectDrawSurface7 *pwin = NULL;
    CHECK(DirectDrawCreateEx(NULL, (void **)&ddw, &g_iid_idirectdraw7, NULL) == DD_OK);
    CHECK(ddw->lpVtbl->SetCooperativeLevel(ddw, hw_win, DDSCL_NORMAL) == DD_OK);
    memset(&sd, 0, sizeof(sd)); sd.dwSize = (DWORD)sizeof(sd);
    sd.dwFlags = DDSD_CAPS; sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    CHECK(ddw->lpVtbl->CreateSurface(ddw, &sd, &pwin, NULL) == DD_OK);
    g_desktop_w = 800; g_desktop_h = 600;
    CHECK(ddw->lpVtbl->TestCooperativeLevel(ddw) == DDERR_WRONGMODE);
    CHECK(pwin->lpVtbl->IsLost(pwin) == DDERR_SURFACELOST);
    pwin->lpVtbl->Release(pwin);
    ddw->lpVtbl->Release(ddw);
    DestroyWindow(hw_win);
    g_desktop_w = 1024; g_desktop_h = 768;
    assert_zero_leaks("suite7_8_9_complete");
    printf("PASS suite7_8_9_focus_loss_resize_subclass\n");
    (void)app_top_subclass;
}

/* Suite 10: D3D7 Fullscreen Flip Chain + Focus Loss + Bound Texture Auto-Recovery + Minimized Teardown */
static void test_suite10_d3d7_fullscreen_recovery(void) {
    host_g9_reset();
    HWND hw = host_create_wnd(WS_OVERLAPPED | WS_CAPTION, 20, 20, 320, 240, NULL, 1);
    SetForegroundWindow(hw);

    IDirectDraw7 *dd = NULL;
    IDirect3D7 *d3d = NULL;
    IDirectDrawSurface7 *prim = NULL, *bb = NULL, *zbuf = NULL, *tex = NULL;
    IDirect3DDevice7 *dev = NULL;
    DDSURFACEDESC2 sd;
    DDSCAPS2 caps;
    DWORD px = 0u;

    CHECK(DirectDrawCreateEx(NULL, (void **)&dd, &g_iid_idirectdraw7, NULL) == DD_OK);
    CHECK(dd->lpVtbl->QueryInterface(dd, &g_iid_idirect3d7, (void **)&d3d) == S_OK);
    CHECK(dd->lpVtbl->SetCooperativeLevel(dd, hw, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == DD_OK);
    CHECK(dd->lpVtbl->SetDisplayMode(dd, 320u, 240u, 32u, 0u, 0u) == DD_OK);

    memset(&sd, 0, sizeof(sd)); sd.dwSize = (DWORD)sizeof(sd);
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
    sd.dwBackBufferCount = 1u;
    CHECK(dd->lpVtbl->CreateSurface(dd, &sd, &prim, NULL) == DD_OK);
    memset(&caps, 0, sizeof(caps)); caps.dwCaps = DDSCAPS_BACKBUFFER;
    CHECK(prim->lpVtbl->GetAttachedSurface(prim, &caps, &bb) == DD_OK);

    memset(&sd, 0, sizeof(sd)); sd.dwSize = (DWORD)sizeof(sd);
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    sd.dwWidth = 320u; sd.dwHeight = 240u;
    sd.ddsCaps.dwCaps = DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY;
    sd.ddpfPixelFormat.dwSize = (DWORD)sizeof(DDPIXELFORMAT);
    sd.ddpfPixelFormat.dwFlags = DDPF_ZBUFFER;
    sd.ddpfPixelFormat.dwZBufferBitDepth = 16u;
    sd.ddpfPixelFormat.dwZBitMask = 0xFFFFu;
    CHECK(dd->lpVtbl->CreateSurface(dd, &sd, &zbuf, NULL) == DD_OK);
    CHECK(bb->lpVtbl->AddAttachedSurface(bb, zbuf) == DD_OK);

    memset(&sd, 0, sizeof(sd)); sd.dwSize = (DWORD)sizeof(sd);
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    sd.dwWidth = 2u; sd.dwHeight = 2u;
    sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
    sd.ddsCaps.dwCaps2 = DDSCAPS2_TEXTUREMANAGE;
    CHECK(dd->lpVtbl->CreateSurface(dd, &sd, &tex, NULL) == DD_OK);
    fill_px(tex, 0x0022EE44u);

    CHECK(d3d->lpVtbl->CreateDevice(d3d, &g_iid_idirect3dhal, bb, &dev) == D3D_OK);
    CHECK(dev->lpVtbl->SetTexture(dev, 0u, tex) == D3D_OK);

    /* Frame 1: draw textured quad into Back1, Flip via zero-extra-blit G9_SHOW */
    unsigned blits_before = g_g9.copy_count;
    CHECK(dev->lpVtbl->Clear(dev, 0u, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF081020u, 1.0f, 0u) == D3D_OK);
    CHECK(dev->lpVtbl->BeginScene(dev) == D3D_OK);
    CHECK(dev->lpVtbl->DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX, NULL, 3u, 0u) == D3D_OK);
    CHECK(dev->lpVtbl->EndScene(dev) == D3D_OK);
    CHECK(prim->lpVtbl->Flip(prim, NULL, DDFLIP_NOVSYNC) == DD_OK);
    CHECK(g_g9.copy_count == blits_before); /* Direct G9_SHOW without extra blit */
    CHECK(g_g9.visible == 1u);
    CHECK(read_px(prim, 160u, 120u, &px) && px == 0x0022EE44u);

    /* Minimize -> focus loss suspends G9R1, drops G9_SHOW, rejects D3D draws */
    ShowWindow(hw, SW_MINIMIZE);
    CHECK(!g_g9.open && g_g9.visible == 0u);
    CHECK(dev->lpVtbl->BeginScene(dev) == DDERR_SURFACELOST);
    CHECK(prim->lpVtbl->Flip(prim, NULL, DDFLIP_NOVSYNC) == DDERR_SURFACELOST);
    CHECK(zbuf->lpVtbl->IsLost(zbuf) == DDERR_SURFACELOST);
    CHECK(tex->lpVtbl->IsLost(tex) == DD_OK);

    /* Regain focus -> RestoreAllSurfaces re-opens G9R1 AND auto-reuploads stage-0 texture */
    ShowWindow(hw, SW_RESTORE);
    SetForegroundWindow(hw);
    CHECK(dd->lpVtbl->TestCooperativeLevel(dd) == DD_OK);
    CHECK(dd->lpVtbl->RestoreAllSurfaces(dd) == DD_OK);
    CHECK(g_g9.open && g_g9.tex != NULL && zbuf->lpVtbl->IsLost(zbuf) == DD_OK);

    /* Frame 2: draw WITHOUT re-calling SetTexture! Must still sample 0x0022EE44 (NOT magenta)! */
    CHECK(dev->lpVtbl->Clear(dev, 0u, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF201008u, 1.0f, 0u) == D3D_OK);
    CHECK(dev->lpVtbl->BeginScene(dev) == D3D_OK);
    CHECK(dev->lpVtbl->DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX, NULL, 3u, 0u) == D3D_OK);
    CHECK(dev->lpVtbl->EndScene(dev) == D3D_OK);
    CHECK(prim->lpVtbl->Flip(prim, NULL, DDFLIP_NOVSYNC) == DD_OK);
    CHECK(read_px(prim, 160u, 120u, &px) && px == 0x0022EE44u);

    /* Now test clean D3D7 teardown WHILE MINIMIZED */
    ShowWindow(hw, SW_MINIMIZE);
    CHECK(!g_g9.open);
    CHECK(dev->lpVtbl->SetTexture(dev, 0u, NULL) == D3D_OK);
    CHECK(dev->lpVtbl->Release(dev) == 0u);
    CHECK(!g_g9.open); /* Must NOT re-open G9R1 for lost primary while minimized! */
    CHECK(tex->lpVtbl->Release(tex) == 0u);
    CHECK(zbuf->lpVtbl->Release(zbuf) == 1u); /* still attached to bb */
    CHECK(bb->lpVtbl->Release(bb) == 1u);     /* still owned by prim */
    CHECK(prim->lpVtbl->Release(prim) == 0u); /* cascades bb + zbuf destruction */
    d3d->lpVtbl->Release(d3d);
    CHECK(dd->lpVtbl->Release(dd) == 0u);
    DestroyWindow(hw);
    assert_zero_leaks("suite10_d3d7_fullscreen_recovery");
    printf("PASS suite10_d3d7_fullscreen_recovery\n");
}

/* Suite 11: DDraw 1/2 parity, quad-buffer vidmem accounting, CREATEDEVICEWINDOW, DllMain detach */
static DWORD g_mode1_count = 0u;
static HRESULT CALLBACK count_mode1_cb(LPDDSURFACEDESC d, LPVOID ctx) {
    (void)ctx;
    CHECK(d != NULL && d->dwSize == (DWORD)sizeof(DDSURFACEDESC) && d->ddpfPixelFormat.dwRGBBitCount == 32u);
    g_mode1_count++;
    return DDENUMRET_OK;
}
static HRESULT CALLBACK count_surf4_cb(LPDIRECTDRAWSURFACE4 s, LPDDSURFACEDESC2 d, LPVOID ctx) {
    DWORD *c = (DWORD *)ctx;
    CHECK(s != NULL && d != NULL && d->dwSize == (DWORD)sizeof(DDSURFACEDESC2));
    (*c)++;
    s->lpVtbl->Release(s);
    return DDENUMRET_OK;
}

static void test_suite11_ddraw12_vidmem_devwnd_detach(void) {
    host_g9_reset();
    g_cds_driver_supports_modes = 1;
    g_cds_calls = 0; g_cds_restore_calls = 0;

    HWND focus_hw = host_create_wnd(WS_OVERLAPPED | WS_CAPTION, 50, 60, 400, 300, NULL, 1);
    SetForegroundWindow(focus_hw);

    IDirectDraw *dd1 = NULL;
    IDirectDraw2 *dd2 = NULL;
    IDirectDraw7 *dd7 = NULL;
    IDirectDrawSurface *p1 = NULL, *bb1_v1 = NULL;
    IDirectDrawSurface2 *p2 = NULL;
    IDirectDrawSurface3 *p3 = NULL;
    IDirectDrawSurface4 *p4 = NULL;
    DDSURFACEDESC sd1;
    DDSCAPS caps1;
    DWORD total = 0u, free_before = 0u, free_after = 0u, ztotal = 0u, zfree = 0u;
    DWORD cnt = 0u;

    /* 1. DDraw 1/2 creation, EnumDisplayModes, 3-arg & 5-arg SetDisplayMode, GetDisplayMode */
    CHECK(DirectDrawCreate(NULL, &dd1, NULL) == DD_OK);
    CHECK(dd1->lpVtbl->QueryInterface(dd1, &g_iid_idirectdraw2, (void **)&dd2) == S_OK);
    CHECK(dd1->lpVtbl->QueryInterface(dd1, &g_iid_idirectdraw7, (void **)&dd7) == S_OK);

    g_mode1_count = 0u;
    CHECK(dd1->lpVtbl->EnumDisplayModes(dd1, 0u, NULL, NULL, count_mode1_cb) == DD_OK && g_mode1_count == 10u);

    /* Test DDSCL_SETFOCUSWINDOW followed by DDSCL_CREATEDEVICEWINDOW */
    CHECK(dd7->lpVtbl->SetCooperativeLevel(dd7, focus_hw, DDSCL_SETFOCUSWINDOW) == DD_OK);
    CHECK(dd7->lpVtbl->SetCooperativeLevel(dd7, NULL, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_CREATEDEVICEWINDOW) == DD_OK);
    CHECK(dd1->lpVtbl->SetDisplayMode(dd1, 640u, 480u, 32u) == DD_OK);

    memset(&sd1, 0, sizeof(sd1)); sd1.dwSize = (DWORD)sizeof(sd1);
    CHECK(dd1->lpVtbl->GetDisplayMode(dd1, &sd1) == DD_OK && sd1.dwWidth == 640u && sd1.dwHeight == 480u);

    /* Quad-buffered vidmem accounting via IDirectDraw2::GetAvailableVidMem */
    memset(&caps1, 0, sizeof(caps1)); caps1.dwCaps = DDSCAPS_VIDEOMEMORY;
    CHECK(dd2->lpVtbl->GetAvailableVidMem(dd2, &caps1, &total, &free_before) == DD_OK);
    CHECK(total == G9DD_VIDMEM_TOTAL && free_before == G9DD_VIDMEM_TOTAL);
    caps1.dwCaps = DDSCAPS_ZBUFFER;
    CHECK(dd2->lpVtbl->GetAvailableVidMem(dd2, &caps1, &ztotal, &zfree) == DD_OK && ztotal == G9DD_ZBUF_VIDMEM);

    memset(&sd1, 0, sizeof(sd1)); sd1.dwSize = (DWORD)sizeof(sd1);
    sd1.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd1.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd1.dwBackBufferCount = 3u; /* quad-buffered: 4 * 640 * 480 * 4 = 4,915,200 bytes */
    CHECK(dd1->lpVtbl->CreateSurface(dd1, &sd1, &p1, NULL) == DD_OK);

    caps1.dwCaps = DDSCAPS_VIDEOMEMORY;
    CHECK(dd2->lpVtbl->GetAvailableVidMem(dd2, &caps1, &total, &free_after) == DD_OK);
    CHECK(free_before - free_after == 4u * 640u * 480u * 4u);

    /* Legacy v1/v2/v3/v4 EnumAttachedSurfaces, Flip, focus loss, Restore */
    caps1.dwCaps = DDSCAPS_BACKBUFFER;
    CHECK(p1->lpVtbl->GetAttachedSurface(p1, &caps1, &bb1_v1) == DD_OK && bb1_v1 != NULL);
    CHECK(p1->lpVtbl->QueryInterface(p1, &surf_iid2, (void **)&p2) == S_OK);
    CHECK(p1->lpVtbl->QueryInterface(p1, &surf_iid3, (void **)&p3) == S_OK);
    CHECK(p1->lpVtbl->QueryInterface(p1, &surf_iid4, (void **)&p4) == S_OK);

    cnt = 0u; CHECK(p1->lpVtbl->EnumAttachedSurfaces(p1, &cnt, count_surf1_cb) == DD_OK && cnt == 1u);
    cnt = 0u; CHECK(p2->lpVtbl->EnumAttachedSurfaces(p2, &cnt, count_surf1_cb) == DD_OK && cnt == 1u);
    cnt = 0u; CHECK(p3->lpVtbl->EnumAttachedSurfaces(p3, &cnt, count_surf1_cb) == DD_OK && cnt == 1u);
    cnt = 0u; CHECK(p4->lpVtbl->EnumAttachedSurfaces(p4, &cnt, count_surf4_cb) == DD_OK && cnt == 1u);

    CHECK(p1->lpVtbl->Flip(p1, NULL, DDFLIP_NOVSYNC) == DD_OK);
    CHECK(g_g9.visible == 1u);

    /* Minimize focus window -> lost on all legacy views -> restore via v2 */
    ShowWindow(focus_hw, SW_MINIMIZE);
    CHECK(p1->lpVtbl->IsLost(p1) == DDERR_SURFACELOST);
    CHECK(p2->lpVtbl->IsLost(p2) == DDERR_SURFACELOST);
    CHECK(p3->lpVtbl->IsLost(p3) == DDERR_SURFACELOST);
    CHECK(p4->lpVtbl->IsLost(p4) == DDERR_SURFACELOST);
    CHECK(p1->lpVtbl->Flip(p1, NULL, DDFLIP_NOVSYNC) == DDERR_SURFACELOST);

    ShowWindow(focus_hw, SW_RESTORE);
    SetForegroundWindow(focus_hw);
    CHECK(p2->lpVtbl->Restore(p2) == DD_OK);
    CHECK(p1->lpVtbl->IsLost(p1) == DD_OK && bb1_v1->lpVtbl->IsLost(bb1_v1) == DD_OK);
    CHECK(p4->lpVtbl->Flip(p4, NULL, DDFLIP_NOVSYNC) == DD_OK);

    /* Switch mode via 5-arg IDirectDraw2::SetDisplayMode */
    CHECK(dd2->lpVtbl->SetDisplayMode(dd2, 320u, 240u, 32u, 0u, 0u) == DD_OK);
    CHECK(p1->lpVtbl->IsLost(p1) == DDERR_SURFACELOST);
    CHECK(p3->lpVtbl->Restore(p3) == DD_OK);
    memset(&sd1, 0, sizeof(sd1)); sd1.dwSize = (DWORD)sizeof(sd1);
    CHECK(p1->lpVtbl->GetSurfaceDesc(p1, &sd1) == DD_OK && sd1.dwWidth == 320u && sd1.dwHeight == 240u);

    /* Clean release must also destroy owned CREATEDEVICEWINDOW & restore CDS */
    p4->lpVtbl->Release(p4);
    p3->lpVtbl->Release(p3);
    p2->lpVtbl->Release(p2);
    bb1_v1->lpVtbl->Release(bb1_v1);
    CHECK(p1->lpVtbl->Release(p1) == 0u);
    dd7->lpVtbl->Release(dd7);
    dd2->lpVtbl->Release(dd2);
    CHECK(dd1->lpVtbl->Release(dd1) == 0u);
    CHECK(!g_cds_active && g_desktop_w == 1024 && g_desktop_h == 768);
    DestroyWindow(focus_hw);
    assert_zero_leaks("suite11_ddraw12_createdevicewindow");

    /* 2. Dirty FreeLibrary (DllMain DLL_PROCESS_DETACH reserved==NULL) while fullscreen active */
    host_g9_reset();
    g_cds_driver_supports_modes = 1;
    HWND hw2 = host_create_wnd(WS_OVERLAPPED | WS_CAPTION, 30, 40, 320, 240, NULL, 1);
    SetForegroundWindow(hw2);
    IDirectDraw7 *dd_dirty = NULL;
    IDirectDrawSurface7 *p_dirty = NULL;
    DDSURFACEDESC2 sd2;
    CHECK(DirectDrawCreateEx(NULL, (void **)&dd_dirty, &g_iid_idirectdraw7, NULL) == DD_OK);
    CHECK(dd_dirty->lpVtbl->SetCooperativeLevel(dd_dirty, hw2, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == DD_OK);
    CHECK(dd_dirty->lpVtbl->SetDisplayMode(dd_dirty, 640u, 480u, 32u, 0u, 0u) == DD_OK);
    memset(&sd2, 0, sizeof(sd2)); sd2.dwSize = (DWORD)sizeof(sd2);
    sd2.dwFlags = DDSD_CAPS; sd2.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    CHECK(dd_dirty->lpVtbl->CreateSurface(dd_dirty, &sd2, &p_dirty, NULL) == DD_OK);
    fill_px(p_dirty, 0x0055AA22u);
    CHECK(g_cds_active && g_g9.open && g_g9.visible == 1u);

    /* Simulate explicit FreeLibrary before app released COM objects */
    CHECK(DllMain((HINSTANCE)1, DLL_PROCESS_DETACH, NULL) == TRUE);
    CHECK(!g_cds_active && !g_g9.open && g_g9.visible == 0u && g_excl_dd == NULL);
    CHECK(g_desktop_w == 1024 && g_desktop_h == 768);
    CHECK((GetWindowLongA(hw2, GWL_STYLE) & WS_CAPTION) != 0);

    /* Releasing objects after detach must remain safe and leak-free */
    CHECK(p_dirty->lpVtbl->Release(p_dirty) == 0u);
    CHECK(dd_dirty->lpVtbl->Release(dd_dirty) == 0u);
    DestroyWindow(hw2);
    assert_zero_leaks("suite11_dirty_detach");
    /* Re-attach for final main cleanup */
    CHECK(DllMain((HINSTANCE)1, DLL_PROCESS_ATTACH, NULL) == TRUE);
    printf("PASS suite11_ddraw12_vidmem_devwnd_detach\n");
}

int main(void) {
    CHECK(DllMain((HINSTANCE)1, DLL_PROCESS_ATTACH, NULL) == TRUE);
    test_suite1_ddtest_13_draws();
    test_suite2_dxgame_launcher_handoff();
    test_suite3_4_coop_modes_and_cds();
    test_suite5_6_flip_chain_gdi_enum();
    test_suite7_8_9_focus_loss_resize_subclass();
    test_suite10_d3d7_fullscreen_recovery();
    test_suite11_ddraw12_vidmem_devwnd_detach();
    CHECK(DllMain((HINSTANCE)1, DLL_PROCESS_DETACH, NULL) == TRUE);
    assert_zero_leaks("final_exit");
    printf("ALL HOST E2E SUITES PASSED (0 leaks, 0 ASan/UBSan faults)\n");
    return 0;
}
