/*
 * DDFSTEST.EXE - Opt-in Win32 i486 DirectDraw 1/2/7 P0 Fullscreen & P1 E2E test.
 *
 * Imports ONLY standard DDRAW.DLL and Win32 system DLLs (GDI32, KERNEL32,
 * USER32) with zero CRT and zero private Glass9x headers or calls.
 * Not part of the baseline 239-draw lab sequence; opt-in via
 * `make -C drivers/graphics/ddraw e2e-fullscreen`.
 *
 * Exercises:
 *   1. DDraw 1/2/7 cooperative level, exclusive arbitration, focus/device windows
 *   2. Fullscreen mode enumeration, SetDisplayMode, GetDisplayMode, RestoreDisplayMode
 *   3. Triple-buffered Flip chain rotation, override target, GetAttachedSurface,
 *      EnumAttachedSurfaces, EnumSurfaces, GetGDISurface (v1/v2/v7), FlipToGDISurface,
 *      GetDC/ReleaseDC/GetSurfaceFromDC, legacy v1..v4 surface views
 *   4. Focus loss (minimize & unowned foreground activation), TestCooperativeLevel,
 *      lost video-memory surfaces vs intact system-memory surfaces, Restore /
 *      RestoreAllSurfaces recovery, mid-session resolution resize, DDSCL_NOWINDOWCHANGES
 *   5. Optional D3D7 fullscreen flip-chain + focus-loss + bound-texture recovery
 *
 * Emits fixed sanitized COM1 markers on Windows 9x (suppress with /nomarkers).
 * Automated execution: no dialogs, exits 0 on pass and 1 on failure.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef WINVER
#define WINVER 0x0400
#endif
#ifndef _WIN32_WINDOWS
#define _WIN32_WINDOWS 0x0400
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0400
#endif
#ifndef DIRECTDRAW_VERSION
#define DIRECTDRAW_VERSION 0x0700
#endif
#ifndef DIRECT3D_VERSION
#define DIRECT3D_VERSION 0x0700
#endif
#ifndef COBJMACROS
#define COBJMACROS
#endif

#include <windows.h>
#include <ddraw.h>
#include <d3d.h>

static volatile DWORD g_data_anchor = 0x53464447u;
static int g_emit_com1;

static const GUID g_iid_dd2 = {
    0xb3a6f3e0u, 0x2b43u, 0x11cfu,
    { 0xa2u, 0xdeu, 0x00u, 0xaau, 0x00u, 0xb9u, 0x33u, 0x56u }
};
static const GUID g_iid_dd7 = {
    0x15e65ec0u, 0x3b9cu, 0x11d2u,
    { 0xb9u, 0x2fu, 0x00u, 0x60u, 0x97u, 0x97u, 0xeau, 0x5bu }
};
static const GUID g_iid_surf1 = {
    0x6c14db81u, 0xa733u, 0x11ceu,
    { 0xa5u, 0x21u, 0x00u, 0x20u, 0xafu, 0x0bu, 0xe5u, 0x60u }
};
static const GUID g_iid_surf4 = {
    0x0b2b8630u, 0xad35u, 0x11d0u,
    { 0x8eu, 0xa6u, 0x00u, 0x60u, 0x97u, 0x97u, 0xeau, 0x5bu }
};
static const GUID g_iid_d3d7 = {
    0xf5049e77u, 0x4861u, 0x11d2u,
    { 0xa4u, 0x07u, 0x00u, 0xa0u, 0xc9u, 0x06u, 0x29u, 0xa8u }
};
static const GUID g_iid_d3dhal = {
    0x84E63dE0u, 0x46AAu, 0x11CFu,
    { 0x81u, 0x6Fu, 0x00u, 0x00u, 0xC0u, 0x20u, 0x15u, 0x6Eu }
};

static void zero_bytes(void *ptr, DWORD len) {
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    DWORD i;
    for (i = 0u; i < len; ++i) {
        p[i] = 0u;
    }
}

static int is_win9x(void) {
    OSVERSIONINFOA ovi;
    zero_bytes(&ovi, (DWORD)sizeof(ovi));
    ovi.dwOSVersionInfoSize = (DWORD)sizeof(ovi);
    if (!GetVersionExA(&ovi)) {
        return 0;
    }
    return (ovi.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS &&
            ovi.dwMajorVersion == 4u) ? 1 : 0;
}

static void emit_marker(const char *s) {
    if (!g_emit_com1) {
        return;
    }
    for (; *s; ++s) {
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s), "d"((WORD)0x3f8));
    }
}

static int has_flag(const char *lit) {
    const char *p = GetCommandLineA();
    if (p == NULL) {
        return 0;
    }
    while (*p != '\0') {
        if (*p == '/' || *p == '-') {
            const char *a = p + 1;
            const char *b = lit;
            while (*b != '\0' && *a != '\0') {
                char ca = *a;
                char cb = *b;
                if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + ('a' - 'A'));
                if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + ('a' - 'A'));
                if (ca != cb) break;
                ++a;
                ++b;
            }
            if (*b == '\0' && (*a == '\0' || *a == ' ' || *a == '\t')) {
                return 1;
            }
        }
        ++p;
    }
    return 0;
}

static void pump_messages(void) {
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0u, 0u, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

static int fill_surface_color(IDirectDrawSurface7 *surf, DWORD rgb) {
    DDBLTFX fx;
    zero_bytes(&fx, (DWORD)sizeof(fx));
    fx.dwSize = (DWORD)sizeof(fx);
    fx.dwFillColor = rgb;
    return IDirectDrawSurface7_Blt(surf, NULL, NULL, NULL,
                                   DDBLT_COLORFILL | DDBLT_WAIT, &fx) == DD_OK;
}

static int read_surface_pixel(IDirectDrawSurface7 *surf, DWORD x, DWORD y, DWORD *out_rgb) {
    RECT r;
    DDSURFACEDESC2 ddsd;

    r.left = (LONG)x;
    r.top = (LONG)y;
    r.right = (LONG)(x + 1u);
    r.bottom = (LONG)(y + 1u);
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    if (IDirectDrawSurface7_Lock(surf, &r, &ddsd,
                                 DDLOCK_READONLY | DDLOCK_WAIT, NULL) != DD_OK) {
        return 0;
    }
    if (ddsd.lpSurface == NULL) {
        IDirectDrawSurface7_Unlock(surf, NULL);
        return 0;
    }
    *out_rgb = (*(const DWORD *)ddsd.lpSurface) & 0x00FFFFFFu;
    return IDirectDrawSurface7_Unlock(surf, NULL) == DD_OK;
}

static HRESULT CALLBACK enum_mode7_cb(LPDDSURFACEDESC2 desc, LPVOID ctx) {
    DWORD *mask = (DWORD *)ctx;
    if (desc != NULL && desc->ddpfPixelFormat.dwRGBBitCount == 32u) {
        if (desc->dwWidth == 320u && desc->dwHeight == 200u) *mask |= 1u;
        if (desc->dwWidth == 320u && desc->dwHeight == 240u) *mask |= 2u;
        if (desc->dwWidth == 640u && desc->dwHeight == 480u) *mask |= 4u;
        if (desc->dwWidth == 800u && desc->dwHeight == 600u) *mask |= 8u;
        if (desc->dwWidth == 1280u && desc->dwHeight == 800u) *mask |= 16u;
    }
    return DDENUMRET_OK;
}

static HRESULT CALLBACK enum_mode1_cb(LPDDSURFACEDESC desc, LPVOID ctx) {
    DWORD *count = (DWORD *)ctx;
    if (desc != NULL && desc->dwSize == (DWORD)sizeof(DDSURFACEDESC) &&
        desc->dwWidth == 640u && desc->dwHeight == 480u &&
        desc->ddpfPixelFormat.dwRGBBitCount == 32u) {
        *count += 1u;
    }
    return DDENUMRET_OK;
}

static HRESULT CALLBACK enum_attached7_cb(
    LPDIRECTDRAWSURFACE7 surf, LPDDSURFACEDESC2 desc, LPVOID ctx)
{
    DWORD *count = (DWORD *)ctx;
    if (surf != NULL && desc != NULL) {
        *count += 1u;
        IDirectDrawSurface7_Release(surf);
    }
    return DDENUMRET_OK;
}

static HRESULT CALLBACK enum_attached1_cb(
    LPDIRECTDRAWSURFACE surf, LPDDSURFACEDESC desc, LPVOID ctx)
{
    DWORD *count = (DWORD *)ctx;
    if (surf != NULL && desc != NULL && desc->dwSize == (DWORD)sizeof(DDSURFACEDESC)) {
        *count += 1u;
        IDirectDrawSurface_Release(surf);
    }
    return DDENUMRET_OK;
}

static HRESULT CALLBACK enum_surfaces7_cb(
    LPDIRECTDRAWSURFACE7 surf, LPDDSURFACEDESC2 desc, LPVOID ctx)
{
    DWORD *count = (DWORD *)ctx;
    if (surf != NULL && desc != NULL) {
        *count += 1u;
        IDirectDrawSurface7_Release(surf);
    }
    return DDENUMRET_OK;
}

static LRESULT CALLBACK test_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_DESTROY) {
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static int check_coop_and_modes(HWND hwnd, HWND aux_hwnd) {
    IDirectDraw *dd1 = NULL;
    IDirectDraw2 *dd2 = NULL;
    IDirectDraw7 *dd7 = NULL;
    IDirectDraw7 *other = NULL;
    DDSURFACEDESC m1;
    DDSURFACEDESC2 m7;
    RECT orig_rc, after_rc;
    LONG orig_style, after_style;
    DWORD mask = 0u, c1 = 0u;
    int ok = 0;

    zero_bytes(&orig_rc, (DWORD)sizeof(orig_rc));
    GetWindowRect(hwnd, &orig_rc);
    orig_style = GetWindowLongA(hwnd, GWL_STYLE);

    if (DirectDrawCreate(NULL, &dd1, NULL) != DD_OK || dd1 == NULL) {
        return 0;
    }
    if (IDirectDraw_QueryInterface(dd1, &g_iid_dd2, (void **)&dd2) != S_OK || dd2 == NULL) {
        goto done;
    }
    if (IDirectDraw2_QueryInterface(dd2, &g_iid_dd7, (void **)&dd7) != S_OK || dd7 == NULL) {
        goto done;
    }

    /* Invalid cooperative level combinations must be rejected cleanly. */
    if (IDirectDraw7_SetCooperativeLevel(dd7, hwnd, DDSCL_NORMAL | DDSCL_EXCLUSIVE) != DDERR_INVALIDPARAMS ||
        IDirectDraw7_SetCooperativeLevel(dd7, hwnd, DDSCL_EXCLUSIVE) != DDERR_INVALIDPARAMS ||
        IDirectDraw7_SetCooperativeLevel(dd7, hwnd, DDSCL_FPUSETUP | DDSCL_FPUPRESERVE | DDSCL_NORMAL) != DDERR_INVALIDPARAMS ||
        IDirectDraw7_SetCooperativeLevel(dd7, hwnd, DDSCL_SETFOCUSWINDOW | DDSCL_SETDEVICEWINDOW) != DDERR_INVALIDPARAMS ||
        IDirectDraw7_SetCooperativeLevel(dd7, hwnd, DDSCL_SETDEVICEWINDOW | DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) != DDERR_NOFOCUSWINDOW) {
        goto done;
    }

    /* EnumDisplayModes on v7 and v1 (filtered). */
    if (IDirectDraw7_EnumDisplayModes(dd7, DDEDM_REFRESHRATES, NULL, &mask, enum_mode7_cb) != DD_OK ||
        (mask & 31u) != 31u) {
        goto done;
    }
    zero_bytes(&m1, (DWORD)sizeof(m1));
    m1.dwSize = (DWORD)sizeof(m1);
    m1.dwFlags = DDSD_WIDTH | DDSD_HEIGHT;
    m1.dwWidth = 640u;
    m1.dwHeight = 480u;
    if (IDirectDraw_EnumDisplayModes(dd1, 0u, &m1, &c1, enum_mode1_cb) != DD_OK || c1 != 1u) {
        goto done;
    }

    /* Enter exclusive fullscreen via v2 and verify competing object arbitration. */
    if (IDirectDraw2_SetCooperativeLevel(dd2, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) != DD_OK) {
        goto done;
    }
    if (DirectDrawCreateEx(NULL, (void **)&other, &g_iid_dd7, NULL) != DD_OK || other == NULL) {
        goto done;
    }
    if (IDirectDraw7_SetCooperativeLevel(other, aux_hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) !=
        DDERR_EXCLUSIVEMODEALREADYSET) {
        goto done;
    }
    if (IDirectDraw7_SetCooperativeLevel(other, aux_hwnd, DDSCL_NORMAL) != DD_OK ||
        IDirectDraw7_TestCooperativeLevel(other) != DDERR_EXCLUSIVEMODEALREADYSET) {
        goto done;
    }

    /* Mode validation & switching across v1, v2, v7. */
    if (IDirectDraw7_SetDisplayMode(dd7, 640u, 480u, 16u, 0u, 0u) != DDERR_UNSUPPORTEDMODE ||
        IDirectDraw7_SetDisplayMode(dd7, 2000u, 1500u, 32u, 0u, 0u) != DDERR_INVALIDMODE ||
        IDirectDraw7_SetDisplayMode(dd7, 640u, 480u, 32u, 999u, 0u) != DDERR_UNSUPPORTEDMODE) {
        goto done;
    }
    if (IDirectDraw_SetDisplayMode(dd1, 320u, 240u, 32u) != DD_OK) {
        goto done;
    }
    zero_bytes(&m7, (DWORD)sizeof(m7));
    m7.dwSize = (DWORD)sizeof(m7);
    if (IDirectDraw7_GetDisplayMode(dd7, &m7) != DD_OK ||
        m7.dwWidth != 320u || m7.dwHeight != 240u) {
        goto done;
    }
    if (IDirectDraw2_SetDisplayMode(dd2, 640u, 480u, 32u, 0u, 0u) != DD_OK) {
        goto done;
    }
    zero_bytes(&m1, (DWORD)sizeof(m1));
    m1.dwSize = (DWORD)sizeof(m1);
    if (IDirectDraw_GetDisplayMode(dd1, &m1) != DD_OK ||
        m1.dwWidth != 640u || m1.dwHeight != 480u) {
        goto done;
    }

    /* RestoreDisplayMode + switch back to DDSCL_NORMAL must restore window state. */
    if (IDirectDraw7_RestoreDisplayMode(dd7) != DD_OK ||
        IDirectDraw7_SetCooperativeLevel(dd7, hwnd, DDSCL_NORMAL) != DD_OK) {
        goto done;
    }
    pump_messages();
    if (IDirectDraw7_TestCooperativeLevel(other) != DD_OK) {
        goto done;
    }
    zero_bytes(&after_rc, (DWORD)sizeof(after_rc));
    GetWindowRect(hwnd, &after_rc);
    after_style = GetWindowLongA(hwnd, GWL_STYLE);
    if (after_style != orig_style ||
        after_rc.left != orig_rc.left || after_rc.top != orig_rc.top) {
        goto done;
    }

    /* Separate focus window + device window path. */
    if (IDirectDraw7_SetCooperativeLevel(other, hwnd, DDSCL_SETFOCUSWINDOW) != DD_OK ||
        IDirectDraw7_SetCooperativeLevel(other, aux_hwnd,
            DDSCL_SETDEVICEWINDOW | DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_NOWINDOWCHANGES) != DD_OK ||
        IDirectDraw7_SetCooperativeLevel(other, aux_hwnd, DDSCL_NORMAL) != DD_OK) {
        goto done;
    }

    ok = 1;
