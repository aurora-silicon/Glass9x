/*
 * DDTEST.EXE - Tiny real standard-client Win32 i486 DirectDraw 7 E2E test.
 *
 * Imports ONLY standard DDRAW.DLL and Win32 system DLLs (GDI32, KERNEL32,
 * USER32) with zero private headers or private calls. Runs windowed at
 * 320x240, exercises DirectDrawCreateEx, IDirectDraw7, IDirectDrawSurface7,
 * IDirectDrawClipper, ColorFill, tiled (>256px) Blt, BltFast, Lock/Unlock
 * readback and writeback, truthful caps, unsupported error paths, lifecycle
 * re-creation, and optional Direct3D7 integration (when G9XD3D.DLL is present).
 *
 * Automated execution: no dialogs, <= 10s, exits 0 on pass and 1 on failure.
 * Emits fixed sanitized COM1 markers on Windows 9x (suppress with /nomarkers;
 * keep window open ~2s for visual inspection with /hold).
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

#define TEST_W 320u
#define TEST_H 240u

/* Non-zero initialized writable global guarantees a non-zero PE32 BaseOfData. */
static volatile DWORD g_data_anchor = 0x54544447u;
static int g_emit_com1;

static const GUID g_iid_iunknown = {
    0x00000000u, 0x0000u, 0x0000u,
    { 0xC0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x46u }
};
static const GUID g_iid_idirectdraw7 = {
    0x15e65ec0u, 0x3b9cu, 0x11d2u,
    { 0xb9u, 0x2fu, 0x00u, 0x60u, 0x97u, 0x97u, 0xeau, 0x5bu }
};
static const GUID g_iid_idirectdrawsurface7 = {
    0x06675a80u, 0x3b9bu, 0x11d2u,
    { 0xb9u, 0x2fu, 0x00u, 0x60u, 0x97u, 0x97u, 0xeau, 0x5bu }
};
static const GUID g_iid_idirect3d7 = {
    0xf5049e77u, 0x4861u, 0x11d2u,
    { 0xa4u, 0x07u, 0x00u, 0xa0u, 0xc9u, 0x06u, 0x29u, 0xa8u }
};
static const GUID g_iid_idirect3dhal = {
    0x84E63dE0u, 0x46AAu, 0x11CFu,
    { 0x81u, 0x6Fu, 0x00u, 0x00u, 0xC0u, 0x20u, 0x15u, 0x6Eu }
};
static const GUID g_guid_bogus = {
    0x11223344u, 0x5566u, 0x7788u,
    { 0x99u, 0xAAu, 0xBBu, 0xCCu, 0xDDu, 0xEEu, 0xFFu, 0x01u }
};

static void zero_bytes(void *ptr, DWORD len) {
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    DWORD i;
    for (i = 0u; i < len; ++i) {
        p[i] = 0u;
    }
}

