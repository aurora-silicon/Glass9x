/*
 * DDRAW.DLL - Original Glass9x Win32 i486 DirectDraw / DirectDraw 7 frontend
 * backed by G9XGPU.DLL (../g9xgpu.h) with optional Direct3D 7 integration via
 * sibling G9XD3D.DLL (../d3d/g9xd3d.h).
 *
 * Implements DirectDrawCreate (authentic 23-slot IDirectDraw v1 bootstrap with
 * COM identity and QueryInterface upgrade to IDirectDraw7 / IDirect3D7),
 * DirectDrawCreateEx, IDirectDraw7 (30 vtable slots), IDirectDrawSurface7
 * (49 vtable slots), IDirectDrawClipper (9 vtable slots),
 * DirectDrawCreateClipper, DirectDrawEnumerateA/W/ExA/ExW, and an optional
 * IDirect3D7 / IDirect3DDevice7 bridge when G9XD3D.DLL is present.
 *
 * Accelerated fills and tiled (<= 256x256) rectangle blits go through
 * g9_blit(), pixel readback through g9_read(), and windowed presentation
 * through g9_present() into a real Win32 window HDC. Unsupported features
 * fail explicitly with truthful DirectDraw error codes.
 */
#include "ddraw_abi.h"
#include <stddef.h>
#include "../d3d/g9xd3d.h"
#include "../g9xgpu.h"
#include "../rgb565.h"

#define G9DD_MAX_FRAME_W     1280u
#define G9DD_MAX_FRAME_H      800u
#define G9DD_MAX_OFFSCREEN_W 2048u
#define G9DD_MAX_OFFSCREEN_H 2048u
#define G9DD_MAX_TEX_W        256u
#define G9DD_MAX_TEX_H        256u
#define G9DD_BLIT_TILE        256u
#define G9DD_VIDMEM_TOTAL    (G9DD_MAX_FRAME_W * G9DD_MAX_FRAME_H * 4u)

#define G9DD_MAGIC_DD    0x47394444u
#define G9DD_MAGIC_SURF  0x47394453u
#define G9DD_MAGIC_CLIP  0x47394443u
#define G9DD_MAGIC_D3DD  0x47394433u

#define G9DD_GPU_NONE    0u
#define G9DD_GPU_PRIMARY 1u
#define G9DD_GPU_D3D     2u

typedef HRESULT (WINAPI *PFN_G9D3DCreateDevice7)(DWORD, DWORD, IDirect3DDevice7 **);
typedef HRESULT (WINAPI *PFN_G9D3DPresent)(IDirect3DDevice7 *, HDC, INT, INT);
typedef HRESULT (WINAPI *PFN_G9D3DReadPixel)(IDirect3DDevice7 *, DWORD, DWORD, D3DCOLOR *);

/* Compile-time check that function pointers match ../d3d/g9xd3d.h exactly
 * without generating external symbol references to G9XD3D.DLL. */
typedef char g9dd_chk_d3d_create[
    __builtin_types_compatible_p(__typeof__(&G9D3DCreateDevice7), PFN_G9D3DCreateDevice7) ? 1 : -1];
typedef char g9dd_chk_d3d_present[
    __builtin_types_compatible_p(__typeof__(&G9D3DPresent), PFN_G9D3DPresent) ? 1 : -1];
typedef char g9dd_chk_d3d_read[
    __builtin_types_compatible_p(__typeof__(&G9D3DReadPixel), PFN_G9D3DReadPixel) ? 1 : -1];

/* Non-zero initialized writable global guarantees a non-zero PE32 BaseOfData. */
static volatile DWORD g_data_anchor = 0x37444447u;

static const GUID g_iid_iunknown = G9DD_IID_IUNKNOWN_INIT;
static const GUID g_iid_idirectdraw = G9DD_IID_IDIRECTDRAW_INIT;
static const GUID g_iid_idirectdraw7 = G9DD_IID_IDIRECTDRAW7_INIT;
static const GUID g_iid_idirectdrawsurface7 = G9DD_IID_IDIRECTDRAWSURFACE7_INIT;
static const GUID g_iid_idirectdrawclipper = G9DD_IID_IDIRECTDRAWCLIPPER_INIT;
static const GUID g_iid_idirect3d7 = G9DD_IID_IDIRECT3D7_INIT;
static const GUID g_iid_idirect3ddevice7 = G9D3D_IID_IDIRECT3DDEVICE7_INIT;
static const GUID g_iid_idirect3dhal = G9DD_IID_IDIRECT3DHALDEVICE_INIT;
static const GUID g_clsid_g9d3d7_inner = G9DD_CLSID_G9D3D7_INNER_INIT;
static const GUID g_guid_g9ddraw_dev = G9DD_GUID_ADAPTER_INIT;

typedef struct G9DirectDraw7 G9DirectDraw7;
typedef struct G9DDSurface7 G9DDSurface7;
typedef struct G9DDClipper G9DDClipper;
typedef struct G9DDD3DDevice7 G9DDD3DDevice7;

struct G9DDClipper {
    IDirectDrawClipper iface;
    DWORD magic;
    volatile LONG refcount;
    HWND hwnd;
    G9DDClipper *next;
};

struct G9DDSurface7 {
    IDirectDrawSurface7 iface;
    IDirectDrawSurface v1;
    IDirectDrawSurface2 v2;
    IDirectDrawSurface3 v3;
    IDirectDrawSurface4 v4;
    LPVOID lock_ptr;
    DWORD magic;
    volatile LONG refcount;
    G9DirectDraw7 *dd;
    DWORD w;
    DWORD h;
    DDSCAPS2 caps;
    DDPIXELFORMAT pf;
    DWORD texture_stage; /* placement hint plus one, or zero if absent */
    DWORD is_primary;
    DWORD is_backbuffer;
    DWORD has_gpu_content;
    DWORD staging_valid;
    DWORD locked;
    HDC texture_dc;
    HBITMAP bitmap;
    HGDIOBJ old_bitmap;
    DWORD *dib;
    WORD *packed;
    RECT lock_rect;
    DWORD lock_flags;
    DWORD *pixels;          /* offscreen / backbuffer / texture pixel buffer */
    DWORD *staging;         /* primary Lock & offscreen-D3D backing buffer */
    G9DDClipper *clipper;
    G9DDSurface7 *backbuffer;
    G9DDSurface7 *depth;         /* strong reference from render target */
    G9DDSurface7 *depth_target;  /* weak, cleared before releasing depth */
    G9DDSurface7 *next;
};

struct G9DDD3DDevice7 {
    IDirect3DDevice7 iface;
    DWORD magic;
    volatile LONG refcount;
    G9DirectDraw7 *dd;
    G9DDSurface7 *target;
    IDirect3DDevice7 *inner;
    GUID clsid;
    DWORD in_scene;
    DWORD rendered;
    DWORD dirty_readback;
    G9DDD3DDevice7 *next;
};

struct G9DirectDraw7 {
    IDirectDraw7 iface;         /* offset 0: canonical IUnknown identity */
    IDirectDraw2 dd2_iface;
    IDirectDraw dd1_iface;      /* authentic 23-slot IDirectDraw (v1) */
    IDirect3D7 d3d7_iface;      /* authentic 8-slot IDirect3D7 */
    DWORD magic;
    volatile LONG refcount;
    HWND hwnd;
    DWORD coop_flags;
    DWORD coop_set;
    DWORD mode_w;
    DWORD mode_h;
    DWORD mode_set;
    DWORD gpu_owner;
    G9DDSurface7 *primary;
    G9DDD3DDevice7 *active_d3d;
    HMODULE hmod_d3d;
    DWORD d3d_probed;
    PFN_G9D3DCreateDevice7 fn_d3d_create;
    PFN_G9D3DPresent fn_d3d_present;
    PFN_G9D3DReadPixel fn_d3d_read;
    DWORD d3d_caps_cached;
    D3DDEVICEDESC7 d3d_caps;
    G9DirectDraw7 *next;
};

static G9DirectDraw7 *g_live_dds;
static G9DDSurface7 *g_live_surfaces;
static G9DDClipper *g_live_clippers;
static G9DDD3DDevice7 *g_live_d3ddevs;
static G9DirectDraw7 *g_gpu_dd;

static const IDirectDraw2Vtbl g_dd2_vtbl;
static const GUID g_iid_idirectdraw2 = {
    0xb3a6f3e0,0x2b43,0x11cf,{0xa2,0xde,0x00,0xaa,0x00,0xb9,0x33,0x56}
};
static const IDirectDrawVtbl g_dd1_vtbl;
static const IDirectDraw7Vtbl g_dd7_vtbl;
static const IDirectDrawSurface7Vtbl g_surf7_vtbl;
static const IDirectDrawSurfaceVtbl legacy1_vt;
static const GUID surf_iid1 = {0x6c14db81,0xa733,0x11ce,{0xa5,0x21,0,0x20,0xaf,0x0b,0xe5,0x60}};
static const IDirectDrawSurface2Vtbl legacy2_vt;
static const GUID surf_iid2 = {0x57805885,0x6eec,0x11cf,{0x94,0x41,0xa8,0x23,3,0xc1,0x0e,0x27}};
static const IDirectDrawSurface3Vtbl legacy3_vt;
static const GUID surf_iid3 = {0xda044e00,0x69b2,0x11d0,{0xa1,0xd5,0,0xaa,0,0xb8,0xdf,0xbb}};
static const IDirectDrawSurface4Vtbl legacy4_vt;
static const GUID surf_iid4 = {0x0b2b8630,0xad35,0x11d0,{0x8e,0xa6,0,0x60,0x97,0x97,0xea,0x5b}};

static const IDirectDrawClipperVtbl g_clip_vtbl;
static const IDirect3D7Vtbl g_d3d7_vtbl;
static const IDirect3DDevice7Vtbl g_d3ddev7_vtbl;

/* =========================================================================
 * Freestanding memory, string, GUID, and i486 atomic helpers
 * ========================================================================= */

static void zero_bytes(void *ptr, DWORD len) {
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    DWORD i;
    for (i = 0u; i < len; ++i) {
        p[i] = 0u;
    }
}