done:
    if (other != NULL) IDirectDraw7_Release(other);
    if (dd7 != NULL) IDirectDraw7_Release(dd7);
    if (dd2 != NULL) IDirectDraw2_Release(dd2);
    if (dd1 != NULL) IDirectDraw_Release(dd1);
    return ok;
}

static int check_flip_chain_and_gdi(HWND hwnd) {
    IDirectDraw *dd1 = NULL;
    IDirectDraw7 *dd7 = NULL;
    IDirectDrawSurface7 *primary = NULL;
    IDirectDrawSurface7 *bb1 = NULL;
    IDirectDrawSurface7 *bb2 = NULL;
    IDirectDrawSurface7 *wrap_front = NULL;
    IDirectDrawSurface7 *gdi7 = NULL;
    IDirectDrawSurface *gdi1 = NULL;
    IDirectDrawSurface *prim1 = NULL;
    IDirectDrawSurface *bb1_v1 = NULL;
    IDirectDrawSurface7 *from_dc = NULL;
    DDSURFACEDESC2 ddsd;
    DDSCAPS2 caps;
    HDC hdc = NULL;
    DWORD p0 = 0u, p1 = 0u, p2 = 0u, count = 0u;
    int ok = 0;

    if (DirectDrawCreate(NULL, &dd1, NULL) != DD_OK || dd1 == NULL ||
        IDirectDraw_QueryInterface(dd1, &g_iid_dd7, (void **)&dd7) != S_OK || dd7 == NULL) {
        goto done;
    }
    if (IDirectDraw7_SetCooperativeLevel(dd7, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) != DD_OK ||
        IDirectDraw7_SetDisplayMode(dd7, 320u, 240u, 32u, 0u, 0u) != DD_OK) {
        goto done;
    }

    /* Triple-buffered primary chain (Primary + Back1 + Back2). */
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    ddsd.dwBackBufferCount = 2u;
    if (IDirectDraw7_CreateSurface(dd7, &ddsd, &primary, NULL) != DD_OK || primary == NULL) {
        goto done;
    }

    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    if (IDirectDrawSurface7_GetSurfaceDesc(primary, &ddsd) != DD_OK ||
        (ddsd.dwFlags & DDSD_BACKBUFFERCOUNT) == 0u ||
        ddsd.dwBackBufferCount != 2u ||
        ddsd.dwWidth != 320u || ddsd.dwHeight != 240u) {
        goto done;
    }

    /* Walk ring: Primary -> Back1 -> Back2 -> Primary. */
    zero_bytes(&caps, (DWORD)sizeof(caps));
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    if (IDirectDrawSurface7_GetAttachedSurface(primary, &caps, &bb1) != DD_OK || bb1 == NULL ||
        IDirectDrawSurface7_GetAttachedSurface(bb1, &caps, &bb2) != DD_OK || bb2 == NULL ||
        bb1 == bb2 ||
        IDirectDrawSurface7_GetAttachedSurface(bb2, &caps, &wrap_front) != DDERR_NOTFOUND) {
        goto done;
    }
    caps.dwCaps = DDSCAPS_FRONTBUFFER;
    if (IDirectDrawSurface7_GetAttachedSurface(bb2, &caps, &wrap_front) != DD_OK ||
        wrap_front != primary) {
        goto done;
    }
    IDirectDrawSurface7_Release(wrap_front);
    wrap_front = NULL;

    /* Implicit backbuffer cannot be detached or individually restored. */
    if (IDirectDrawSurface7_DeleteAttachedSurface(primary, 0u, bb1) != DDERR_CANNOTDETACHSURFACE ||
        IDirectDrawSurface7_Restore(bb1) != DDERR_IMPLICITLYCREATED) {
        goto done;
    }

    /* EnumAttachedSurfaces and EnumSurfaces on v7 and v1. */
    count = 0u;
    if (IDirectDrawSurface7_EnumAttachedSurfaces(primary, &count, enum_attached7_cb) != DD_OK ||
        count != 1u) {
        goto done;
    }
    count = 0u;
    if (IDirectDraw7_EnumSurfaces(dd7, DDENUMSURFACES_DOESEXIST | DDENUMSURFACES_ALL,
                                  NULL, &count, enum_surfaces7_cb) != DD_OK ||
        count != 3u) {
        goto done;
    }
    if (IDirectDrawSurface7_QueryInterface(primary, &g_iid_surf1, (void **)&prim1) != S_OK ||
        prim1 == NULL) {
        goto done;
    }
    count = 0u;
    if (IDirectDrawSurface_EnumAttachedSurfaces(prim1, &count, enum_attached1_cb) != DD_OK ||
        count != 1u) {
        goto done;
    }

    /* Paint distinct colors: Primary = Red, Back1 = Green, Back2 = Blue. */
    if (!fill_surface_color(primary, 0x00CC1111u) ||
        !fill_surface_color(bb1, 0x0011CC11u) ||
        !fill_surface_color(bb2, 0x001111CCu)) {
        goto done;
    }

    /* Test GetDC / GetSurfaceFromDC / ReleaseDC on Back1. */
    if (IDirectDrawSurface7_GetDC(bb1, &hdc) != DD_OK || hdc == NULL) {
        goto done;
    }
    if (IDirectDraw7_GetSurfaceFromDC(dd7, hdc, &from_dc) != DD_OK || from_dc != bb1) {
        IDirectDrawSurface7_ReleaseDC(bb1, hdc);
        goto done;
    }
    IDirectDrawSurface7_Release(from_dc);
    from_dc = NULL;
    SetPixel(hdc, 10, 10, RGB(0xEE, 0xEE, 0x22));
    if (IDirectDrawSurface7_ReleaseDC(bb1, hdc) != DD_OK) {
        goto done;
    }
    hdc = NULL;

    /* Flip #1 (NULL): Primary <- Green (with yellow dot), Back1 <- Blue, Back2 <- Red. */
    if (IDirectDrawSurface7_Flip(primary, NULL, DDFLIP_NOVSYNC) != DD_OK) {
        goto done;
    }
    if (!read_surface_pixel(primary, 10u, 10u, &p0) || p0 != 0x00EEEE22u ||
        !read_surface_pixel(primary, 20u, 20u, &p0) || p0 != 0x0011CC11u ||
        !read_surface_pixel(bb1, 20u, 20u, &p1) || p1 != 0x001111CCu ||
        !read_surface_pixel(bb2, 20u, 20u, &p2) || p2 != 0x00CC1111u) {
        goto done;
    }

    /* GetGDISurface on v7 and v1 must now point to Back2 (the rotated original front). */
    if (IDirectDraw7_GetGDISurface(dd7, &gdi7) != DD_OK || gdi7 != bb2) {
        goto done;
    }
    IDirectDrawSurface7_Release(gdi7);
    gdi7 = NULL;
    if (IDirectDraw_GetGDISurface(dd1, &gdi1) != DD_OK || gdi1 == NULL) {
        goto done;
    }
    IDirectDrawSurface_Release(gdi1);
    gdi1 = NULL;

    /* Flip #2 via v1 with override target bb2 (Red -> Primary). */
    if (IDirectDrawSurface7_QueryInterface(bb2, &g_iid_surf1, (void **)&bb1_v1) != S_OK ||
        bb1_v1 == NULL) {
        goto done;
    }
    if (IDirectDrawSurface_Flip(prim1, bb1_v1, DDFLIP_NOVSYNC) != DD_OK) {
        goto done;
    }
    if (!read_surface_pixel(primary, 20u, 20u, &p0) || p0 != 0x00CC1111u ||
        !read_surface_pixel(bb1, 20u, 20u, &p1) || p1 != 0x0011CC11u ||
        !read_surface_pixel(bb2, 20u, 20u, &p2) || p2 != 0x001111CCu) {
        goto done;
    }

    /* FlipToGDISurface drops overlay without losing surfaces, then Flip resumes cleanly. */
    if (IDirectDraw7_FlipToGDISurface(dd7) != DD_OK ||
        IDirectDrawSurface7_IsLost(primary) != DD_OK ||
        IDirectDrawSurface7_Flip(primary, NULL, DDFLIP_NOVSYNC) != DD_OK ||
        !read_surface_pixel(primary, 20u, 20u, &p0) || p0 != 0x0011CC11u) {
        goto done;
    }

    ok = 1;
done:
    if (from_dc != NULL) IDirectDrawSurface7_Release(from_dc);
    if (gdi7 != NULL) IDirectDrawSurface7_Release(gdi7);
    if (gdi1 != NULL) IDirectDrawSurface_Release(gdi1);
    if (bb1_v1 != NULL) IDirectDrawSurface_Release(bb1_v1);
    if (prim1 != NULL) IDirectDrawSurface_Release(prim1);
    if (wrap_front != NULL) IDirectDrawSurface7_Release(wrap_front);
    if (bb2 != NULL) IDirectDrawSurface7_Release(bb2);
    if (bb1 != NULL) IDirectDrawSurface7_Release(bb1);
    if (primary != NULL) IDirectDrawSurface7_Release(primary);
    if (dd7 != NULL) {
        IDirectDraw7_RestoreDisplayMode(dd7);
        IDirectDraw7_SetCooperativeLevel(dd7, hwnd, DDSCL_NORMAL);
        IDirectDraw7_Release(dd7);
    }
    if (dd1 != NULL) IDirectDraw_Release(dd1);
    return ok;
}