static int guid_equal(const GUID *a, const GUID *b) {
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    DWORD i;
    for (i = 0u; i < (DWORD)sizeof(GUID); ++i) {
        if (pa[i] != pb[i]) {
            return 0;
        }
    }
    return 1;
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
                if (ca != cb) {
                    break;
                }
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

static DWORD pixel_rgb(const DDSURFACEDESC2 *ddsd, DWORD rx, DWORD ry) {
    const BYTE *row = (const BYTE *)ddsd->lpSurface + ry * (DWORD)ddsd->lPitch;
    const DWORD *px = (const DWORD *)row;
    return px[rx] & 0x00FFFFFFu;
}

static int read_primary_pixel(IDirectDrawSurface7 *primary, DWORD x, DWORD y, DWORD *out_rgb) {
    RECT r;
    DDSURFACEDESC2 ddsd;

    r.left = (LONG)x;
    r.top = (LONG)y;
    r.right = (LONG)(x + 1u);
    r.bottom = (LONG)(y + 1u);
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    if (IDirectDrawSurface7_Lock(primary, &r, &ddsd,
                                 DDLOCK_READONLY | DDLOCK_WAIT, NULL) != DD_OK) {
        return 0;
    }
    if (ddsd.lpSurface == NULL || ddsd.lPitch != (LONG)(TEST_W * 4u)) {
        IDirectDrawSurface7_Unlock(primary, NULL);
        return 0;
    }
    *out_rgb = pixel_rgb(&ddsd, 0u, 0u);
    return IDirectDrawSurface7_Unlock(primary, NULL) == DD_OK;
}

static BOOL CALLBACK dd_enum_cb(GUID *guid, LPSTR desc, LPSTR name, LPVOID ctx) {
    DWORD *count = (DWORD *)ctx;
    (void)guid;
    if (desc != NULL && desc[0] != '\0' && name != NULL && name[0] != '\0') {
        *count += 1u;
    }
    return DDENUMRET_OK;
}

static HRESULT CALLBACK mode_enum_cb(LPDDSURFACEDESC2 desc, LPVOID ctx) {
    DWORD *mask = (DWORD *)ctx;
    if (desc != NULL && desc->ddpfPixelFormat.dwRGBBitCount == 32u) {
        if (desc->dwWidth == 320u && desc->dwHeight == 240u) {
            *mask |= 1u;
        }
        if (desc->dwWidth == 640u && desc->dwHeight == 480u) {
            *mask |= 2u;
        }
    }
    return DDENUMRET_OK;
}

static HRESULT CALLBACK d3d_enum_cb(
    char *desc_str,
    char *name_str,
    D3DDEVICEDESC7 *desc,
    void *ctx)
{
    int *found_hal = (int *)ctx;
    (void)desc_str; (void)name_str;
    if (desc != NULL && guid_equal(&desc->deviceGUID, &g_iid_idirect3dhal) &&
        (desc->dwDevCaps & D3DDEVCAPS_DRAWPRIMTLVERTEX) != 0u) {
        *found_hal = 1;
    }
    return D3DENUMRET_OK;
}

static int check_com(HWND hwnd, IDirectDraw7 **out_dd) {
    IDirectDraw7 *dd = NULL;
    IDirectDraw7 *qi_dd = NULL;
    IUnknown *unk = NULL;
    void *bad_ptr = (void *)1;
    IDirectDrawSurface7 *early_surf = NULL;
    DDSURFACEDESC2 ddsd;
    DWORD enum_count = 0u;
    GUID bogus = g_guid_bogus;

    if (DirectDrawEnumerateA(dd_enum_cb, &enum_count) != DD_OK || enum_count == 0u) {
        return 0;
    }

    /* DirectDrawCreateEx argument & GUID validation. */
    if (DirectDrawCreateEx(NULL, (void **)&dd, &g_iid_iunknown, NULL) != DDERR_INVALIDPARAMS ||
        dd != NULL) {
        return 0;
    }
    if (DirectDrawCreateEx(NULL, (void **)&dd, &g_iid_idirectdraw7, (IUnknown *)1) !=
        CLASS_E_NOAGGREGATION || dd != NULL) {
        return 0;
    }
    if (DirectDrawCreateEx((GUID *)(UINT_PTR)DDCREATE_EMULATIONONLY, (void **)&dd,
                           &g_iid_idirectdraw7, NULL) != DDERR_NOEMULATION || dd != NULL) {
        return 0;
    }
    if (DirectDrawCreateEx(&bogus, (void **)&dd, &g_iid_idirectdraw7, NULL) !=
        DDERR_INVALIDDIRECTDRAWGUID || dd != NULL) {
        return 0;
    }

    if (DirectDrawCreateEx(NULL, (void **)&dd, &g_iid_idirectdraw7, NULL) != DD_OK ||
        dd == NULL) {
        return 0;
    }

    /* Refcount and QueryInterface checks. */
    if (IDirectDraw7_AddRef(dd) != 2u || IDirectDraw7_Release(dd) != 1u) {
        IDirectDraw7_Release(dd);
        return 0;
    }
    if (IDirectDraw7_QueryInterface(dd, &g_iid_iunknown, (void **)&unk) != S_OK ||
        unk == NULL || unk->lpVtbl->Release(unk) != 1u) {
        IDirectDraw7_Release(dd);
        return 0;
    }
    if (IDirectDraw7_QueryInterface(dd, &g_iid_idirectdraw7, (void **)&qi_dd) != S_OK ||
        qi_dd != dd || IDirectDraw7_Release(qi_dd) != 1u) {
        IDirectDraw7_Release(dd);
        return 0;
    }
    if (IDirectDraw7_QueryInterface(dd, &g_guid_bogus, &bad_ptr) != E_NOINTERFACE ||
        bad_ptr != NULL) {
        IDirectDraw7_Release(dd);
        return 0;
    }

    /* CreateSurface before SetCooperativeLevel must fail cleanly. */
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS;
    ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &early_surf, NULL) !=
        DDERR_NOCOOPERATIVELEVELSET || early_surf != NULL) {
        IDirectDraw7_Release(dd);
        return 0;
    }

    if (IDirectDraw7_SetCooperativeLevel(dd, hwnd, DDSCL_NORMAL) != DD_OK) {
        IDirectDraw7_Release(dd);
        return 0;
    }
    if (IDirectDraw7_TestCooperativeLevel(dd) != DD_OK) {
        IDirectDraw7_Release(dd);
        return 0;
    }

    *out_dd = dd;
    return 1;
}