static void copy_bytes(void *dst, const void *src, DWORD len) {
    volatile unsigned char *d = (volatile unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    DWORD i;
    for (i = 0u; i < len; ++i) {
        d[i] = s[i];
    }
}

static void copy_cstr(char *dst, DWORD cap, const char *src) {
    DWORD i = 0u;
    if (cap == 0u) {
        return;
    }
    while (i + 1u < cap && src[i] != '\0') {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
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

/*
 * Exact i486 atomic add returning the new value. Avoids the Windows 95
 * InterlockedIncrement/InterlockedDecrement quirk where only sign is guaranteed.
 */
static ULONG atomic_add_u32(volatile LONG *ptr, LONG delta) {
    LONG old_val = delta;
    __asm__ __volatile__(
        "lock xaddl %0, %1"
        : "+r"(old_val), "+m"(*ptr)
        :
        : "memory", "cc"
    );
    return (ULONG)(old_val + delta);
}

static DWORD opaque_xrgb(DWORD color) {
    return 0xFF000000u | (color & 0x00FFFFFFu);
}

static void fill_xrgb_pixelformat(DDPIXELFORMAT *pf) {
    zero_bytes(pf, (DWORD)sizeof(*pf));
    pf->dwSize = (DWORD)sizeof(DDPIXELFORMAT);
    pf->dwFlags = DDPF_RGB;
    pf->dwRGBBitCount = 32u;
    pf->dwRBitMask = 0x00FF0000u;
    pf->dwGBitMask = 0x0000FF00u;
    pf->dwBBitMask = 0x000000FFu;
    pf->dwRGBAlphaBitMask = 0x00000000u;
}

static int is_supported_xrgb_pf(const DDPIXELFORMAT *pf) {
    if (pf == NULL || pf->dwSize != (DWORD)sizeof(DDPIXELFORMAT)) {
        return 0;
    }
    if (pf->dwFlags != DDPF_RGB) {
        return 0;
    }
    if (pf->dwRGBBitCount != 32u) {
        return 0;
    }
    if (pf->dwRBitMask != 0x00FF0000u ||
        pf->dwGBitMask != 0x0000FF00u ||
        pf->dwBBitMask != 0x000000FFu ||
        pf->dwRGBAlphaBitMask != 0x00000000u) {
        return 0;
    }
    return 1;
}

static int is_matching_mode_xrgb_pf(const DDPIXELFORMAT *pf) {
    if (pf == NULL || pf->dwSize != (DWORD)sizeof(DDPIXELFORMAT)) {
        return 0;
    }
    if (pf->dwFlags != DDPF_RGB || pf->dwRGBBitCount != 32u) {
        return 0;
    }
    if (pf->dwRBitMask == 0u && pf->dwGBitMask == 0u &&
        pf->dwBBitMask == 0u && pf->dwRGBAlphaBitMask == 0u) {
        return 1;
    }
    return is_supported_xrgb_pf(pf);
}

static int is_supported_tex_pf(const DDPIXELFORMAT *pf) {
    int has_alpha;
    int is_rgb_order;
    int is_bgr_order;

    if (pf == NULL || pf->dwSize != (DWORD)sizeof(DDPIXELFORMAT)) {
        return 0;
    }
    if (g9_is565(pf)) return 1;
    if (pf->dwFlags != DDPF_RGB &&
        pf->dwFlags != (DWORD)(DDPF_RGB | DDPF_ALPHAPIXELS)) {
        return 0;
    }
    if (pf->dwRGBBitCount != 32u) {
        return 0;
    }
    has_alpha = ((pf->dwFlags & DDPF_ALPHAPIXELS) != 0u);
    if (has_alpha) {
        if (pf->dwRGBAlphaBitMask != 0xFF000000u) {
            return 0;
        }
    } else if (pf->dwRGBAlphaBitMask != 0u) {
        return 0;
    }
    is_rgb_order = (pf->dwRBitMask == 0x00FF0000u &&
                    pf->dwGBitMask == 0x0000FF00u &&
                    pf->dwBBitMask == 0x000000FFu);
    is_bgr_order = (pf->dwRBitMask == 0x000000FFu &&
                    pf->dwGBitMask == 0x0000FF00u &&
                    pf->dwBBitMask == 0x00FF0000u);
    return (is_rgb_order || is_bgr_order) ? 1 : 0;
}

static int surf_has_alpha(const G9DDSurface7 *surf) {
    return ((surf->pf.dwFlags & DDPF_ALPHAPIXELS) != 0u) ? 1 : 0;
}

static int surf_same_rgb_order(const G9DDSurface7 *a, const G9DDSurface7 *b) {
    return (a->pf.dwRBitMask == b->pf.dwRBitMask &&
            a->pf.dwGBitMask == b->pf.dwGBitMask &&
            a->pf.dwBBitMask == b->pf.dwBBitMask) ? 1 : 0;
}

static void fill_surface_desc(const G9DDSurface7 *surf, DDSURFACEDESC2 *desc) {
    zero_bytes(desc, (DWORD)sizeof(*desc));
    desc->dwSize = (DWORD)sizeof(DDSURFACEDESC2);
    desc->dwFlags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT;
    desc->dwWidth = surf->w;
    desc->dwHeight = surf->h;
    if (surf->texture_stage) {
        desc->dwFlags |= DDSD_TEXTURESTAGE;
        desc->dwTextureStage = surf->texture_stage - 1u;
    }
    desc->lPitch = g9_is565(&surf->pf) ? (LONG)((surf->w*2u+3u)&~3u) :
        (LONG)(surf->w * ((surf->caps.dwCaps & DDSCAPS_ZBUFFER) ? 2u : 4u));
    if (surf->backbuffer != NULL) {
        desc->dwFlags |= DDSD_BACKBUFFERCOUNT;
        desc->dwBackBufferCount = 1u;
    }
    copy_bytes(&desc->ddpfPixelFormat, &surf->pf, (DWORD)sizeof(DDPIXELFORMAT));
    copy_bytes(&desc->ddsCaps, &surf->caps, (DWORD)sizeof(DDSCAPS2));
}

/* =========================================================================
 * Live-object validation lists
 * ========================================================================= */

static void list_add_dd(G9DirectDraw7 *dd) {
    dd->next = g_live_dds;
    g_live_dds = dd;
}

static void list_remove_dd(G9DirectDraw7 *dd) {
    G9DirectDraw7 **pp = &g_live_dds;
    while (*pp != NULL) {
        if (*pp == dd) {
            *pp = dd->next;
            dd->next = NULL;
            return;
        }
        pp = &(*pp)->next;
    }
}

static void list_add_surface(G9DDSurface7 *s) {
    s->next = g_live_surfaces;
    g_live_surfaces = s;
}

static void list_remove_surface(G9DDSurface7 *s) {
    G9DDSurface7 **pp = &g_live_surfaces;
    while (*pp != NULL) {
        if (*pp == s) {
            *pp = s->next;
            s->next = NULL;
            return;
        }
        pp = &(*pp)->next;
    }
}

static G9DDSurface7 *surface_from_iface(IDirectDrawSurface7 *iface) {
    G9DDSurface7 *cur;
    if (iface == NULL) {
        return NULL;
    }
    for (cur = g_live_surfaces; cur != NULL; cur = cur->next) {
        if (&cur->iface == iface && cur->magic == G9DD_MAGIC_SURF && cur->refcount > 0) {
            return cur;
        }
    }
    return NULL;
}

static void list_add_clipper(G9DDClipper *c) {
    c->next = g_live_clippers;
    g_live_clippers = c;
}

static void list_remove_clipper(G9DDClipper *c) {
    G9DDClipper **pp = &g_live_clippers;
    while (*pp != NULL) {
        if (*pp == c) {
            *pp = c->next;
            c->next = NULL;
            return;
        }
        pp = &(*pp)->next;
    }
}

static G9DDClipper *clipper_from_iface(IDirectDrawClipper *iface) {
    G9DDClipper *cur;
    if (iface == NULL) {
        return NULL;
    }
    for (cur = g_live_clippers; cur != NULL; cur = cur->next) {
        if (&cur->iface == iface && cur->magic == G9DD_MAGIC_CLIP && cur->refcount > 0) {
            return cur;
        }
    }
    return NULL;
}

static void list_add_d3ddev(G9DDD3DDevice7 *dev) {
    dev->next = g_live_d3ddevs;
    g_live_d3ddevs = dev;
}

static void list_remove_d3ddev(G9DDD3DDevice7 *dev) {
    G9DDD3DDevice7 **pp = &g_live_d3ddevs;
    while (*pp != NULL) {
        if (*pp == dev) {
            *pp = dev->next;
            dev->next = NULL;
            return;
        }
        pp = &(*pp)->next;
    }
}

static G9DirectDraw7 *dd_from_iface(IDirectDraw7 *iface) {
    G9DirectDraw7 *cur;
    if (iface == NULL) {
        return NULL;
    }
    for (cur = g_live_dds; cur != NULL; cur = cur->next) {
        if (&cur->iface == iface && cur->magic == G9DD_MAGIC_DD && cur->refcount > 0) {
            return cur;
        }
    }
    return NULL;
}

static G9DirectDraw7 *dd_from_dd1(IDirectDraw *iface) {
    G9DirectDraw7 *cur;
    if (iface == NULL) {
        return NULL;
    }
    for (cur = g_live_dds; cur != NULL; cur = cur->next) {
        if (&cur->dd1_iface == iface && cur->magic == G9DD_MAGIC_DD && cur->refcount > 0) {
            return cur;
        }
    }
    return NULL;
}

static G9DirectDraw7 *dd_from_d3d7(IDirect3D7 *iface) {
    G9DirectDraw7 *cur;
    if (iface == NULL) {
        return NULL;
    }
    for (cur = g_live_dds; cur != NULL; cur = cur->next) {
        if (&cur->d3d7_iface == iface && cur->magic == G9DD_MAGIC_DD && cur->refcount > 0) {
            return cur;
        }
    }
    return NULL;
}

static G9DDD3DDevice7 *d3ddev_from_iface(IDirect3DDevice7 *iface) {
    G9DDD3DDevice7 *cur;
    if (iface == NULL) {
        return NULL;
    }
    for (cur = g_live_d3ddevs; cur != NULL; cur = cur->next) {
        if (&cur->iface == iface && cur->magic == G9DD_MAGIC_D3DD && cur->refcount > 0) {
            return cur;
        }
    }
    return NULL;
}

/* =========================================================================
 * Optional G9XD3D.DLL dynamic loader (no hard load-time dependency)
 * ========================================================================= */

static int ensure_d3d_module(G9DirectDraw7 *dd) {
    HMODULE mod;
    PFN_G9D3DCreateDevice7 fn_create;
    PFN_G9D3DPresent fn_present;
    PFN_G9D3DReadPixel fn_read;

    if (dd->d3d_probed != 0u) {
        return (dd->hmod_d3d != NULL) ? 1 : 0;
    }
    dd->d3d_probed = 1u;

    mod = LoadLibraryA("G9XD3D.DLL");
    if (mod == NULL) {
        return 0;
    }
    fn_create = (PFN_G9D3DCreateDevice7)(void *)GetProcAddress(mod, "G9D3DCreateDevice7");
    fn_present = (PFN_G9D3DPresent)(void *)GetProcAddress(mod, "G9D3DPresent");
    fn_read = (PFN_G9D3DReadPixel)(void *)GetProcAddress(mod, "G9D3DReadPixel");
    if (fn_create == NULL || fn_present == NULL || fn_read == NULL) {
        FreeLibrary(mod);
        return 0;
    }

    dd->hmod_d3d = mod;
    dd->fn_d3d_create = fn_create;
    dd->fn_d3d_present = fn_present;
    dd->fn_d3d_read = fn_read;
    return 1;
}

/* =========================================================================
 * G9XGPU accelerated fill, tiled blit, readback, and presentation helpers
 * ========================================================================= */

static int primary_owns_direct_gpu(const G9DDSurface7 *surf) {
    const G9DirectDraw7 *dd = surf->dd;
    if (!surf->is_primary) {
        return 0;
    }
    if (dd->gpu_owner == G9DD_GPU_PRIMARY) {
        return 1;
    }
    if (dd->gpu_owner == G9DD_GPU_D3D && dd->active_d3d != NULL &&
        dd->active_d3d->target == surf) {
        return 1;
    }
    return 0;
}

static int primary_uses_staging(const G9DDSurface7 *surf) {
    const G9DirectDraw7 *dd = surf->dd;
    if (!surf->is_primary || surf->staging == NULL) {
        return 0;
    }
    if (dd->gpu_owner == G9DD_GPU_NONE) {
        return surf->staging_valid != 0u;
    }
    return dd->gpu_owner == G9DD_GPU_D3D && dd->active_d3d != NULL &&
           dd->active_d3d->target != surf;
}

static int primary_blocked_by_scene(const G9DDSurface7 *surf) {
    const G9DirectDraw7 *dd = surf->dd;
    if (!surf->is_primary) {
        return 0;
    }
    return (dd->gpu_owner == G9DD_GPU_D3D && dd->active_d3d != NULL &&
            dd->active_d3d->target == surf && dd->active_d3d->in_scene != 0u) ? 1 : 0;
}

static int surf_is_active_offscreen_d3d(const G9DDSurface7 *surf) {
    const G9DirectDraw7 *dd = surf->dd;
    return (!surf->is_primary && dd->gpu_owner == G9DD_GPU_D3D &&
            dd->active_d3d != NULL && dd->active_d3d->target == surf) ? 1 : 0;
}

static int sync_offscreen_d3d_readback(G9DDSurface7 *surf) {
    G9DirectDraw7 *dd = surf->dd;
    DWORD row, col;

    if (!surf_is_active_offscreen_d3d(surf) ||
        dd->active_d3d->dirty_readback == 0u ||
        surf->pixels == NULL || dd->fn_d3d_read == NULL) {
        return 1;
    }
    if (dd->active_d3d->in_scene != 0u) {
        return 0;
    }
    for (row = 0u; row < surf->h; ++row) {
        DWORD *dst_row = surf->pixels + row * surf->w;
        for (col = 0u; col < surf->w; ++col) {
            D3DCOLOR c = 0u;
            if (FAILED(dd->fn_d3d_read(dd->active_d3d->inner, col, row, &c))) {
                return 0;
            }
            dst_row[col] = (DWORD)c;
        }
    }
    dd->active_d3d->dirty_readback = 0u;
    return 1;
}

static int gpu_fill_rect(DWORD x, DWORD y, DWORD w, DWORD h, DWORD argb) {
    if (w == 0u || h == 0u) {
        return 1;
    }
    return g9_blit((unsigned)x, (unsigned)y, (unsigned)w, (unsigned)h,
                   (unsigned)opaque_xrgb(argb), NULL, 0u);
}

/*
 * Blits a top-left XRGB rectangle from system memory to G9XGPU using
 * tiles of at most 256x256 pixels, matching g9_blit()'s source contract.
 * pitch_px is in pixels (not bytes).
 */
static int gpu_blit_tiled(
    DWORD dst_x,
    DWORD dst_y,
    DWORD bw,
    DWORD bh,
    const DWORD *src_top_left,
    DWORD pitch_px)
{
    DWORD ty;
    for (ty = 0u; ty < bh; ty += G9DD_BLIT_TILE) {
        DWORD th = bh - ty;
        DWORD tx;
        if (th > G9DD_BLIT_TILE) {
            th = G9DD_BLIT_TILE;
        }
        for (tx = 0u; tx < bw; tx += G9DD_BLIT_TILE) {
            DWORD tw = bw - tx;
            const unsigned *tile_src;
            if (tw > G9DD_BLIT_TILE) {
                tw = G9DD_BLIT_TILE;
            }
            tile_src = (const unsigned *)(src_top_left + ty * pitch_px + tx);
            if (!g9_blit((unsigned)(dst_x + tx), (unsigned)(dst_y + ty),
                         (unsigned)tw, (unsigned)th, 0u,
                         tile_src, (unsigned)pitch_px)) {
                return 0;
            }
        }
    }
    return 1;
}

static int gpu_read_rect(
    const G9DDSurface7 *primary,
    DWORD sx,
    DWORD sy,
    DWORD bw,
    DWORD bh,
    DWORD *dst_base,
    DWORD dst_pitch_px,
    DWORD dst_x,
    DWORD dst_y)
{
    G9DirectDraw7 *dd = primary->dd;
    int use_d3d = (dd->gpu_owner == G9DD_GPU_D3D && dd->active_d3d != NULL &&
                   dd->active_d3d->target == primary && dd->fn_d3d_read != NULL);
    DWORD row, col;

    for (row = 0u; row < bh; ++row) {
        DWORD *dst_row = dst_base + (dst_y + row) * dst_pitch_px + dst_x;
        for (col = 0u; col < bw; ++col) {
            if (use_d3d) {
                D3DCOLOR c = 0u;
                if (FAILED(dd->fn_d3d_read(dd->active_d3d->inner,
                                           sx + col, sy + row, &c))) {
                    return 0;
                }
                dst_row[col] = (DWORD)c;
            } else {
                unsigned argb = 0u;
                if (!g9_read((unsigned)(sx + col), (unsigned)(sy + row), &argb)) {
                    return 0;
                }
                dst_row[col] = (DWORD)argb;
            }
        }
    }
    return 1;
}

/* A launcher can retain a windowed primary while a second DirectDraw
 * object starts fullscreen rendering. Keep the old surface and its COM
 * views alive in staging memory. Never evict a locked surface, an exclusive
 * owner, or a live D3D device, even when outside BeginScene/EndScene. */
static HRESULT yield_windowed_primary(G9DirectDraw7 *owner) {
    G9DDSurface7 *primary = owner->primary;
    if (owner->gpu_owner != G9DD_GPU_PRIMARY || owner->active_d3d != NULL ||
        (owner->coop_flags & DDSCL_EXCLUSIVE) != 0u || primary == NULL ||
        primary->locked || primary->staging == NULL) {
        return DDERR_SURFACEBUSY;
    }
    if (primary->has_gpu_content &&
        !gpu_read_rect(primary, 0u, 0u, primary->w, primary->h,
                       primary->staging, primary->w, 0u, 0u)) {
        return DDERR_GENERIC;
    }
    primary->staging_valid = 1u;
    primary->has_gpu_content = 0u;
    g9_end();
    owner->gpu_owner = G9DD_GPU_NONE;
    g_gpu_dd = NULL;
    return DD_OK;
}

static HWND primary_target_hwnd(const G9DDSurface7 *surf) {
    if (surf->clipper != NULL && surf->clipper->hwnd != NULL &&
        IsWindow(surf->clipper->hwnd)) {
        return surf->clipper->hwnd;
    }
    if (surf->dd->hwnd != NULL && IsWindow(surf->dd->hwnd)) {
        return surf->dd->hwnd;
    }
    return NULL;
}

static int present_primary_staging(G9DDSurface7 *surf) {
    HWND hwnd;
    HDC hdc;
    BITMAPINFO bmi;
    int lines;

    if (!surf->is_primary || surf->staging == NULL) {
        return 1;
    }
    hwnd = primary_target_hwnd(surf);
    if (hwnd == NULL || IsIconic(hwnd)) {
        return 1;
    }
    hdc = GetDC(hwnd);
    if (hdc == NULL) {
        return 0;
    }
    zero_bytes(&bmi, (DWORD)sizeof(bmi));
    bmi.bmiHeader.biSize = (DWORD)sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = (LONG)surf->w;
    bmi.bmiHeader.biHeight = -(LONG)surf->h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    lines = SetDIBitsToDevice(hdc, 0, 0, surf->w, surf->h,
                              0, 0, 0, surf->h,
                              surf->staging, &bmi, DIB_RGB_COLORS);
    GdiFlush();
    ReleaseDC(hwnd, hdc);
    return (lines == (int)surf->h) ? 1 : 0;
}

static int present_primary(G9DDSurface7 *surf) {
    G9DirectDraw7 *dd = surf->dd;
    HWND hwnd;
    int ok;

    if (!surf->is_primary) {
        return 1;
    }
    if (primary_uses_staging(surf)) {
        return present_primary_staging(surf);
    }
    if ((dd->coop_flags & DDSCL_FULLSCREEN) != 0u &&
        (dd->coop_flags & DDSCL_EXCLUSIVE) != 0u) {
        /* Exclusive fullscreen presents directly to native G9R1 overlay if available,
         * falling back to the window HDC if G9_SHOW is not wired. */
        if (g9_present(NULL, 0, 0)) {
            return 1;
        }
    }

    hwnd = primary_target_hwnd(surf);
    if (hwnd == NULL) {
        return 1;
    }
    if (IsIconic(hwnd)) {
        return 1;
    }

    {
        HDC hdc = GetDC(hwnd);
        if (hdc == NULL) {
            return 0;
        }
        if (dd->gpu_owner == G9DD_GPU_D3D && dd->active_d3d != NULL &&
            dd->active_d3d->target == surf && dd->fn_d3d_present != NULL) {
            ok = SUCCEEDED(dd->fn_d3d_present(dd->active_d3d->inner, hdc, 0, 0)) ? 1 : 0;
        } else {
            ok = g9_present((void *)hdc, 0, 0);
        }
        GdiFlush();
        ReleaseDC(hwnd, hdc);
    }
    return ok;
}

static void get_default_primary_size(const G9DirectDraw7 *dd, DWORD *out_w, DWORD *out_h) {
    DWORD w = 0u;
    DWORD h = 0u;

    if (dd->mode_set != 0u) {
        *out_w = dd->mode_w;
        *out_h = dd->mode_h;
        return;
    }
    if (dd->hwnd != NULL && IsWindow(dd->hwnd)) {
        RECT cr;
        zero_bytes(&cr, (DWORD)sizeof(cr));
        if (GetClientRect(dd->hwnd, &cr) && cr.right > cr.left && cr.bottom > cr.top) {
            w = (DWORD)(cr.right - cr.left);
            h = (DWORD)(cr.bottom - cr.top);
        }
    }
    if (w == 0u || h == 0u) {
        int sx = GetSystemMetrics(SM_CXSCREEN);
        int sy = GetSystemMetrics(SM_CYSCREEN);
        w = (sx > 0) ? (DWORD)sx : 640u;
        h = (sy > 0) ? (DWORD)sy : 480u;
    }
    if (w > G9DD_MAX_FRAME_W) {
        w = G9DD_MAX_FRAME_W;
    }
    if (h > G9DD_MAX_FRAME_H) {
        h = G9DD_MAX_FRAME_H;
    }
    *out_w = w;
    *out_h = h;
}

static int valid_rect_in_bounds(const RECT *r, DWORD w, DWORD h) {
    if (r->left < 0 || r->top < 0 || r->left >= r->right || r->top >= r->bottom) {
        return 0;
    }
    if ((DWORD)r->right > w || (DWORD)r->bottom > h) {
        return 0;
    }
    return 1;
}

static void copy_ram_rect(
    DWORD *dst_base,
    DWORD dst_pitch_px,
    DWORD dx,
    DWORD dy,
    const DWORD *src_base,
    DWORD src_pitch_px,
    DWORD sx,
    DWORD sy,
    DWORD bw,
    DWORD bh,
    int force_opaque)
{
    int same = (dst_base == src_base);
    DWORD row, col;

    if (same && dy > sy) {
        for (row = bh; row > 0u; --row) {
            DWORD r = row - 1u;
            DWORD *d = dst_base + (dy + r) * dst_pitch_px + dx;
            const DWORD *s = src_base + (sy + r) * src_pitch_px + sx;
            for (col = 0u; col < bw; ++col) {
                d[col] = force_opaque ? opaque_xrgb(s[col]) : s[col];
            }
        }
    } else if (same && dy == sy && dx > sx) {
        for (row = 0u; row < bh; ++row) {
            DWORD *d = dst_base + (dy + row) * dst_pitch_px + dx;
            const DWORD *s = src_base + (sy + row) * src_pitch_px + sx;
            for (col = bw; col > 0u; --col) {
                d[col - 1u] = force_opaque ? opaque_xrgb(s[col - 1u]) : s[col - 1u];
            }
        }
    } else {
        for (row = 0u; row < bh; ++row) {
            DWORD *d = dst_base + (dy + row) * dst_pitch_px + dx;
            const DWORD *s = src_base + (sy + row) * src_pitch_px + sx;
            for (col = 0u; col < bw; ++col) {
                d[col] = force_opaque ? opaque_xrgb(s[col]) : s[col];
            }
        }
    }
}

static HRESULT execute_rect_copy(
    G9DDSurface7 *dst_surf,
    DWORD dx,
    DWORD dy,
    G9DDSurface7 *src_surf,
    DWORD sx,
    DWORD sy,
    DWORD bw,
    DWORD bh)
{
    if (bw == 0u || bh == 0u) {
        return DD_OK;
    }
    if ((dst_surf->caps.dwCaps | src_surf->caps.dwCaps) & DDSCAPS_ZBUFFER)
        return DDERR_NOZBUFFERHW;
    if (!surf_same_rgb_order(dst_surf, src_surf)) {
        return DDERR_NOCOLORCONVHW;
    }

    if (surf_is_active_offscreen_d3d(src_surf)) {
        if (src_surf->dd->active_d3d->in_scene != 0u) {
            return DDERR_SURFACEBUSY;
        }
        if (!sync_offscreen_d3d_readback(src_surf)) {
            return DDERR_GENERIC;
        }
    }

    if (dst_surf->is_primary) {
        if (primary_blocked_by_scene(dst_surf)) {
            return DDERR_SURFACEBUSY;
        }
        if (src_surf->is_primary && primary_blocked_by_scene(src_surf)) {
            return DDERR_SURFACEBUSY;
        }
        if (primary_owns_direct_gpu(dst_surf)) {
            if (primary_owns_direct_gpu(src_surf)) {
                /* Primary -> Primary: read source rect to temp RAM, then tiled g9_blit. */
                DWORD *tmp = (DWORD *)GlobalAlloc(GMEM_FIXED, bw * bh * (DWORD)sizeof(DWORD));
                int ok;
                if (tmp == NULL) {
                    return DDERR_OUTOFMEMORY;
                }
                if (!gpu_read_rect(src_surf, sx, sy, bw, bh, tmp, bw, 0u, 0u)) {
                    GlobalFree(tmp);
                    return DDERR_GENERIC;
                }
                ok = gpu_blit_tiled(dx, dy, bw, bh, tmp, bw);
                GlobalFree(tmp);
                if (!ok) {
                    return DDERR_GENERIC;
                }
            } else {
                /* Offscreen -> Primary: tiled g9_blit (backend forces opaque 0xFF). */
                const DWORD *base = src_surf->is_primary ? src_surf->staging : src_surf->pixels;
                const DWORD *src_tl = base + sy * src_surf->w + sx;
                if (!gpu_blit_tiled(dx, dy, bw, bh, src_tl, src_surf->w)) {
                    return DDERR_GENERIC;
                }
            }
            dst_surf->has_gpu_content = 1u;
            if (!present_primary(dst_surf)) {
                return DDERR_GENERIC;
            }
            return DD_OK;
        }
        if (primary_uses_staging(dst_surf)) {
            G9DirectDraw7 *dd = dst_surf->dd;
            if (primary_owns_direct_gpu(src_surf)) {
                if (!gpu_read_rect(src_surf, sx, sy, bw, bh,
                                   dst_surf->staging, dst_surf->w, dx, dy)) {
                    return DDERR_GENERIC;
                }
            } else {
                const DWORD *base = src_surf->is_primary ? src_surf->staging : src_surf->pixels;
                copy_ram_rect(dst_surf->staging, dst_surf->w, dx, dy,
                              base, src_surf->w, sx, sy, bw, bh, 1);
            }
            dst_surf->staging_valid = 1u;
            /* Fullscreen flip/blit of the active D3D7 target can present directly
             * via native G9R1 overlay without copying back through GDI. */
            if ((dd->coop_flags & (DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE)) ==
                (DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE) &&
                dd->active_d3d != NULL && dd->active_d3d->target == src_surf &&
                dd->active_d3d->in_scene == 0u &&
                dx == 0u && dy == 0u && sx == 0u && sy == 0u &&
                bw == dst_surf->w && bh == dst_surf->h &&
                bw == src_surf->w && bh == src_surf->h) {
                if (g9_present(NULL, 0, 0)) {
                    return DD_OK;
                }
            }
            if (!present_primary_staging(dst_surf)) {
                return DDERR_GENERIC;
            }
            return DD_OK;
        }
        return DDERR_SURFACEBUSY;
    }

    /* Destination is an offscreen / backbuffer / texture surface in RAM. */
    if (surf_is_active_offscreen_d3d(dst_surf) &&
        dst_surf->dd->active_d3d->in_scene != 0u) {
        return DDERR_SURFACEBUSY;
    }

    if (src_surf->is_primary) {
        if (primary_blocked_by_scene(src_surf)) {
            return DDERR_SURFACEBUSY;
        }
        if (primary_owns_direct_gpu(src_surf)) {
            if (!gpu_read_rect(src_surf, sx, sy, bw, bh,
                               dst_surf->pixels, dst_surf->w, dx, dy)) {
                return DDERR_GENERIC;
            }
        } else if (primary_uses_staging(src_surf)) {
            copy_ram_rect(dst_surf->pixels, dst_surf->w, dx, dy,
                          src_surf->staging, src_surf->w, sx, sy, bw, bh,
                          !surf_has_alpha(dst_surf));
        } else {
            return DDERR_SURFACEBUSY;
        }
    } else {
        int force_opaque = (!surf_has_alpha(dst_surf) || !surf_has_alpha(src_surf)) ? 1 : 0;
        copy_ram_rect(dst_surf->pixels, dst_surf->w, dx, dy,
                      src_surf->pixels, src_surf->w, sx, sy, bw, bh,
                      force_opaque);
    }

    if (surf_is_active_offscreen_d3d(dst_surf)) {
        const DWORD *dst_tl = dst_surf->pixels + dy * dst_surf->w + dx;
        if (!gpu_blit_tiled(dx, dy, bw, bh, dst_tl, dst_surf->w)) {
            return DDERR_GENERIC;
        }
    }
    return DD_OK;
}

/* =========================================================================
 * IDirectDrawClipper (9 vtable slots)
 * ========================================================================= */

static HRESULT STDMETHODCALLTYPE clip_QueryInterface(
    IDirectDrawClipper *This,
    REFIID riid,
    void **ppvObject)
{
    G9DDClipper *clip;

    if (ppvObject == NULL) {
        return E_POINTER;
    }
    *ppvObject = NULL;

    clip = clipper_from_iface(This);
    if (clip == NULL || riid == NULL) {
        return E_INVALIDARG;
    }

    if (guid_equal(riid, &g_iid_iunknown) || guid_equal(riid, &g_iid_idirectdrawclipper)) {
        atomic_add_u32(&clip->refcount, 1);
        *ppvObject = &clip->iface;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE clip_AddRef(IDirectDrawClipper *This) {
    G9DDClipper *clip = clipper_from_iface(This);
    if (clip == NULL) {
        return 0u;
    }
    return atomic_add_u32(&clip->refcount, 1);
}

static ULONG STDMETHODCALLTYPE clip_Release(IDirectDrawClipper *This) {
    G9DDClipper *clip = clipper_from_iface(This);
    ULONG remaining;

    if (clip == NULL) {
        return 0u;
    }
    remaining = atomic_add_u32(&clip->refcount, -1);
    if (remaining == 0u) {
        list_remove_clipper(clip);
        clip->magic = 0u;
        GlobalFree(clip);
    }
    return remaining;
}

static HRESULT STDMETHODCALLTYPE clip_GetClipList(
    IDirectDrawClipper *This,
    LPRECT lpRect,
    LPRGNDATA lpClipList,
    LPDWORD lpdwSize)
{
    G9DDClipper *clip = clipper_from_iface(This);
    (void)lpRect; (void)lpClipList; (void)lpdwSize;
    if (clip == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE clip_GetHWnd(IDirectDrawClipper *This, HWND *lphWnd) {
    G9DDClipper *clip = clipper_from_iface(This);
    if (clip == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lphWnd == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    *lphWnd = clip->hwnd;
    if (clip->hwnd == NULL) {
        return DDERR_NOHWND;
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE clip_Initialize(
    IDirectDrawClipper *This,
    LPDIRECTDRAW lpDD,
    DWORD dwFlags)
{
    G9DDClipper *clip = clipper_from_iface(This);
    (void)lpDD; (void)dwFlags;
    if (clip == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DDERR_ALREADYINITIALIZED;
}

static HRESULT STDMETHODCALLTYPE clip_IsClipListChanged(
    IDirectDrawClipper *This,
    WINBOOL *lpbChanged)
{
    G9DDClipper *clip = clipper_from_iface(This);
    if (clip == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpbChanged == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    *lpbChanged = FALSE;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE clip_SetClipList(
    IDirectDrawClipper *This,
    LPRGNDATA lpClipList,
    DWORD dwFlags)
{
    G9DDClipper *clip = clipper_from_iface(This);
    (void)lpClipList; (void)dwFlags;
    if (clip == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (clip->hwnd != NULL) {
        return DDERR_CLIPPERISUSINGHWND;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE clip_SetHWnd(
    IDirectDrawClipper *This,
    DWORD dwFlags,
    HWND hWnd)
{
    G9DDClipper *clip = clipper_from_iface(This);
    if (clip == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (dwFlags != 0u) {
        return DDERR_INVALIDPARAMS;
    }
    if (hWnd != NULL && !IsWindow(hWnd)) {
        return DDERR_INVALIDPARAMS;
    }
    clip->hwnd = hWnd;
    return DD_OK;
}

static const IDirectDrawClipperVtbl g_clip_vtbl = {
    clip_QueryInterface,
    clip_AddRef,
    clip_Release,
    clip_GetClipList,
    clip_GetHWnd,
    clip_Initialize,
    clip_IsClipListChanged,
    clip_SetClipList,
    clip_SetHWnd
};

static HRESULT create_clipper_obj(
    DWORD dwFlags,
    LPDIRECTDRAWCLIPPER *lplpDDClipper,
    IUnknown *pUnkOuter)
{
    G9DDClipper *clip;

    if (lplpDDClipper == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    *lplpDDClipper = NULL;

    if (pUnkOuter != NULL) {
        return CLASS_E_NOAGGREGATION;
    }
    if (dwFlags != 0u) {
        return DDERR_INVALIDPARAMS;
    }

    clip = (G9DDClipper *)GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, (DWORD)sizeof(G9DDClipper));
    if (clip == NULL) {
        return DDERR_OUTOFMEMORY;
    }
    clip->iface.lpVtbl = (IDirectDrawClipperVtbl *)&g_clip_vtbl;
    clip->magic = G9DD_MAGIC_CLIP;
    clip->refcount = 1;
    clip->hwnd = NULL;
    list_add_clipper(clip);

    *lplpDDClipper = &clip->iface;
    return DD_OK;
}

/* =========================================================================
 * IDirectDrawSurface7 (49 vtable slots)
 * ========================================================================= */

static HRESULT STDMETHODCALLTYPE surf_QueryInterface(
    IDirectDrawSurface7 *This,
    REFIID riid,
    void **ppvObject)
{
    G9DDSurface7 *surf;

    if (ppvObject == NULL) {
        return E_POINTER;
    }
    *ppvObject = NULL;

    surf = surface_from_iface(This);
    if (surf == NULL || riid == NULL) {
        return E_INVALIDARG;
    }
    if (guid_equal(riid, &surf_iid1)) {
        atomic_add_u32(&surf->refcount, 1);
        *ppvObject = &surf->v1;
        return S_OK;
    }
    if (guid_equal(riid, &surf_iid2)) {
        atomic_add_u32(&surf->refcount, 1);
        *ppvObject = &surf->v2;
        return S_OK;
    }
    if (guid_equal(riid, &surf_iid3)) {
        atomic_add_u32(&surf->refcount, 1);
        *ppvObject = &surf->v3;
        return S_OK;
    }
    if (guid_equal(riid, &surf_iid4)) {
        atomic_add_u32(&surf->refcount, 1);
        *ppvObject = &surf->v4;
        return S_OK;
    }
    if (guid_equal(riid, &g_iid_iunknown) || guid_equal(riid, &g_iid_idirectdrawsurface7)) {
        atomic_add_u32(&surf->refcount, 1);
        *ppvObject = &surf->iface;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE surf_AddRef(IDirectDrawSurface7 *This) {
    G9DDSurface7 *surf = surface_from_iface(This);
    if (surf == NULL) {
        return 0u;
    }
    return atomic_add_u32(&surf->refcount, 1);
}

static void close_texture_dc(G9DDSurface7 *surf)
{
    if (surf->texture_dc) {
        if (surf->old_bitmap) SelectObject(surf->texture_dc, surf->old_bitmap);
        DeleteDC(surf->texture_dc);
    }
    if (surf->bitmap) DeleteObject(surf->bitmap);
    surf->texture_dc = NULL;
    surf->bitmap = NULL;
    surf->old_bitmap = NULL;
    surf->dib = NULL;
}

static ULONG STDMETHODCALLTYPE surf_Release(IDirectDrawSurface7 *This) {
    G9DDSurface7 *surf = surface_from_iface(This);
    ULONG remaining;

    if (surf == NULL) {
        return 0u;
    }
    remaining = atomic_add_u32(&surf->refcount, -1);
    if (remaining == 0u) {
        G9DirectDraw7 *dd = surf->dd;
        G9DDClipper *clip = surf->clipper;
        G9DDSurface7 *bb = surf->backbuffer;

        list_remove_surface(surf);
        close_texture_dc(surf);
        if (surf->packed) GlobalFree(surf->packed);
        if (surf->depth) {
            surf->depth->depth_target = NULL;
            IDirectDrawSurface7_Release(&surf->depth->iface);
            surf->depth = NULL;
        }
        surf->locked = 0u;
        surf->clipper = NULL;
        surf->backbuffer = NULL;

        if (clip != NULL) {
            IDirectDrawClipper_Release(&clip->iface);
        }
        if (bb != NULL) {
            IDirectDrawSurface7_Release(&bb->iface);
        }
        if (surf->is_primary) {
            if (dd->primary == surf) {
                dd->primary = NULL;
            }
            if (dd->gpu_owner == G9DD_GPU_PRIMARY) {
                g9_end();
                dd->gpu_owner = G9DD_GPU_NONE;
                if (g_gpu_dd == dd) {
                    g_gpu_dd = NULL;
                }
            }
            if (surf->staging != NULL) {
                GlobalFree(surf->staging);
                surf->staging = NULL;
            }
        } else if (surf->pixels != NULL) {
            GlobalFree(surf->pixels);
            surf->pixels = NULL;
        }

        surf->magic = 0u;
        GlobalFree(surf);

        if (dd != NULL) {
            IDirectDraw7_Release(&dd->iface);
        }
    }
    return remaining;
}

static HRESULT STDMETHODCALLTYPE surf_AddAttachedSurface(
    IDirectDrawSurface7 *This,
    LPDIRECTDRAWSURFACE7 lpDDSAttachedSurface)
{
    G9DDSurface7 *rt = surface_from_iface(This);
    G9DDSurface7 *z = surface_from_iface(lpDDSAttachedSurface);
    if (!rt) return DDERR_INVALIDOBJECT;
    if (!z) return DDERR_INVALIDPARAMS;
    if (!(z->caps.dwCaps & DDSCAPS_ZBUFFER)) return DDERR_UNSUPPORTED;
    if (rt->dd != z->dd || !(rt->caps.dwCaps & DDSCAPS_3DDEVICE) ||
        rt->w != z->w || rt->h != z->h)
        return DDERR_CANNOTATTACHSURFACE;
    if (rt->depth || z->depth_target) return DDERR_SURFACEALREADYATTACHED;
    /* The DX7 framework creates the device first, then attaches D16
     * and reselects this target. The device already owns its Z plane. */
    if (rt->locked || (rt->dd->active_d3d && rt->dd->active_d3d->target == rt &&
                       rt->dd->active_d3d->in_scene))
        return DDERR_SURFACEBUSY;
    IDirectDrawSurface7_AddRef(&z->iface);
    z->depth_target = rt;
    rt->depth = z;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_AddOverlayDirtyRect(
    IDirectDrawSurface7 *This,
    LPRECT lpRect)
{
    (void)This; (void)lpRect;
    return DDERR_NOTAOVERLAYSURFACE;
}

static HRESULT STDMETHODCALLTYPE surf_Blt(
    IDirectDrawSurface7 *This,
    LPRECT lpDestRect,
    LPDIRECTDRAWSURFACE7 lpDDSrcSurface,
    LPRECT lpSrcRect,
    DWORD dwFlags,
    LPDDBLTFX lpDDBltFx)
{
    const DWORD sync_flags = (DWORD)(DDBLT_WAIT | DDBLT_DONOTWAIT | DDBLT_ASYNC);
    const DWORD ckey_flags = (DWORD)(DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE |
                                     DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE);
    const DWORD alpha_flags = (DWORD)(DDBLT_ALPHADEST | DDBLT_ALPHADESTCONSTOVERRIDE |
                                      DDBLT_ALPHADESTNEG | DDBLT_ALPHADESTSURFACEOVERRIDE |
                                      DDBLT_ALPHAEDGEBLEND | DDBLT_ALPHASRC |
                                      DDBLT_ALPHASRCCONSTOVERRIDE | DDBLT_ALPHASRCNEG |
                                      DDBLT_ALPHASRCSURFACEOVERRIDE);
    const DWORD z_flags = (DWORD)(DDBLT_ZBUFFER | DDBLT_ZBUFFERDESTCONSTOVERRIDE |
                                  DDBLT_ZBUFFERDESTOVERRIDE | DDBLT_ZBUFFERSRCCONSTOVERRIDE |
                                  DDBLT_ZBUFFERSRCOVERRIDE | DDBLT_DEPTHFILL);
    G9DDSurface7 *dst_surf = surface_from_iface(This);
    RECT dst;
    int has_hwnd_clip;

    if (dst_surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (dst_surf->locked != 0u) {
        return DDERR_SURFACEBUSY;
    }

    if (dst_surf->caps.dwCaps & DDSCAPS_ZBUFFER) return DDERR_NOZBUFFERHW;
    if ((dwFlags & ckey_flags) != 0u) {
        return DDERR_NOCOLORKEYHW;
    }
    if ((dwFlags & alpha_flags) != 0u) {
        return DDERR_NOALPHAHW;
    }
    if ((dwFlags & z_flags) != 0u) {
        return DDERR_NOZBUFFERHW;
    }
    if ((dwFlags & (DDBLT_DDFX | DDBLT_DDROPS | DDBLT_ROTATIONANGLE)) != 0u) {
        return DDERR_UNSUPPORTED;
    }

    has_hwnd_clip = (dst_surf->is_primary &&
                     dst_surf->clipper != NULL &&
                     dst_surf->clipper->hwnd != NULL &&
                     IsWindow(dst_surf->clipper->hwnd));

    /* Mode 1: Solid color fill (DDBLT_COLORFILL). */
    if ((dwFlags & DDBLT_COLORFILL) != 0u) {
        DWORD allowed = sync_flags | DDBLT_COLORFILL;
        DWORD fill_color;
        DWORD dx, dy, bw, bh;

        if ((dwFlags & ~allowed) != 0u) {
            return DDERR_UNSUPPORTED;
        }
        if (lpDDBltFx == NULL || lpDDBltFx->dwSize != (DWORD)sizeof(DDBLTFX)) {
            return DDERR_INVALIDPARAMS;
        }

        if (lpDestRect == NULL) {
            dst.left = 0;
            dst.top = 0;
            dst.right = (LONG)dst_surf->w;
            dst.bottom = (LONG)dst_surf->h;
        } else {
            if (lpDestRect->left >= lpDestRect->right ||
                lpDestRect->top >= lpDestRect->bottom) {
                return DDERR_INVALIDRECT;
            }
            dst.left = lpDestRect->left;
            dst.top = lpDestRect->top;
            dst.right = lpDestRect->right;
            dst.bottom = lpDestRect->bottom;
            if (has_hwnd_clip) {
                POINT org;
                org.x = 0;
                org.y = 0;
                ClientToScreen(dst_surf->clipper->hwnd, &org);
                /* Disjointness check avoids signed overflow on extreme coords. */
                if (dst.right <= org.x || dst.bottom <= org.y ||
                    dst.left >= org.x + (LONG)dst_surf->w ||
                    dst.top >= org.y + (LONG)dst_surf->h) {
                    return DD_OK;
                }
                dst.left = (dst.left < org.x) ? 0 : (dst.left - org.x);
                dst.top = (dst.top < org.y) ? 0 : (dst.top - org.y);
                dst.right = (dst.right > org.x + (LONG)dst_surf->w)
                    ? (LONG)dst_surf->w : (dst.right - org.x);
                dst.bottom = (dst.bottom > org.y + (LONG)dst_surf->h)
                    ? (LONG)dst_surf->h : (dst.bottom - org.y);
                if (dst.left >= dst.right || dst.top >= dst.bottom) {
                    return DD_OK;
                }
            } else if (!valid_rect_in_bounds(&dst, dst_surf->w, dst_surf->h)) {
                return DDERR_INVALIDRECT;
            }
        }

        fill_color = surf_has_alpha(dst_surf)
            ? lpDDBltFx->dwFillColor : opaque_xrgb(lpDDBltFx->dwFillColor);
        if (g9_is565(&dst_surf->pf)) fill_color = g9_unpack565(fill_color);
        dx = (DWORD)dst.left;
        dy = (DWORD)dst.top;
        bw = (DWORD)(dst.right - dst.left);
        bh = (DWORD)(dst.bottom - dst.top);

        if (dst_surf->is_primary) {
            if (primary_blocked_by_scene(dst_surf)) {
                return DDERR_SURFACEBUSY;
            }
            if (primary_owns_direct_gpu(dst_surf)) {
                if (!gpu_fill_rect(dx, dy, bw, bh, fill_color)) {
                    return DDERR_GENERIC;
                }
                dst_surf->has_gpu_content = 1u;
                if (!present_primary(dst_surf)) {
                    return DDERR_GENERIC;
                }
            } else if (primary_uses_staging(dst_surf)) {
                DWORD row, col;
                for (row = 0u; row < bh; ++row) {
                    DWORD *line = dst_surf->staging + (dy + row) * dst_surf->w + dx;
                    for (col = 0u; col < bw; ++col) {
                        line[col] = fill_color;
                    }
                }
                dst_surf->staging_valid = 1u;
                if (!present_primary_staging(dst_surf)) {
                    return DDERR_GENERIC;
                }
            } else {
                return DDERR_SURFACEBUSY;
            }
        } else {
            DWORD row, col;
            if (surf_is_active_offscreen_d3d(dst_surf) &&
                dst_surf->dd->active_d3d->in_scene != 0u) {
                return DDERR_SURFACEBUSY;
            }
            for (row = 0u; row < bh; ++row) {
                DWORD *line = dst_surf->pixels + (dy + row) * dst_surf->w + dx;
                for (col = 0u; col < bw; ++col) {
                    line[col] = fill_color;
                }
            }
            if (surf_is_active_offscreen_d3d(dst_surf)) {
                if (!gpu_fill_rect(dx, dy, bw, bh, fill_color)) {
                    return DDERR_GENERIC;
                }
            }
        }
        return DD_OK;
    }

    /* Mode 2: 1:1 rectangle copy (standard copy or DDBLT_ROP with SRCCOPY). */
    {
        DWORD allowed = sync_flags | DDBLT_ROP;
        G9DDSurface7 *src_surf;
        RECT src;
        DWORD src_w, src_h, dst_w, dst_h;

        if ((dwFlags & ~allowed) != 0u) {
            return DDERR_UNSUPPORTED;
        }
        if ((dwFlags & DDBLT_ROP) != 0u) {
            if (lpDDBltFx == NULL || lpDDBltFx->dwSize != (DWORD)sizeof(DDBLTFX)) {
                return DDERR_INVALIDPARAMS;
            }
            if (lpDDBltFx->dwROP != SRCCOPY) {
                return DDERR_NORASTEROPHW;
            }
        }

        src_surf = surface_from_iface(lpDDSrcSurface);
        if (src_surf == NULL) {
            return DDERR_INVALIDPARAMS;
        }
        if (src_surf->locked != 0u) {
            return DDERR_SURFACEBUSY;
        }

        if (lpSrcRect == NULL) {
            src.left = 0;
            src.top = 0;
            src.right = (LONG)src_surf->w;
            src.bottom = (LONG)src_surf->h;
        } else {
            src.left = lpSrcRect->left;
            src.top = lpSrcRect->top;
            src.right = lpSrcRect->right;
            src.bottom = lpSrcRect->bottom;
            if (!valid_rect_in_bounds(&src, src_surf->w, src_surf->h)) {
                return DDERR_INVALIDRECT;
            }
        }

        if (lpDestRect == NULL) {
            dst.left = 0;
            dst.top = 0;
            dst.right = (LONG)dst_surf->w;
            dst.bottom = (LONG)dst_surf->h;
        } else {
            if (lpDestRect->left >= lpDestRect->right ||
                lpDestRect->top >= lpDestRect->bottom) {
                return DDERR_INVALIDRECT;
            }
            dst.left = lpDestRect->left;
            dst.top = lpDestRect->top;
            dst.right = lpDestRect->right;
            dst.bottom = lpDestRect->bottom;
        }

        src_w = (DWORD)src.right - (DWORD)src.left;
        src_h = (DWORD)src.bottom - (DWORD)src.top;
        dst_w = (DWORD)dst.right - (DWORD)dst.left;
        dst_h = (DWORD)dst.bottom - (DWORD)dst.top;
        if (dst_w != src_w || dst_h != src_h) {
            return DDERR_NOSTRETCHHW;
        }

        if (lpDestRect != NULL && has_hwnd_clip) {
            POINT org;
            org.x = 0;
            org.y = 0;
            ClientToScreen(dst_surf->clipper->hwnd, &org);
            if (dst.right <= org.x || dst.bottom <= org.y ||
                dst.left >= org.x + (LONG)dst_surf->w ||
                dst.top >= org.y + (LONG)dst_surf->h) {
                return DD_OK;
            }
            if (dst.left < org.x) {
                src.left += (LONG)((DWORD)org.x - (DWORD)dst.left);
                dst.left = 0;
            } else {
                dst.left -= org.x;
            }
            if (dst.top < org.y) {
                src.top += (LONG)((DWORD)org.y - (DWORD)dst.top);
                dst.top = 0;
            } else {
                dst.top -= org.y;
            }
            if (dst.right > org.x + (LONG)dst_surf->w) {
                src.right -= (LONG)((DWORD)dst.right - (DWORD)(org.x + (LONG)dst_surf->w));
                dst.right = (LONG)dst_surf->w;
            } else {
                dst.right -= org.x;
            }
            if (dst.bottom > org.y + (LONG)dst_surf->h) {
                src.bottom -= (LONG)((DWORD)dst.bottom - (DWORD)(org.y + (LONG)dst_surf->h));
                dst.bottom = (LONG)dst_surf->h;
            } else {
                dst.bottom -= org.y;
            }
            if (dst.left >= dst.right || dst.top >= dst.bottom) {
                return DD_OK;
            }
        } else if (!valid_rect_in_bounds(&dst, dst_surf->w, dst_surf->h)) {
            return DDERR_INVALIDRECT;
        }

        return execute_rect_copy(
            dst_surf, (DWORD)dst.left, (DWORD)dst.top,
            src_surf, (DWORD)src.left, (DWORD)src.top,
            (DWORD)(dst.right - dst.left), (DWORD)(dst.bottom - dst.top));
    }
}

static HRESULT STDMETHODCALLTYPE surf_BltBatch(
    IDirectDrawSurface7 *This,
    LPDDBLTBATCH lpDDBltBatch,
    DWORD dwCount,
    DWORD dwFlags)
{
    (void)This; (void)lpDDBltBatch; (void)dwCount; (void)dwFlags;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_BltFast(
    IDirectDrawSurface7 *This,
    DWORD dwX,
    DWORD dwY,
    LPDIRECTDRAWSURFACE7 lpDDSrcSurface,
    LPRECT lpSrcRect,
    DWORD dwTrans)
{
    G9DDSurface7 *dst_surf = surface_from_iface(This);
    G9DDSurface7 *src_surf;
    RECT src;
    DWORD bw, bh;
    DWORD mode;

    if (dst_surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (dst_surf->locked != 0u) {
        return DDERR_SURFACEBUSY;
    }
    if (dst_surf->clipper != NULL) {
        return DDERR_BLTFASTCANTCLIP;
    }

    if ((dwTrans & (DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY)) != 0u) {
        return DDERR_NOCOLORKEYHW;
    }
    mode = dwTrans & ~(DWORD)(DDBLTFAST_WAIT | DDBLTFAST_DONOTWAIT);
    if (mode != DDBLTFAST_NOCOLORKEY) {
        return DDERR_INVALIDPARAMS;
    }

    src_surf = surface_from_iface(lpDDSrcSurface);
    if (src_surf == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (src_surf->locked != 0u) {
        return DDERR_SURFACEBUSY;
    }

    if (lpSrcRect == NULL) {
        src.left = 0;
        src.top = 0;
        src.right = (LONG)src_surf->w;
        src.bottom = (LONG)src_surf->h;
    } else {
        src.left = lpSrcRect->left;
        src.top = lpSrcRect->top;
        src.right = lpSrcRect->right;
        src.bottom = lpSrcRect->bottom;
        if (!valid_rect_in_bounds(&src, src_surf->w, src_surf->h)) {
            return DDERR_INVALIDRECT;
        }
    }

    bw = (DWORD)(src.right - src.left);
    bh = (DWORD)(src.bottom - src.top);
    if (dwX > dst_surf->w || dwY > dst_surf->h ||
        bw > dst_surf->w - dwX || bh > dst_surf->h - dwY) {
        return DDERR_INVALIDRECT;
    }

    return execute_rect_copy(dst_surf, dwX, dwY,
                             src_surf, (DWORD)src.left, (DWORD)src.top,
                             bw, bh);
}

static HRESULT STDMETHODCALLTYPE surf_DeleteAttachedSurface(
    IDirectDrawSurface7 *This,
    DWORD dwFlags,
    LPDIRECTDRAWSURFACE7 lpDDSAttachedSurface)
{
    G9DDSurface7 *rt = surface_from_iface(This);
    G9DDSurface7 *z = surface_from_iface(lpDDSAttachedSurface);
    if (!rt) return DDERR_INVALIDOBJECT;
    if (!z || dwFlags) return DDERR_INVALIDPARAMS;
    if (rt->depth != z) return DDERR_SURFACENOTATTACHED;
    if (rt->locked || (rt->dd->active_d3d && rt->dd->active_d3d->target == rt))
        return DDERR_SURFACEBUSY;
    rt->depth = NULL;
    z->depth_target = NULL;
    IDirectDrawSurface7_Release(&z->iface);
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_EnumAttachedSurfaces(
    IDirectDrawSurface7 *This,
    LPVOID lpContext,
    LPDDENUMSURFACESCALLBACK7 lpEnumSurfacesCallback)
{
    (void)This; (void)lpContext; (void)lpEnumSurfacesCallback;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_EnumOverlayZOrders(
    IDirectDrawSurface7 *This,
    DWORD dwFlags,
    LPVOID lpContext,
    LPDDENUMSURFACESCALLBACK7 lpfnCallback)
{
    (void)This; (void)dwFlags; (void)lpContext; (void)lpfnCallback;
    return DDERR_NOTAOVERLAYSURFACE;
}

static HRESULT STDMETHODCALLTYPE surf_Flip(
    IDirectDrawSurface7 *This,
    LPDIRECTDRAWSURFACE7 lpDDSurfaceTargetOverride,
    DWORD dwFlags)
{
    const DWORD allowed = (DWORD)(DDFLIP_WAIT | DDFLIP_NOVSYNC | DDFLIP_DONOTWAIT |
                                  DDFLIP_INTERVAL2 | DDFLIP_INTERVAL3 | DDFLIP_INTERVAL4);
    G9DDSurface7 *surf = surface_from_iface(This);

    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (!surf->is_primary || surf->backbuffer == NULL) {
        return DDERR_NOTFLIPPABLE;
    }
    if ((dwFlags & (DDFLIP_EVEN | DDFLIP_ODD | DDFLIP_STEREO)) != 0u) {
        return DDERR_UNSUPPORTED;
    }
    if ((dwFlags & ~allowed) != 0u) {
        return DDERR_INVALIDPARAMS;
    }
    if (lpDDSurfaceTargetOverride != NULL &&
        lpDDSurfaceTargetOverride != &surf->backbuffer->iface) {
        return DDERR_INVALIDPARAMS;
    }
    if (surf->locked != 0u || surf->backbuffer->locked != 0u) {
        return DDERR_SURFACEBUSY;
    }
    return execute_rect_copy(surf, 0u, 0u, surf->backbuffer, 0u, 0u, surf->w, surf->h);
}

static HRESULT STDMETHODCALLTYPE surf_GetAttachedSurface(
    IDirectDrawSurface7 *This,
    LPDDSCAPS2 lpDDSCaps,
    LPDIRECTDRAWSURFACE7 *lplpDDAttachedSurface)
{
    G9DDSurface7 *surf = surface_from_iface(This);

    if (lplpDDAttachedSurface != NULL) {
        *lplpDDAttachedSurface = NULL;
    }
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpDDSCaps == NULL || lplpDDAttachedSurface == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    G9DDSurface7 *attached = (lpDDSCaps->dwCaps & DDSCAPS_ZBUFFER)
                                ? surf->depth : surf->backbuffer;
    if (attached && lpDDSCaps->dwCaps != 0u &&
        !lpDDSCaps->dwCaps2 && !lpDDSCaps->dwCaps3 && !lpDDSCaps->dwCaps4 &&
        (attached->caps.dwCaps & lpDDSCaps->dwCaps) == lpDDSCaps->dwCaps) {
        IDirectDrawSurface7_AddRef(&attached->iface);
        *lplpDDAttachedSurface = &attached->iface;
        return DD_OK;
    }
    return DDERR_NOTFOUND;
}

static HRESULT STDMETHODCALLTYPE surf_GetBltStatus(
    IDirectDrawSurface7 *This,
    DWORD dwFlags)
{
    G9DDSurface7 *surf = surface_from_iface(This);
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (dwFlags != DDGBS_CANBLT && dwFlags != DDGBS_ISBLTDONE) {
        return DDERR_INVALIDPARAMS;
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_GetCaps(
    IDirectDrawSurface7 *This,
    LPDDSCAPS2 lpDDSCaps)
{
    G9DDSurface7 *surf = surface_from_iface(This);
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpDDSCaps == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    copy_bytes(lpDDSCaps, &surf->caps, (DWORD)sizeof(DDSCAPS2));
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_GetClipper(
    IDirectDrawSurface7 *This,
    LPDIRECTDRAWCLIPPER *lplpDDClipper)
{
    G9DDSurface7 *surf = surface_from_iface(This);
    if (lplpDDClipper != NULL) {
        *lplpDDClipper = NULL;
    }
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lplpDDClipper == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (surf->clipper == NULL) {
        return DDERR_NOCLIPPERATTACHED;
    }
    atomic_add_u32(&surf->clipper->refcount, 1);
    *lplpDDClipper = &surf->clipper->iface;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_GetColorKey(
    IDirectDrawSurface7 *This,
    DWORD dwFlags,
    LPDDCOLORKEY lpDDColorKey)
{
    (void)This; (void)dwFlags; (void)lpDDColorKey;
    return DDERR_NOCOLORKEY;
}

static HRESULT STDMETHODCALLTYPE surf_GetDC(IDirectDrawSurface7 *This, HDC *lphDC) {
    G9DDSurface7 *surf = surface_from_iface(This);
    BITMAPINFO bi;
    if (!surf) return DDERR_INVALIDOBJECT;
    if (!lphDC) return DDERR_INVALIDPARAMS;
    *lphDC = NULL;
    if (surf->locked) return DDERR_SURFACEBUSY;
    if (!(surf->caps.dwCaps & DDSCAPS_TEXTURE) || !surf->pixels ||
        (!g9_is565(&surf->pf) && surf->pf.dwRBitMask != 0xff0000u))
        return DDERR_UNSUPPORTED;
    zero_bytes(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)surf->w;
    bi.bmiHeader.biHeight = -(LONG)surf->h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    surf->texture_dc = CreateCompatibleDC(NULL);
    if (surf->texture_dc)
        surf->bitmap = CreateDIBSection(surf->texture_dc,&bi,DIB_RGB_COLORS,
                                        (void **)&surf->dib,NULL,0);
    if (surf->bitmap && surf->dib)
        surf->old_bitmap = SelectObject(surf->texture_dc,surf->bitmap);
    if (!surf->old_bitmap || surf->old_bitmap == HGDI_ERROR) {
        surf->old_bitmap = NULL;
        close_texture_dc(surf);
        return DDERR_CANTCREATEDC;
    }
    copy_bytes(surf->dib, surf->pixels, surf->w*surf->h*4u);
    surf->locked = 1u;
    *lphDC = surf->texture_dc;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_GetFlipStatus(
    IDirectDrawSurface7 *This,
    DWORD dwFlags)
{
    G9DDSurface7 *surf = surface_from_iface(This);
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (dwFlags != DDGFS_CANFLIP && dwFlags != DDGFS_ISFLIPDONE) {
        return DDERR_INVALIDPARAMS;
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_GetOverlayPosition(
    IDirectDrawSurface7 *This,
    LPLONG lplX,
    LPLONG lplY)
{
    (void)This; (void)lplX; (void)lplY;
    return DDERR_NOTAOVERLAYSURFACE;
}

static HRESULT STDMETHODCALLTYPE surf_GetPalette(
    IDirectDrawSurface7 *This,
    LPDIRECTDRAWPALETTE *lplpDDPalette)
{
    (void)This;
    if (lplpDDPalette != NULL) {
        *lplpDDPalette = NULL;
    }
    return DDERR_NOPALETTEATTACHED;
}

static HRESULT STDMETHODCALLTYPE surf_GetPixelFormat(
    IDirectDrawSurface7 *This,
    LPDDPIXELFORMAT lpDDPixelFormat)
{
    G9DDSurface7 *surf = surface_from_iface(This);
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpDDPixelFormat == NULL || lpDDPixelFormat->dwSize != (DWORD)sizeof(DDPIXELFORMAT)) {
        return DDERR_INVALIDPARAMS;
    }
    copy_bytes(lpDDPixelFormat, &surf->pf, (DWORD)sizeof(DDPIXELFORMAT));
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_GetSurfaceDesc(
    IDirectDrawSurface7 *This,
    LPDDSURFACEDESC2 lpDDSurfaceDesc)
{
    G9DDSurface7 *surf = surface_from_iface(This);
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpDDSurfaceDesc == NULL || lpDDSurfaceDesc->dwSize != (DWORD)sizeof(DDSURFACEDESC2)) {
        return DDERR_INVALIDPARAMS;
    }
    fill_surface_desc(surf, lpDDSurfaceDesc);
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_Initialize(
    IDirectDrawSurface7 *This,
    LPDIRECTDRAW lpDD,
    LPDDSURFACEDESC2 lpDDSurfaceDesc)
{
    (void)This; (void)lpDD; (void)lpDDSurfaceDesc;
    return DDERR_ALREADYINITIALIZED;
}

static HRESULT STDMETHODCALLTYPE surf_IsLost(IDirectDrawSurface7 *This) {
    G9DDSurface7 *surf = surface_from_iface(This);
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_Lock(
    IDirectDrawSurface7 *This,
    LPRECT lpDestRect,
    LPDDSURFACEDESC2 lpDDSurfaceDesc,
    DWORD dwFlags,
    HANDLE hEvent)
{
    const DWORD allowed = (DWORD)(DDLOCK_WAIT | DDLOCK_READONLY | DDLOCK_WRITEONLY |
                                  DDLOCK_NOSYSLOCK | DDLOCK_NOOVERWRITE |
                                  DDLOCK_DISCARDCONTENTS | DDLOCK_DONOTWAIT |
                                  DDLOCK_NODIRTYUPDATE);
    G9DDSurface7 *surf = surface_from_iface(This);
    RECT r;
    DWORD *base;

    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpDDSurfaceDesc == NULL || lpDDSurfaceDesc->dwSize != (DWORD)sizeof(DDSURFACEDESC2)) {
        return DDERR_INVALIDPARAMS;
    }
    if (surf->caps.dwCaps & DDSCAPS_ZBUFFER) return DDERR_CANTLOCKSURFACE;
    if (hEvent != NULL || (dwFlags & DDLOCK_EVENT) != 0u) {
        return DDERR_UNSUPPORTED;
    }
    if ((dwFlags & ~allowed) != 0u) {
        return DDERR_INVALIDPARAMS;
    }
    if ((dwFlags & DDLOCK_READONLY) != 0u && (dwFlags & DDLOCK_WRITEONLY) != 0u) {
        return DDERR_INVALIDPARAMS;
    }
    if (surf->locked != 0u) {
        return DDERR_SURFACEBUSY;
    }

    if (lpDestRect == NULL) {
        r.left = 0;
        r.top = 0;
        r.right = (LONG)surf->w;
        r.bottom = (LONG)surf->h;
    } else {
        r.left = lpDestRect->left;
        r.top = lpDestRect->top;
        r.right = lpDestRect->right;
        r.bottom = lpDestRect->bottom;
        if (!valid_rect_in_bounds(&r, surf->w, surf->h)) {
            return DDERR_INVALIDRECT;
        }
    }

    if (surf->is_primary) {
        if (primary_blocked_by_scene(surf)) {
            return DDERR_SURFACEBUSY;
        }
        if (primary_owns_direct_gpu(surf)) {
            if ((dwFlags & (DDLOCK_WRITEONLY | DDLOCK_DISCARDCONTENTS)) == 0u) {
                DWORD sx = (DWORD)r.left;
                DWORD sy = (DWORD)r.top;
                DWORD bw = (DWORD)(r.right - r.left);
                DWORD bh = (DWORD)(r.bottom - r.top);
                if (!gpu_read_rect(surf, sx, sy, bw, bh,
                                   surf->staging, surf->w, sx, sy)) {
                    return DDERR_GENERIC;
                }
            }
            base = surf->staging;
        } else if (primary_uses_staging(surf)) {
            base = surf->staging;
        } else {
            return DDERR_SURFACEBUSY;
        }
    } else {
        G9DirectDraw7 *dd = surf->dd;
        if (surf_is_active_offscreen_d3d(surf)) {
            if (dd->active_d3d->in_scene != 0u) {
                return DDERR_SURFACEBUSY;
            }
            if (dd->active_d3d->dirty_readback != 0u &&
                (dwFlags & (DDLOCK_WRITEONLY | DDLOCK_DISCARDCONTENTS)) == 0u &&
                dd->fn_d3d_read != NULL) {
                DWORD sx = (DWORD)r.left;
                DWORD sy = (DWORD)r.top;
                DWORD bw = (DWORD)(r.right - r.left);
                DWORD bh = (DWORD)(r.bottom - r.top);
                DWORD row, col;
                for (row = 0u; row < bh; ++row) {
                    DWORD *dst_row = surf->pixels + (sy + row) * surf->w + sx;
                    for (col = 0u; col < bw; ++col) {
                        D3DCOLOR c = 0u;
                        if (FAILED(dd->fn_d3d_read(dd->active_d3d->inner,
                                                   sx + col, sy + row, &c))) {
                            return DDERR_GENERIC;
                        }
                        dst_row[col] = (DWORD)c;
                    }
                }
                if (sx == 0u && sy == 0u && bw == surf->w && bh == surf->h) {
                    dd->active_d3d->dirty_readback = 0u;
                }
            }
        }
        base = surf->pixels;
    }

    fill_surface_desc(surf, lpDDSurfaceDesc);
    lpDDSurfaceDesc->dwFlags |= DDSD_LPSURFACE;
    lpDDSurfaceDesc->lpSurface = (LPVOID)(base + (DWORD)r.top * surf->w + (DWORD)r.left);

    if (g9_is565(&surf->pf)) {
        DWORD stride=(DWORD)lpDDSurfaceDesc->lPitch/2u;
        if (!surf->packed)
            surf->packed = GlobalAlloc(GMEM_FIXED|GMEM_ZEROINIT, stride*surf->h*2u);
        if (!surf->packed) return DDERR_OUTOFMEMORY;
        for (LONG y=r.top; y<r.bottom; ++y)
            for (LONG x=r.left; x<r.right; ++x) {
                DWORD c=base[(DWORD)y*surf->w+(DWORD)x];
                surf->packed[(DWORD)y*stride+(DWORD)x] =
                    (WORD)(((c>>8)&0xf800u)|((c>>5)&0x7e0u)|((c>>3)&31u));
            }
        lpDDSurfaceDesc->lpSurface = surf->packed+(DWORD)r.top*stride+(DWORD)r.left;
    }
    surf->lock_ptr = lpDDSurfaceDesc->lpSurface;
    surf->locked = 1u;
    surf->lock_rect = r;
    surf->lock_flags = dwFlags;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_ReleaseDC(IDirectDrawSurface7 *This, HDC hDC) {
    G9DDSurface7 *surf = surface_from_iface(This);
    if (!surf) return DDERR_INVALIDOBJECT;
    if (!hDC || hDC != surf->texture_dc) return DDERR_NODC;
    GdiFlush();
    for (DWORD i=0; i<surf->w*surf->h; ++i)
        surf->pixels[i] = (surf->dib[i]&0xffffffu) |
            (surf_has_alpha(surf) ? (surf->pixels[i]&0xff000000u) : 0xff000000u);
    close_texture_dc(surf);
    surf->locked = 0u;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_Restore(IDirectDrawSurface7 *This) {
    G9DDSurface7 *surf = surface_from_iface(This);
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_SetClipper(
    IDirectDrawSurface7 *This,
    LPDIRECTDRAWCLIPPER lpDDClipper)
{
    G9DDSurface7 *surf = surface_from_iface(This);
    G9DDClipper *new_clip = NULL;
    G9DDClipper *old_clip;

    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpDDClipper != NULL) {
        new_clip = clipper_from_iface(lpDDClipper);
        if (new_clip == NULL) {
            return DDERR_INVALIDPARAMS;
        }
        atomic_add_u32(&new_clip->refcount, 1);
    }

    old_clip = surf->clipper;
    surf->clipper = new_clip;
    if (old_clip != NULL) {
        IDirectDrawClipper_Release(&old_clip->iface);
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_SetColorKey(
    IDirectDrawSurface7 *This,
    DWORD dwFlags,
    LPDDCOLORKEY lpDDColorKey)
{
    (void)This; (void)dwFlags; (void)lpDDColorKey;
    return DDERR_NOCOLORKEYHW;
}

static HRESULT STDMETHODCALLTYPE surf_SetOverlayPosition(
    IDirectDrawSurface7 *This,
    LONG lX,
    LONG lY)
{
    (void)This; (void)lX; (void)lY;
    return DDERR_NOTAOVERLAYSURFACE;
}

static HRESULT STDMETHODCALLTYPE surf_SetPalette(
    IDirectDrawSurface7 *This,
    LPDIRECTDRAWPALETTE lpDDPalette)
{
    (void)This; (void)lpDDPalette;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_Unlock(
    IDirectDrawSurface7 *This,
    LPRECT lpRect)
{
    G9DDSurface7 *surf = surface_from_iface(This);
    RECT r;
    DWORD flags;

    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (surf->locked == 0u || surf->texture_dc) {
        return DDERR_NOTLOCKED;
    }
    if (lpRect != NULL && !valid_rect_in_bounds(lpRect, surf->w, surf->h)) {
        return DDERR_INVALIDRECT;
    }

    r = surf->lock_rect;
    flags = surf->lock_flags;
    surf->locked = 0u;
    surf->lock_ptr = NULL;
    if (g9_is565(&surf->pf) && !(flags & DDLOCK_READONLY)) {
        DWORD stride=(surf->w+1u)&~1u;
        for (LONG y=r.top; y<r.bottom; ++y)
            for (LONG x=r.left; x<r.right; ++x)
                surf->pixels[(DWORD)y*surf->w+(DWORD)x] =
                    g9_unpack565(surf->packed[(DWORD)y*stride+(DWORD)x]);
    }

    if (surf->is_primary && (flags & DDLOCK_READONLY) == 0u) {
        DWORD sx = (DWORD)r.left;
        DWORD sy = (DWORD)r.top;
        DWORD bw = (DWORD)(r.right - r.left);
        DWORD bh = (DWORD)(r.bottom - r.top);
        DWORD row, col;

        if (primary_blocked_by_scene(surf)) {
            return DDERR_SURFACEBUSY;
        }
        for (row = 0u; row < bh; ++row) {
            DWORD *line = surf->staging + (sy + row) * surf->w + sx;
            for (col = 0u; col < bw; ++col) {
                line[col] = opaque_xrgb(line[col]);
            }
        }
        if (primary_owns_direct_gpu(surf)) {
            if (!gpu_blit_tiled(sx, sy, bw, bh,
                                surf->staging + sy * surf->w + sx, surf->w)) {
                return DDERR_GENERIC;
            }
            surf->has_gpu_content = 1u;
            if (!present_primary(surf)) {
                return DDERR_GENERIC;
            }
        } else if (primary_uses_staging(surf)) {
            surf->staging_valid = 1u;
            if (!present_primary_staging(surf)) {
                return DDERR_GENERIC;
            }
        } else {
            return DDERR_SURFACEBUSY;
        }
    } else if (!surf->is_primary && (flags & DDLOCK_READONLY) == 0u &&
               surf_is_active_offscreen_d3d(surf)) {
        DWORD sx = (DWORD)r.left;
        DWORD sy = (DWORD)r.top;
        DWORD bw = (DWORD)(r.right - r.left);
        DWORD bh = (DWORD)(r.bottom - r.top);
        DWORD row, col;

        if (surf->dd->active_d3d->in_scene != 0u) {
            return DDERR_SURFACEBUSY;
        }
        if (!surf_has_alpha(surf)) {
            for (row = 0u; row < bh; ++row) {
                DWORD *line = surf->pixels + (sy + row) * surf->w + sx;
                for (col = 0u; col < bw; ++col) {
                    line[col] = opaque_xrgb(line[col]);
                }
            }
        }
        if (!gpu_blit_tiled(sx, sy, bw, bh,
                            surf->pixels + sy * surf->w + sx, surf->w)) {
            return DDERR_GENERIC;
        }
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_UpdateOverlay(
    IDirectDrawSurface7 *This,
    LPRECT lpSrcRect,
    LPDIRECTDRAWSURFACE7 lpDDDestSurface,
    LPRECT lpDestRect,
    DWORD dwFlags,
    LPDDOVERLAYFX lpDDOverlayFx)
{
    (void)This; (void)lpSrcRect; (void)lpDDDestSurface;
    (void)lpDestRect; (void)dwFlags; (void)lpDDOverlayFx;
    return DDERR_NOTAOVERLAYSURFACE;
}

static HRESULT STDMETHODCALLTYPE surf_UpdateOverlayDisplay(
    IDirectDrawSurface7 *This,
    DWORD dwFlags)
{
    (void)This; (void)dwFlags;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_UpdateOverlayZOrder(
    IDirectDrawSurface7 *This,
    DWORD dwFlags,
    LPDIRECTDRAWSURFACE7 lpDDSReference)
{
    (void)This; (void)dwFlags; (void)lpDDSReference;
    return DDERR_NOTAOVERLAYSURFACE;
}

static HRESULT STDMETHODCALLTYPE surf_GetDDInterface(
    IDirectDrawSurface7 *This,
    LPVOID *lplpDD)
{
    G9DDSurface7 *surf = surface_from_iface(This);
    if (lplpDD != NULL) {
        *lplpDD = NULL;
    }
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lplpDD == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    atomic_add_u32(&surf->dd->refcount, 1);
    *lplpDD = &surf->dd->iface;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_PageLock(IDirectDrawSurface7 *This, DWORD dwFlags) {
    G9DDSurface7 *surf = surface_from_iface(This);
    (void)dwFlags;
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_PageUnlock(IDirectDrawSurface7 *This, DWORD dwFlags) {
    G9DDSurface7 *surf = surface_from_iface(This);
    (void)dwFlags;
    if (surf == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_SetSurfaceDesc(
    IDirectDrawSurface7 *This,
    LPDDSURFACEDESC2 lpDDSD,
    DWORD dwFlags)
{
    (void)This; (void)lpDDSD; (void)dwFlags;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_SetPrivateData(
    IDirectDrawSurface7 *This,
    REFGUID tag,
    LPVOID pData,
    DWORD cbSize,
    DWORD dwFlags)
{
    (void)This; (void)tag; (void)pData; (void)cbSize; (void)dwFlags;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_GetPrivateData(
    IDirectDrawSurface7 *This,
    REFGUID tag,
    LPVOID pBuffer,
    LPDWORD pcbBufferSize)
{
    (void)This; (void)tag; (void)pBuffer; (void)pcbBufferSize;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_FreePrivateData(
    IDirectDrawSurface7 *This,
    REFGUID tag)
{
    (void)This; (void)tag;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_GetUniquenessValue(
    IDirectDrawSurface7 *This,
    LPDWORD pValue)
{
    (void)This; (void)pValue;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_ChangeUniquenessValue(IDirectDrawSurface7 *This) {
    (void)This;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_SetPriority(IDirectDrawSurface7 *This, DWORD prio) {
    (void)This; (void)prio;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_GetPriority(IDirectDrawSurface7 *This, LPDWORD prio) {
    (void)This; (void)prio;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_SetLOD(IDirectDrawSurface7 *This, DWORD lod) {
    (void)This; (void)lod;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE surf_GetLOD(IDirectDrawSurface7 *This, LPDWORD lod) {
    (void)This; (void)lod;
    return DDERR_UNSUPPORTED;
}

/* The old descriptor is the prefix of DDSURFACEDESC2 up through the
 * first caps word. Never let a version 7 method write into a smaller buffer. */
_Static_assert(offsetof(DDSURFACEDESC2, ddsCaps) == offsetof(DDSURFACEDESC, ddsCaps),
               "descriptor caps offsets");
_Static_assert(offsetof(DDSURFACEDESC2, ddsCaps) + sizeof(DWORD) == sizeof(DDSURFACEDESC),
               "desktop descriptor prefix");
static void init_legacy_views(G9DDSurface7 *surf) {
    surf->v1.lpVtbl = (IDirectDrawSurfaceVtbl *)&legacy1_vt;
    surf->v2.lpVtbl = (IDirectDrawSurface2Vtbl *)&legacy2_vt;
    surf->v3.lpVtbl = (IDirectDrawSurface3Vtbl *)&legacy3_vt;
    surf->v4.lpVtbl = (IDirectDrawSurface4Vtbl *)&legacy4_vt;
}

#define LS_VER 1
#define LS_IFACE IDirectDrawSurface
#define LS_VT IDirectDrawSurfaceVtbl
#define LS_MEMBER v1
#define LS_FN(m) legacy1_##m
#include "surface_legacy.inc"
#define LS_VER 2
#define LS_IFACE IDirectDrawSurface2
#define LS_VT IDirectDrawSurface2Vtbl
#define LS_MEMBER v2
#define LS_FN(m) legacy2_##m
#include "surface_legacy.inc"
#define LS_VER 3
#define LS_IFACE IDirectDrawSurface3
#define LS_VT IDirectDrawSurface3Vtbl
#define LS_MEMBER v3
#define LS_FN(m) legacy3_##m
#include "surface_legacy.inc"
#define LS_VER 4
#define LS_IFACE IDirectDrawSurface4
#define LS_VT IDirectDrawSurface4Vtbl
#define LS_MEMBER v4
#define LS_FN(m) legacy4_##m
#include "surface_legacy.inc"

static const IDirectDrawSurface7Vtbl g_surf7_vtbl = {
    surf_QueryInterface,
    surf_AddRef,
    surf_Release,
    surf_AddAttachedSurface,
    surf_AddOverlayDirtyRect,
    surf_Blt,
    surf_BltBatch,
    surf_BltFast,
    surf_DeleteAttachedSurface,
    surf_EnumAttachedSurfaces,
    surf_EnumOverlayZOrders,
    surf_Flip,
    surf_GetAttachedSurface,
    surf_GetBltStatus,
    surf_GetCaps,
    surf_GetClipper,
    surf_GetColorKey,
    surf_GetDC,
    surf_GetFlipStatus,
    surf_GetOverlayPosition,
    surf_GetPalette,
    surf_GetPixelFormat,
    surf_GetSurfaceDesc,
    surf_Initialize,
    surf_IsLost,
    surf_Lock,
    surf_ReleaseDC,
    surf_Restore,
    surf_SetClipper,
    surf_SetColorKey,
    surf_SetOverlayPosition,
    surf_SetPalette,
    surf_Unlock,
    surf_UpdateOverlay,
    surf_UpdateOverlayDisplay,
    surf_UpdateOverlayZOrder,
    surf_GetDDInterface,
    surf_PageLock,
    surf_PageUnlock,
    surf_SetSurfaceDesc,
    surf_SetPrivateData,
    surf_GetPrivateData,
    surf_FreePrivateData,
    surf_GetUniquenessValue,
    surf_ChangeUniquenessValue,
    surf_SetPriority,
    surf_GetPriority,
    surf_SetLOD,
    surf_GetLOD
};

/* =========================================================================
 * IDirect3DDevice7 bridge wrapping G9XD3D.DLL (all 49 vtable slots)
 * ========================================================================= */

static HRESULT STDMETHODCALLTYPE d3ddev_QueryInterface(
    IDirect3DDevice7 *This,
    REFIID riid,
    void **ppvObject)
{
    G9DDD3DDevice7 *dev;
    if (ppvObject == NULL) {
        return E_POINTER;
    }
    *ppvObject = NULL;
    dev = d3ddev_from_iface(This);
    if (dev == NULL || riid == NULL) {
        return E_INVALIDARG;
    }
    if (guid_equal(riid, &g_iid_iunknown) || guid_equal(riid, &g_iid_idirect3ddevice7)) {
        atomic_add_u32(&dev->refcount, 1);
        *ppvObject = &dev->iface;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE d3ddev_AddRef(IDirect3DDevice7 *This) {
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) {
        return 0u;
    }
    return atomic_add_u32(&dev->refcount, 1);
}

static void fill_default_d3d7_hal_caps(D3DDEVICEDESC7 *desc) {
    zero_bytes(desc, (DWORD)sizeof(*desc));
    desc->dwDevCaps = (DWORD)(D3DDEVCAPS_DRAWPRIMTLVERTEX |
                              D3DDEVCAPS_TEXTURESYSTEMMEMORY);
    desc->dpcLineCaps.dwSize = (DWORD)sizeof(D3DPRIMCAPS);
    desc->dpcTriCaps.dwSize = (DWORD)sizeof(D3DPRIMCAPS);
    desc->dpcTriCaps.dwMiscCaps =
        D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW |
        D3DPMISCCAPS_CULLCCW | D3DPMISCCAPS_MASKZ;
    desc->dpcTriCaps.dwRasterCaps = D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX;
    desc->dpcTriCaps.dwAlphaCmpCaps = D3DPCMPCAPS_NEVER | D3DPCMPCAPS_LESS |
        D3DPCMPCAPS_EQUAL | D3DPCMPCAPS_LESSEQUAL | D3DPCMPCAPS_GREATER |
        D3DPCMPCAPS_NOTEQUAL | D3DPCMPCAPS_GREATEREQUAL | D3DPCMPCAPS_ALWAYS;
    desc->dpcTriCaps.dwZCmpCaps = desc->dpcTriCaps.dwAlphaCmpCaps;
    desc->dpcTriCaps.dwSrcBlendCaps =
        D3DPBLENDCAPS_ZERO | D3DPBLENDCAPS_ONE | D3DPBLENDCAPS_SRCALPHA;
    desc->dpcTriCaps.dwDestBlendCaps =
        D3DPBLENDCAPS_ZERO | D3DPBLENDCAPS_ONE | D3DPBLENDCAPS_SRCCOLOR | D3DPBLENDCAPS_INVSRCCOLOR |
        D3DPBLENDCAPS_INVSRCALPHA;
    desc->dpcTriCaps.dwShadeCaps =
        D3DPSHADECAPS_COLORFLATRGB | D3DPSHADECAPS_COLORGOURAUDRGB |
        D3DPSHADECAPS_ALPHAFLATBLEND | D3DPSHADECAPS_ALPHAGOURAUDBLEND;
    desc->dpcTriCaps.dwTextureCaps =
        D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_TEXREPEATNOTSCALEDBYSIZE;
    desc->dpcTriCaps.dwTextureFilterCaps =
        D3DPTFILTERCAPS_LINEAR | D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MAGFLINEAR |
        D3DPTFILTERCAPS_NEAREST | D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MAGFPOINT;
    desc->dpcTriCaps.dwTextureAddressCaps =
        D3DPTADDRESSCAPS_WRAP | D3DPTADDRESSCAPS_CLAMP | D3DPTADDRESSCAPS_INDEPENDENTUV;
    desc->dwDeviceRenderBitDepth = DDBD_32;
    desc->dwDeviceZBufferBitDepth = DDBD_16;
    desc->dwMinTextureWidth = 1u;
    desc->dwMinTextureHeight = 1u;
    desc->dwMaxTextureWidth = G9D3D_MAX_TEX_DIM;
    desc->dwMaxTextureHeight = G9D3D_MAX_TEX_DIM;
    desc->dwMaxActiveLights = G9D3D_LIGHTS;
    desc->dwMaxTextureRepeat = 32u;
    desc->dwMaxAnisotropy = 1u;
    desc->dwFVFCaps = 1u;
    desc->dwTextureOpCaps =
        D3DTEXOPCAPS_DISABLE | D3DTEXOPCAPS_SELECTARG1 |
        D3DTEXOPCAPS_SELECTARG2 | D3DTEXOPCAPS_MODULATE;
    desc->wMaxTextureBlendStages = 1u;
    desc->wMaxSimultaneousTextures = 1u;
}

/*
 * Normalizes D3DDEVICEDESC7 returned by G9XD3D.DLL (or fallback baseline) so
 * IDirect3D7::EnumDevices and IDirect3DDevice7::GetCaps report identical,
 * standard Direct3D 7 HAL capabilities while preserving any additional caps
 * (such as alpha-test or transform caps) reported live by G9XD3D.DLL.
 */
static void normalize_d3d7_hal_caps(D3DDEVICEDESC7 *desc, const GUID *clsid) {
    desc->dwDevCaps |= (DWORD)(D3DDEVCAPS_HWRASTERIZATION |
                               D3DDEVCAPS_FLOATTLVERTEX |
                               D3DDEVCAPS_TLVERTEXSYSTEMMEMORY |
                               D3DDEVCAPS_DRAWPRIMTLVERTEX |
                               D3DDEVCAPS_DRAWPRIMITIVES2 |
                               D3DDEVCAPS_TEXTURESYSTEMMEMORY |
                               D3DDEVCAPS_CANRENDERAFTERFLIP);
    desc->dpcLineCaps.dwSize = (DWORD)sizeof(D3DPRIMCAPS);
    desc->dpcTriCaps.dwSize = (DWORD)sizeof(D3DPRIMCAPS);
    if ((desc->dwTextureOpCaps & (D3DTEXOPCAPS_SELECTARG1 | D3DTEXOPCAPS_MODULATE)) ==
        (D3DTEXOPCAPS_SELECTARG1 | D3DTEXOPCAPS_MODULATE)) {
        desc->dpcTriCaps.dwTextureBlendCaps |= (DWORD)(D3DPTBLENDCAPS_DECAL |
                                                       D3DPTBLENDCAPS_MODULATE |
                                                       D3DPTBLENDCAPS_MODULATEALPHA |
                                                       D3DPTBLENDCAPS_COPY);
    }
    copy_bytes(&desc->deviceGUID, clsid, (DWORD)sizeof(GUID));
}

static ULONG STDMETHODCALLTYPE d3ddev_Release(IDirect3DDevice7 *This) {
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    ULONG remaining;

    if (dev == NULL) {
        return 0u;
    }
    remaining = atomic_add_u32(&dev->refcount, -1);
    if (remaining == 0u) {
        G9DirectDraw7 *dd = dev->dd;
        G9DDSurface7 *target = dev->target;
        IDirect3DDevice7 *inner = dev->inner;
        int restore_primary_pixels = 0;

        list_remove_d3ddev(dev);

        if (dev->in_scene != 0u && inner != NULL) {
            (void)IDirect3DDevice7_EndScene(inner);
            dev->in_scene = 0u;
        }

        /* If primary will outlive this D3D7 device and holds GPU pixels,
         * snapshot before inner->Release() calls g9_end(). */
        if (dd->primary != NULL && dd->primary == target &&
            target->refcount > 1 &&
            (dev->rendered != 0u || target->has_gpu_content != 0u) &&
            dd->fn_d3d_read != NULL && target->staging != NULL) {
            if (gpu_read_rect(target, 0u, 0u, target->w, target->h,
                              target->staging, target->w, 0u, 0u)) {
                restore_primary_pixels = 1;
            }
        }

        if (dd->active_d3d == dev) {
            dd->active_d3d = NULL;
        }
        if (dd->gpu_owner == G9DD_GPU_D3D) {
            dd->gpu_owner = G9DD_GPU_NONE;
            if (g_gpu_dd == dd) {
                g_gpu_dd = NULL;
            }
        }

        dev->inner = NULL;
        dev->target = NULL;
        dev->magic = 0u;

        if (inner != NULL) {
            IDirect3DDevice7_Release(inner);
        }
        if (target != NULL) {
            IDirectDrawSurface7_Release(&target->iface);
        }

        /* Re-acquire G9XGPU for the surviving primary surface if still alive. */
        if (dd->primary != NULL) {
            G9DDSurface7 *prim = dd->primary;
            if (g9_begin((unsigned)prim->w, (unsigned)prim->h)) {
                dd->gpu_owner = G9DD_GPU_PRIMARY;
                g_gpu_dd = dd;
                if ((restore_primary_pixels || prim->staging_valid != 0u) &&
                    prim->staging != NULL) {
                    if (gpu_blit_tiled(0u, 0u, prim->w, prim->h, prim->staging, prim->w)) {
                        prim->has_gpu_content = 1u;
                    }
                    prim->staging_valid = 0u;
                }
            }
        }

        GlobalFree(dev);
        IDirectDraw7_Release(&dd->iface);
    }
    return remaining;
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetCaps(IDirect3DDevice7 *This, D3DDEVICEDESC7 *desc) {
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    HRESULT hr;
    if (dev == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (desc == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    hr = IDirect3DDevice7_GetCaps(dev->inner, desc);
    if (SUCCEEDED(hr)) {
        copy_bytes(&dev->dd->d3d_caps, desc, (DWORD)sizeof(D3DDEVICEDESC7));
        dev->dd->d3d_caps_cached = 1u;
        normalize_d3d7_hal_caps(desc, &dev->clsid);
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE d3ddev_EnumTextureFormats(
    IDirect3DDevice7 *This, LPD3DENUMPIXELFORMATSCALLBACK cb, void *ctx)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_EnumTextureFormats(dev->inner, cb, ctx);
}

static HRESULT STDMETHODCALLTYPE d3ddev_BeginScene(IDirect3DDevice7 *This) {
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    HRESULT hr;
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    hr = IDirect3DDevice7_BeginScene(dev->inner);
    if (SUCCEEDED(hr)) {
        dev->in_scene = 1u;
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE d3ddev_EndScene(IDirect3DDevice7 *This) {
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    HRESULT hr;

    if (dev == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    hr = IDirect3DDevice7_EndScene(dev->inner);
    if (FAILED(hr)) {
        return hr;
    }
    dev->in_scene = 0u;
    dev->rendered = 1u;

    if (dev->target->is_primary) {
        dev->target->has_gpu_content = 1u;
        if (!present_primary(dev->target)) {
            return DDERR_GENERIC;
        }
    } else if (dev->target->pixels != NULL && dev->dd->fn_d3d_read != NULL) {
        DWORD row, col;
        for (row = 0u; row < dev->target->h; ++row) {
            DWORD *line = dev->target->pixels + row * dev->target->w;
            for (col = 0u; col < dev->target->w; ++col) {
                D3DCOLOR c = 0u;
                if (FAILED(dev->dd->fn_d3d_read(dev->inner, col, row, &c))) {
                    return DDERR_GENERIC;
                }
                line[col] = (DWORD)c;
            }
        }
        dev->dirty_readback = 0u;
    }
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetDirect3D(
    IDirect3DDevice7 *This, IDirect3D7 **d3d)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (d3d != NULL) *d3d = NULL;
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    if (d3d == NULL) return DDERR_INVALIDPARAMS;
    atomic_add_u32(&dev->dd->refcount, 1);
    *d3d = &dev->dd->d3d7_iface;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE d3ddev_SetRenderTarget(
    IDirect3DDevice7 *This, IDirectDrawSurface7 *surface, DWORD flags)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    if (surface == NULL || flags != 0u) return DDERR_INVALIDPARAMS;
    if (surface == &dev->target->iface) {
        return D3D_OK;
    }
    if (surface_from_iface(surface) == NULL) return DDERR_INVALIDPARAMS;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetRenderTarget(
    IDirect3DDevice7 *This, IDirectDrawSurface7 **surface)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (surface != NULL) *surface = NULL;
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    if (surface == NULL) return DDERR_INVALIDPARAMS;
    atomic_add_u32(&dev->target->refcount, 1);
    *surface = &dev->target->iface;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE d3ddev_Clear(
    IDirect3DDevice7 *This, DWORD count, D3DRECT *rects, DWORD flags,
    D3DCOLOR color, D3DVALUE z, DWORD stencil)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    HRESULT hr;
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    if (dev->target->locked != 0u) return DDERR_SURFACEBUSY;
    hr = IDirect3DDevice7_Clear(dev->inner, count, rects, flags, color, z, stencil);
    if (SUCCEEDED(hr)) {
        dev->rendered = 1u;
        dev->dirty_readback = 1u;
        if (dev->target->is_primary) {
            dev->target->has_gpu_content = 1u;
        }
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE d3ddev_SetTransform(
    IDirect3DDevice7 *This, D3DTRANSFORMSTATETYPE state, D3DMATRIX *matrix)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_SetTransform(dev->inner, state, matrix);
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetTransform(
    IDirect3DDevice7 *This, D3DTRANSFORMSTATETYPE state, D3DMATRIX *matrix)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_GetTransform(dev->inner, state, matrix);
}

static HRESULT STDMETHODCALLTYPE d3ddev_SetViewport(
    IDirect3DDevice7 *This, D3DVIEWPORT7 *data)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_SetViewport(dev->inner, data);
}

static HRESULT STDMETHODCALLTYPE d3ddev_MultiplyTransform(
    IDirect3DDevice7 *This, D3DTRANSFORMSTATETYPE state, D3DMATRIX *matrix)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_MultiplyTransform(dev->inner, state, matrix);
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetViewport(
    IDirect3DDevice7 *This, D3DVIEWPORT7 *data)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_GetViewport(dev->inner, data);
}

static HRESULT STDMETHODCALLTYPE d3ddev_SetMaterial(
    IDirect3DDevice7 *This, D3DMATERIAL7 *data)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_SetMaterial(dev->inner, data);
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetMaterial(
    IDirect3DDevice7 *This, D3DMATERIAL7 *data)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_GetMaterial(dev->inner, data);
}

static HRESULT STDMETHODCALLTYPE d3ddev_SetLight(
    IDirect3DDevice7 *This, DWORD idx, D3DLIGHT7 *data)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_SetLight(dev->inner, idx, data);
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetLight(
    IDirect3DDevice7 *This, DWORD idx, D3DLIGHT7 *data)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_GetLight(dev->inner, idx, data);
}

static HRESULT STDMETHODCALLTYPE d3ddev_SetRenderState(
    IDirect3DDevice7 *This, D3DRENDERSTATETYPE state, DWORD value)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_SetRenderState(dev->inner, state, value);
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetRenderState(
    IDirect3DDevice7 *This, D3DRENDERSTATETYPE state, LPDWORD value)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_GetRenderState(dev->inner, state, value);
}

static HRESULT STDMETHODCALLTYPE d3ddev_BeginStateBlock(IDirect3DDevice7 *This) {
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_BeginStateBlock(dev->inner);
}

static HRESULT STDMETHODCALLTYPE d3ddev_EndStateBlock(
    IDirect3DDevice7 *This, LPDWORD handle)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_EndStateBlock(dev->inner, handle);
}

static HRESULT STDMETHODCALLTYPE d3ddev_PreLoad(
    IDirect3DDevice7 *This, IDirectDrawSurface7 *surface)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_PreLoad(dev->inner, surface);
}

static HRESULT STDMETHODCALLTYPE d3ddev_DrawPrimitive(
    IDirect3DDevice7 *This, D3DPRIMITIVETYPE pt, DWORD fvf,
    void *verts, DWORD count, DWORD flags)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    HRESULT hr;
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    if (dev->target->locked != 0u) return DDERR_SURFACEBUSY;
    hr = IDirect3DDevice7_DrawPrimitive(dev->inner, pt, fvf, verts, count, flags);
    if (SUCCEEDED(hr)) {
        dev->rendered = 1u;
        dev->dirty_readback = 1u;
        if (dev->target->is_primary) {
            dev->target->has_gpu_content = 1u;
        }
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE d3ddev_DrawIndexedPrimitive(
    IDirect3DDevice7 *This, D3DPRIMITIVETYPE pt, DWORD fvf,
    void *verts, DWORD vcount, WORD *indices, DWORD icount, DWORD flags)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    HRESULT hr;
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    if (dev->target->locked != 0u) return DDERR_SURFACEBUSY;
    hr = IDirect3DDevice7_DrawIndexedPrimitive(dev->inner, pt, fvf, verts, vcount,
                                               indices, icount, flags);
    if (SUCCEEDED(hr)) {
        dev->rendered = 1u;
        dev->dirty_readback = 1u;
        if (dev->target->is_primary) {
            dev->target->has_gpu_content = 1u;
        }
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE d3ddev_SetClipStatus(
    IDirect3DDevice7 *This, D3DCLIPSTATUS *cs)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_SetClipStatus(dev->inner, cs);
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetClipStatus(
    IDirect3DDevice7 *This, D3DCLIPSTATUS *cs)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_GetClipStatus(dev->inner, cs);
}

static HRESULT STDMETHODCALLTYPE d3ddev_DrawPrimitiveStrided(
    IDirect3DDevice7 *This, D3DPRIMITIVETYPE pt, DWORD fvf,
    D3DDRAWPRIMITIVESTRIDEDDATA *sd, DWORD count, DWORD flags)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    HRESULT hr;
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    if (dev->target->locked != 0u) return DDERR_SURFACEBUSY;
    hr = IDirect3DDevice7_DrawPrimitiveStrided(dev->inner, pt, fvf, sd, count, flags);
    if (SUCCEEDED(hr)) {
        dev->rendered = 1u;
        dev->dirty_readback = 1u;
        if (dev->target->is_primary) {
            dev->target->has_gpu_content = 1u;
        }
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE d3ddev_DrawIndexedPrimitiveStrided(
    IDirect3DDevice7 *This, D3DPRIMITIVETYPE pt, DWORD fvf,
    D3DDRAWPRIMITIVESTRIDEDDATA *sd, DWORD vcount, WORD *indices, DWORD icount, DWORD flags)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    HRESULT hr;
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    if (dev->target->locked != 0u) return DDERR_SURFACEBUSY;
    hr = IDirect3DDevice7_DrawIndexedPrimitiveStrided(dev->inner, pt, fvf, sd, vcount,
                                                      indices, icount, flags);
    if (SUCCEEDED(hr)) {
        dev->rendered = 1u;
        dev->dirty_readback = 1u;
        if (dev->target->is_primary) {
            dev->target->has_gpu_content = 1u;
        }
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE d3ddev_DrawPrimitiveVB(
    IDirect3DDevice7 *This, D3DPRIMITIVETYPE pt, struct IDirect3DVertexBuffer7 *vb,
    DWORD start, DWORD count, DWORD flags)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    HRESULT hr;
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    if (dev->target->locked != 0u) return DDERR_SURFACEBUSY;
    hr = IDirect3DDevice7_DrawPrimitiveVB(dev->inner, pt, vb, start, count, flags);
    if (SUCCEEDED(hr)) {
        dev->rendered = 1u;
        dev->dirty_readback = 1u;
        if (dev->target->is_primary) {
            dev->target->has_gpu_content = 1u;
        }
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE d3ddev_DrawIndexedPrimitiveVB(
    IDirect3DDevice7 *This, D3DPRIMITIVETYPE pt, struct IDirect3DVertexBuffer7 *vb,
    DWORD start, DWORD vcount, WORD *indices, DWORD icount, DWORD flags)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    HRESULT hr;
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    if (dev->target->locked != 0u) return DDERR_SURFACEBUSY;
    hr = IDirect3DDevice7_DrawIndexedPrimitiveVB(dev->inner, pt, vb, start, vcount,
                                                 indices, icount, flags);
    if (SUCCEEDED(hr)) {
        dev->rendered = 1u;
        dev->dirty_readback = 1u;
        if (dev->target->is_primary) {
            dev->target->has_gpu_content = 1u;
        }
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE d3ddev_ComputeSphereVisibility(
    IDirect3DDevice7 *This, D3DVECTOR *centers, D3DVALUE *radii,
    DWORD count, DWORD flags, DWORD *ret)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_ComputeSphereVisibility(dev->inner, centers, radii,
                                                    count, flags, ret);
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetTexture(
    IDirect3DDevice7 *This, DWORD stage, IDirectDrawSurface7 **surface)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (surface != NULL) *surface = NULL;
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_GetTexture(dev->inner, stage, surface);
}

static HRESULT STDMETHODCALLTYPE d3ddev_SetTexture(
    IDirect3DDevice7 *This, DWORD stage, IDirectDrawSurface7 *surface)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_SetTexture(dev->inner, stage, surface);
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetTextureStageState(
    IDirect3DDevice7 *This, DWORD stage, D3DTEXTURESTAGESTATETYPE type, LPDWORD state)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_GetTextureStageState(dev->inner, stage, type, state);
}

static HRESULT STDMETHODCALLTYPE d3ddev_SetTextureStageState(
    IDirect3DDevice7 *This, DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD state)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_SetTextureStageState(dev->inner, stage, type, state);
}

static HRESULT STDMETHODCALLTYPE d3ddev_ValidateDevice(
    IDirect3DDevice7 *This, LPDWORD passes)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_ValidateDevice(dev->inner, passes);
}

static HRESULT STDMETHODCALLTYPE d3ddev_ApplyStateBlock(
    IDirect3DDevice7 *This, DWORD handle)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_ApplyStateBlock(dev->inner, handle);
}

static HRESULT STDMETHODCALLTYPE d3ddev_CaptureStateBlock(
    IDirect3DDevice7 *This, DWORD handle)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_CaptureStateBlock(dev->inner, handle);
}

static HRESULT STDMETHODCALLTYPE d3ddev_DeleteStateBlock(
    IDirect3DDevice7 *This, DWORD handle)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_DeleteStateBlock(dev->inner, handle);
}

static HRESULT STDMETHODCALLTYPE d3ddev_CreateStateBlock(
    IDirect3DDevice7 *This, D3DSTATEBLOCKTYPE type, LPDWORD handle)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_CreateStateBlock(dev->inner, type, handle);
}

static HRESULT STDMETHODCALLTYPE d3ddev_Load(
    IDirect3DDevice7 *This, IDirectDrawSurface7 *dst, POINT *dp,
    IDirectDrawSurface7 *src, RECT *sr, DWORD flags)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_Load(dev->inner, dst, dp, src, sr, flags);
}

static HRESULT STDMETHODCALLTYPE d3ddev_LightEnable(
    IDirect3DDevice7 *This, DWORD idx, WINBOOL enable)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_LightEnable(dev->inner, idx, enable);
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetLightEnable(
    IDirect3DDevice7 *This, DWORD idx, WINBOOL *enable)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_GetLightEnable(dev->inner, idx, enable);
}

static HRESULT STDMETHODCALLTYPE d3ddev_SetClipPlane(
    IDirect3DDevice7 *This, DWORD idx, D3DVALUE *plane_eq)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_SetClipPlane(dev->inner, idx, plane_eq);
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetClipPlane(
    IDirect3DDevice7 *This, DWORD idx, D3DVALUE *plane_eq)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_GetClipPlane(dev->inner, idx, plane_eq);
}

static HRESULT STDMETHODCALLTYPE d3ddev_GetInfo(
    IDirect3DDevice7 *This, DWORD info_id, void *info, DWORD info_size)
{
    G9DDD3DDevice7 *dev = d3ddev_from_iface(This);
    if (dev == NULL) return DDERR_INVALIDOBJECT;
    return IDirect3DDevice7_GetInfo(dev->inner, info_id, info, info_size);
}

static const IDirect3DDevice7Vtbl g_d3ddev7_vtbl = {
    d3ddev_QueryInterface,
    d3ddev_AddRef,
    d3ddev_Release,
    d3ddev_GetCaps,
    d3ddev_EnumTextureFormats,
    d3ddev_BeginScene,
    d3ddev_EndScene,
    d3ddev_GetDirect3D,
    d3ddev_SetRenderTarget,
    d3ddev_GetRenderTarget,
    d3ddev_Clear,
    d3ddev_SetTransform,
    d3ddev_GetTransform,
    d3ddev_SetViewport,
    d3ddev_MultiplyTransform,
    d3ddev_GetViewport,
    d3ddev_SetMaterial,
    d3ddev_GetMaterial,
    d3ddev_SetLight,
    d3ddev_GetLight,
    d3ddev_SetRenderState,
    d3ddev_GetRenderState,
    d3ddev_BeginStateBlock,
    d3ddev_EndStateBlock,
    d3ddev_PreLoad,
    d3ddev_DrawPrimitive,
    d3ddev_DrawIndexedPrimitive,
    d3ddev_SetClipStatus,
    d3ddev_GetClipStatus,
    d3ddev_DrawPrimitiveStrided,
    d3ddev_DrawIndexedPrimitiveStrided,
    d3ddev_DrawPrimitiveVB,
    d3ddev_DrawIndexedPrimitiveVB,
    d3ddev_ComputeSphereVisibility,
    d3ddev_GetTexture,
    d3ddev_SetTexture,
    d3ddev_GetTextureStageState,
    d3ddev_SetTextureStageState,
    d3ddev_ValidateDevice,
    d3ddev_ApplyStateBlock,
    d3ddev_CaptureStateBlock,
    d3ddev_DeleteStateBlock,
    d3ddev_CreateStateBlock,
    d3ddev_Load,
    d3ddev_LightEnable,
    d3ddev_GetLightEnable,
    d3ddev_SetClipPlane,
    d3ddev_GetClipPlane,
    d3ddev_GetInfo
};

/* =========================================================================
 * IDirect3D7 (8 vtable slots, embedded in G9DirectDraw7 for COM identity)
 * ========================================================================= */

static HRESULT STDMETHODCALLTYPE d3d7_QueryInterface(
    IDirect3D7 *This,
    REFIID riid,
    void **ppvObject)
{
    G9DirectDraw7 *dd;

    if (ppvObject == NULL) {
        return E_POINTER;
    }
    *ppvObject = NULL;

    dd = dd_from_d3d7(This);
    if (dd == NULL || riid == NULL) {
        return E_INVALIDARG;
    }
    return IDirectDraw7_QueryInterface(&dd->iface, riid, ppvObject);
}

static ULONG STDMETHODCALLTYPE d3d7_AddRef(IDirect3D7 *This) {
    G9DirectDraw7 *dd = dd_from_d3d7(This);
    if (dd == NULL) return 0u;
    return IDirectDraw7_AddRef(&dd->iface);
}

static ULONG STDMETHODCALLTYPE d3d7_Release(IDirect3D7 *This) {
    G9DirectDraw7 *dd = dd_from_d3d7(This);
    if (dd == NULL) return 0u;
    return IDirectDraw7_Release(&dd->iface);
}

static HRESULT STDMETHODCALLTYPE d3d7_EnumDevices(
    IDirect3D7 *This,
    LPD3DENUMDEVICESCALLBACK7 cb,
    void *ctx)
{
    G9DirectDraw7 *dd = dd_from_d3d7(This);
    D3DDEVICEDESC7 desc;
    char desc_str[64];
    char name_str[32];

    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (cb == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (!ensure_d3d_module(dd)) {
        return D3D_OK;
    }

    if (dd->d3d_caps_cached != 0u) {
        copy_bytes(&desc, &dd->d3d_caps, (DWORD)sizeof(desc));
    } else if (dd->active_d3d != NULL &&
               SUCCEEDED(IDirect3DDevice7_GetCaps(dd->active_d3d->inner, &desc))) {
        copy_bytes(&dd->d3d_caps, &desc, (DWORD)sizeof(desc));
        dd->d3d_caps_cached = 1u;
    } else if (g_gpu_dd == NULL && dd->fn_d3d_create != NULL) {
        /* Safe zero-draw probe against G9XD3D.DLL using the existing
         * G9D3DCreateDevice7 signature so EnumDevices stays in sync with
         * G9XD3D.DLL's live GetCaps (transforms, alpha-test, etc.). */
        IDirect3DDevice7 *probe = NULL;
        if (SUCCEEDED(dd->fn_d3d_create(16u, 16u, &probe)) && probe != NULL) {
            if (SUCCEEDED(IDirect3DDevice7_GetCaps(probe, &desc))) {
                copy_bytes(&dd->d3d_caps, &desc, (DWORD)sizeof(desc));
                dd->d3d_caps_cached = 1u;
            } else {
                fill_default_d3d7_hal_caps(&desc);
            }
            IDirect3DDevice7_Release(probe);
        } else {
            fill_default_d3d7_hal_caps(&desc);
        }
    } else {
        fill_default_d3d7_hal_caps(&desc);
    }

    normalize_d3d7_hal_caps(&desc, &g_iid_idirect3dhal);
    copy_cstr(desc_str, (DWORD)sizeof(desc_str), g9_renderer());
    copy_cstr(name_str, (DWORD)sizeof(name_str), g9_renderer());

    (void)cb(desc_str, name_str, &desc, ctx);
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE d3d7_CreateDevice(
    IDirect3D7 *This,
    REFCLSID rclsid,
    IDirectDrawSurface7 *surface,
    IDirect3DDevice7 **device)
{
    G9DirectDraw7 *dd = dd_from_d3d7(This);
    G9DDSurface7 *target;
    G9DDD3DDevice7 *wrap;
    IDirect3DDevice7 *inner = NULL;
    D3DDEVICEDESC7 live_caps;
    int released_primary_gpu = 0;
    int saved_primary_pixels = 0;
    HRESULT hr;

    if (device != NULL) {
        *device = NULL;
    }
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (rclsid == NULL || surface == NULL || device == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (!ensure_d3d_module(dd)) {
        return DDERR_NO3D;
    }
    if (!guid_equal(rclsid, &g_iid_idirect3dhal) &&
        !guid_equal(rclsid, &g_clsid_g9d3d7_inner)) {
        return D3DERR_INVALID_DEVICE;
    }

    target = surface_from_iface(surface);
    if (target == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (target->dd != dd) {
        return DDERR_DEVICEDOESNTOWNSURFACE;
    }
    if ((target->caps.dwCaps & DDSCAPS_3DDEVICE) == 0u) {
        return DDERR_INVALIDCAPS;
    }
    if (target->locked != 0u) {
        return DDERR_SURFACEBUSY;
    }
    if (target->w == 0u || target->h == 0u ||
        target->w > G9D3D_MAX_WIDTH || target->h > G9D3D_MAX_HEIGHT) {
        return DDERR_INVALIDPARAMS;
    }
    if (dd->active_d3d != NULL || (g_gpu_dd != NULL && g_gpu_dd != dd)) {
        return D3DERR_INITFAILED;
    }

    wrap = (G9DDD3DDevice7 *)GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT,
                                        (DWORD)sizeof(G9DDD3DDevice7));
    if (wrap == NULL) {
        return DDERR_OUTOFMEMORY;
    }

    /* Cleanly hand off G9XGPU single-context ownership from primary to G9XD3D.DLL.
     * Preserve existing primary pixels in primary->staging whether target is
     * primary itself or an offscreen/backbuffer render target. */
    if (dd->gpu_owner == G9DD_GPU_PRIMARY && dd->primary != NULL) {
        G9DDSurface7 *prim = dd->primary;
        if (prim->has_gpu_content != 0u && prim->staging != NULL) {
            if (gpu_read_rect(prim, 0u, 0u, prim->w, prim->h,
                              prim->staging, prim->w, 0u, 0u)) {
                saved_primary_pixels = 1;
            }
        }
        g9_end();
        dd->gpu_owner = G9DD_GPU_NONE;
        if (g_gpu_dd == dd) {
            g_gpu_dd = NULL;
        }
        released_primary_gpu = 1;
    }

    hr = dd->fn_d3d_create(target->w, target->h, &inner);
    if (FAILED(hr) || inner == NULL) {
        GlobalFree(wrap);
        if (released_primary_gpu && dd->primary != NULL) {
            if (g9_begin((unsigned)dd->primary->w, (unsigned)dd->primary->h)) {
                dd->gpu_owner = G9DD_GPU_PRIMARY;
                g_gpu_dd = dd;
                if (saved_primary_pixels && dd->primary->staging != NULL) {
                    (void)gpu_blit_tiled(0u, 0u, dd->primary->w, dd->primary->h,
                                         dd->primary->staging, dd->primary->w);
                }
            }
        }
        return FAILED(hr) ? hr : D3DERR_INITFAILED;
    }

    if (dd->primary != NULL && dd->primary->staging != NULL &&
        (saved_primary_pixels || dd->primary->staging_valid)) {
        if (dd->primary == target) {
            (void)gpu_blit_tiled(0u, 0u, target->w, target->h, target->staging, target->w);
        } else {
            dd->primary->staging_valid = 1u;
        }
    }

    if (SUCCEEDED(IDirect3DDevice7_GetCaps(inner, &live_caps))) {
        copy_bytes(&dd->d3d_caps, &live_caps, (DWORD)sizeof(live_caps));
        dd->d3d_caps_cached = 1u;
    }

    wrap->iface.lpVtbl = (IDirect3DDevice7Vtbl *)&g_d3ddev7_vtbl;
    wrap->magic = G9DD_MAGIC_D3DD;
    wrap->refcount = 1;
    wrap->dd = dd;
    wrap->target = target;
    wrap->inner = inner;
    copy_bytes(&wrap->clsid, rclsid, (DWORD)sizeof(GUID));
    wrap->in_scene = 0u;
    wrap->rendered = 0u;
    wrap->dirty_readback = 0u;

    atomic_add_u32(&dd->refcount, 1);
    atomic_add_u32(&target->refcount, 1);
    list_add_d3ddev(wrap);

    dd->active_d3d = wrap;
    dd->gpu_owner = G9DD_GPU_D3D;
    g_gpu_dd = dd;

    *device = &wrap->iface;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE d3d7_CreateVertexBuffer(
    IDirect3D7 *This,
    D3DVERTEXBUFFERDESC *desc,
    IDirect3DVertexBuffer7 **buffer,
    DWORD flags)
{
    G9DirectDraw7 *dd = dd_from_d3d7(This);
    (void)desc; (void)flags;
    if (buffer != NULL) {
        *buffer = NULL;
    }
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE d3d7_EnumZBufferFormats(
    IDirect3D7 *This,
    REFCLSID device_iid,
    LPD3DENUMPIXELFORMATSCALLBACK cb,
    void *ctx)
{
    G9DirectDraw7 *dd = dd_from_d3d7(This);
    (void)ctx;
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (device_iid == NULL || cb == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (!guid_equal(device_iid, &g_iid_idirect3dhal) &&
        !guid_equal(device_iid, &g_clsid_g9d3d7_inner)) {
        return D3DERR_INVALID_DEVICE;
    }
    if (ensure_d3d_module(dd)) {
        DDPIXELFORMAT pf;
        zero_bytes(&pf, sizeof(pf));
        pf.dwSize = sizeof(pf);
        pf.dwFlags = DDPF_ZBUFFER;
        pf.dwZBufferBitDepth = 16u;
        pf.dwZBitMask = 0xffffu;
        (void)cb(&pf, ctx);
    }
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE d3d7_EvictManagedTextures(IDirect3D7 *This) {
    G9DirectDraw7 *dd = dd_from_d3d7(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return D3D_OK;
}

static const IDirect3D7Vtbl g_d3d7_vtbl = {
    d3d7_QueryInterface,
    d3d7_AddRef,
    d3d7_Release,
    d3d7_EnumDevices,
    d3d7_CreateDevice,
    d3d7_CreateVertexBuffer,
    d3d7_EnumZBufferFormats,
    d3d7_EvictManagedTextures
};

/* =========================================================================
 * IDirectDraw7 (30 vtable slots)
 * ========================================================================= */

static HRESULT STDMETHODCALLTYPE dd_QueryInterface(
    IDirectDraw7 *This,
    REFIID riid,
    void **ppvObject)
{
    G9DirectDraw7 *dd;

    if (ppvObject == NULL) {
        return E_POINTER;
    }
    *ppvObject = NULL;

    dd = dd_from_iface(This);
    if (dd == NULL || riid == NULL) {
        return E_INVALIDARG;
    }
    if (guid_equal(riid, &g_iid_iunknown) || guid_equal(riid, &g_iid_idirectdraw7)) {
        atomic_add_u32(&dd->refcount, 1);
        *ppvObject = &dd->iface;
        return S_OK;
    }
    if (guid_equal(riid, &g_iid_idirectdraw2)) {
        atomic_add_u32(&dd->refcount, 1);
        *ppvObject = &dd->dd2_iface;
        return S_OK;
    }
    if (guid_equal(riid, &g_iid_idirectdraw)) {
        atomic_add_u32(&dd->refcount, 1);
        *ppvObject = &dd->dd1_iface;
        return S_OK;
    }
    if (guid_equal(riid, &g_iid_idirect3d7)) {
        if (!ensure_d3d_module(dd)) {
            return E_NOINTERFACE;
        }
        atomic_add_u32(&dd->refcount, 1);
        *ppvObject = &dd->d3d7_iface;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE dd_AddRef(IDirectDraw7 *This) {
    G9DirectDraw7 *dd = dd_from_iface(This);
    if (dd == NULL) {
        return 0u;
    }
    return atomic_add_u32(&dd->refcount, 1);
}

static ULONG STDMETHODCALLTYPE dd_Release(IDirectDraw7 *This) {
    G9DirectDraw7 *dd = dd_from_iface(This);
    ULONG remaining;

    if (dd == NULL) {
        return 0u;
    }
    remaining = atomic_add_u32(&dd->refcount, -1);
    if (remaining == 0u) {
        list_remove_dd(dd);
        if (dd->gpu_owner == G9DD_GPU_PRIMARY) {
            g9_end();
            dd->gpu_owner = G9DD_GPU_NONE;
        }
        if (g_gpu_dd == dd) {
            g_gpu_dd = NULL;
        }
        if (dd->hmod_d3d != NULL) {
            FreeLibrary(dd->hmod_d3d);
            dd->hmod_d3d = NULL;
        }
        dd->magic = 0u;
        GlobalFree(dd);
    }
    return remaining;
}

static HRESULT STDMETHODCALLTYPE dd_Compact(IDirectDraw7 *This) {
    G9DirectDraw7 *dd = dd_from_iface(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_CreateClipper(
    IDirectDraw7 *This,
    DWORD dwFlags,
    LPDIRECTDRAWCLIPPER *lplpDDClipper,
    IUnknown *pUnkOuter)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    if (dd == NULL) {
        if (lplpDDClipper != NULL) *lplpDDClipper = NULL;
        return DDERR_INVALIDOBJECT;
    }
    return create_clipper_obj(dwFlags, lplpDDClipper, pUnkOuter);
}

static HRESULT STDMETHODCALLTYPE dd_CreatePalette(
    IDirectDraw7 *This,
    DWORD dwFlags,
    LPPALETTEENTRY lpColorTable,
    LPDIRECTDRAWPALETTE *lplpDDPalette,
    IUnknown *pUnkOuter)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    (void)dwFlags; (void)lpColorTable;
    if (lplpDDPalette != NULL) {
        *lplpDDPalette = NULL;
    }
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (pUnkOuter != NULL) {
        return CLASS_E_NOAGGREGATION;
    }
    return DDERR_UNSUPPORTED;
}

static G9DDSurface7 *alloc_local_surface(
    G9DirectDraw7 *dd,
    DWORD w,
    DWORD h,
    DWORD caps_flags,
    const DDPIXELFORMAT *pf,
    DWORD is_backbuffer)
{
    G9DDSurface7 *surf;
    DWORD byte_size;

    if (w == 0u || h == 0u || w > G9DD_MAX_OFFSCREEN_W || h > G9DD_MAX_OFFSCREEN_H) {
        return NULL;
    }
    byte_size = w * h * (DWORD)sizeof(DWORD);
    surf = (G9DDSurface7 *)GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT,
                                       (DWORD)sizeof(G9DDSurface7));
    if (surf == NULL) {
        return NULL;
    }
    /* The single active G9XGPU render context supplies the D16 plane.
     * It has no CPU-accessible XRGB allocation or lockable address. */
    if (!(caps_flags & DDSCAPS_ZBUFFER)) {
        surf->pixels = (DWORD *)GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, byte_size);
        if (surf->pixels == NULL) {
            GlobalFree(surf);
            return NULL;
        }
    }

    surf->iface.lpVtbl = (IDirectDrawSurface7Vtbl *)&g_surf7_vtbl;
    init_legacy_views(surf);
    surf->magic = G9DD_MAGIC_SURF;
    surf->refcount = 1;
    surf->dd = dd;
    surf->w = w;
    surf->h = h;
    surf->caps.dwCaps = caps_flags;
    if (pf != NULL) {
        copy_bytes(&surf->pf, pf, (DWORD)sizeof(DDPIXELFORMAT));
    } else {
        fill_xrgb_pixelformat(&surf->pf);
    }
    surf->is_primary = 0u;
    surf->is_backbuffer = is_backbuffer;
    atomic_add_u32(&dd->refcount, 1);
    list_add_surface(surf);
    return surf;
}

static HRESULT STDMETHODCALLTYPE dd_CreateSurface(
    IDirectDraw7 *This,
    LPDDSURFACEDESC2 lpDDSurfaceDesc,
    LPDIRECTDRAWSURFACE7 *lplpDDSurface,
    IUnknown *pUnkOuter)
{
    const DWORD allowed_flags = (DWORD)(DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT |
                                        DDSD_PIXELFORMAT | DDSD_BACKBUFFERCOUNT |
                                        DDSD_TEXTURESTAGE | DDSD_MIPMAPCOUNT);
    const DWORD benign_caps2 = (DWORD)(DDSCAPS2_HINTSTATIC | DDSCAPS2_HINTDYNAMIC);
    G9DirectDraw7 *dd = dd_from_iface(This);
    DWORD flags, caps;

    if (lplpDDSurface != NULL) {
        *lplpDDSurface = NULL;
    }
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (pUnkOuter != NULL) {
        return CLASS_E_NOAGGREGATION;
    }
    if (lpDDSurfaceDesc == NULL || lplpDDSurface == NULL ||
        lpDDSurfaceDesc->dwSize != (DWORD)sizeof(DDSURFACEDESC2)) {
        return DDERR_INVALIDPARAMS;
    }
    if (dd->coop_set == 0u) {
        return DDERR_NOCOOPERATIVELEVELSET;
    }

    flags = lpDDSurfaceDesc->dwFlags;
    if ((flags & DDSD_CAPS) == 0u) {
        return DDERR_INVALIDPARAMS;
    }
    if ((flags & ~allowed_flags) != 0u) {
        return DDERR_UNSUPPORTED;
    }
    /* DDSD_TEXTURESTAGE describes preferred placement. The SDK creates
     * its lightmap for stage one even on single-stage devices, then uses
     * stage zero twice. This does not enable additional sampler stages. */
    if ((flags & DDSD_TEXTURESTAGE) != 0u) {
        if (lpDDSurfaceDesc->dwTextureStage >= 8u)
            return DDERR_INVALIDPARAMS;
        if (lpDDSurfaceDesc->dwTextureStage && !(lpDDSurfaceDesc->ddsCaps.dwCaps & DDSCAPS_TEXTURE))
            return DDERR_UNSUPPORTED;
    }
    if ((flags & DDSD_MIPMAPCOUNT) != 0u) {
        if (lpDDSurfaceDesc->dwMipMapCount == 0u) {
            return DDERR_INVALIDPARAMS;
        }
        if (lpDDSurfaceDesc->dwMipMapCount > 1u) {
            return DDERR_NOMIPMAPHW;
        }
    }
    /* The canonical 32-bit texels stay in system memory. SetTexture
     * uploads them to the single G9XGPU texture slot at bind time. */
    const DWORD manage_bits = DDSCAPS2_TEXTUREMANAGE | DDSCAPS2_D3DTEXTUREMANAGE;
    DWORD managed = lpDDSurfaceDesc->ddsCaps.dwCaps2 & manage_bits;
    if (managed && (!(lpDDSurfaceDesc->ddsCaps.dwCaps & DDSCAPS_TEXTURE) ||
                    managed == manage_bits ||
                    (lpDDSurfaceDesc->ddsCaps.dwCaps & (DDSCAPS_SYSTEMMEMORY |
                        DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM))))
        return DDERR_INVALIDCAPS;
    if ((lpDDSurfaceDesc->ddsCaps.dwCaps2 & ~(benign_caps2 | manage_bits)) != 0u ||
        lpDDSurfaceDesc->ddsCaps.dwCaps3 != 0u ||
        lpDDSurfaceDesc->ddsCaps.dwCaps4 != 0u) {
        return DDERR_UNSUPPORTED;
    }

    caps = lpDDSurfaceDesc->ddsCaps.dwCaps;
    if ((caps & DDSCAPS_ZBUFFER) != 0u) {
        const DDPIXELFORMAT *pf = &lpDDSurfaceDesc->ddpfPixelFormat;
        DWORD w = lpDDSurfaceDesc->dwWidth, h = lpDDSurfaceDesc->dwHeight;
        G9DDSurface7 *z;
        if (!(flags & DDSD_PIXELFORMAT) || !ensure_d3d_module(dd))
            return DDERR_NOZBUFFERHW;
        if (flags != (DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT) ||
            !w || !h || w > G9D3D_MAX_WIDTH || h > G9D3D_MAX_HEIGHT)
            return DDERR_INVALIDPARAMS;
        if (caps & ~(DWORD)(DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM))
            return DDERR_INVALIDCAPS;
        if (pf->dwSize != sizeof(*pf) || pf->dwFlags != DDPF_ZBUFFER ||
            pf->dwZBufferBitDepth != 16u || pf->dwZBitMask != 0xffffu ||
            pf->dwStencilBitDepth || pf->dwStencilBitMask)
            return DDERR_INVALIDPIXELFORMAT;
        z = alloc_local_surface(dd, w, h, DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY |
                                DDSCAPS_LOCALVIDMEM, pf, 0u);
        if (!z) return DDERR_OUTOFVIDEOMEMORY;
        *lplpDDSurface = &z->iface;
        return DD_OK;
    }
    if ((caps & DDSCAPS_OVERLAY) != 0u) {
        return DDERR_NOOVERLAYHW;
    }
    if ((caps & DDSCAPS_MIPMAP) != 0u) {
        return DDERR_NOMIPMAPHW;
    }
    if ((caps & (DDSCAPS_PALETTE | DDSCAPS_ALPHA | DDSCAPS_PRIMARYSURFACELEFT |
                 DDSCAPS_MODEX | DDSCAPS_LIVEVIDEO | DDSCAPS_HWCODEC |
                 DDSCAPS_VIDEOPORT | DDSCAPS_NONLOCALVIDMEM | DDSCAPS_OWNDC)) != 0u) {
        return DDERR_UNSUPPORTED;
    }

    /* Primary surface creation. */
    if ((caps & DDSCAPS_PRIMARYSURFACE) != 0u) {
        const DWORD allowed_prim = (DWORD)(DDSCAPS_PRIMARYSURFACE | DDSCAPS_VIDEOMEMORY |
                                           DDSCAPS_LOCALVIDMEM | DDSCAPS_VISIBLE |
                                           DDSCAPS_FLIP | DDSCAPS_COMPLEX |
                                           DDSCAPS_3DDEVICE);
        G9DDSurface7 *surf;
        G9DDSurface7 *bb = NULL;
        DWORD pw, ph;
        int want_flip = 0;

        if ((caps & ~allowed_prim) != 0u) {
            return DDERR_INVALIDCAPS;
        }
        if ((flags & (DDSD_WIDTH | DDSD_HEIGHT)) != 0u) {
            return DDERR_INVALIDPARAMS;
        }
        if ((flags & DDSD_PIXELFORMAT) != 0u &&
            !is_supported_xrgb_pf(&lpDDSurfaceDesc->ddpfPixelFormat)) {
            return DDERR_INVALIDPIXELFORMAT;
        }
        if (dd->primary != NULL) {
            return DDERR_PRIMARYSURFACEALREADYEXISTS;
        }
        if ((caps & DDSCAPS_FLIP) != 0u) {
            if ((caps & DDSCAPS_COMPLEX) == 0u) {
                return DDERR_DDSCAPSCOMPLEXREQUIRED;
            }
            if ((dd->coop_flags & (DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)) !=
                (DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)) {
                return DDERR_NOEXCLUSIVEMODE;
            }
            if ((flags & DDSD_BACKBUFFERCOUNT) == 0u ||
                lpDDSurfaceDesc->dwBackBufferCount == 0u) {
                return DDERR_INVALIDPARAMS;
            }
            if (lpDDSurfaceDesc->dwBackBufferCount > 1u) {
                return DDERR_OUTOFVIDEOMEMORY;
            }
            want_flip = 1;
        } else if ((flags & DDSD_BACKBUFFERCOUNT) != 0u) {
            return DDERR_INVALIDPARAMS;
        }

        get_default_primary_size(dd, &pw, &ph);
        if (pw == 0u || ph == 0u) {
            return DDERR_INVALIDPARAMS;
        }
        if (pw > G9DD_MAX_FRAME_W) {
            return DDERR_TOOBIGWIDTH;
        }
        if (ph > G9DD_MAX_FRAME_H) {
            return DDERR_TOOBIGHEIGHT;
        }
        if ((caps & DDSCAPS_3DDEVICE) != 0u && !ensure_d3d_module(dd)) {
            return DDERR_NO3D;
        }
        {
            int acquired_gpu = 0;

            if (dd->gpu_owner == G9DD_GPU_NONE) {
                if (g_gpu_dd != NULL) {
                    HRESULT hr = yield_windowed_primary(g_gpu_dd);
                    if (FAILED(hr)) return hr;
                }
                if (!g9_begin((unsigned)pw, (unsigned)ph)) {
                    return DDERR_NODIRECTDRAWHW;
                }
                acquired_gpu = 1;
            } else if (!(dd->gpu_owner == G9DD_GPU_D3D &&
                         dd->active_d3d != NULL &&
                         g_gpu_dd == dd)) {
                return DDERR_SURFACEBUSY;
            }

            surf = (G9DDSurface7 *)GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT,
                                               (DWORD)sizeof(G9DDSurface7));
            if (surf == NULL) {
                if (acquired_gpu) g9_end();
                return DDERR_OUTOFMEMORY;
            }
            surf->staging = (DWORD *)GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT,
                                                 pw * ph * (DWORD)sizeof(DWORD));
            if (surf->staging == NULL) {
                GlobalFree(surf);
                if (acquired_gpu) g9_end();
                return DDERR_OUTOFMEMORY;
            }

            if (want_flip) {
                DWORD bb_caps = (DWORD)(DDSCAPS_BACKBUFFER | DDSCAPS_FLIP | DDSCAPS_COMPLEX |
                                        DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM);
                if ((caps & DDSCAPS_3DDEVICE) != 0u) {
                    bb_caps |= DDSCAPS_3DDEVICE;
                }
                bb = alloc_local_surface(dd, pw, ph, bb_caps, NULL, 1u);
                if (bb == NULL) {
                    GlobalFree(surf->staging);
                    GlobalFree(surf);
                    if (acquired_gpu) g9_end();
                    return DDERR_OUTOFMEMORY;
                }
            }

            surf->iface.lpVtbl = (IDirectDrawSurface7Vtbl *)&g_surf7_vtbl;
            init_legacy_views(surf);
            surf->magic = G9DD_MAGIC_SURF;
            surf->refcount = 1;
            surf->dd = dd;
            surf->w = pw;
            surf->h = ph;
            fill_xrgb_pixelformat(&surf->pf);
            surf->caps.dwCaps = (DWORD)(DDSCAPS_PRIMARYSURFACE | DDSCAPS_VIDEOMEMORY |
                                        DDSCAPS_LOCALVIDMEM | DDSCAPS_VISIBLE);
            if (want_flip) {
                surf->caps.dwCaps |= (DWORD)(DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_FRONTBUFFER);
            }
            if ((caps & DDSCAPS_3DDEVICE) != 0u) {
                surf->caps.dwCaps |= DDSCAPS_3DDEVICE;
            }
            surf->is_primary = 1u;
            surf->staging_valid = acquired_gpu ? 0u : 1u;
            surf->backbuffer = bb;

            atomic_add_u32(&dd->refcount, 1);
            list_add_surface(surf);
            dd->primary = surf;
            if (acquired_gpu) {
                dd->gpu_owner = G9DD_GPU_PRIMARY;
                g_gpu_dd = dd;
            }
        }

        *lplpDDSurface = &surf->iface;
        return DD_OK;
    }

    /* Offscreen plain or bare offscreen 3D render target creation. */
    if ((caps & (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE)) != 0u &&
        (caps & DDSCAPS_TEXTURE) == 0u) {
        const DWORD allowed_off = (DWORD)(DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY |
                                          DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM |
                                          DDSCAPS_3DDEVICE | DDSCAPS_WRITEONLY);
        DWORD w, h, res_caps;
        G9DDSurface7 *surf;

        if ((caps & ~allowed_off) != 0u) {
            return DDERR_INVALIDCAPS;
        }
        if ((caps & DDSCAPS_SYSTEMMEMORY) != 0u && (caps & DDSCAPS_VIDEOMEMORY) != 0u) {
            return DDERR_INVALIDCAPS;
        }
        if ((flags & (DDSD_WIDTH | DDSD_HEIGHT)) != (DDSD_WIDTH | DDSD_HEIGHT)) {
            return DDERR_INVALIDPARAMS;
        }
        if ((flags & DDSD_BACKBUFFERCOUNT) != 0u) {
            return DDERR_INVALIDPARAMS;
        }
        if ((flags & DDSD_PIXELFORMAT) != 0u &&
            !is_supported_xrgb_pf(&lpDDSurfaceDesc->ddpfPixelFormat)) {
            return DDERR_INVALIDPIXELFORMAT;
        }
        if ((caps & DDSCAPS_3DDEVICE) != 0u && !ensure_d3d_module(dd)) {
            return DDERR_NO3D;
        }

        w = lpDDSurfaceDesc->dwWidth;
        h = lpDDSurfaceDesc->dwHeight;
        if (w == 0u || h == 0u) {
            return DDERR_INVALIDPARAMS;
        }
        if (w > G9DD_MAX_OFFSCREEN_W) {
            return DDERR_TOOBIGWIDTH;
        }
        if (h > G9DD_MAX_OFFSCREEN_H) {
            return DDERR_TOOBIGHEIGHT;
        }

        res_caps = DDSCAPS_OFFSCREENPLAIN;
        if ((caps & DDSCAPS_VIDEOMEMORY) != 0u) {
            res_caps |= (DWORD)(DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM);
        } else {
            res_caps |= DDSCAPS_SYSTEMMEMORY;
        }
        if ((caps & DDSCAPS_3DDEVICE) != 0u) {
            res_caps |= DDSCAPS_3DDEVICE;
        }

        surf = alloc_local_surface(dd, w, h, res_caps, NULL, 0u);
        if (surf == NULL) {
            return DDERR_OUTOFMEMORY;
        }
        *lplpDDSurface = &surf->iface;
        return DD_OK;
    }

    /* System-memory RGB565 or 32-bit RGB/ARGB texture surface creation (<= 256x256, no mipmaps). */
    if ((caps & DDSCAPS_TEXTURE) != 0u) {
        const DWORD allowed_tex = (DWORD)(DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY |
                                          DDSCAPS_WRITEONLY);
        const DDPIXELFORMAT *tex_pf = NULL;
        DWORD w, h;
        G9DDSurface7 *surf;

        if ((caps & (DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM)) != 0u) {
            return DDERR_NOTEXTUREHW;
        }
        if ((caps & ~allowed_tex) != 0u) {
            return DDERR_INVALIDCAPS;
        }
        if ((flags & (DDSD_WIDTH | DDSD_HEIGHT)) != (DDSD_WIDTH | DDSD_HEIGHT)) {
            return DDERR_INVALIDPARAMS;
        }
        if ((flags & DDSD_BACKBUFFERCOUNT) != 0u) {
            return DDERR_INVALIDPARAMS;
        }
        if ((flags & DDSD_PIXELFORMAT) != 0u) {
            if (!is_supported_tex_pf(&lpDDSurfaceDesc->ddpfPixelFormat)) {
                return DDERR_INVALIDPIXELFORMAT;
            }
            tex_pf = &lpDDSurfaceDesc->ddpfPixelFormat;
        }

        w = lpDDSurfaceDesc->dwWidth;
        h = lpDDSurfaceDesc->dwHeight;
        if (w == 0u || h == 0u) {
            return DDERR_INVALIDPARAMS;
        }
        if (w > G9DD_MAX_TEX_W) {
            return DDERR_TOOBIGWIDTH;
        }
        if (h > G9DD_MAX_TEX_H) {
            return DDERR_TOOBIGHEIGHT;
        }

        surf = alloc_local_surface(dd, w, h,
                                 (DWORD)(DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY),
                                 tex_pf, 0u);
        if (surf == NULL) {
            return DDERR_OUTOFMEMORY;
        }
        surf->caps.dwCaps2 = lpDDSurfaceDesc->ddsCaps.dwCaps2;
        if (managed) surf->caps.dwCaps = DDSCAPS_TEXTURE;
        if (flags & DDSD_TEXTURESTAGE)
            surf->texture_stage = lpDDSurfaceDesc->dwTextureStage + 1u;
        *lplpDDSurface = &surf->iface;
        return DD_OK;
    }

    return DDERR_INVALIDCAPS;
}

static HRESULT STDMETHODCALLTYPE dd_DuplicateSurface(
    IDirectDraw7 *This,
    LPDIRECTDRAWSURFACE7 lpDDSurface,
    LPDIRECTDRAWSURFACE7 *lplpDupDDSurface)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    (void)lpDDSurface;
    if (lplpDupDDSurface != NULL) {
        *lplpDupDDSurface = NULL;
    }
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DDERR_UNSUPPORTED;
}

static const DWORD g_display_modes[5][2] = {
    {  320u, 240u },
    {  640u, 480u },
    {  800u, 600u },
    { 1024u, 768u },
    { 1280u, 800u }
};

static HRESULT STDMETHODCALLTYPE dd_EnumDisplayModes(
    IDirectDraw7 *This,
    DWORD dwFlags,
    LPDDSURFACEDESC2 lpDDSurfaceDesc,
    LPVOID lpContext,
    LPDDENUMMODESCALLBACK2 lpEnumModesCallback)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    DWORD i;

    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpEnumModesCallback == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if ((dwFlags & ~(DWORD)(DDEDM_REFRESHRATES | DDEDM_STANDARDVGAMODES)) != 0u) {
        return DDERR_INVALIDPARAMS;
    }
    if (lpDDSurfaceDesc != NULL && lpDDSurfaceDesc->dwSize != (DWORD)sizeof(DDSURFACEDESC2)) {
        return DDERR_INVALIDPARAMS;
    }

    for (i = 0u; i < 5u; ++i) {
        DDSURFACEDESC2 m;
        if (lpDDSurfaceDesc != NULL) {
            if ((lpDDSurfaceDesc->dwFlags & DDSD_WIDTH) != 0u &&
                lpDDSurfaceDesc->dwWidth != g_display_modes[i][0]) {
                continue;
            }
            if ((lpDDSurfaceDesc->dwFlags & DDSD_HEIGHT) != 0u &&
                lpDDSurfaceDesc->dwHeight != g_display_modes[i][1]) {
                continue;
            }
            if ((lpDDSurfaceDesc->dwFlags & DDSD_PIXELFORMAT) != 0u &&
                !is_matching_mode_xrgb_pf(&lpDDSurfaceDesc->ddpfPixelFormat)) {
                continue;
            }
        }
        zero_bytes(&m, (DWORD)sizeof(m));
        m.dwSize = (DWORD)sizeof(DDSURFACEDESC2);
        m.dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT;
        if ((dwFlags & DDEDM_REFRESHRATES) != 0u) {
            m.dwFlags |= DDSD_REFRESHRATE;
            m.dwRefreshRate = 0u;
        }
        m.dwWidth = g_display_modes[i][0];
        m.dwHeight = g_display_modes[i][1];
        m.lPitch = (LONG)(g_display_modes[i][0] * 4u);
        fill_xrgb_pixelformat(&m.ddpfPixelFormat);
        if (lpEnumModesCallback(&m, lpContext) == DDENUMRET_CANCEL) {
            break;
        }
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_EnumSurfaces(
    IDirectDraw7 *This,
    DWORD dwFlags,
    LPDDSURFACEDESC2 lpDDSD,
    LPVOID lpContext,
    LPDDENUMSURFACESCALLBACK7 lpEnumSurfacesCallback)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    (void)dwFlags; (void)lpDDSD; (void)lpContext; (void)lpEnumSurfacesCallback;
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dd_FlipToGDISurface(IDirectDraw7 *This) {
    G9DirectDraw7 *dd = dd_from_iface(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DD_OK;
}

static int valid_ddcaps_size(DWORD sz) {
    return (sz == (DWORD)sizeof(DDCAPS_DX7) ||
            sz == (DWORD)sizeof(DDCAPS_DX5) ||
            sz == (DWORD)sizeof(DDCAPS_DX3) ||
            sz == G9DD_DDCAPS_DX1_SIZE);
}

static DWORD compute_used_vidmem(const G9DirectDraw7 *dd) {
    const G9DDSurface7 *cur;
    DWORD used = 0u;
    for (cur = g_live_surfaces; cur != NULL; cur = cur->next) {
        if (cur->dd == dd && (cur->caps.dwCaps & DDSCAPS_VIDEOMEMORY) != 0u) {
            DWORD bytes = cur->w * cur->h * 4u;
            if (bytes > G9DD_VIDMEM_TOTAL - used) {
                return G9DD_VIDMEM_TOTAL;
            }
            used += bytes;
        }
    }
    return used;
}

static HRESULT STDMETHODCALLTYPE dd_GetCaps(
    IDirectDraw7 *This,
    LPDDCAPS lpDDDriverCaps,
    LPDDCAPS lpDDHELCaps)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    DWORD used, vid_free;
    int has_d3d;

    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpDDDriverCaps == NULL && lpDDHELCaps == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (lpDDDriverCaps != NULL && !valid_ddcaps_size(lpDDDriverCaps->dwSize)) {
        return DDERR_INVALIDPARAMS;
    }
    if (lpDDHELCaps != NULL && !valid_ddcaps_size(lpDDHELCaps->dwSize)) {
        return DDERR_INVALIDPARAMS;
    }

    has_d3d = ensure_d3d_module(dd);
    used = compute_used_vidmem(dd);
    vid_free = (used < G9DD_VIDMEM_TOTAL) ? (G9DD_VIDMEM_TOTAL - used) : 0u;

    if (lpDDDriverCaps != NULL) {
        DDCAPS_DX7 drv;
        DWORD saved_sz = lpDDDriverCaps->dwSize;
        DWORD surf_caps = (DWORD)(DDSCAPS_PRIMARYSURFACE | DDSCAPS_OFFSCREENPLAIN |
                                  DDSCAPS_COMPLEX | DDSCAPS_FLIP | DDSCAPS_BACKBUFFER |
                                  DDSCAPS_FRONTBUFFER | DDSCAPS_VIDEOMEMORY |
                                  DDSCAPS_LOCALVIDMEM);
        if (has_d3d) {
            surf_caps |= DDSCAPS_3DDEVICE | DDSCAPS_ZBUFFER;
        }
        zero_bytes(&drv, (DWORD)sizeof(drv));
        drv.dwSize = saved_sz;
        drv.dwCaps = (DWORD)(DDCAPS_BLT | DDCAPS_BLTCOLORFILL |
                             DDCAPS_CANBLTSYSMEM | DDCAPS_CANCLIP);
        if (has_d3d) {
            drv.dwCaps |= DDCAPS_3D;
            drv.dwZBufferBitDepths = DDBD_16;
        }
        drv.dwCaps2 = (DWORD)(DDCAPS2_CANRENDERWINDOWED | DDCAPS2_NOPAGELOCKREQUIRED |
                              DDCAPS2_FLIPNOVSYNC | DDCAPS2_WIDESURFACES);
        if (has_d3d) {
            drv.dwCaps2 |= DDCAPS2_NO2DDURING3DSCENE;
        }
        drv.dwVidMemTotal = G9DD_VIDMEM_TOTAL;
        drv.dwVidMemFree = vid_free;
        drv.dwRops[0xCCu >> 5] = (1u << (0xCCu & 31u)); /* SRCCOPY only */
        drv.ddsOldCaps.dwCaps = surf_caps;
        drv.dwSVBCaps = (DWORD)(DDCAPS_BLT | DDCAPS_BLTCOLORFILL);
        drv.dwSVBRops[0xCCu >> 5] = (1u << (0xCCu & 31u));
        drv.dwVSBCaps = DDCAPS_BLT;
        drv.dwVSBRops[0xCCu >> 5] = (1u << (0xCCu & 31u));
        drv.dwSSBCaps = (DWORD)(DDCAPS_BLT | DDCAPS_BLTCOLORFILL);
        drv.dwSSBRops[0xCCu >> 5] = (1u << (0xCCu & 31u));
        drv.ddsCaps.dwCaps = surf_caps;
        copy_bytes(lpDDDriverCaps, &drv, saved_sz);
    }

    if (lpDDHELCaps != NULL) {
        DDCAPS_DX7 hel;
        DWORD saved_sz = lpDDHELCaps->dwSize;
        zero_bytes(&hel, (DWORD)sizeof(hel));
        hel.dwSize = saved_sz;
        hel.dwCaps = (DWORD)(DDCAPS_BLT | DDCAPS_BLTCOLORFILL | DDCAPS_CANBLTSYSMEM);
        hel.dwRops[0xCCu >> 5] = (1u << (0xCCu & 31u));
        hel.dwSSBCaps = (DWORD)(DDCAPS_BLT | DDCAPS_BLTCOLORFILL);
        hel.dwSSBRops[0xCCu >> 5] = (1u << (0xCCu & 31u));
        hel.ddsOldCaps.dwCaps = (DWORD)(DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY |
                                        DDSCAPS_TEXTURE);
        hel.ddsCaps.dwCaps = hel.ddsOldCaps.dwCaps;
        copy_bytes(lpDDHELCaps, &hel, saved_sz);
    }

    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_GetDisplayMode(
    IDirectDraw7 *This,
    LPDDSURFACEDESC2 lpDDSurfaceDesc)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    DWORD w, h;

    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpDDSurfaceDesc == NULL || lpDDSurfaceDesc->dwSize != (DWORD)sizeof(DDSURFACEDESC2)) {
        return DDERR_INVALIDPARAMS;
    }
    if (dd->primary != NULL) {
        w = dd->primary->w;
        h = dd->primary->h;
    } else {
        get_default_primary_size(dd, &w, &h);
    }

    zero_bytes(lpDDSurfaceDesc, (DWORD)sizeof(*lpDDSurfaceDesc));
    lpDDSurfaceDesc->dwSize = (DWORD)sizeof(DDSURFACEDESC2);
    lpDDSurfaceDesc->dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT;
    lpDDSurfaceDesc->dwWidth = w;
    lpDDSurfaceDesc->dwHeight = h;
    lpDDSurfaceDesc->lPitch = (LONG)(w * 4u);
    fill_xrgb_pixelformat(&lpDDSurfaceDesc->ddpfPixelFormat);
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_GetFourCCCodes(
    IDirectDraw7 *This,
    LPDWORD lpNumCodes,
    LPDWORD lpCodes)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    (void)lpCodes;
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpNumCodes == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    *lpNumCodes = 0u;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_GetGDISurface(
    IDirectDraw7 *This,
    LPDIRECTDRAWSURFACE7 *lplpGDIDDSurface)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    if (lplpGDIDDSurface != NULL) {
        *lplpGDIDDSurface = NULL;
    }
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lplpGDIDDSurface == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (dd->primary == NULL) {
        return DDERR_NOTFOUND;
    }
    atomic_add_u32(&dd->primary->refcount, 1);
    *lplpGDIDDSurface = &dd->primary->iface;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_GetMonitorFrequency(
    IDirectDraw7 *This,
    LPDWORD lpdwFrequency)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    if (!dd) return DDERR_INVALIDOBJECT;
    if (!lpdwFrequency) return DDERR_INVALIDPARAMS;
    unsigned t = g9_timing();
    if (!t) return DDERR_NOVSYNCHW;
    *lpdwFrequency = t >> 24;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_GetScanLine(
    IDirectDraw7 *This,
    LPDWORD lpdwScanLine)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    if (!dd) return DDERR_INVALIDOBJECT;
    if (!lpdwScanLine) return DDERR_INVALIDPARAMS;
    unsigned t = g9_timing();
    if (!t) return DDERR_NOVSYNCHW;
    if (t & 65536u) return DDERR_VERTICALBLANKINPROGRESS;
    DWORD h = dd->mode_set ? dd->mode_h : (DWORD)GetSystemMetrics(SM_CYSCREEN);
    *lpdwScanLine = ((t & 65535u)*h) >> 16;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_GetVerticalBlankStatus(
    IDirectDraw7 *This,
    WINBOOL *lpbIsInVB)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    if (!dd) return DDERR_INVALIDOBJECT;
    if (!lpbIsInVB) return DDERR_INVALIDPARAMS;
    unsigned t = g9_timing();
    if (!t) return DDERR_NOVSYNCHW;
    *lpbIsInVB = (t & 65536u) != 0;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_Initialize(IDirectDraw7 *This, GUID *lpGUID) {
    G9DirectDraw7 *dd = dd_from_iface(This);
    (void)lpGUID;
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DDERR_ALREADYINITIALIZED;
}

static HRESULT STDMETHODCALLTYPE dd_RestoreDisplayMode(IDirectDraw7 *This) {
    G9DirectDraw7 *dd = dd_from_iface(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    dd->mode_set = 0u;
    dd->mode_w = 0u;
    dd->mode_h = 0u;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_SetCooperativeLevel(
    IDirectDraw7 *This,
    HWND hWnd,
    DWORD dwFlags)
{
    const DWORD allowed = (DWORD)(DDSCL_NORMAL | DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN |
                                  DDSCL_ALLOWREBOOT | DDSCL_NOWINDOWCHANGES |
                                  DDSCL_ALLOWMODEX | DDSCL_MULTITHREADED |
                                  DDSCL_FPUSETUP | DDSCL_FPUPRESERVE);
    const DWORD unsupported = (DWORD)(DDSCL_SETFOCUSWINDOW |
                                      DDSCL_SETDEVICEWINDOW | DDSCL_CREATEDEVICEWINDOW);
    G9DirectDraw7 *dd = dd_from_iface(This);
    int is_normal, is_excl, is_fs;

    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if ((dwFlags & unsupported) != 0u) {
        return DDERR_UNSUPPORTED;
    }
    if ((dwFlags & ~allowed) != 0u) {
        return DDERR_INVALIDPARAMS;
    }

    is_normal = (dwFlags & DDSCL_NORMAL) != 0u;
    is_excl = (dwFlags & DDSCL_EXCLUSIVE) != 0u;
    is_fs = (dwFlags & DDSCL_FULLSCREEN) != 0u;

    if (is_normal && (is_excl || is_fs)) {
        return DDERR_INVALIDPARAMS;
    }
    if (!is_normal && !(is_excl && is_fs)) {
        return DDERR_INVALIDPARAMS;
    }
    if ((dwFlags & DDSCL_ALLOWMODEX) != 0u && !(is_excl && is_fs)) {
        return DDERR_INVALIDPARAMS;
    }
    if (is_excl && (hWnd == NULL || !IsWindow(hWnd))) {
        return DDERR_INVALIDPARAMS;
    }
    if (hWnd != NULL && !IsWindow(hWnd)) {
        return DDERR_INVALIDPARAMS;
    }

    if (is_normal) {
        dd->mode_set = 0u;
        dd->mode_w = 0u;
        dd->mode_h = 0u;
    }
    dd->hwnd = hWnd;
    dd->coop_flags = dwFlags;
    dd->coop_set = 1u;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_SetDisplayMode(
    IDirectDraw7 *This,
    DWORD dwWidth,
    DWORD dwHeight,
    DWORD dwBPP,
    DWORD dwRefreshRate,
    DWORD dwFlags)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    (void)dwRefreshRate;

    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if ((dd->coop_flags & (DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)) !=
        (DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)) {
        return DDERR_NOEXCLUSIVEMODE;
    }
    if (dwFlags != 0u) {
        return DDERR_UNSUPPORTED;
    }
    if (dwBPP != 32u) {
        return DDERR_UNSUPPORTEDMODE;
    }
    if (dwWidth == 0u || dwHeight == 0u ||
        dwWidth > G9DD_MAX_FRAME_W || dwHeight > G9DD_MAX_FRAME_H) {
        return DDERR_INVALIDMODE;
    }

    dd->mode_w = dwWidth;
    dd->mode_h = dwHeight;
    dd->mode_set = 1u;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_WaitForVerticalBlank(
    IDirectDraw7 *This,
    DWORD dwFlags,
    HANDLE hEvent)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    (void)hEvent;
    if (!dd) return DDERR_INVALIDOBJECT;
    if (dwFlags == DDWAITVB_BLOCKBEGINEVENT) return DDERR_UNSUPPORTED;
    if (dwFlags != DDWAITVB_BLOCKBEGIN && dwFlags != DDWAITVB_BLOCKEND)
        return DDERR_INVALIDPARAMS;
    DWORD start = GetTickCount();
    unsigned target = dwFlags == DDWAITVB_BLOCKBEGIN ? 65536u : 0u;
    unsigned prev = g9_timing();
    if (!prev) return DDERR_NOVSYNCHW;
    for (unsigned i=0; i<1000000u && GetTickCount()-start < 250u; ++i) {
        unsigned t = g9_timing();
        if (!t) break;
        if (((t^prev) & 65536u) && (t & 65536u) == target) return DD_OK;
        prev = t;
    }
    return DDERR_NOVSYNCHW;
}

static HRESULT STDMETHODCALLTYPE dd_GetAvailableVidMem(
    IDirectDraw7 *This,
    LPDDSCAPS2 lpDDCaps,
    LPDWORD lpdwTotal,
    LPDWORD lpdwFree)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    DWORD total = G9DD_VIDMEM_TOTAL;
    DWORD used, free_mem;

    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpDDCaps == NULL || (lpdwTotal == NULL && lpdwFree == NULL)) {
        return DDERR_INVALIDPARAMS;
    }
    if ((lpDDCaps->dwCaps & (DDSCAPS_NONLOCALVIDMEM | DDSCAPS_OVERLAY |
                             DDSCAPS_ZBUFFER | DDSCAPS_TEXTURE)) != 0u ||
        (lpDDCaps->dwCaps2 & (DDSCAPS2_CUBEMAP | DDSCAPS2_VOLUME)) != 0u) {
        if (lpdwTotal != NULL) *lpdwTotal = 0u;
        if (lpdwFree != NULL) *lpdwFree = 0u;
        return DD_OK;
    }
    used = compute_used_vidmem(dd);
    free_mem = (used < total) ? (total - used) : 0u;
    if (lpdwTotal != NULL) {
        *lpdwTotal = total;
    }
    if (lpdwFree != NULL) {
        *lpdwFree = free_mem;
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_GetSurfaceFromDC(
    IDirectDraw7 *This,
    HDC hdc,
    LPDIRECTDRAWSURFACE7 *pSurf)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    (void)hdc;
    if (pSurf != NULL) {
        *pSurf = NULL;
    }
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dd_RestoreAllSurfaces(IDirectDraw7 *This) {
    G9DirectDraw7 *dd = dd_from_iface(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_TestCooperativeLevel(IDirectDraw7 *This) {
    G9DirectDraw7 *dd = dd_from_iface(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_GetDeviceIdentifier(
    IDirectDraw7 *This,
    LPDDDEVICEIDENTIFIER2 pDDDI,
    DWORD dwFlags)
{
    G9DirectDraw7 *dd = dd_from_iface(This);

    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (pDDDI == NULL || (dwFlags & ~(DWORD)DDGDI_GETHOSTIDENTIFIER) != 0u) {
        return DDERR_INVALIDPARAMS;
    }

    zero_bytes(pDDDI, (DWORD)sizeof(*pDDDI));
    copy_cstr(pDDDI->szDriver, MAX_DDDEVICEID_STRING, "G9XGPU.DLL");
    copy_cstr(pDDDI->szDescription, MAX_DDDEVICEID_STRING, g9_renderer());
    pDDDI->liDriverVersion.HighPart = 0x00040000;
    pDDDI->liDriverVersion.LowPart = 0x00010000;
    copy_bytes(&pDDDI->guidDeviceIdentifier, &g_guid_g9ddraw_dev, (DWORD)sizeof(GUID));
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_StartModeTest(
    IDirectDraw7 *This,
    LPSIZE pModes,
    DWORD dwNumModes,
    DWORD dwFlags)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    (void)pModes; (void)dwNumModes; (void)dwFlags;
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dd_EvaluateMode(
    IDirectDraw7 *This,
    DWORD dwFlags,
    DWORD *pTimeout)
{
    G9DirectDraw7 *dd = dd_from_iface(This);
    (void)dwFlags; (void)pTimeout;
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DDERR_UNSUPPORTED;
}

static const IDirectDraw7Vtbl g_dd7_vtbl = {
    dd_QueryInterface,
    dd_AddRef,
    dd_Release,
    dd_Compact,
    dd_CreateClipper,
    dd_CreatePalette,
    dd_CreateSurface,
    dd_DuplicateSurface,
    dd_EnumDisplayModes,
    dd_EnumSurfaces,
    dd_FlipToGDISurface,
    dd_GetCaps,
    dd_GetDisplayMode,
    dd_GetFourCCCodes,
    dd_GetGDISurface,
    dd_GetMonitorFrequency,
    dd_GetScanLine,
    dd_GetVerticalBlankStatus,
    dd_Initialize,
    dd_RestoreDisplayMode,
    dd_SetCooperativeLevel,
    dd_SetDisplayMode,
    dd_WaitForVerticalBlank,
    dd_GetAvailableVidMem,
    dd_GetSurfaceFromDC,
    dd_RestoreAllSurfaces,
    dd_TestCooperativeLevel,
    dd_GetDeviceIdentifier,
    dd_StartModeTest,
    dd_EvaluateMode
};

/* =========================================================================
 * Authentic Legacy IDirectDraw v1 (23 vtable slots, embedded in G9DirectDraw7)
 * ========================================================================= */

static HRESULT STDMETHODCALLTYPE dd1_QueryInterface(
    IDirectDraw *This,
    REFIID riid,
    void **ppvObject)
{
    G9DirectDraw7 *dd;

    if (ppvObject == NULL) {
        return E_POINTER;
    }
    *ppvObject = NULL;

    dd = dd_from_dd1(This);
    if (dd == NULL || riid == NULL) {
        return E_INVALIDARG;
    }
    return dd_QueryInterface(&dd->iface, riid, ppvObject);
}

static ULONG STDMETHODCALLTYPE dd1_AddRef(IDirectDraw *This) {
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return 0u;
    }
    return dd_AddRef(&dd->iface);
}

static ULONG STDMETHODCALLTYPE dd1_Release(IDirectDraw *This) {
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return 0u;
    }
    return dd_Release(&dd->iface);
}

static HRESULT STDMETHODCALLTYPE dd1_Compact(IDirectDraw *This) {
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_Compact(&dd->iface);
}

static HRESULT STDMETHODCALLTYPE dd1_CreateClipper(
    IDirectDraw *This,
    DWORD dwFlags,
    LPDIRECTDRAWCLIPPER *lplpDDClipper,
    IUnknown *pUnkOuter)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        if (lplpDDClipper != NULL) *lplpDDClipper = NULL;
        return DDERR_INVALIDOBJECT;
    }
    return dd_CreateClipper(&dd->iface, dwFlags, lplpDDClipper, pUnkOuter);
}

static HRESULT STDMETHODCALLTYPE dd1_CreatePalette(
    IDirectDraw *This,
    DWORD dwFlags,
    LPPALETTEENTRY lpColorTable,
    LPDIRECTDRAWPALETTE *lplpDDPalette,
    IUnknown *pUnkOuter)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (lplpDDPalette != NULL) {
        *lplpDDPalette = NULL;
    }
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_CreatePalette(&dd->iface, dwFlags, lpColorTable, lplpDDPalette, pUnkOuter);
}

static HRESULT STDMETHODCALLTYPE dd1_CreateSurface(
    IDirectDraw *This,
    LPDDSURFACEDESC lpDDSurfaceDesc,
    LPDIRECTDRAWSURFACE *lplpDDSurface,
    IUnknown *pUnkOuter)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (lplpDDSurface != NULL) {
        *lplpDDSurface = NULL;
    }
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (pUnkOuter != NULL) {
        return CLASS_E_NOAGGREGATION;
    }
    if (lpDDSurfaceDesc == NULL || lplpDDSurface == NULL ||
        lpDDSurfaceDesc->dwSize != (DWORD)sizeof(DDSURFACEDESC)) {
        return DDERR_INVALIDPARAMS;
    }
    DDSURFACEDESC2 desc = {0};
    IDirectDrawSurface7 *surface = NULL;
    copy_bytes(&desc, lpDDSurfaceDesc, (DWORD)sizeof(*lpDDSurfaceDesc));
    desc.dwSize = (DWORD)sizeof(desc);
    HRESULT hr = dd_CreateSurface(&dd->iface, &desc, &surface, NULL);
    if (FAILED(hr)) return hr;
    /* Transfer the initial reference to the requested view. */
    *lplpDDSurface = &surface_from_iface(surface)->v1;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd1_DuplicateSurface(
    IDirectDraw *This,
    LPDIRECTDRAWSURFACE lpDDSurface,
    LPDIRECTDRAWSURFACE *lplpDupDDSurface)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    (void)lpDDSurface;
    if (lplpDupDDSurface != NULL) {
        *lplpDupDDSurface = NULL;
    }
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dd1_EnumDisplayModes(
    IDirectDraw *This,
    DWORD dwFlags,
    LPDDSURFACEDESC lpDDSurfaceDesc,
    LPVOID lpContext,
    LPDDENUMMODESCALLBACK lpEnumModesCallback)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    DWORD i;

    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpEnumModesCallback == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if ((dwFlags & ~(DWORD)(DDEDM_REFRESHRATES | DDEDM_STANDARDVGAMODES)) != 0u) {
        return DDERR_INVALIDPARAMS;
    }
    if (lpDDSurfaceDesc != NULL && lpDDSurfaceDesc->dwSize != (DWORD)sizeof(DDSURFACEDESC)) {
        return DDERR_INVALIDPARAMS;
    }

    for (i = 0u; i < 5u; ++i) {
        DDSURFACEDESC m;
        if (lpDDSurfaceDesc != NULL) {
            if ((lpDDSurfaceDesc->dwFlags & DDSD_WIDTH) != 0u &&
                lpDDSurfaceDesc->dwWidth != g_display_modes[i][0]) {
                continue;
            }
            if ((lpDDSurfaceDesc->dwFlags & DDSD_HEIGHT) != 0u &&
                lpDDSurfaceDesc->dwHeight != g_display_modes[i][1]) {
                continue;
            }
            if ((lpDDSurfaceDesc->dwFlags & DDSD_PIXELFORMAT) != 0u &&
                !is_matching_mode_xrgb_pf(&lpDDSurfaceDesc->ddpfPixelFormat)) {
                continue;
            }
        }
        zero_bytes(&m, (DWORD)sizeof(m));
        m.dwSize = (DWORD)sizeof(DDSURFACEDESC);
        m.dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT;
        if ((dwFlags & DDEDM_REFRESHRATES) != 0u) {
            m.dwFlags |= DDSD_REFRESHRATE;
            m.dwRefreshRate = 0u;
        }
        m.dwWidth = g_display_modes[i][0];
        m.dwHeight = g_display_modes[i][1];
        m.lPitch = (LONG)(g_display_modes[i][0] * 4u);
        fill_xrgb_pixelformat(&m.ddpfPixelFormat);
        if (lpEnumModesCallback(&m, lpContext) == DDENUMRET_CANCEL) {
            break;
        }
    }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd1_EnumSurfaces(
    IDirectDraw *This,
    DWORD dwFlags,
    LPDDSURFACEDESC lpDDSD,
    LPVOID lpContext,
    LPDDENUMSURFACESCALLBACK lpEnumSurfacesCallback)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    (void)dwFlags; (void)lpDDSD; (void)lpContext; (void)lpEnumSurfacesCallback;
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dd1_FlipToGDISurface(IDirectDraw *This) {
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_FlipToGDISurface(&dd->iface);
}

static HRESULT STDMETHODCALLTYPE dd1_GetCaps(
    IDirectDraw *This,
    LPDDCAPS lpDDDriverCaps,
    LPDDCAPS lpDDHELCaps)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_GetCaps(&dd->iface, lpDDDriverCaps, lpDDHELCaps);
}

static HRESULT STDMETHODCALLTYPE dd1_GetDisplayMode(
    IDirectDraw *This,
    LPDDSURFACEDESC lpDDSurfaceDesc)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    DWORD w, h;

    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    if (lpDDSurfaceDesc == NULL || lpDDSurfaceDesc->dwSize != (DWORD)sizeof(DDSURFACEDESC)) {
        return DDERR_INVALIDPARAMS;
    }
    if (dd->primary != NULL) {
        w = dd->primary->w;
        h = dd->primary->h;
    } else {
        get_default_primary_size(dd, &w, &h);
    }

    zero_bytes(lpDDSurfaceDesc, (DWORD)sizeof(*lpDDSurfaceDesc));
    lpDDSurfaceDesc->dwSize = (DWORD)sizeof(DDSURFACEDESC);
    lpDDSurfaceDesc->dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT;
    lpDDSurfaceDesc->dwWidth = w;
    lpDDSurfaceDesc->dwHeight = h;
    lpDDSurfaceDesc->lPitch = (LONG)(w * 4u);
    fill_xrgb_pixelformat(&lpDDSurfaceDesc->ddpfPixelFormat);
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd1_GetFourCCCodes(
    IDirectDraw *This,
    LPDWORD lpNumCodes,
    LPDWORD lpCodes)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_GetFourCCCodes(&dd->iface, lpNumCodes, lpCodes);
}

static HRESULT STDMETHODCALLTYPE dd1_GetGDISurface(
    IDirectDraw *This,
    LPDIRECTDRAWSURFACE *lplpGDIDDSurface)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (lplpGDIDDSurface != NULL) {
        *lplpGDIDDSurface = NULL;
    }
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    /* Truthful: never return a v7 surface pointer through a v1 out-parameter. */
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dd1_GetMonitorFrequency(
    IDirectDraw *This,
    LPDWORD lpdwFrequency)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_GetMonitorFrequency(&dd->iface, lpdwFrequency);
}

static HRESULT STDMETHODCALLTYPE dd1_GetScanLine(
    IDirectDraw *This,
    LPDWORD lpdwScanLine)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_GetScanLine(&dd->iface, lpdwScanLine);
}

static HRESULT STDMETHODCALLTYPE dd1_GetVerticalBlankStatus(
    IDirectDraw *This,
    WINBOOL *lpbIsInVB)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_GetVerticalBlankStatus(&dd->iface, lpbIsInVB);
}

static HRESULT STDMETHODCALLTYPE dd1_Initialize(IDirectDraw *This, GUID *lpGUID) {
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_Initialize(&dd->iface, lpGUID);
}

static HRESULT STDMETHODCALLTYPE dd1_RestoreDisplayMode(IDirectDraw *This) {
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_RestoreDisplayMode(&dd->iface);
}

static HRESULT STDMETHODCALLTYPE dd1_SetCooperativeLevel(
    IDirectDraw *This,
    HWND hWnd,
    DWORD dwFlags)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_SetCooperativeLevel(&dd->iface, hWnd, dwFlags);
}

static HRESULT STDMETHODCALLTYPE dd1_SetDisplayMode(
    IDirectDraw *This,
    DWORD dwWidth,
    DWORD dwHeight,
    DWORD dwBPP)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_SetDisplayMode(&dd->iface, dwWidth, dwHeight, dwBPP, 0u, 0u);
}

static HRESULT STDMETHODCALLTYPE dd1_WaitForVerticalBlank(
    IDirectDraw *This,
    DWORD dwFlags,
    HANDLE hEvent)
{
    G9DirectDraw7 *dd = dd_from_dd1(This);
    if (dd == NULL) {
        return DDERR_INVALIDOBJECT;
    }
    return dd_WaitForVerticalBlank(&dd->iface, dwFlags, hEvent);
}

#include "ddraw2.h"

static const IDirectDrawVtbl g_dd1_vtbl = {
    dd1_QueryInterface,
    dd1_AddRef,
    dd1_Release,
    dd1_Compact,
    dd1_CreateClipper,
    dd1_CreatePalette,
    dd1_CreateSurface,
    dd1_DuplicateSurface,
    dd1_EnumDisplayModes,
    dd1_EnumSurfaces,
    dd1_FlipToGDISurface,
    dd1_GetCaps,
    dd1_GetDisplayMode,
    dd1_GetFourCCCodes,
    dd1_GetGDISurface,
    dd1_GetMonitorFrequency,
    dd1_GetScanLine,
    dd1_GetVerticalBlankStatus,
    dd1_Initialize,
    dd1_RestoreDisplayMode,
    dd1_SetCooperativeLevel,
    dd1_SetDisplayMode,
    dd1_WaitForVerticalBlank
};

/* =========================================================================
 * Standard DDRAW.DLL Exported Entry Points & DllMain
 * ========================================================================= */

static HRESULT validate_dd_guid(GUID *lpGuid) {
    /* A primary GUID copied from an enumerator may be zero-filled. */
    static const GUID primary = {0};
    if (lpGuid == (GUID *)(UINT_PTR)DDCREATE_EMULATIONONLY) {
        return DDERR_NOEMULATION;
    }
    if (lpGuid != NULL &&
        lpGuid != (GUID *)(UINT_PTR)DDCREATE_HARDWAREONLY &&
        !guid_equal(lpGuid, &primary) &&
        !guid_equal(lpGuid, &g_guid_g9ddraw_dev)) {
        return DDERR_INVALIDDIRECTDRAWGUID;
    }
    return DD_OK;
}

static G9DirectDraw7 *alloc_dd_object(void) {
    G9DirectDraw7 *dd = (G9DirectDraw7 *)GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT,
                                                     (DWORD)sizeof(G9DirectDraw7));
    if (dd == NULL) {
        return NULL;
    }
    dd->iface.lpVtbl = (IDirectDraw7Vtbl *)&g_dd7_vtbl;
    dd->dd2_iface.lpVtbl = (IDirectDraw2Vtbl *)&g_dd2_vtbl;
    dd->dd1_iface.lpVtbl = (IDirectDrawVtbl *)&g_dd1_vtbl;
    dd->d3d7_iface.lpVtbl = (IDirect3D7Vtbl *)&g_d3d7_vtbl;
    dd->magic = G9DD_MAGIC_DD;
    dd->refcount = 1;
    dd->gpu_owner = G9DD_GPU_NONE;
    list_add_dd(dd);
    return dd;
}

HRESULT WINAPI DirectDrawCreateEx(
    GUID *lpGuid,
    LPVOID *lplpDD,
    REFIID iid,
    IUnknown *pUnkOuter)
{
    G9DirectDraw7 *dd;
    HRESULT hr;

    if (lplpDD == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    *lplpDD = NULL;

    if (iid == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (pUnkOuter != NULL) {
        return CLASS_E_NOAGGREGATION;
    }
    if (!guid_equal(iid, &g_iid_idirectdraw7)) {
        return DDERR_INVALIDPARAMS;
    }

    hr = validate_dd_guid(lpGuid);
    if (FAILED(hr)) {
        return hr;
    }

    dd = alloc_dd_object();
    if (dd == NULL) {
        return DDERR_OUTOFMEMORY;
    }

    *lplpDD = &dd->iface;
    return DD_OK;
}

HRESULT WINAPI DirectDrawCreate(
    GUID *lpGUID,
    LPDIRECTDRAW *lplpDD,
    IUnknown *pUnkOuter)
{
    G9DirectDraw7 *dd;
    HRESULT hr;

    if (lplpDD == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    *lplpDD = NULL;

    if (pUnkOuter != NULL) {
        return CLASS_E_NOAGGREGATION;
    }

    hr = validate_dd_guid(lpGUID);
    if (FAILED(hr)) {
        return hr;
    }

    dd = alloc_dd_object();
    if (dd == NULL) {
        return DDERR_OUTOFMEMORY;
    }

    *lplpDD = &dd->dd1_iface;
    return DD_OK;
}

HRESULT WINAPI DirectDrawCreateClipper(
    DWORD dwFlags,
    LPDIRECTDRAWCLIPPER *lplpDDClipper,
    IUnknown *pUnkOuter)
{
    return create_clipper_obj(dwFlags, lplpDDClipper, pUnkOuter);
}

static void copy_wstr_ascii(WCHAR *dst, DWORD cap, const char *src) {
    DWORD i = 0u;
    if (cap == 0u) {
        return;
    }
    while (i + 1u < cap && src[i] != '\0') {
        dst[i] = (WCHAR)(unsigned char)src[i];
        ++i;
    }
    dst[i] = (WCHAR)0;
}

HRESULT WINAPI DirectDrawEnumerateA(
    LPDDENUMCALLBACKA lpCallback,
    LPVOID lpContext)
{
    char drv_desc[32];
    char drv_name[16];

    if (lpCallback == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    copy_cstr(drv_desc, (DWORD)sizeof(drv_desc), g9_renderer());
    copy_cstr(drv_name, (DWORD)sizeof(drv_name), "display");
    (void)lpCallback(NULL, drv_desc, drv_name, lpContext);
    return DD_OK;
}

HRESULT WINAPI DirectDrawEnumerateW(
    LPDDENUMCALLBACKW lpCallback,
    LPVOID lpContext)
{
    WCHAR drv_desc[32];
    WCHAR drv_name[16];

    if (lpCallback == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    copy_wstr_ascii(drv_desc, 32u, g9_renderer());
    copy_wstr_ascii(drv_name, 16u, "display");
    (void)lpCallback(NULL, drv_desc, drv_name, lpContext);
    return DD_OK;
}

HRESULT WINAPI DirectDrawEnumerateExA(
    LPDDENUMCALLBACKEXA lpCallback,
    LPVOID lpContext,
    DWORD dwFlags)
{
    const DWORD allowed = (DWORD)(DDENUM_ATTACHEDSECONDARYDEVICES |
                                  DDENUM_DETACHEDSECONDARYDEVICES |
                                  DDENUM_NONDISPLAYDEVICES);
    char drv_desc[32];
    char drv_name[16];

    if (lpCallback == NULL || (dwFlags & ~allowed) != 0u) {
        return DDERR_INVALIDPARAMS;
    }
    copy_cstr(drv_desc, (DWORD)sizeof(drv_desc), g9_renderer());
    copy_cstr(drv_name, (DWORD)sizeof(drv_name), "display");
    (void)lpCallback(NULL, drv_desc, drv_name, lpContext, NULL);
    return DD_OK;
}

HRESULT WINAPI DirectDrawEnumerateExW(
    LPDDENUMCALLBACKEXW lpCallback,
    LPVOID lpContext,
    DWORD dwFlags)
{
    const DWORD allowed = (DWORD)(DDENUM_ATTACHEDSECONDARYDEVICES |
                                  DDENUM_DETACHEDSECONDARYDEVICES |
                                  DDENUM_NONDISPLAYDEVICES);
    WCHAR drv_desc[32];
    WCHAR drv_name[16];

    if (lpCallback == NULL || (dwFlags & ~allowed) != 0u) {
        return DDERR_INVALIDPARAMS;
    }
    copy_wstr_ascii(drv_desc, 32u, g9_renderer());
    copy_wstr_ascii(drv_name, 16u, "display");
    (void)lpCallback(NULL, drv_desc, drv_name, lpContext, NULL);
    return DD_OK;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_data_anchor ^= 1u;
        DisableThreadLibraryCalls(hinst);
    } else if (reason == DLL_PROCESS_DETACH) {
        /* Only touch G9XGPU.DLL on explicit FreeLibrary (reserved == NULL). */
        if (reserved == NULL && g_gpu_dd != NULL) {
            if (g_gpu_dd->gpu_owner == G9DD_GPU_PRIMARY) {
                g9_end();
                g_gpu_dd->gpu_owner = G9DD_GPU_NONE;
            }
            g_gpu_dd = NULL;
        }
    }
    return TRUE;
}