static int check_focus_loss_and_recovery(HWND hwnd, HWND other_hwnd) {
    IDirectDraw7 *dd = NULL;
    IDirectDrawSurface7 *primary = NULL;
    IDirectDrawSurface7 *bb = NULL;
    IDirectDrawSurface7 *vidoff = NULL;
    IDirectDrawSurface7 *sysoff = NULL;
    IDirectDrawSurface4 *prim4 = NULL;
    DDSURFACEDESC2 ddsd;
    DDSCAPS2 caps;
    DWORD px = 0u;
    int ok = 0;

    ShowWindow(hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd);
    pump_messages();

    if (DirectDrawCreateEx(NULL, (void **)&dd, &g_iid_dd7, NULL) != DD_OK || dd == NULL) {
        goto done;
    }
    if (IDirectDraw7_SetCooperativeLevel(dd, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) != DD_OK ||
        IDirectDraw7_SetDisplayMode(dd, 320u, 240u, 32u, 0u, 0u) != DD_OK) {
        goto done;
    }

    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    ddsd.dwBackBufferCount = 1u;
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &primary, NULL) != DD_OK || primary == NULL) {
        goto done;
    }
    zero_bytes(&caps, (DWORD)sizeof(caps));
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    if (IDirectDrawSurface7_GetAttachedSurface(primary, &caps, &bb) != DD_OK || bb == NULL) {
        goto done;
    }

    /* One video-memory offscreen surface and one system-memory offscreen surface. */
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    ddsd.dwWidth = 64u;
    ddsd.dwHeight = 64u;
    ddsd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &vidoff, NULL) != DD_OK || vidoff == NULL) {
        goto done;
    }
    ddsd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &sysoff, NULL) != DD_OK || sysoff == NULL) {
        goto done;
    }
    if (!fill_surface_color(sysoff, 0x0042A5F5u) ||
        !fill_surface_color(bb, 0x00208040u) ||
        IDirectDrawSurface7_Flip(primary, NULL, DDFLIP_NOVSYNC) != DD_OK) {
        goto done;
    }

    /* Trigger focus loss via minimize. */
    ShowWindow(hwnd, SW_MINIMIZE);
    pump_messages();

    if (IDirectDraw7_TestCooperativeLevel(dd) != DDERR_NOEXCLUSIVEMODE) {
        goto done;
    }
    if (IDirectDrawSurface7_IsLost(primary) != DDERR_SURFACELOST ||
        IDirectDrawSurface7_IsLost(bb) != DDERR_SURFACELOST ||
        IDirectDrawSurface7_IsLost(vidoff) != DDERR_SURFACELOST ||
        IDirectDrawSurface7_IsLost(sysoff) != DD_OK) {
        goto done;
    }
    /* System memory surface retains exact pixel data during focus loss. */
    if (!read_surface_pixel(sysoff, 8u, 8u, &px) || px != 0x0042A5F5u) {
        goto done;
    }
    /* Flip and Restore must fail while still minimized. */
    if (IDirectDrawSurface7_Flip(primary, NULL, DDFLIP_NOVSYNC) != DDERR_SURFACELOST ||
        IDirectDrawSurface7_Restore(primary) != DDERR_NOEXCLUSIVEMODE ||
        IDirectDraw7_RestoreAllSurfaces(dd) != DDERR_NOEXCLUSIVEMODE) {
        goto done;
    }

    /* Regain focus: TestCooperativeLevel returns DD_OK; surfaces stay lost until restored. */
    ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
    pump_messages();

    if (IDirectDraw7_TestCooperativeLevel(dd) != DD_OK) {
        goto done;
    }
    if (IDirectDrawSurface7_IsLost(primary) != DDERR_SURFACELOST ||
        IDirectDrawSurface7_IsLost(bb) != DDERR_SURFACELOST ||
        IDirectDrawSurface7_IsLost(vidoff) != DDERR_SURFACELOST) {
        goto done;
    }

    /* Primary->Restore restores Primary + Backbuffer; RestoreAllSurfaces restores VidOff. */
    if (IDirectDrawSurface7_QueryInterface(primary, &g_iid_surf4, (void **)&prim4) != S_OK ||
        prim4 == NULL ||
        IDirectDrawSurface4_Restore(prim4) != DD_OK) {
        goto done;
    }
    if (IDirectDrawSurface7_IsLost(primary) != DD_OK ||
        IDirectDrawSurface7_IsLost(bb) != DD_OK ||
        IDirectDrawSurface7_IsLost(vidoff) != DDERR_SURFACELOST) {
        goto done;
    }
    if (IDirectDraw7_RestoreAllSurfaces(dd) != DD_OK ||
        IDirectDrawSurface7_IsLost(vidoff) != DD_OK) {
        goto done;
    }

    /* Redraw and flip after recovery. */
    if (!fill_surface_color(bb, 0x00AA44EEu) ||
        IDirectDrawSurface7_Flip(primary, NULL, DDFLIP_NOVSYNC) != DD_OK ||
        !read_surface_pixel(primary, 16u, 16u, &px) || px != 0x00AA44EEu) {
        goto done;
    }

    /* Mid-session resolution change (320x240 -> 640x480) + Restore resize. */
    if (IDirectDraw7_SetDisplayMode(dd, 640u, 480u, 32u, 0u, 0u) != DD_OK ||
        IDirectDrawSurface7_IsLost(primary) != DDERR_SURFACELOST ||
        IDirectDrawSurface7_IsLost(bb) != DDERR_SURFACELOST ||
        IDirectDraw7_RestoreAllSurfaces(dd) != DD_OK) {
        goto done;
    }
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    if (IDirectDrawSurface7_GetSurfaceDesc(primary, &ddsd) != DD_OK ||
        ddsd.dwWidth != 640u || ddsd.dwHeight != 480u) {
        goto done;
    }
    if (!fill_surface_color(bb, 0x00123456u) ||
        IDirectDrawSurface7_Flip(primary, NULL, DDFLIP_NOVSYNC) != DD_OK ||
        !read_surface_pixel(primary, 600u, 440u, &px) || px != 0x00123456u) {
        goto done;
    }

    /* Second focus-loss trigger via activating an unowned top-level window. */
    ShowWindow(other_hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(other_hwnd);
    pump_messages();
    if (IDirectDraw7_TestCooperativeLevel(dd) != DDERR_NOEXCLUSIVEMODE ||
        IDirectDrawSurface7_IsLost(primary) != DDERR_SURFACELOST) {
        goto done;
    }
    ShowWindow(other_hwnd, SW_HIDE);
    SetForegroundWindow(hwnd);
    pump_messages();
    if (IDirectDraw7_TestCooperativeLevel(dd) != DD_OK ||
        IDirectDraw7_RestoreAllSurfaces(dd) != DD_OK) {
        goto done;
    }

    ok = 1;
done:
    if (prim4 != NULL) IDirectDrawSurface4_Release(prim4);
    if (sysoff != NULL) IDirectDrawSurface7_Release(sysoff);
    if (vidoff != NULL) IDirectDrawSurface7_Release(vidoff);
    if (bb != NULL) IDirectDrawSurface7_Release(bb);
    if (primary != NULL) IDirectDrawSurface7_Release(primary);
    if (dd != NULL) {
        IDirectDraw7_RestoreDisplayMode(dd);
        IDirectDraw7_SetCooperativeLevel(dd, hwnd, DDSCL_NORMAL);
        IDirectDraw7_Release(dd);
    }
    return ok;
}