static int check_caps_and_surfaces(
    IDirectDraw7 *dd,
    IDirectDrawSurface7 **out_primary,
    IDirectDrawSurface7 **out_offscreen)
{
    DDCAPS drv, hel;
    DDDEVICEIDENTIFIER2 devid;
    DDSURFACEDESC2 mode, ddsd, desc;
    DDPIXELFORMAT pf;
    IDirectDrawSurface7 *primary = NULL;
    IDirectDrawSurface7 *dup_primary = NULL;
    IDirectDrawSurface7 *offscreen = NULL;
    IDirectDrawSurface7 *qi_surf = NULL;
    void *parent_dd = NULL;
    DWORD mode_mask = 0u;

    zero_bytes(&drv, (DWORD)sizeof(drv));
    drv.dwSize = (DWORD)sizeof(drv);
    zero_bytes(&hel, (DWORD)sizeof(hel));
    hel.dwSize = (DWORD)sizeof(hel);
    if (IDirectDraw7_GetCaps(dd, &drv, &hel) != DD_OK) {
        return 0;
    }
    if ((drv.dwCaps & (DDCAPS_BLT | DDCAPS_BLTCOLORFILL |
                       DDCAPS_CANBLTSYSMEM | DDCAPS_CANCLIP)) !=
        (DDCAPS_BLT | DDCAPS_BLTCOLORFILL | DDCAPS_CANBLTSYSMEM | DDCAPS_CANCLIP)) {
        return 0;
    }
    if ((drv.dwCaps & (DDCAPS_BLTSTRETCH | DDCAPS_COLORKEY |
                       DDCAPS_ALPHA | DDCAPS_OVERLAY)) != 0u) {
        return 0;
    }
    if (drv.dwZBufferBitDepths != DDBD_16 || !(drv.ddsCaps.dwCaps & DDSCAPS_ZBUFFER) || drv.dwVidMemTotal == 0u) {
        return 0;
    }

    zero_bytes(&devid, (DWORD)sizeof(devid));
    if (IDirectDraw7_GetDeviceIdentifier(dd, &devid, 0u) != DD_OK ||
        devid.szDriver[0] == '\0' || devid.szDescription[0] == '\0') {
        return 0;
    }

    zero_bytes(&mode, (DWORD)sizeof(mode));
    mode.dwSize = (DWORD)sizeof(mode);
    if (IDirectDraw7_GetDisplayMode(dd, &mode) != DD_OK ||
        mode.ddpfPixelFormat.dwRGBBitCount != 32u ||
        mode.ddpfPixelFormat.dwRBitMask != 0x00FF0000u ||
        mode.ddpfPixelFormat.dwGBitMask != 0x0000FF00u ||
        mode.ddpfPixelFormat.dwBBitMask != 0x000000FFu) {
        return 0;
    }

    if (IDirectDraw7_EnumDisplayModes(dd, 0u, NULL, &mode_mask, mode_enum_cb) != DD_OK ||
        (mode_mask & 3u) != 3u) {
        return 0;
    }

    /* Create primary surface (inherits 320x240 client rect). */
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS;
    ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &primary, NULL) != DD_OK || primary == NULL) {
        return 0;
    }

    /* Second primary must fail cleanly. */
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &dup_primary, NULL) !=
        DDERR_PRIMARYSURFACEALREADYEXISTS || dup_primary != NULL) {
        IDirectDrawSurface7_Release(primary);
        return 0;
    }

    /* Check primary GetSurfaceDesc, GetPixelFormat, QueryInterface, GetDDInterface. */
    zero_bytes(&desc, (DWORD)sizeof(desc));
    desc.dwSize = (DWORD)sizeof(desc);
    if (IDirectDrawSurface7_GetSurfaceDesc(primary, &desc) != DD_OK ||
        desc.dwWidth != TEST_W || desc.dwHeight != TEST_H ||
        desc.lPitch != (LONG)(TEST_W * 4u) ||
        (desc.ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE) == 0u) {
        IDirectDrawSurface7_Release(primary);
        return 0;
    }
    zero_bytes(&pf, (DWORD)sizeof(pf));
    pf.dwSize = (DWORD)sizeof(pf);
    if (IDirectDrawSurface7_GetPixelFormat(primary, &pf) != DD_OK ||
        pf.dwFlags != DDPF_RGB || pf.dwRGBBitCount != 32u) {
        IDirectDrawSurface7_Release(primary);
        return 0;
    }
    if (IDirectDrawSurface7_QueryInterface(primary, &g_iid_idirectdrawsurface7,
                                           (void **)&qi_surf) != S_OK ||
        qi_surf != primary || IDirectDrawSurface7_Release(qi_surf) != 1u) {
        IDirectDrawSurface7_Release(primary);
        return 0;
    }
    if (IDirectDrawSurface7_GetDDInterface(primary, &parent_dd) != DD_OK ||
        parent_dd != (void *)dd) {
        IDirectDrawSurface7_Release(primary);
        return 0;
    }
    IDirectDraw7_Release((IDirectDraw7 *)parent_dd);

    /* Create 320x240 offscreen plain surface (> 256px wide to test blit tiling). */
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    ddsd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    ddsd.dwWidth = TEST_W;
    ddsd.dwHeight = TEST_H;
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &offscreen, NULL) != DD_OK ||
        offscreen == NULL) {
        IDirectDrawSurface7_Release(primary);
        return 0;
    }

    zero_bytes(&desc, (DWORD)sizeof(desc));
    desc.dwSize = (DWORD)sizeof(desc);
    if (IDirectDrawSurface7_GetSurfaceDesc(offscreen, &desc) != DD_OK ||
        desc.dwWidth != TEST_W || desc.dwHeight != TEST_H ||
        desc.lPitch != (LONG)(TEST_W * 4u) ||
        (desc.ddsCaps.dwCaps & DDSCAPS_OFFSCREENPLAIN) == 0u) {
        IDirectDrawSurface7_Release(offscreen);
        IDirectDrawSurface7_Release(primary);
        return 0;
    }

    *out_primary = primary;
    *out_offscreen = offscreen;
    return 1;
}

static int check_unsupported(
    IDirectDraw7 *dd,
    IDirectDrawSurface7 *primary,
    IDirectDrawSurface7 *offscreen)
{
    DDSURFACEDESC2 bad_desc;
    IDirectDrawSurface7 *bad_surf = NULL;
    IDirectDrawPalette *bad_pal = NULL;
    DDBLTFX fx;
    RECT r1, r2;

    /* 16-bit surface must fail cleanly. */
    zero_bytes(&bad_desc, (DWORD)sizeof(bad_desc));
    bad_desc.dwSize = (DWORD)sizeof(bad_desc);
    bad_desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    bad_desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    bad_desc.dwWidth = 64u;
    bad_desc.dwHeight = 64u;
    bad_desc.ddpfPixelFormat.dwSize = (DWORD)sizeof(DDPIXELFORMAT);
    bad_desc.ddpfPixelFormat.dwFlags = DDPF_RGB;
    bad_desc.ddpfPixelFormat.dwRGBBitCount = 16u;
    bad_desc.ddpfPixelFormat.dwRBitMask = 0xF800u;
    bad_desc.ddpfPixelFormat.dwGBitMask = 0x07E0u;
    bad_desc.ddpfPixelFormat.dwBBitMask = 0x001Fu;
    if (IDirectDraw7_CreateSurface(dd, &bad_desc, &bad_surf, NULL) !=
        DDERR_INVALIDPIXELFORMAT || bad_surf != NULL) {
        return 0;
    }

    /* Mipmap and oversized/vidmem textures must fail cleanly. */
    zero_bytes(&bad_desc, (DWORD)sizeof(bad_desc));
    bad_desc.dwSize = (DWORD)sizeof(bad_desc);
    bad_desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    bad_desc.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY | DDSCAPS_MIPMAP;
    bad_desc.dwWidth = 16u;
    bad_desc.dwHeight = 16u;
    if (IDirectDraw7_CreateSurface(dd, &bad_desc, &bad_surf, NULL) !=
        DDERR_NOMIPMAPHW || bad_surf != NULL) {
        return 0;
    }

    bad_desc.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
    bad_desc.dwWidth = 257u;
    bad_desc.dwHeight = 16u;
    if (IDirectDraw7_CreateSurface(dd, &bad_desc, &bad_surf, NULL) !=
        DDERR_TOOBIGWIDTH || bad_surf != NULL) {
        return 0;
    }

    bad_desc.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY;
    bad_desc.dwWidth = 16u;
    bad_desc.dwHeight = 16u;
    if (IDirectDraw7_CreateSurface(dd, &bad_desc, &bad_surf, NULL) !=
        DDERR_NOTEXTUREHW || bad_surf != NULL) {
        return 0;
    }

    /* Missing depth format and unsupported overlays must fail cleanly. */
    zero_bytes(&bad_desc, (DWORD)sizeof(bad_desc));
    bad_desc.dwSize = (DWORD)sizeof(bad_desc);
    bad_desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    bad_desc.ddsCaps.dwCaps = DDSCAPS_ZBUFFER;
    bad_desc.dwWidth = 64u;
    bad_desc.dwHeight = 64u;
    if (IDirectDraw7_CreateSurface(dd, &bad_desc, &bad_surf, NULL) !=
        DDERR_NOZBUFFERHW || bad_surf != NULL) {
        return 0;
    }

    bad_desc.ddsCaps.dwCaps = DDSCAPS_OVERLAY;
    if (IDirectDraw7_CreateSurface(dd, &bad_desc, &bad_surf, NULL) !=
        DDERR_NOOVERLAYHW || bad_surf != NULL) {
        return 0;
    }

    if (IDirectDraw7_CreatePalette(dd, DDPCAPS_8BIT, NULL, &bad_pal, NULL) !=
        DDERR_UNSUPPORTED || bad_pal != NULL) {
        return 0;
    }

    /* SetDisplayMode without exclusive mode. */
    if (IDirectDraw7_SetDisplayMode(dd, 640u, 480u, 32u, 0u, 0u) != DDERR_NOEXCLUSIVEMODE) {
        return 0;
    }

    /* Stretch Blt, color-key Blt, alpha Blt, non-SRCCOPY ROP, color-key BltFast. */
    r1.left = 0; r1.top = 0; r1.right = 32; r1.bottom = 32;
    r2.left = 0; r2.top = 0; r2.right = 64; r2.bottom = 64;
    if (IDirectDrawSurface7_Blt(primary, &r2, offscreen, &r1, DDBLT_WAIT, NULL) !=
        DDERR_NOSTRETCHHW) {
        return 0;
    }
    if (IDirectDrawSurface7_Blt(primary, &r1, offscreen, &r1,
                                DDBLT_KEYSRC | DDBLT_WAIT, NULL) != DDERR_NOCOLORKEYHW) {
        return 0;
    }
    if (IDirectDrawSurface7_Blt(primary, &r1, offscreen, &r1,
                                DDBLT_ALPHASRC | DDBLT_WAIT, NULL) != DDERR_NOALPHAHW) {
        return 0;
    }
    zero_bytes(&fx, (DWORD)sizeof(fx));
    fx.dwSize = (DWORD)sizeof(fx);
    fx.dwROP = NOTSRCCOPY;
    if (IDirectDrawSurface7_Blt(primary, &r1, offscreen, &r1,
                                DDBLT_ROP | DDBLT_WAIT, &fx) != DDERR_NORASTEROPHW) {
        return 0;
    }
    if (IDirectDrawSurface7_BltFast(primary, 0u, 0u, offscreen, &r1,
                                    DDBLTFAST_SRCCOLORKEY) != DDERR_NOCOLORKEYHW) {
        return 0;
    }
    if (IDirectDrawSurface7_Unlock(primary, NULL) != DDERR_NOTLOCKED) {
        return 0;
    }

    return 1;
}

static int check_colorfill(IDirectDrawSurface7 *primary) {
    DDBLTFX fx;
    RECT sub;
    DWORD c0 = 0u, c1 = 0u, c2 = 0u, c3 = 0u, c4 = 0u;

    zero_bytes(&fx, (DWORD)sizeof(fx));
    fx.dwSize = (DWORD)sizeof(fx);
    fx.dwFillColor = 0x00102030u;
    if (IDirectDrawSurface7_Blt(primary, NULL, NULL, NULL,
                                DDBLT_COLORFILL | DDBLT_WAIT, &fx) != DD_OK) {
        return 0;
    }

    sub.left = 20;
    sub.top = 20;
    sub.right = 120;
    sub.bottom = 90;
    fx.dwFillColor = 0x00CC2211u;
    if (IDirectDrawSurface7_Blt(primary, &sub, NULL, NULL,
                                DDBLT_COLORFILL | DDBLT_WAIT, &fx) != DD_OK) {
        return 0;
    }

    if (!read_primary_pixel(primary, 4u, 4u, &c0) ||
        !read_primary_pixel(primary, 20u, 20u, &c1) ||
        !read_primary_pixel(primary, 70u, 55u, &c2) ||
        !read_primary_pixel(primary, 119u, 89u, &c3) ||
        !read_primary_pixel(primary, 120u, 55u, &c4)) {
        return 0;
    }

    return (c0 == 0x00102030u &&
            c1 == 0x00CC2211u &&
            c2 == 0x00CC2211u &&
            c3 == 0x00CC2211u &&
            c4 == 0x00102030u);
}

static void fill_offscreen_rect_cpu(
    DDSURFACEDESC2 *ddsd,
    DWORD x0,
    DWORD y0,
    DWORD x1,
    DWORD y1,
    DWORD color)
{
    DWORD y, x;
    for (y = y0; y < y1; ++y) {
        DWORD *row = (DWORD *)((BYTE *)ddsd->lpSurface + y * (DWORD)ddsd->lPitch);
        for (x = x0; x < x1; ++x) {
            row[x] = color;
        }
    }
}