static int check_d3d7_fullscreen_recovery(HWND hwnd, int *out_skipped) {
    IDirectDraw7 *dd = NULL;
    IDirect3D7 *d3d7 = NULL;
    IDirectDrawSurface7 *primary = NULL;
    IDirectDrawSurface7 *bb = NULL;
    IDirectDrawSurface7 *zbuf = NULL;
    IDirectDrawSurface7 *tex = NULL;
    IDirect3DDevice7 *dev = NULL;
    DDSURFACEDESC2 ddsd;
    DDSCAPS2 caps;
    D3DTLVERTEX tri[3];
    DWORD px = 0u;
    HRESULT hr;
    int ok = 0;

    *out_skipped = 0;
    ShowWindow(hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd);
    pump_messages();

    if (DirectDrawCreateEx(NULL, (void **)&dd, &g_iid_dd7, NULL) != DD_OK || dd == NULL) {
        return 0;
    }
    hr = IDirectDraw7_QueryInterface(dd, &g_iid_d3d7, (void **)&d3d7);
    if (hr == E_NOINTERFACE || d3d7 == NULL) {
        *out_skipped = 1;
        IDirectDraw7_Release(dd);
        return 1;
    }
    if (FAILED(hr)) {
        IDirectDraw7_Release(dd);
        return 0;
    }

    if (IDirectDraw7_SetCooperativeLevel(dd, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) != DD_OK ||
        IDirectDraw7_SetDisplayMode(dd, 320u, 240u, 32u, 0u, 0u) != DD_OK) {
        goto done;
    }
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
    ddsd.dwBackBufferCount = 1u;
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &primary, NULL) != DD_OK || primary == NULL) {
        goto done;
    }
    zero_bytes(&caps, (DWORD)sizeof(caps));
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    if (IDirectDrawSurface7_GetAttachedSurface(primary, &caps, &bb) != DD_OK || bb == NULL) {
        goto done;
    }

    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    ddsd.dwWidth = 320u;
    ddsd.dwHeight = 240u;
    ddsd.ddsCaps.dwCaps = DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY;
    ddsd.ddpfPixelFormat.dwSize = (DWORD)sizeof(DDPIXELFORMAT);
    ddsd.ddpfPixelFormat.dwFlags = DDPF_ZBUFFER;
    ddsd.ddpfPixelFormat.dwZBufferBitDepth = 16u;
    ddsd.ddpfPixelFormat.dwZBitMask = 0xFFFFu;
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &zbuf, NULL) != DD_OK || zbuf == NULL ||
        IDirectDrawSurface7_AddAttachedSurface(bb, zbuf) != DD_OK) {
        goto done;
    }

    /* Managed texture must survive focus loss and re-bind cleanly on RestoreAllSurfaces. */
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    ddsd.dwWidth = 2u;
    ddsd.dwHeight = 2u;
    ddsd.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
    ddsd.ddsCaps.dwCaps2 = DDSCAPS2_TEXTUREMANAGE;
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &tex, NULL) != DD_OK || tex == NULL ||
        !fill_surface_color(tex, 0x0022EE44u)) {
        goto done;
    }

    if (IDirect3D7_CreateDevice(d3d7, &g_iid_d3dhal, bb, &dev) != D3D_OK || dev == NULL) {
        goto done;
    }

    zero_bytes(tri, (DWORD)sizeof(tri));
    tri[0].sx = 160.0f; tri[0].sy =  40.0f; tri[0].sz = 0.5f; tri[0].rhw = 1.0f; tri[0].color = 0xFFFFFFFFu; tri[0].tu = 0.5f; tri[0].tv = 0.5f;
    tri[1].sx = 240.0f; tri[1].sy = 200.0f; tri[1].sz = 0.5f; tri[1].rhw = 1.0f; tri[1].color = 0xFFFFFFFFu; tri[1].tu = 0.5f; tri[1].tv = 0.5f;
    tri[2].sx =  80.0f; tri[2].sy = 200.0f; tri[2].sz = 0.5f; tri[2].rhw = 1.0f; tri[2].color = 0xFFFFFFFFu; tri[2].tu = 0.5f; tri[2].tv = 0.5f;

    if (IDirect3DDevice7_SetTexture(dev, 0u, tex) != D3D_OK ||
        IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF081020u, 1.0f, 0u) != D3D_OK ||
        IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
        IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX, tri, 3u, 0u) != D3D_OK ||
        IDirect3DDevice7_EndScene(dev) != D3D_OK ||
        IDirectDrawSurface7_Flip(primary, NULL, DDFLIP_NOVSYNC) != DD_OK ||
        !read_surface_pixel(primary, 160u, 150u, &px) || px != 0x0022EE44u) {
        goto done;
    }

    /* Minimize -> focus loss must reject BeginScene & Flip, then RestoreAllSurfaces recovers
     * BOTH G9R1 and the still-bound stage-0 texture without requiring SetTexture again. */
    ShowWindow(hwnd, SW_MINIMIZE);
    pump_messages();
    if (IDirect3DDevice7_BeginScene(dev) != DDERR_SURFACELOST ||
        IDirectDrawSurface7_Flip(primary, NULL, DDFLIP_NOVSYNC) != DDERR_SURFACELOST ||
        IDirectDrawSurface7_IsLost(zbuf) != DDERR_SURFACELOST ||
        IDirectDrawSurface7_IsLost(tex) != DD_OK) {
        goto done;
    }

    ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
    pump_messages();
    if (IDirectDraw7_TestCooperativeLevel(dd) != DD_OK ||
        IDirectDraw7_RestoreAllSurfaces(dd) != DD_OK ||
        IDirectDrawSurface7_IsLost(zbuf) != DD_OK) {
        goto done;
    }

    if (IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF201008u, 1.0f, 0u) != D3D_OK ||
        IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
        IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX, tri, 3u, 0u) != D3D_OK ||
        IDirect3DDevice7_EndScene(dev) != D3D_OK ||
        IDirectDrawSurface7_Flip(primary, NULL, DDFLIP_NOVSYNC) != DD_OK ||
        !read_surface_pixel(primary, 160u, 150u, &px) || px != 0x0022EE44u) {
        goto done;
    }

    ok = 1;