static int check_tiled_blit(
    IDirectDrawSurface7 *primary,
    IDirectDrawSurface7 *offscreen)
{
    DDBLTFX fx;
    DDSURFACEDESC2 ddsd;
    RECT s1, d1, s2, d2;
    int ok = 0;

    /* Fill offscreen 320x240 background with ColorFill. */
    zero_bytes(&fx, (DWORD)sizeof(fx));
    fx.dwSize = (DWORD)sizeof(fx);
    fx.dwFillColor = 0x00224466u;
    if (IDirectDrawSurface7_Blt(offscreen, NULL, NULL, NULL,
                                DDBLT_COLORFILL | DDBLT_WAIT, &fx) != DD_OK) {
        return 0;
    }

    /* Paint blocks spanning both tiles (left < 256, seam 255/256, right >= 256). */
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    if (IDirectDrawSurface7_Lock(offscreen, NULL, &ddsd, DDLOCK_WAIT, NULL) != DD_OK) {
        return 0;
    }
    fill_offscreen_rect_cpu(&ddsd,  16u,  16u, 116u,  96u, 0x0020D040u); /* Left tile */
    fill_offscreen_rect_cpu(&ddsd, 240u,  40u, 304u, 120u, 0x00E0C010u); /* Seam 255..256 */
    fill_offscreen_rect_cpu(&ddsd, 270u, 150u, 318u, 220u, 0x0010B0E0u); /* Right tile */
    if (IDirectDrawSurface7_Unlock(offscreen, NULL) != DD_OK) {
        return 0;
    }

    /* Also verify offscreen-to-offscreen copy and overlapping self-blit. */
    s1.left = 16; s1.top = 16; s1.right = 80; s1.bottom = 56;
    d1.left = 20; d1.top = 140; d1.right = 84; d1.bottom = 180;
    if (IDirectDrawSurface7_Blt(offscreen, &d1, offscreen, &s1, DDBLT_WAIT, NULL) != DD_OK) {
        return 0;
    }
    s2 = d1;
    d2.left = 28; d2.top = 148; d2.right = 92; d2.bottom = 188;
    if (IDirectDrawSurface7_Blt(offscreen, &d2, offscreen, &s2, DDBLT_WAIT, NULL) != DD_OK) {
        return 0;
    }

    /* Full 320x240 tiled blit (offscreen -> primary) + present to window HDC. */
    if (IDirectDrawSurface7_Blt(primary, NULL, offscreen, NULL, DDBLT_WAIT, NULL) != DD_OK) {
        return 0;
    }

    /* Verify via full-surface primary Lock(NULL, DDLOCK_READONLY). */
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    if (IDirectDrawSurface7_Lock(primary, NULL, &ddsd,
                                 DDLOCK_READONLY | DDLOCK_WAIT, NULL) != DD_OK) {
        return 0;
    }
    if (ddsd.lpSurface != NULL && ddsd.lPitch == (LONG)(TEST_W * 4u)) {
        ok = (pixel_rgb(&ddsd,   4u,   4u) == 0x00224466u &&
              pixel_rgb(&ddsd,  50u,  50u) == 0x0020D040u &&
              pixel_rgb(&ddsd, 255u,  80u) == 0x00E0C010u &&
              pixel_rgb(&ddsd, 256u,  80u) == 0x00E0C010u &&
              pixel_rgb(&ddsd, 300u,  80u) == 0x00E0C010u &&
              pixel_rgb(&ddsd, 290u, 180u) == 0x0010B0E0u &&
              pixel_rgb(&ddsd, 317u, 219u) == 0x0010B0E0u &&
              pixel_rgb(&ddsd,  60u, 168u) == 0x0020D040u);
    }
    if (IDirectDrawSurface7_Unlock(primary, NULL) != DD_OK) {
        return 0;
    }
    return ok;
}

static int check_bltfast(
    IDirectDrawSurface7 *primary,
    IDirectDrawSurface7 *offscreen)
{
    DDBLTFX fx;
    RECT src, check;
    DDSURFACEDESC2 ddsd;
    int ok = 0;

    src.left = 0;
    src.top = 0;
    src.right = 48;
    src.bottom = 48;
    zero_bytes(&fx, (DWORD)sizeof(fx));
    fx.dwSize = (DWORD)sizeof(fx);
    fx.dwFillColor = 0x00D020D0u;
    if (IDirectDrawSurface7_Blt(offscreen, &src, NULL, NULL,
                                DDBLT_COLORFILL | DDBLT_WAIT, &fx) != DD_OK) {
        return 0;
    }

    if (IDirectDrawSurface7_BltFast(primary, 130u, 130u, offscreen, &src,
                                    DDBLTFAST_NOCOLORKEY | DDBLTFAST_WAIT) != DD_OK) {
        return 0;
    }

    check.left = 128;
    check.top = 128;
    check.right = 180;
    check.bottom = 180;
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    if (IDirectDrawSurface7_Lock(primary, &check, &ddsd,
                                 DDLOCK_READONLY | DDLOCK_WAIT, NULL) != DD_OK) {
        return 0;
    }
    if (ddsd.lpSurface != NULL && ddsd.lPitch == (LONG)(TEST_W * 4u)) {
        ok = (pixel_rgb(&ddsd,  0u,  0u) == 0x00224466u &&
              pixel_rgb(&ddsd,  2u,  2u) == 0x00D020D0u &&
              pixel_rgb(&ddsd, 49u, 49u) == 0x00D020D0u &&
              pixel_rgb(&ddsd, 50u, 50u) == 0x00224466u);
    }
    if (IDirectDrawSurface7_Unlock(primary, NULL) != DD_OK) {
        return 0;
    }
    return ok;
}

static int check_clipper(
    HWND hwnd,
    IDirectDrawSurface7 *primary,
    IDirectDrawSurface7 *offscreen)
{
    IDirectDrawClipper *clip = NULL;
    IDirectDrawClipper *got = NULL;
    HWND got_hwnd = NULL;
    POINT org;
    RECT scr_rect, clip_rect, tiny_src;
    DDBLTFX fx;
    DWORD c_in = 0u, c_clip = 0u, c_out = 0u;
    int ok = 0;

    if (DirectDrawCreateClipper(0u, &clip, NULL) != DD_OK || clip == NULL) {
        return 0;
    }
    if (IDirectDrawClipper_SetHWnd(clip, 0u, hwnd) != DD_OK ||
        IDirectDrawClipper_GetHWnd(clip, &got_hwnd) != DD_OK ||
        got_hwnd != hwnd) {
        IDirectDrawClipper_Release(clip);
        return 0;
    }
    if (IDirectDrawSurface7_SetClipper(primary, clip) != DD_OK) {
        IDirectDrawClipper_Release(clip);
        return 0;
    }
    if (IDirectDrawSurface7_GetClipper(primary, &got) != DD_OK || got != clip) {
        IDirectDrawSurface7_SetClipper(primary, NULL);
        IDirectDrawClipper_Release(clip);
        return 0;
    }
    IDirectDrawClipper_Release(got);

    /* BltFast MUST fail with DDERR_BLTFASTCANTCLIP while clipper is attached. */
    tiny_src.left = 0; tiny_src.top = 0; tiny_src.right = 16; tiny_src.bottom = 16;
    if (IDirectDrawSurface7_BltFast(primary, 0u, 0u, offscreen, &tiny_src,
                                    DDBLTFAST_NOCOLORKEY) != DDERR_BLTFASTCANTCLIP) {
        IDirectDrawSurface7_SetClipper(primary, NULL);
        IDirectDrawClipper_Release(clip);
        return 0;
    }

    org.x = 0;
    org.y = 0;
    ClientToScreen(hwnd, &org);

    /* Standard windowed ClientToScreen destination rect Blt. */
    scr_rect.left = org.x + 40;
    scr_rect.top = org.y + 195;
    scr_rect.right = org.x + 100;
    scr_rect.bottom = org.y + 225;
    zero_bytes(&fx, (DWORD)sizeof(fx));
    fx.dwSize = (DWORD)sizeof(fx);
    fx.dwFillColor = 0x00EE8811u;
    if (IDirectDrawSurface7_Blt(primary, &scr_rect, NULL, NULL,
                                DDBLT_COLORFILL | DDBLT_WAIT, &fx) != DD_OK) {
        IDirectDrawSurface7_SetClipper(primary, NULL);
        IDirectDrawClipper_Release(clip);
        return 0;
    }

    /* Partially off-left screen rect must clip cleanly to [0..10) x [195..215). */
    clip_rect.left = org.x - 10;
    clip_rect.top = org.y + 195;
    clip_rect.right = org.x + 10;
    clip_rect.bottom = org.y + 215;
    fx.dwFillColor = 0x00F0F0F0u;
    if (IDirectDrawSurface7_Blt(primary, &clip_rect, NULL, NULL,
                                DDBLT_COLORFILL | DDBLT_WAIT, &fx) != DD_OK) {
        IDirectDrawSurface7_SetClipper(primary, NULL);
        IDirectDrawClipper_Release(clip);
        return 0;
    }

    if (read_primary_pixel(primary, 60u, 210u, &c_in) &&
        read_primary_pixel(primary,  5u, 205u, &c_clip) &&
        read_primary_pixel(primary, 15u, 205u, &c_out)) {
        ok = (c_in == 0x00EE8811u &&
              c_clip == 0x00F0F0F0u &&
              c_out == 0x00224466u);
    }

    IDirectDrawSurface7_SetClipper(primary, NULL);
    IDirectDrawClipper_Release(clip);
    return ok;
}

static int check_primary_lock_write(IDirectDrawSurface7 *primary) {
    RECT wr, rd;
    DDSURFACEDESC2 ddsd;
    DWORD y, x;
    int ok = 0;

    wr.left = 180;
    wr.top = 10;
    wr.right = 220;
    wr.bottom = 34;
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    if (IDirectDrawSurface7_Lock(primary, &wr, &ddsd,
                                 DDLOCK_WRITEONLY | DDLOCK_WAIT, NULL) != DD_OK) {
        return 0;
    }
    for (y = 0u; y < 24u; ++y) {
        DWORD *row = (DWORD *)((BYTE *)ddsd.lpSurface + y * (DWORD)ddsd.lPitch);
        for (x = 0u; x < 40u; ++x) {
            row[x] = 0x0044EEAAu;
        }
    }
    if (IDirectDrawSurface7_Unlock(primary, NULL) != DD_OK) {
        return 0;
    }

    rd.left = 179;
    rd.top = 9;
    rd.right = 221;
    rd.bottom = 35;
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    if (IDirectDrawSurface7_Lock(primary, &rd, &ddsd,
                                 DDLOCK_READONLY | DDLOCK_WAIT, NULL) != DD_OK) {
        return 0;
    }
    if (ddsd.lpSurface != NULL) {
        ok = (pixel_rgb(&ddsd,  0u,  0u) == 0x00224466u &&
              pixel_rgb(&ddsd,  1u,  1u) == 0x0044EEAAu &&
              pixel_rgb(&ddsd, 20u, 12u) == 0x0044EEAAu &&
              pixel_rgb(&ddsd, 40u, 24u) == 0x0044EEAAu &&
              pixel_rgb(&ddsd, 41u, 25u) == 0x00224466u);
    }
    if (IDirectDrawSurface7_Unlock(primary, NULL) != DD_OK) {
        return 0;
    }
    return ok;
}