done:
    if (dev != NULL) {
        (void)IDirect3DDevice7_SetTexture(dev, 0u, NULL);
        IDirect3DDevice7_Release(dev);
    }
    if (tex != NULL) IDirectDrawSurface7_Release(tex);
    if (zbuf != NULL) IDirectDrawSurface7_Release(zbuf);
    if (bb != NULL) IDirectDrawSurface7_Release(bb);
    if (primary != NULL) IDirectDrawSurface7_Release(primary);
    if (d3d7 != NULL) IDirect3D7_Release(d3d7);
    if (dd != NULL) {
        IDirectDraw7_RestoreDisplayMode(dd);
        IDirectDraw7_SetCooperativeLevel(dd, hwnd, DDSCL_NORMAL);
        IDirectDraw7_Release(dd);
    }
    return ok;
}

void WINAPI WinMainCRTStartup(void) {
    HINSTANCE hinst = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    HWND hwnd = NULL;
    HWND aux = NULL;
    int coop_ok = 0;
    int flip_ok = 0;
    int focus_ok = 0;
    int d3d_ok = 0;
    int d3d_skip = 0;
    int all_ok = 0;

    g_data_anchor ^= 1u;
    g_emit_com1 = (is_win9x() && !has_flag("nomarkers")) ? 1 : 0;
    emit_marker("[G9DDFS] start\r\n");

    zero_bytes(&wc, (DWORD)sizeof(wc));
    wc.lpfnWndProc = test_wndproc;
    wc.hInstance = hinst;
    wc.lpszClassName = "G9XDDFSTestWnd";
    RegisterClassA(&wc);

    hwnd = CreateWindowExA(
        0u, "G9XDDFSTestWnd", "Glass9x Fullscreen E2E",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        40, 40, 320, 240, NULL, NULL, hinst, NULL);
    aux = CreateWindowExA(
        0u, "G9XDDFSTestWnd", "Glass9x Aux Window",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        80, 80, 200, 160, NULL, NULL, hinst, NULL);

    if (hwnd != NULL && aux != NULL) {
        ShowWindow(hwnd, SW_SHOWNORMAL);
        SetForegroundWindow(hwnd);
        pump_messages();

        coop_ok = check_coop_and_modes(hwnd, aux);
        emit_marker(coop_ok ? "[G9DDFS] coop_modes pass\r\n" : "[G9DDFS] coop_modes fail\r\n");

        flip_ok = check_flip_chain_and_gdi(hwnd);
        emit_marker(flip_ok ? "[G9DDFS] flip_gdi pass\r\n" : "[G9DDFS] flip_gdi fail\r\n");

        focus_ok = check_focus_loss_and_recovery(hwnd, aux);
        emit_marker(focus_ok ? "[G9DDFS] focus_recovery pass\r\n" : "[G9DDFS] focus_recovery fail\r\n");

        d3d_ok = check_d3d7_fullscreen_recovery(hwnd, &d3d_skip);
        if (d3d_skip) {
            emit_marker("[G9DDFS] d3d7_recovery skip\r\n");
        } else {
            emit_marker(d3d_ok ? "[G9DDFS] d3d7_recovery pass\r\n" : "[G9DDFS] d3d7_recovery fail\r\n");
        }
    }

    if (aux != NULL) DestroyWindow(aux);
    if (hwnd != NULL) DestroyWindow(hwnd);
    GdiFlush();

    all_ok = coop_ok && flip_ok && focus_ok && d3d_ok;
    emit_marker(all_ok ? "[G9DDFS] PASS\r\n" : "[G9DDFS] FAIL\r\n");
    emit_marker("[G9DDFS] done\r\n");
    ExitProcess(all_ok ? 0u : 1u);
}