static int check_optional_d3d7(IDirectDraw7 *dd, int *out_skipped) {
    IDirect3D7 *d3d7 = NULL;
    IDirectDrawSurface7 *primary3d = NULL;
    IDirectDrawSurface7 *tex2 = NULL;
    IDirect3DDevice7 *dev = NULL;
    IDirectDrawSurface7 *rt = NULL;
    DDSURFACEDESC2 ddsd;
    D3DTLVERTEX tri[3];
    DDBLTFX fx;
    DWORD px_tri = 0u, px_bg = 0u, px_after = 0u;
    int found_hal = 0;
    int ok = 0;
    HRESULT hr;

    *out_skipped = 0;
    hr = IDirectDraw7_QueryInterface(dd, &g_iid_idirect3d7, (void **)&d3d7);
    if (hr == E_NOINTERFACE || d3d7 == NULL) {
        *out_skipped = 1;
        return 1;
    }
    if (FAILED(hr)) {
        return 0;
    }

    if (IDirect3D7_EnumDevices(d3d7, d3d_enum_cb, &found_hal) != D3D_OK || !found_hal) {
        IDirect3D7_Release(d3d7);
        return 0;
    }

    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS;
    ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_3DDEVICE;
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &primary3d, NULL) != DD_OK ||
        primary3d == NULL) {
        IDirect3D7_Release(d3d7);
        return 0;
    }

    /* Create 2x2 system-memory XRGB texture surface and fill via Lock/Unlock. */
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    ddsd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
    ddsd.dwWidth = 2u;
    ddsd.dwHeight = 2u;
    if (IDirectDraw7_CreateSurface(dd, &ddsd, &tex2, NULL) != DD_OK || tex2 == NULL) {
        IDirectDrawSurface7_Release(primary3d);
        IDirect3D7_Release(d3d7);
        return 0;
    }
    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    if (IDirectDrawSurface7_Lock(tex2, NULL, &ddsd, DDLOCK_WAIT, NULL) != DD_OK) {
        IDirectDrawSurface7_Release(tex2);
        IDirectDrawSurface7_Release(primary3d);
        IDirect3D7_Release(d3d7);
        return 0;
    }
    ((DWORD *)ddsd.lpSurface)[0] = 0x00FF2020u;
    ((DWORD *)ddsd.lpSurface)[1] = 0x00FF2020u;
    ((DWORD *)((BYTE *)ddsd.lpSurface + (DWORD)ddsd.lPitch))[0] = 0x00FF2020u;
    ((DWORD *)((BYTE *)ddsd.lpSurface + (DWORD)ddsd.lPitch))[1] = 0x00FF2020u;
    if (IDirectDrawSurface7_Unlock(tex2, NULL) != DD_OK) {
        IDirectDrawSurface7_Release(tex2);
        IDirectDrawSurface7_Release(primary3d);
        IDirect3D7_Release(d3d7);
        return 0;
    }

    if (IDirect3D7_CreateDevice(d3d7, &g_iid_idirect3dhal, primary3d, &dev) != D3D_OK ||
        dev == NULL) {
        IDirectDrawSurface7_Release(tex2);
        IDirectDrawSurface7_Release(primary3d);
        IDirect3D7_Release(d3d7);
        return 0;
    }

    if (IDirect3DDevice7_GetRenderTarget(dev, &rt) != D3D_OK || rt != primary3d) {
        IDirect3DDevice7_Release(dev);
        IDirectDrawSurface7_Release(tex2);
        IDirectDrawSurface7_Release(primary3d);
        IDirect3D7_Release(d3d7);
        return 0;
    }
    IDirectDrawSurface7_Release(rt);

    zero_bytes(tri, (DWORD)sizeof(tri));
    tri[0].sx = 160.0f; tri[0].sy =  40.0f; tri[0].sz = 0.5f; tri[0].rhw = 1.0f; tri[0].color = 0xFFFFFFFFu; tri[0].tu = 0.5f; tri[0].tv = 0.5f;
    tri[1].sx = 240.0f; tri[1].sy = 200.0f; tri[1].sz = 0.5f; tri[1].rhw = 1.0f; tri[1].color = 0xFFFFFFFFu; tri[1].tu = 0.5f; tri[1].tv = 0.5f;
    tri[2].sx =  80.0f; tri[2].sy = 200.0f; tri[2].sz = 0.5f; tri[2].rhw = 1.0f; tri[2].color = 0xFFFFFFFFu; tri[2].tu = 0.5f; tri[2].tv = 0.5f;

    if (IDirect3DDevice7_SetTexture(dev, 0u, tex2) == D3D_OK &&
        IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_TARGET, 0xFF102030u, 1.0f, 0u) == D3D_OK &&
        IDirect3DDevice7_BeginScene(dev) == D3D_OK &&
        IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX,
                                       tri, 3u, 0u) == D3D_OK &&
        IDirect3DDevice7_EndScene(dev) == D3D_OK) {
        if (read_primary_pixel(primary3d, 160u, 150u, &px_tri) &&
            read_primary_pixel(primary3d,  10u,  10u, &px_bg) &&
            px_tri == 0x00FF2020u && px_bg == 0x00102030u) {
            ok = 1;
        }
    }
    (void)IDirect3DDevice7_SetTexture(dev, 0u, NULL);

    /* Release D3D7 device and confirm 2D primary Blt continues working seamlessly. */
    if (IDirect3DDevice7_Release(dev) != 0u) {
        ok = 0;
    }
    if (IDirectDrawSurface7_Release(tex2) != 0u) {
        ok = 0;
    }
    if (ok) {
        zero_bytes(&fx, (DWORD)sizeof(fx));
        fx.dwSize = (DWORD)sizeof(fx);
        fx.dwFillColor = 0x00336699u;
        if (IDirectDrawSurface7_Blt(primary3d, NULL, NULL, NULL,
                                    DDBLT_COLORFILL | DDBLT_WAIT, &fx) != DD_OK ||
            !read_primary_pixel(primary3d, 160u, 150u, &px_after) ||
            px_after != 0x00336699u) {
            ok = 0;
        }
    }

    if (IDirectDrawSurface7_Release(primary3d) != 0u) {
        ok = 0;
    }
    IDirect3D7_Release(d3d7);
    return ok;
}

static LRESULT CALLBACK test_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

void WINAPI WinMainCRTStartup(void) {
    HINSTANCE hinst = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    RECT wr;
    MSG msg;
    HWND hwnd = NULL;
    IDirectDraw7 *dd = NULL;
    IDirectDrawSurface7 *primary = NULL;
    IDirectDrawSurface7 *offscreen = NULL;
    int com_ok = 0;
    int caps_ok = 0;
    int unsup_ok = 0;
    int fill_ok = 0;
    int blit_ok = 0;
    int fast_ok = 0;
    int clip_ok = 0;
    int lockw_ok = 0;
    int life_ok = 0;
    int d3d_ok = 0;
    int d3d_skip = 0;
    int all_ok = 0;

    g_data_anchor ^= 1u;
    g_emit_com1 = (is_win9x() && !has_flag("nomarkers")) ? 1 : 0;
    emit_marker("[G9DD] start\r\n");

    zero_bytes(&wc, (DWORD)sizeof(wc));
    wc.lpfnWndProc = test_wndproc;
    wc.hInstance = hinst;
    wc.lpszClassName = "G9XDDTestWnd";
    RegisterClassA(&wc);

    wr.left = 0;
    wr.top = 0;
    wr.right = (LONG)TEST_W;
    wr.bottom = (LONG)TEST_H;
    AdjustWindowRect(&wr, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);

    hwnd = CreateWindowExA(
        0u,
        "G9XDDTestWnd",
        "Glass9x DirectDraw 7 Test",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        32, 32,
        wr.right - wr.left, wr.bottom - wr.top,
        NULL, NULL, hinst, NULL);
    if (hwnd != NULL) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd);
        while (PeekMessageA(&msg, NULL, 0u, 0u, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    if (hwnd != NULL) {
        com_ok = check_com(hwnd, &dd);
    }
    emit_marker(com_ok ? "[G9DD] com pass\r\n" : "[G9DD] com fail\r\n");

    if (com_ok && dd != NULL) {
        caps_ok = check_caps_and_surfaces(dd, &primary, &offscreen);
    }
    emit_marker(caps_ok ? "[G9DD] caps pass\r\n" : "[G9DD] caps fail\r\n");

    if (caps_ok) {
        unsup_ok = check_unsupported(dd, primary, offscreen);
        emit_marker(unsup_ok ? "[G9DD] unsupported pass\r\n" : "[G9DD] unsupported fail\r\n");

        fill_ok = check_colorfill(primary);
        emit_marker(fill_ok ? "[G9DD] fill pass\r\n" : "[G9DD] fill fail\r\n");

        blit_ok = check_tiled_blit(primary, offscreen);
        emit_marker(blit_ok ? "[G9DD] blit pass\r\n" : "[G9DD] blit fail\r\n");

        fast_ok = check_bltfast(primary, offscreen);
        emit_marker(fast_ok ? "[G9DD] bltfast pass\r\n" : "[G9DD] bltfast fail\r\n");

        clip_ok = check_clipper(hwnd, primary, offscreen);
        emit_marker(clip_ok ? "[G9DD] clipper pass\r\n" : "[G9DD] clipper fail\r\n");

        lockw_ok = check_primary_lock_write(primary);
        emit_marker(lockw_ok ? "[G9DD] lockwrite pass\r\n" : "[G9DD] lockwrite fail\r\n");

        if (has_flag("hold")) {
            DWORD t;
            for (t = 0u; t < 20u; ++t) {
                while (PeekMessageA(&msg, NULL, 0u, 0u, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageA(&msg);
                }
                Sleep(100u);
            }
        }

        /* Release surfaces and verify clean primary recreation lifecycle. */
        if (IDirectDrawSurface7_Release(offscreen) == 0u) {
            offscreen = NULL;
            if (IDirectDrawSurface7_Release(primary) == 0u) {
                DDSURFACEDESC2 ddsd;
                IDirectDrawSurface7 *primary2 = NULL;
                DDBLTFX fx;
                DWORD c = 0u;

                primary = NULL;
                zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
                ddsd.dwSize = (DWORD)sizeof(ddsd);
                ddsd.dwFlags = DDSD_CAPS;
                ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
                zero_bytes(&fx, (DWORD)sizeof(fx));
                fx.dwSize = (DWORD)sizeof(fx);
                fx.dwFillColor = 0x00118822u;
                if (IDirectDraw7_CreateSurface(dd, &ddsd, &primary2, NULL) == DD_OK &&
                    primary2 != NULL) {
                    if (IDirectDrawSurface7_Blt(primary2, NULL, NULL, NULL,
                                                DDBLT_COLORFILL | DDBLT_WAIT, &fx) == DD_OK &&
                        read_primary_pixel(primary2, 16u, 16u, &c) &&
                        c == 0x00118822u &&
                        IDirectDrawSurface7_Release(primary2) == 0u) {
                        life_ok = 1;
                    }
                }
            }
        }
        emit_marker(life_ok ? "[G9DD] lifecycle pass\r\n" : "[G9DD] lifecycle fail\r\n");

        if (life_ok) {
            d3d_ok = check_optional_d3d7(dd, &d3d_skip);
        }
        if (d3d_skip) {
            emit_marker("[G9DD] d3d7 skip\r\n");
        } else {
            emit_marker(d3d_ok ? "[G9DD] d3d7 pass\r\n" : "[G9DD] d3d7 fail\r\n");
        }
    }

    if (offscreen != NULL) {
        IDirectDrawSurface7_Release(offscreen);
    }
    if (primary != NULL) {
        IDirectDrawSurface7_Release(primary);
    }
    if (dd != NULL) {
        if (IDirectDraw7_Release(dd) != 0u) {
            life_ok = 0;
        }
    }
    if (hwnd != NULL) {
        DestroyWindow(hwnd);
    }
    GdiFlush();

    all_ok = com_ok && caps_ok && unsup_ok && fill_ok && blit_ok &&
             fast_ok && clip_ok && lockw_ok && life_ok && d3d_ok;
    emit_marker(all_ok ? "[G9DD] PASS\r\n" : "[G9DD] FAIL\r\n");
    emit_marker("[G9DD] done\r\n");
    ExitProcess(all_ok ? 0u : 1u);
}
