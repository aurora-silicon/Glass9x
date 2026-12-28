/*
 * DXDEMO.EXE - Real Win32 i486 Direct3D 7 client for Glass9x G9XD3D.DLL.
 *
 * Renders a known Gouraud-shaded RGB triangle plus triangle-strip, flat-shaded
 * indexed triangle-fan, indexed triangle-list, and back-face culled checks
 * through the real IDirect3DDevice7 COM vtable, verifies rendered pixels via
 * G9D3DReadPixel, presents to a real Win32 window HDC via G9D3DPresent, and
 * emits only fixed sanitized COM1 diagnostic markers (no audio, no paths or
 * machine identifiers).
 */
#include "g9xd3d.h"

#define DEMO_W 320u
#define DEMO_H 240u
#define BG_COLOR 0xFF102030u

/* Non-zero initialized writable global guarantees a non-zero PE32 BaseOfData. */
static volatile DWORD g_data_anchor = 0x444D3347u;

static const GUID g_iid_iunknown = G9D3D_IID_IUNKNOWN_INIT;
static const GUID g_iid_idirect3ddevice7 = G9D3D_IID_IDIRECT3DDEVICE7_INIT;
static const GUID g_iid_idirectdrawsurface7 = G9D3D_IID_IDIRECTDRAWSURFACE7_INIT;
static const GUID g_iid_unsupported = {
    0xf5049e77u, 0x4861u, 0x11d2u,
    { 0xa4u, 0x07u, 0x00u, 0xa0u, 0xc9u, 0x06u, 0x29u, 0xa8u }
};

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

/* =========================================================================
 * Minimal real IDirectDrawSurface7 COM surface (all 49 stdcall vtable slots)
 * for validating and exercising G9XD3D.DLL texture support without DDRAW.DLL.
 * ========================================================================= */

typedef struct DemoSurface7 {
    IDirectDrawSurface7 iface;
    LONG refcount;
    DWORD width;
    DWORD height;
    LONG pitch;
    DWORD locked;
    DWORD caps;
    DWORD mip_count;
    struct DemoSurface7 *next_mip;
    DDPIXELFORMAT ddpf;
    void *pixels;
} DemoSurface7;

static HRESULT STDMETHODCALLTYPE surf_QueryInterface(
    IDirectDrawSurface7 *This,
    REFIID riid,
    void **ppv)
{
    DemoSurface7 *s = (DemoSurface7 *)This;
    if (ppv == NULL) {
        return E_POINTER;
    }
    *ppv = NULL;
    if (riid == NULL) {
        return E_INVALIDARG;
    }
    if (guid_equal(riid, &g_iid_iunknown) || guid_equal(riid, &g_iid_idirectdrawsurface7)) {
        ++s->refcount;
        *ppv = This;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE surf_AddRef(IDirectDrawSurface7 *This) {
    DemoSurface7 *s = (DemoSurface7 *)This;
    ++s->refcount;
    return (ULONG)s->refcount;
}

static ULONG STDMETHODCALLTYPE surf_Release(IDirectDrawSurface7 *This) {
    DemoSurface7 *s = (DemoSurface7 *)This;
    if (s->refcount > 0) {
        --s->refcount;
    }
    return (ULONG)s->refcount;
}

static HRESULT STDMETHODCALLTYPE surf_GetPixelFormat(
    IDirectDrawSurface7 *This,
    LPDDPIXELFORMAT lpDDPixelFormat)
{
    DemoSurface7 *s = (DemoSurface7 *)This;
    if (lpDDPixelFormat == NULL || lpDDPixelFormat->dwSize != (DWORD)sizeof(DDPIXELFORMAT)) {
        return DDERR_INVALIDPARAMS;
    }
    *lpDDPixelFormat = s->ddpf;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_GetSurfaceDesc(
    IDirectDrawSurface7 *This,
    LPDDSURFACEDESC2 lpDDSurfaceDesc)
{
    DemoSurface7 *s = (DemoSurface7 *)This;
    if (lpDDSurfaceDesc == NULL || lpDDSurfaceDesc->dwSize != (DWORD)sizeof(DDSURFACEDESC2)) {
        return DDERR_INVALIDPARAMS;
    }
    lpDDSurfaceDesc->dwFlags =
        DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT;
    lpDDSurfaceDesc->dwWidth = s->width;
    lpDDSurfaceDesc->dwHeight = s->height;
    lpDDSurfaceDesc->lPitch = s->pitch;
    lpDDSurfaceDesc->ddpfPixelFormat = s->ddpf;
    lpDDSurfaceDesc->ddsCaps.dwCaps = s->caps;
    lpDDSurfaceDesc->ddsCaps.dwCaps2 = 0u;
    if (s->mip_count > 0u) {
        lpDDSurfaceDesc->dwFlags |= DDSD_MIPMAPCOUNT;
        lpDDSurfaceDesc->dwMipMapCount = s->mip_count;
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
    DemoSurface7 *s = (DemoSurface7 *)This;
    (void)dwFlags;
    if (lpDestRect != NULL || hEvent != NULL || lpDDSurfaceDesc == NULL ||
        lpDDSurfaceDesc->dwSize != (DWORD)sizeof(DDSURFACEDESC2)) {
        return DDERR_INVALIDPARAMS;
    }
    if (s->locked != 0u) {
        return DDERR_SURFACEBUSY;
    }
    s->locked = 1u;
    lpDDSurfaceDesc->dwFlags =
        DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_LPSURFACE | DDSD_PIXELFORMAT;
    lpDDSurfaceDesc->dwWidth = s->width;
    lpDDSurfaceDesc->dwHeight = s->height;
    lpDDSurfaceDesc->lPitch = s->pitch;
    lpDDSurfaceDesc->lpSurface = s->pixels;
    lpDDSurfaceDesc->ddpfPixelFormat = s->ddpf;
    lpDDSurfaceDesc->ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
    lpDDSurfaceDesc->ddsCaps.dwCaps2 = 0u;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_Unlock(IDirectDrawSurface7 *This, LPRECT lpRect) {
    DemoSurface7 *s = (DemoSurface7 *)This;
    (void)lpRect;
    if (s->locked == 0u) {
        return DDERR_NOTLOCKED;
    }
    s->locked = 0u;
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE surf_AddAttachedSurface(IDirectDrawSurface7 *T, LPDIRECTDRAWSURFACE7 a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_AddOverlayDirtyRect(IDirectDrawSurface7 *T, LPRECT a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_Blt(IDirectDrawSurface7 *T, LPRECT a, LPDIRECTDRAWSURFACE7 b, LPRECT c, DWORD d, LPDDBLTFX e) { (void)T; (void)a; (void)b; (void)c; (void)d; (void)e; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_BltBatch(IDirectDrawSurface7 *T, LPDDBLTBATCH a, DWORD b, DWORD c) { (void)T; (void)a; (void)b; (void)c; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_BltFast(IDirectDrawSurface7 *T, DWORD a, DWORD b, LPDIRECTDRAWSURFACE7 c, LPRECT d, DWORD e) { (void)T; (void)a; (void)b; (void)c; (void)d; (void)e; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_DeleteAttachedSurface(IDirectDrawSurface7 *T, DWORD a, LPDIRECTDRAWSURFACE7 b) { (void)T; (void)a; (void)b; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_EnumAttachedSurfaces(IDirectDrawSurface7 *T, LPVOID a, LPDDENUMSURFACESCALLBACK7 b) { (void)T; (void)a; (void)b; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_EnumOverlayZOrders(IDirectDrawSurface7 *T, DWORD a, LPVOID b, LPDDENUMSURFACESCALLBACK7 c) { (void)T; (void)a; (void)b; (void)c; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_Flip(IDirectDrawSurface7 *T, LPDIRECTDRAWSURFACE7 a, DWORD b) { (void)T; (void)a; (void)b; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetAttachedSurface(
    IDirectDrawSurface7 *T,
    LPDDSCAPS2 a,
    LPDIRECTDRAWSURFACE7 *b)
{
    DemoSurface7 *s = (DemoSurface7 *)T;
    if (b) *b = NULL;
    if (!a || !b) return DDERR_INVALIDPARAMS;
    if (s->next_mip != NULL && (a->dwCaps & DDSCAPS_MIPMAP) != 0u) {
        ++s->next_mip->refcount;
        *b = &s->next_mip->iface;
        return DD_OK;
    }
    return DDERR_NOTFOUND;
}
static HRESULT STDMETHODCALLTYPE surf_GetBltStatus(IDirectDrawSurface7 *T, DWORD a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetCaps(IDirectDrawSurface7 *T, LPDDSCAPS2 a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetClipper(IDirectDrawSurface7 *T, LPDIRECTDRAWCLIPPER *a) { (void)T; if (a) *a = NULL; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetColorKey(IDirectDrawSurface7 *T, DWORD a, LPDDCOLORKEY b) { (void)T; (void)a; (void)b; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetDC(IDirectDrawSurface7 *T, HDC *a) { (void)T; if (a) *a = NULL; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetFlipStatus(IDirectDrawSurface7 *T, DWORD a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetOverlayPosition(IDirectDrawSurface7 *T, LPLONG a, LPLONG b) { (void)T; (void)a; (void)b; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetPalette(IDirectDrawSurface7 *T, LPDIRECTDRAWPALETTE *a) { (void)T; if (a) *a = NULL; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_Initialize(IDirectDrawSurface7 *T, LPDIRECTDRAW a, LPDDSURFACEDESC2 b) { (void)T; (void)a; (void)b; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_IsLost(IDirectDrawSurface7 *T) { (void)T; return DD_OK; }
static HRESULT STDMETHODCALLTYPE surf_ReleaseDC(IDirectDrawSurface7 *T, HDC a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_Restore(IDirectDrawSurface7 *T) { (void)T; return DD_OK; }
static HRESULT STDMETHODCALLTYPE surf_SetClipper(IDirectDrawSurface7 *T, LPDIRECTDRAWCLIPPER a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_SetColorKey(IDirectDrawSurface7 *T, DWORD a, LPDDCOLORKEY b) { (void)T; (void)a; (void)b; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_SetOverlayPosition(IDirectDrawSurface7 *T, LONG a, LONG b) { (void)T; (void)a; (void)b; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_SetPalette(IDirectDrawSurface7 *T, LPDIRECTDRAWPALETTE a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_UpdateOverlay(IDirectDrawSurface7 *T, LPRECT a, LPDIRECTDRAWSURFACE7 b, LPRECT c, DWORD d, LPDDOVERLAYFX e) { (void)T; (void)a; (void)b; (void)c; (void)d; (void)e; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_UpdateOverlayDisplay(IDirectDrawSurface7 *T, DWORD a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_UpdateOverlayZOrder(IDirectDrawSurface7 *T, DWORD a, LPDIRECTDRAWSURFACE7 b) { (void)T; (void)a; (void)b; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetDDInterface(IDirectDrawSurface7 *T, LPVOID *a) { (void)T; if (a) *a = NULL; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_PageLock(IDirectDrawSurface7 *T, DWORD a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_PageUnlock(IDirectDrawSurface7 *T, DWORD a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_SetSurfaceDesc(IDirectDrawSurface7 *T, LPDDSURFACEDESC2 a, DWORD b) { (void)T; (void)a; (void)b; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_SetPrivateData(IDirectDrawSurface7 *T, REFGUID a, LPVOID b, DWORD c, DWORD d) { (void)T; (void)a; (void)b; (void)c; (void)d; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetPrivateData(IDirectDrawSurface7 *T, REFGUID a, LPVOID b, LPDWORD c) { (void)T; (void)a; (void)b; (void)c; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_FreePrivateData(IDirectDrawSurface7 *T, REFGUID a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetUniquenessValue(IDirectDrawSurface7 *T, LPDWORD a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_ChangeUniquenessValue(IDirectDrawSurface7 *T) { (void)T; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_SetPriority(IDirectDrawSurface7 *T, DWORD a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetPriority(IDirectDrawSurface7 *T, LPDWORD a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_SetLOD(IDirectDrawSurface7 *T, DWORD a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE surf_GetLOD(IDirectDrawSurface7 *T, LPDWORD a) { (void)T; (void)a; return DDERR_UNSUPPORTED; }

static const IDirectDrawSurface7Vtbl g_demo_surf_vtbl = {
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

static void zero_bytes(void *ptr, DWORD len) {
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    DWORD i;
    for (i = 0u; i < len; ++i) {
        p[i] = 0u;
    }
}

static void com1_write(const char *s) {
    for (; *s; ++s) {
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s), "d"((WORD)0x3f8));
    }
}

static void init_demo_surface(
    DemoSurface7 *s,
    DWORD width,
    DWORD height,
    LONG pitch,
    DWORD bpp,
    DWORD flags,
    DWORD rmask,
    DWORD gmask,
    DWORD bmask,
    DWORD amask,
    void *pixels)
{
    zero_bytes(s, (DWORD)sizeof(*s));
    s->iface.lpVtbl = (IDirectDrawSurface7Vtbl *)&g_demo_surf_vtbl;
    s->refcount = 1;
    s->width = width;
    s->height = height;
    s->pitch = pitch;
    s->caps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
    s->mip_count = 0u;
    s->next_mip = NULL;
    s->pixels = pixels;
    s->ddpf.dwSize = (DWORD)sizeof(DDPIXELFORMAT);
    s->ddpf.dwFlags = flags;
    s->ddpf.dwRGBBitCount = bpp;
    s->ddpf.dwRBitMask = rmask;
    s->ddpf.dwGBitMask = gmask;
    s->ddpf.dwBBitMask = bmask;
    s->ddpf.dwRGBAlphaBitMask = amask;
}

typedef struct EnumFmtState {
    DWORD count;
    DWORD cancel_after_one;
    DWORD saw_argb;
    DWORD saw_xrgb, saw_565;
} EnumFmtState;

static HRESULT CALLBACK enum_fmt_cb(DDPIXELFORMAT *pf, void *ctx) {
    EnumFmtState *st = (EnumFmtState *)ctx;
    if (pf == NULL || pf->dwSize != (DWORD)sizeof(DDPIXELFORMAT)) {
        return (HRESULT)D3DENUMRET_CANCEL;
    }
    ++st->count;
    if (pf->dwFlags == DDPF_RGB && pf->dwRGBBitCount == 16u &&
        pf->dwRBitMask == 0xf800u && pf->dwGBitMask == 0x7e0u &&
        pf->dwBBitMask == 31u && !pf->dwRGBAlphaBitMask) st->saw_565 = 1u;
    if (pf->dwRGBBitCount == 32u &&
        pf->dwRBitMask == 0x00FF0000u &&
        pf->dwGBitMask == 0x0000FF00u &&
        pf->dwBBitMask == 0x000000FFu) {
        if (pf->dwFlags == (DDPF_RGB | DDPF_ALPHAPIXELS) &&
            pf->dwRGBAlphaBitMask == 0xFF000000u) {
            st->saw_argb = 1u;
        } else if (pf->dwFlags == DDPF_RGB && pf->dwRGBAlphaBitMask == 0u) {
            st->saw_xrgb = 1u;
        }
    }
    return st->cancel_after_one ? (HRESULT)D3DENUMRET_CANCEL : (HRESULT)D3DENUMRET_OK;
}

static void init_tl_vertex_uv(
    D3DTLVERTEX *v,
    float sx,
    float sy,
    float sz,
    float rhw,
    D3DCOLOR color,
    float tu,
    float tv)
{
    v->sx = sx;
    v->sy = sy;
    v->sz = sz;
    v->rhw = rhw;
    v->color = color;
    v->specular = 0u;
    v->tu = tu;
    v->tv = tv;
}

static void init_tl_vertex(
    D3DTLVERTEX *v,
    float sx,
    float sy,
    float sz,
    float rhw,
    D3DCOLOR color)
{
    init_tl_vertex_uv(v, sx, sy, sz, rhw, color, 0.0f, 0.0f);
}

static float make_nan(void) {
    union {
        DWORD u;
        float f;
    } bits;
    bits.u = 0x7FC00000u;
    return bits.f;
}

static int chan_r(D3DCOLOR c) { return (int)((c >> 16) & 0xFFu); }
static int chan_g(D3DCOLOR c) { return (int)((c >> 8) & 0xFFu); }
static int chan_b(D3DCOLOR c) { return (int)(c & 0xFFu); }
static int chan_a(D3DCOLOR c) { return (int)((c >> 24) & 0xFFu); }

static int check_com_and_caps(IDirect3DDevice7 *dev) {
    IDirect3DDevice7 *dup = NULL;
    IUnknown *unk = NULL;
    IDirect3DDevice7 *qi_dev = NULL;
    void *bad_qi = (void *)1;
    D3DDEVICEDESC7 caps;
    D3DVIEWPORT7 vp;
    DWORD passes = 0u;
    DWORD val = 0u;

    /* Bounds rejection on factory (0x0 and > 640x480) + single-context guard. */
    if (G9D3DCreateDevice7(0u, DEMO_H, &dup) != DDERR_INVALIDPARAMS || dup != NULL) {
        return 0;
    }
    if (G9D3DCreateDevice7(G9D3D_MAX_WIDTH + 1u, DEMO_H, &dup) != DDERR_INVALIDPARAMS ||
        dup != NULL) {
        return 0;
    }
    if (SUCCEEDED(G9D3DCreateDevice7(DEMO_W, DEMO_H, &dup)) || dup != NULL) {
        return 0;
    }

    /* AddRef / Release refcount progression. */
    if (IDirect3DDevice7_AddRef(dev) != 2u || IDirect3DDevice7_Release(dev) != 1u) {
        return 0;
    }

    /* QueryInterface for IUnknown and IDirect3DDevice7. */
    if (IDirect3DDevice7_QueryInterface(dev, &g_iid_iunknown, (void **)&unk) != S_OK ||
        unk == NULL) {
        return 0;
    }
    if (unk->lpVtbl->Release(unk) != 1u) {
        return 0;
    }

    if (IDirect3DDevice7_QueryInterface(dev, &g_iid_idirect3ddevice7, (void **)&qi_dev) != S_OK ||
        qi_dev != dev) {
        return 0;
    }
    if (IDirect3DDevice7_Release(qi_dev) != 1u) {
        return 0;
    }

    /* Unsupported IID must return E_NOINTERFACE and clear output pointer. */
    if (IDirect3DDevice7_QueryInterface(dev, &g_iid_unsupported, &bad_qi) != E_NOINTERFACE ||
        bad_qi != NULL) {
        return 0;
    }

    /* Truthful capabilities and default viewport / render states. */
    zero_bytes(&caps, (DWORD)sizeof(caps));
    if (IDirect3DDevice7_GetCaps(dev, &caps) != D3D_OK) {
        return 0;
    }
    if ((caps.dwDevCaps & (D3DDEVCAPS_DRAWPRIMTLVERTEX | D3DDEVCAPS_TEXTURESYSTEMMEMORY)) !=
            (D3DDEVCAPS_DRAWPRIMTLVERTEX | D3DDEVCAPS_TEXTURESYSTEMMEMORY) ||
        caps.dwDeviceRenderBitDepth != DDBD_32 ||
        caps.dwDeviceZBufferBitDepth != DDBD_16 ||
        caps.dwMinTextureWidth != 1u || caps.dwMinTextureHeight != 1u ||
        caps.dwMaxTextureWidth != G9D3D_MAX_TEX_DIM ||
        caps.dwMaxTextureHeight != G9D3D_MAX_TEX_DIM ||
        caps.dwMaxTextureRepeat != 32u ||
        caps.dwStencilCaps != 0u ||
        (caps.dwFVFCaps & D3DFVFCAPS_TEXCOORDCOUNTMASK) != 8u ||
        caps.wMaxTextureBlendStages != 1u || caps.wMaxSimultaneousTextures != 1u ||
        caps.wMaxUserClipPlanes != 6u ||
        (caps.dpcTriCaps.dwMiscCaps & D3DPMISCCAPS_MASKZ) == 0u ||
        caps.dpcTriCaps.dwRasterCaps !=
            (D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_SUBPIXEL |
             D3DPRASTERCAPS_ZBIAS | D3DPRASTERCAPS_FOGVERTEX |
             D3DPRASTERCAPS_FOGRANGE | D3DPRASTERCAPS_MIPMAPLODBIAS) ||
        caps.dpcTriCaps.dwZCmpCaps != 0xffu ||
        caps.dpcTriCaps.dwAlphaCmpCaps != 0xffu ||
        caps.dpcTriCaps.dwSrcBlendCaps !=
            (D3DPBLENDCAPS_ZERO | D3DPBLENDCAPS_ONE | D3DPBLENDCAPS_SRCALPHA |
             D3DPBLENDCAPS_DESTCOLOR | D3DPBLENDCAPS_BOTHSRCALPHA) ||
        caps.dpcTriCaps.dwDestBlendCaps !=
            (D3DPBLENDCAPS_ZERO | D3DPBLENDCAPS_ONE | D3DPBLENDCAPS_SRCCOLOR | D3DPBLENDCAPS_INVSRCCOLOR |
             D3DPBLENDCAPS_INVSRCALPHA) ||
        caps.dpcTriCaps.dwShadeCaps !=
            (D3DPSHADECAPS_COLORFLATRGB | D3DPSHADECAPS_COLORGOURAUDRGB |
             D3DPSHADECAPS_ALPHAFLATBLEND | D3DPSHADECAPS_ALPHAGOURAUDBLEND |
             D3DPSHADECAPS_FOGFLAT | D3DPSHADECAPS_FOGGOURAUD) ||
        (caps.dpcTriCaps.dwTextureCaps & D3DPTEXTURECAPS_PERSPECTIVE) == 0u ||
        (caps.dpcTriCaps.dwTextureCaps & D3DPTEXTURECAPS_ALPHA) == 0u ||
        caps.dpcTriCaps.dwTextureFilterCaps !=
            (D3DPTFILTERCAPS_LINEAR | D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MAGFLINEAR |
             D3DPTFILTERCAPS_NEAREST | D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MAGFPOINT |
             D3DPTFILTERCAPS_MIPFPOINT | D3DPTFILTERCAPS_MIPNEAREST | D3DPTFILTERCAPS_MIPLINEAR) ||
        caps.dpcTriCaps.dwTextureBlendCaps !=
            (D3DPTBLENDCAPS_DECAL | D3DPTBLENDCAPS_MODULATE |
             D3DPTBLENDCAPS_MODULATEALPHA | D3DPTBLENDCAPS_COPY) ||
        caps.dpcTriCaps.dwTextureAddressCaps !=
            (D3DPTADDRESSCAPS_WRAP | D3DPTADDRESSCAPS_CLAMP | D3DPTADDRESSCAPS_INDEPENDENTUV) ||
        caps.dwTextureOpCaps !=
            (D3DTEXOPCAPS_DISABLE | D3DTEXOPCAPS_SELECTARG1 |
             D3DTEXOPCAPS_SELECTARG2 | D3DTEXOPCAPS_MODULATE)) {
        return 0;
    }

    /* Texture format enumeration (ARGB, XRGB, RGB565, respects CANCEL). */
    {
        EnumFmtState st;
        zero_bytes(&st, (DWORD)sizeof(st));
        if (IDirect3DDevice7_EnumTextureFormats(dev, enum_fmt_cb, &st) != D3D_OK ||
            st.count != 3u || !st.saw_565 || st.saw_argb == 0u || st.saw_xrgb == 0u) {
            return 0;
        }
        zero_bytes(&st, (DWORD)sizeof(st));
        st.cancel_after_one = 1u;
        if (IDirect3DDevice7_EnumTextureFormats(dev, enum_fmt_cb, &st) != D3D_OK ||
            st.count != 1u) {
            return 0;
        }
    }

    zero_bytes(&vp, (DWORD)sizeof(vp));
    if (IDirect3DDevice7_GetViewport(dev, &vp) != D3D_OK) {
        return 0;
    }
    if (vp.dwX != 0u || vp.dwY != 0u || vp.dwWidth != DEMO_W || vp.dwHeight != DEMO_H ||
        vp.dvMinZ != 0.0f || vp.dvMaxZ != 1.0f) {
        return 0;
    }
    if (IDirect3DDevice7_SetViewport(dev, &vp) != D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_CULLMODE, &val) != D3D_OK ||
        val != D3DCULL_CCW) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE) != D3D_OK ||
        IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_CULLMODE, &val) != D3D_OK ||
        val != D3DCULL_NONE ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_CCW) != D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_SHADEMODE, &val) != D3D_OK ||
        val != D3DSHADE_GOURAUD) {
        return 0;
    }

    /* Depth, blend, and texture stage state defaults + round-trips (restored to default). */
    if (IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_ZENABLE, &val) != D3D_OK ||
        val != D3DZB_FALSE ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE) != D3D_OK ||
        IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_ZENABLE, &val) != D3D_OK ||
        val != D3DZB_TRUE ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_FALSE) != D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, &val) != D3D_OK ||
        val != 1u ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, 0u) != D3D_OK ||
        IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, &val) != D3D_OK ||
        val != 0u ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, 1u) != D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_ZFUNC, &val) != D3D_OK ||
        val != (DWORD)D3DCMP_LESSEQUAL ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS) != D3D_OK ||
        IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_ZFUNC, &val) != D3D_OK ||
        val != (DWORD)D3DCMP_LESS ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL) != D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, &val) != D3D_OK ||
        val != 0u ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, 1u) != D3D_OK ||
        IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, &val) != D3D_OK ||
        val != 1u ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, 0u) != D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_SRCBLEND, &val) != D3D_OK ||
        val != (DWORD)D3DBLEND_ONE ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA) != D3D_OK ||
        IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_DESTBLEND, &val) != D3D_OK ||
        val != (DWORD)D3DBLEND_ZERO ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA) != D3D_OK) {
        return 0;
    }
    {
        IDirectDrawSurface7 *bound = (IDirectDrawSurface7 *)1;
        if (IDirect3DDevice7_GetTexture(dev, 0u, &bound) != D3D_OK || bound != NULL ||
            IDirect3DDevice7_SetTexture(dev, 0u, NULL) != D3D_OK) {
            return 0;
        }
    }
    if (IDirect3DDevice7_GetTextureStageState(dev, 0u, D3DTSS_COLOROP, &val) != D3D_OK ||
        val != (DWORD)D3DTOP_MODULATE ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_SELECTARG1) != D3D_OK ||
        IDirect3DDevice7_GetTextureStageState(dev, 0u, D3DTSS_COLOROP, &val) != D3D_OK ||
        val != (DWORD)D3DTOP_SELECTARG1 ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_MODULATE) != D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_GetTextureStageState(dev, 0u, D3DTSS_ADDRESSU, &val) != D3D_OK ||
        val != (DWORD)D3DTADDRESS_WRAP ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP) != D3D_OK ||
        IDirect3DDevice7_GetTextureStageState(dev, 0u, D3DTSS_ADDRESSU, &val) != D3D_OK ||
        val != (DWORD)D3DTADDRESS_CLAMP ||
        IDirect3DDevice7_GetTextureStageState(dev, 0u, D3DTSS_ADDRESSV, &val) != D3D_OK ||
        val != (DWORD)D3DTADDRESS_WRAP ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP) != D3D_OK ||
        IDirect3DDevice7_SetTextureStageState(dev, 1u, D3DTSS_COLOROP, D3DTOP_DISABLE) != D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_ValidateDevice(dev, &passes) != D3D_OK || passes != 1u) {
        return 0;
    }

    return 1;
}

static int check_validation_and_unsupported(IDirect3DDevice7 *dev) {
    D3DTLVERTEX tri[3];
    WORD bad_idx[3];
    D3DRECT sub_rect;
    D3DVIEWPORT7 sub_vp;
    D3DMATRIX mat;

    init_tl_vertex(&tri[0], 10.0f, 10.0f, 0.5f, 1.0f, 0xFFFF0000u);
    init_tl_vertex(&tri[1], 30.0f, 10.0f, 0.5f, 1.0f, 0xFF00FF00u);
    init_tl_vertex(&tri[2], 20.0f, 30.0f, 0.5f, 1.0f, 0xFF0000FFu);

    /* Scene state machine enforcement. */
    if (IDirect3DDevice7_EndScene(dev) != D3DERR_SCENE_NOT_IN_SCENE) {
        return 0;
    }
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX,
                                       tri, 3u, 0u) != D3DERR_SCENE_NOT_IN_SCENE) {
        return 0;
    }
    if (IDirect3DDevice7_BeginScene(dev) != D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_BeginScene(dev) != D3DERR_SCENE_IN_SCENE) {
        return 0;
    }

    /* Unsupported clear flags, out-of-range Z, & empty clear rects must fail explicitly. */
    if (IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_STENCIL, 0u, 1.0f, 0u) !=
        D3DERR_STENCILBUFFER_NOTPRESENT) {
        return 0;
    }
    if (IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_ZBUFFER, 0u, 1.5f, 0u) !=
        DDERR_INVALIDPARAMS) {
        return 0;
    }
    if (IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_ZBUFFER, 0u, make_nan(), 0u) !=
        DDERR_INVALIDPARAMS) {
        return 0;
    }
    sub_rect.x1 = 0; sub_rect.y1 = 0; sub_rect.x2 = 0; sub_rect.y2 = 16;
    if (IDirect3DDevice7_Clear(dev, 1u, &sub_rect, D3DCLEAR_TARGET, BG_COLOR, 1.0f, 0u) !=
        DDERR_INVALIDPARAMS) {
        return 0;
    }

    /* The viewport cannot extend beyond the render target. */
    sub_vp.dwX = 319u; sub_vp.dwY = 8u; sub_vp.dwWidth = 64u; sub_vp.dwHeight = 64u;
    sub_vp.dvMinZ = 0.0f; sub_vp.dvMaxZ = 1.0f;
    if (IDirect3DDevice7_SetViewport(dev, &sub_vp) != DDERR_INVALIDPARAMS) {
        return 0;
    }

    /* Unsupported render states, texture stage states, and fixed-function T&L entry points. */
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_USEW) !=
        DDERR_UNSUPPORTED) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_GREATER) !=
        D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_DESTALPHA) !=
        DDERR_UNSUPPORTED) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_DESTCOLOR) !=
        D3D_OK ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA) !=
        D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE) !=
        D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL) != D3D_OK ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA) != D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHAFUNC, 0) !=
        DDERR_INVALIDPARAMS) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGENABLE, TRUE) !=
        D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FILLMODE, D3DFILL_WIREFRAME) !=
        DDERR_UNSUPPORTED) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_PHONG) !=
        DDERR_UNSUPPORTED) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, TRUE) !=
        D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREPERSPECTIVE, TRUE) !=
        D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_SetTexture(dev, 1u, NULL) != DDERR_UNSUPPORTED) {
        return 0;
    }
    if (IDirect3DDevice7_SetTexture(dev, 8u, NULL) != DDERR_INVALIDPARAMS) {
        return 0;
    }
    if (IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MAGFILTER, D3DTFG_LINEAR) !=
        D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MINFILTER, D3DTFN_LINEAR) !=
        D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGENABLE, FALSE) != D3D_OK ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MAGFILTER, D3DTFG_POINT) != D3D_OK ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MINFILTER, D3DTFN_POINT) != D3D_OK)
        return 0;
    if (IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MIPFILTER, D3DTFP_POINT) !=
        D3D_OK ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MIPFILTER, D3DTFP_NONE) !=
        D3D_OK ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MIPFILTER, D3DTFP_LINEAR) !=
        DDERR_UNSUPPORTED) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGTABLEMODE, D3DFOG_LINEAR) !=
        DDERR_UNSUPPORTED) {
        return 0;
    }
    if (IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG1,
                                              D3DTA_TEXTURE | D3DTA_COMPLEMENT) !=
        DDERR_UNSUPPORTED) {
        return 0;
    }
    if (IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ADDRESSU, D3DTADDRESS_MIRROR) !=
        DDERR_UNSUPPORTED) {
        return 0;
    }
    if (IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_ADD) !=
        DDERR_UNSUPPORTED) {
        return 0;
    }
    if (IDirect3DDevice7_SetTextureStageState(dev, 1u, D3DTSS_COLOROP, D3DTOP_MODULATE) !=
        DDERR_UNSUPPORTED) {
        return 0;
    }
    /* Unsupported texture dimensions and overlapping color masks fail before Lock/GPU upload. */
    {
        DemoSurface7 bad_surf;
        DWORD dummy_px[4];
        DWORD passes = 0u;
        dummy_px[0] = 0u; dummy_px[1] = 0u; dummy_px[2] = 0u; dummy_px[3] = 0u;
        init_demo_surface(&bad_surf, G9D3D_MAX_TEX_DIM + 1u, 4u,
                          (LONG)((G9D3D_MAX_TEX_DIM + 1u) * 4u), 32u,
                          DDPF_RGB | DDPF_ALPHAPIXELS,
                          0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u, dummy_px);
        if (IDirect3DDevice7_SetTexture(dev, 0u, &bad_surf.iface) != D3DERR_TEXTURE_BADSIZE) {
            return 0;
        }
        init_demo_surface(&bad_surf, 2u, 2u, 4, 16u, DDPF_RGB,
                          0x0000F800u, 0x00000FE0u, 0x0000001Fu, 0u, dummy_px);
        if (IDirect3DDevice7_SetTexture(dev, 0u, &bad_surf.iface) != D3DERR_WRONGTEXTUREFORMAT) {
            return 0;
        }
        if (IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG2, D3DTA_TEXTURE) !=
                D3D_OK ||
            SUCCEEDED(IDirect3DDevice7_ValidateDevice(dev, &passes)) ||
            passes != 0u ||
            IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG2, D3DTA_CURRENT) !=
                D3D_OK) {
            return 0;
        }
    }
    zero_bytes(&mat, (DWORD)sizeof(mat));
    mat._11 = mat._22 = mat._33 = mat._44 = 1.0f;
    if (IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mat) != D3D_OK) {
        return 0;
    }

    /* Invalid FVF (TEX9 > 8), unsupported primitive type, bad vertex Z/NaN, bad index. */
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_XYZRHW | D3DFVF_NORMAL,
                                       tri, 3u, 0u) != D3DERR_INVALIDVERTEXFORMAT) {
        return 0;
    }
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST,
                                       D3DFVF_XYZRHW | D3DFVF_DIFFUSE | (9u << D3DFVF_TEXCOUNT_SHIFT),
                                       tri, 3u, 0u) != D3DERR_INVALIDVERTEXFORMAT) {
        return 0;
    }
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_LINELIST, D3DFVF_TLVERTEX,
                                       tri, 3u, 0u) != DDERR_UNSUPPORTED) {
        return 0;
    }
    tri[1].sz = 1.5f;
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX,
                                       tri, 3u, 0u) != DDERR_INVALIDPARAMS) {
        return 0;
    }
    tri[1].sz = 0.5f;
    tri[2].sx = make_nan();
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX,
                                       tri, 3u, 0u) != DDERR_INVALIDPARAMS) {
        return 0;
    }
    tri[2].sx = 20.0f;
    bad_idx[0] = 0u; bad_idx[1] = 1u; bad_idx[2] = 3u;
    if (IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX,
                                              tri, 3u, bad_idx, 3u, 0u) != DDERR_INVALIDPARAMS) {
        return 0;
    }

    if (IDirect3DDevice7_EndScene(dev) != D3D_OK) {
        return 0;
    }
    return 1;
}

static int render_demo_scene(IDirect3DDevice7 *dev) {
    D3DTLVERTEX main_tri[3];
    D3DTLVERTEX culled_tri[3];
    D3DTLVERTEX strip_quad[4];
    D3DTLVERTEX fan_quad[4];
    WORD fan_idx[4];
    D3DTLVERTEX idx_tri[3];
    WORD list_idx[3];

    if (IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_TARGET, BG_COLOR, 1.0f, 0u) != D3D_OK) {
        return 0;
    }
    if (IDirect3DDevice7_BeginScene(dev) != D3D_OK) {
        return 0;
    }

    /* 1. Main Gouraud-shaded RGB triangle (CW front face under default D3DCULL_CCW). */
    init_tl_vertex(&main_tri[0], 160.0f,  20.0f, 0.5f, 1.0f, 0xFFFF0000u); /* Top: Red */
    init_tl_vertex(&main_tri[1], 280.0f, 220.0f, 0.5f, 1.0f, 0xFF00FF00u); /* Right: Green */
    init_tl_vertex(&main_tri[2],  40.0f, 220.0f, 0.5f, 1.0f, 0xFF0000FFu); /* Left: Blue */
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX,
                                       main_tri, 3u, 0u) != D3D_OK) {
        IDirect3DDevice7_EndScene(dev);
        return 0;
    }

    /* 2. Counter-clockwise triangle that MUST be culled under default D3DCULL_CCW. */
    init_tl_vertex(&culled_tri[0], 10.0f,  70.0f, 0.5f, 1.0f, 0xFFFFFFFFu);
    init_tl_vertex(&culled_tri[1], 10.0f, 120.0f, 0.5f, 1.0f, 0xFFFFFFFFu);
    init_tl_vertex(&culled_tri[2], 40.0f, 120.0f, 0.5f, 1.0f, 0xFFFFFFFFu);
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX,
                                       culled_tri, 3u, 0u) != D3D_OK) {
        IDirect3DDevice7_EndScene(dev);
        return 0;
    }

    /* 3. Triangle strip quad in top-left (10..50, 10..50), verifying odd-triangle flip. */
    init_tl_vertex(&strip_quad[0], 10.0f, 50.0f, 0.5f, 1.0f, 0xFF00E0E0u);
    init_tl_vertex(&strip_quad[1], 10.0f, 10.0f, 0.5f, 1.0f, 0xFF00E0E0u);
    init_tl_vertex(&strip_quad[2], 50.0f, 50.0f, 0.5f, 1.0f, 0xFF00E0E0u);
    init_tl_vertex(&strip_quad[3], 50.0f, 10.0f, 0.5f, 1.0f, 0xFF00E0E0u);
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX,
                                       strip_quad, 4u, 0u) != D3D_OK) {
        IDirect3DDevice7_EndScene(dev);
        return 0;
    }

    /* 4. Indexed triangle fan quad in top-right (270..310, 10..50) with flat shading. */
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT) != D3D_OK) {
        IDirect3DDevice7_EndScene(dev);
        return 0;
    }
    init_tl_vertex(&fan_quad[0], 270.0f, 10.0f, 0.5f, 1.0f, 0xFF111111u); /* Hub */
    init_tl_vertex(&fan_quad[1], 310.0f, 10.0f, 0.5f, 1.0f, 0xFFE0E000u); /* Wedge 0: Yellow */
    init_tl_vertex(&fan_quad[2], 310.0f, 50.0f, 0.5f, 1.0f, 0xFFE000E0u); /* Wedge 1: Magenta */
    init_tl_vertex(&fan_quad[3], 270.0f, 50.0f, 0.5f, 1.0f, 0xFF222222u);
    fan_idx[0] = 0u; fan_idx[1] = 1u; fan_idx[2] = 2u; fan_idx[3] = 3u;
    if (IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLEFAN, D3DFVF_TLVERTEX,
                                              fan_quad, 4u, fan_idx, 4u, 0u) != D3D_OK) {
        IDirect3DDevice7_EndScene(dev);
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD) !=
        D3D_OK) {
        IDirect3DDevice7_EndScene(dev);
        return 0;
    }

    /* 5. Indexed triangle list marker in bottom-left (10,190)-(30,230)-(10,230). */
    init_tl_vertex(&idx_tri[0], 10.0f, 190.0f, 0.5f, 1.0f, RGB_MAKE(255u, 255u, 255u));
    init_tl_vertex(&idx_tri[1], 30.0f, 230.0f, 0.5f, 1.0f, RGB_MAKE(255u, 255u, 255u));
    init_tl_vertex(&idx_tri[2], 10.0f, 230.0f, 0.5f, 1.0f, RGB_MAKE(255u, 255u, 255u));
    list_idx[0] = 0u; list_idx[1] = 1u; list_idx[2] = 2u;
    if (IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX,
                                              idx_tri, 3u, list_idx, 3u, 0u) != D3D_OK) {
        IDirect3DDevice7_EndScene(dev);
        return 0;
    }

    return IDirect3DDevice7_EndScene(dev) == D3D_OK;
}

static int verify_demo_pixels(IDirect3DDevice7 *dev) {
    D3DCOLOR bg = 0u, red = 0u, green = 0u, blue = 0u, center = 0u;
    D3DCOLOR culled = 0u, strip0 = 0u, strip1 = 0u, fan0 = 0u, fan1 = 0u, idxp = 0u;

    if (G9D3DReadPixel(dev,   4u,   4u, &bg)     != D3D_OK ||
        G9D3DReadPixel(dev, 160u,  24u, &red)    != D3D_OK ||
        G9D3DReadPixel(dev, 270u, 216u, &green)  != D3D_OK ||
        G9D3DReadPixel(dev,  50u, 216u, &blue)   != D3D_OK ||
        G9D3DReadPixel(dev, 160u, 153u, &center) != D3D_OK ||
        G9D3DReadPixel(dev,  20u, 110u, &culled) != D3D_OK ||
        G9D3DReadPixel(dev,  20u,  40u, &strip0) != D3D_OK ||
        G9D3DReadPixel(dev,  40u,  20u, &strip1) != D3D_OK ||
        G9D3DReadPixel(dev, 300u,  20u, &fan0)   != D3D_OK ||
        G9D3DReadPixel(dev, 280u,  40u, &fan1)   != D3D_OK ||
        G9D3DReadPixel(dev,  15u, 220u, &idxp)   != D3D_OK) {
        return 0;
    }

    /* Exact clear background and culled CCW region. */
    if (bg != BG_COLOR || culled != BG_COLOR) {
        return 0;
    }

    /* Gouraud RGB triangle corners and centroid (opaque alpha + expected channels). */
    if (chan_a(red) != 255 || chan_r(red) < 230 || chan_g(red) > 25 || chan_b(red) > 25) {
        return 0;
    }
    if (chan_a(green) != 255 || chan_g(green) < 210 || chan_r(green) > 30 || chan_b(green) > 30) {
        return 0;
    }
    if (chan_a(blue) != 255 || chan_b(blue) < 210 || chan_r(blue) > 30 || chan_g(blue) > 30) {
        return 0;
    }
    if (chan_a(center) != 255 ||
        chan_r(center) < 75 || chan_r(center) > 95 ||
        chan_g(center) < 75 || chan_g(center) > 95 ||
        chan_b(center) < 75 || chan_b(center) > 95) {
        return 0;
    }

    /* Exact strip, flat-shaded fan wedges, and RGB_MAKE->opaque indexed list pixel. */
    if (strip0 != 0xFF00E0E0u || strip1 != 0xFF00E0E0u) {
        return 0;
    }
    if (fan0 != 0xFFE0E000u || fan1 != 0xFFE000E0u) {
        return 0;
    }
    if (idxp != 0xFFFFFFFFu) {
        return 0;
    }

    return 1;
}

static LRESULT CALLBACK demo_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static int has_flag(const char *flag) {
    const char *cmd = GetCommandLineA();
    if (cmd == NULL) {
        return 0;
    }
    while (*cmd) {
        if (cmd[0] == '/' || cmd[0] == '-') {
            const char *a = cmd + 1;
            const char *b = flag;
            while (*b) {
                char ca = *a;
                char cb = *b;
                if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
                if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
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
        ++cmd;
    }
    return 0;
}

static int verify_extended_features(IDirect3DDevice7 *dev) {
    /* Optional /ext E2E verification for depth, alpha blend, and 32-bit textures.
     * Never invoked on default run so DXDEMO.EXE keeps the exact six draws. */
    DemoSurface7 rgba_surf;
    DemoSurface7 xrgb_surf;
    IDirectDrawSurface7 *got_tex = NULL;
    /* 2x2 RGBA texture with padded stride (3 DWORDs = 12 bytes per row). */
    DWORD rgba_px[6];
    /* 2x2 XRGB texture with intentionally zero high byte to verify 0xFF force. */
    DWORD xrgb_px[4];
    D3DTLVERTEX q[4];
    D3DCOLOR p = 0u;

    /* Row 0: (Red 100%, Green 50%), Row 1: (Blue 100%, White 50%). */
    rgba_px[0] = 0xFFFF0000u; rgba_px[1] = 0x8000FF00u; rgba_px[2] = 0x12345678u;
    rgba_px[3] = 0xFF0000FFu; rgba_px[4] = 0x80FFFFFFu; rgba_px[5] = 0x87654321u;
    init_demo_surface(&rgba_surf, 2u, 2u, 12, 32u,
                      DDPF_RGB | DDPF_ALPHAPIXELS,
                      0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u, rgba_px);

    xrgb_px[0] = 0x00FF0000u; xrgb_px[1] = 0x0000FF00u;
    xrgb_px[2] = 0x000000FFu; xrgb_px[3] = 0x00FFFF00u;
    init_demo_surface(&xrgb_surf, 2u, 2u, 8, 32u,
                      DDPF_RGB,
                      0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0u, xrgb_px);

    /* 1. Depth clear + Z test/write (LESS vs LEQUAL, ZWRITE on/off). */
    if (IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER,
                               0xFF000000u, 1.0f, 0u) != D3D_OK ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE) != D3D_OK ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE) != D3D_OK ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS) != D3D_OK ||
        IDirect3DDevice7_BeginScene(dev) != D3D_OK) {
        return 0;
    }

    /* Near quad at z=0.3 (Red), then far quad at z=0.7 (Green) must lose. */
    init_tl_vertex(&q[0], 10.0f, 50.0f, 0.3f, 1.0f, 0xFFFF0000u);
    init_tl_vertex(&q[1], 10.0f, 10.0f, 0.3f, 1.0f, 0xFFFF0000u);
    init_tl_vertex(&q[2], 50.0f, 50.0f, 0.3f, 1.0f, 0xFFFF0000u);
    init_tl_vertex(&q[3], 50.0f, 10.0f, 0.3f, 1.0f, 0xFFFF0000u);
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX,
                                       q, 4u, 0u) != D3D_OK) {
        IDirect3DDevice7_EndScene(dev);
        return 0;
    }
    init_tl_vertex(&q[0], 10.0f, 50.0f, 0.7f, 1.0f, 0xFF00FF00u);
    init_tl_vertex(&q[1], 10.0f, 10.0f, 0.7f, 1.0f, 0xFF00FF00u);
    init_tl_vertex(&q[2], 50.0f, 50.0f, 0.7f, 1.0f, 0xFF00FF00u);
    init_tl_vertex(&q[3], 50.0f, 10.0f, 0.7f, 1.0f, 0xFF00FF00u);
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX,
                                       q, 4u, 0u) != D3D_OK) {
        IDirect3DDevice7_EndScene(dev);
        return 0;
    }
    /* Same z=0.3 (Blue) under LESS must fail; under LEQUAL must overwrite. */
    init_tl_vertex(&q[0], 10.0f, 50.0f, 0.3f, 1.0f, 0xFF0000FFu);
    init_tl_vertex(&q[1], 10.0f, 10.0f, 0.3f, 1.0f, 0xFF0000FFu);
    init_tl_vertex(&q[2], 50.0f, 50.0f, 0.3f, 1.0f, 0xFF0000FFu);
    init_tl_vertex(&q[3], 50.0f, 10.0f, 0.3f, 1.0f, 0xFF0000FFu);
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX,
                                       q, 4u, 0u) != D3D_OK ||
        IDirect3DDevice7_EndScene(dev) != D3D_OK ||
        G9D3DReadPixel(dev, 30u, 30u, &p) != D3D_OK || p != 0xFFFF0000u) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL) != D3D_OK ||
        IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
        IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX,
                                       q, 4u, 0u) != D3D_OK ||
        IDirect3DDevice7_EndScene(dev) != D3D_OK ||
        G9D3DReadPixel(dev, 30u, 30u, &p) != D3D_OK || p != 0xFF0000FFu) {
        return 0;
    }
    /* ZWRITEENABLE = FALSE: draw at z=0.1 (Yellow) passes, does not update Z=0.3,
     * so a subsequent draw at z=0.2 (Blue) still passes. */
    init_tl_vertex(&q[0], 10.0f, 50.0f, 0.1f, 1.0f, 0xFFFFFF00u);
    init_tl_vertex(&q[1], 10.0f, 10.0f, 0.1f, 1.0f, 0xFFFFFF00u);
    init_tl_vertex(&q[2], 50.0f, 50.0f, 0.1f, 1.0f, 0xFFFFFF00u);
    init_tl_vertex(&q[3], 50.0f, 10.0f, 0.1f, 1.0f, 0xFFFFFF00u);
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, FALSE) != D3D_OK ||
        IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
        IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX,
                                       q, 4u, 0u) != D3D_OK ||
        IDirect3DDevice7_EndScene(dev) != D3D_OK ||
        G9D3DReadPixel(dev, 30u, 30u, &p) != D3D_OK || p != 0xFFFFFF00u) {
        return 0;
    }
    init_tl_vertex(&q[0], 10.0f, 50.0f, 0.2f, 1.0f, 0xFF0000FFu);
    init_tl_vertex(&q[1], 10.0f, 10.0f, 0.2f, 1.0f, 0xFF0000FFu);
    init_tl_vertex(&q[2], 50.0f, 50.0f, 0.2f, 1.0f, 0xFF0000FFu);
    init_tl_vertex(&q[3], 50.0f, 10.0f, 0.2f, 1.0f, 0xFF0000FFu);
    if (IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
        IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX,
                                       q, 4u, 0u) != D3D_OK ||
        IDirect3DDevice7_EndScene(dev) != D3D_OK ||
        G9D3DReadPixel(dev, 30u, 30u, &p) != D3D_OK || p != 0xFF0000FFu ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE) != D3D_OK) {
        return 0;
    }

    /* 2. SRCALPHA / INVSRCALPHA blending over blue background. */
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_FALSE) != D3D_OK ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE) != D3D_OK ||
        IDirect3DDevice7_BeginScene(dev) != D3D_OK) {
        return 0;
    }
    init_tl_vertex(&q[0], 10.0f, 50.0f, 0.5f, 1.0f, 0x80FF0000u);
    init_tl_vertex(&q[1], 10.0f, 10.0f, 0.5f, 1.0f, 0x80FF0000u);
    init_tl_vertex(&q[2], 50.0f, 50.0f, 0.5f, 1.0f, 0x80FF0000u);
    init_tl_vertex(&q[3], 50.0f, 10.0f, 0.5f, 1.0f, 0x80FF0000u);
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX,
                                       q, 4u, 0u) != D3D_OK ||
        IDirect3DDevice7_EndScene(dev) != D3D_OK ||
        G9D3DReadPixel(dev, 30u, 30u, &p) != D3D_OK) {
        return 0;
    }
    if (chan_r(p) < 120 || chan_r(p) > 136 || chan_g(p) > 4 ||
        chan_b(p) < 120 || chan_b(p) > 136) {
        return 0;
    }

    /* 3. Texture bind/refcount, padded RGBA modulate, UV bounds reject, XRGB replace. */
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE) != D3D_OK ||
        IDirect3DDevice7_SetTexture(dev, 0u, &rgba_surf.iface) != D3D_OK ||
        rgba_surf.refcount != 2 ||
        IDirect3DDevice7_GetTexture(dev, 0u, &got_tex) != D3D_OK ||
        got_tex != &rgba_surf.iface || rgba_surf.refcount != 3 ||
        IDirectDrawSurface7_Release(got_tex) != 2u ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ADDRESS, D3DTADDRESS_CLAMP) != D3D_OK ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_SELECTARG1) != D3D_OK ||
        IDirect3DDevice7_BeginScene(dev) != D3D_OK) {
        return 0;
    }
    /* Out-of-range UV (> 32) must fail atomically when textured. */
    init_tl_vertex_uv(&q[0], 10.0f, 50.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 0.0f, 33.0f);
    init_tl_vertex_uv(&q[1], 10.0f, 10.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 0.0f, 0.0f);
    init_tl_vertex_uv(&q[2], 50.0f, 50.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 1.0f, 1.0f);
    init_tl_vertex_uv(&q[3], 50.0f, 10.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 1.0f, 0.0f);
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX,
                                       q, 4u, 0u) != DDERR_INVALIDPARAMS) {
        IDirect3DDevice7_EndScene(dev);
        return 0;
    }
    /* Valid 0..1 quad with REPLACE (diffuse gray ignored). */
    init_tl_vertex_uv(&q[0], 10.0f, 50.0f, 0.5f, 1.0f, 0xFF404040u, 0.0f, 1.0f);
    init_tl_vertex_uv(&q[1], 10.0f, 10.0f, 0.5f, 1.0f, 0xFF404040u, 0.0f, 0.0f);
    init_tl_vertex_uv(&q[2], 50.0f, 50.0f, 0.5f, 1.0f, 0xFF404040u, 1.0f, 1.0f);
    init_tl_vertex_uv(&q[3], 50.0f, 10.0f, 0.5f, 1.0f, 0xFF404040u, 1.0f, 0.0f);
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX,
                                       q, 4u, 0u) != D3D_OK ||
        IDirect3DDevice7_EndScene(dev) != D3D_OK ||
        G9D3DReadPixel(dev, 20u, 20u, &p) != D3D_OK || p != 0xFFFF0000u ||
        G9D3DReadPixel(dev, 40u, 20u, &p) != D3D_OK || p != 0xFF00FF00u ||
        G9D3DReadPixel(dev, 20u, 40u, &p) != D3D_OK || p != 0xFF0000FFu) {
        return 0;
    }

    /* Switch to XRGB surface (verifies old RGBA surface Release), test MODULATE +
     * independent WRAP U / CLAMP V + XRGB forced opaque alpha under blend, then unbind. */
    if (IDirect3DDevice7_SetTexture(dev, 0u, &xrgb_surf.iface) != D3D_OK ||
        rgba_surf.refcount != 1 || xrgb_surf.refcount != 2 ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_MODULATE) != D3D_OK ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP) != D3D_OK ||
        IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP) != D3D_OK ||
        IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE) != D3D_OK ||
        IDirect3DDevice7_BeginScene(dev) != D3D_OK) {
        return 0;
    }
    /* U in [1.0, 2.0] wraps to [0, 1]; V=2.0 clamps to row 1 (Blue on left, Yellow on right).
     * Modulate with 0x00808080 (zero diffuse alpha; ALPHAOP=SELECTARG1(TEX) uses XRGB 0xFF). */
    init_tl_vertex_uv(&q[0], 10.0f, 50.0f, 0.5f, 1.0f, 0x00808080u, 1.0f, 2.0f);
    init_tl_vertex_uv(&q[1], 10.0f, 10.0f, 0.5f, 1.0f, 0x00808080u, 1.0f, 2.0f);
    init_tl_vertex_uv(&q[2], 50.0f, 50.0f, 0.5f, 1.0f, 0x00808080u, 2.0f, 2.0f);
    init_tl_vertex_uv(&q[3], 50.0f, 10.0f, 0.5f, 1.0f, 0x00808080u, 2.0f, 2.0f);
    if (IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX,
                                       q, 4u, 0u) != D3D_OK ||
        IDirect3DDevice7_EndScene(dev) != D3D_OK ||
        G9D3DReadPixel(dev, 20u, 30u, &p) != D3D_OK) {
        return 0;
    }
    if (chan_r(p) > 4 || chan_g(p) > 4 || chan_b(p) < 120 || chan_b(p) > 136) {
        return 0;
    }
    if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE) != D3D_OK ||
        IDirect3DDevice7_SetTexture(dev, 0u, NULL) != D3D_OK ||
        xrgb_surf.refcount != 1) {
        return 0;
    }

    /* 4. Multi-level COM mipmap chain (4x4 Red -> 2x2 Green -> 1x1 Blue),
     *    D3DTFP_POINT, MAXMIPLEVEL, MIPMAPLODBIAS, legacy TEXTUREMIN,
     *    cyclic/incomplete rejection, and IDirect3DDevice7::Load. */
    {
        DemoSurface7 m0, m1, m2, bad_m0, bad_m1, src_m0, src_m1;
        DWORD px0[16], px1[4], px2[1], spx0[16], spx1[4];
        DWORD k;
        union { float f; DWORD u; } bias;

        for (k = 0u; k < 16u; ++k) { px0[k] = 0xFFFF0000u; spx0[k] = 0xFF00FFFFu; }
        for (k = 0u; k < 4u; ++k)  { px1[k] = 0xFF00FF00u; spx1[k] = 0xFFFF00FFu; }
        px2[0] = 0xFF0000FFu;

        init_demo_surface(&m0, 4u, 4u, 16, 32u, DDPF_RGB, 0xFF0000u, 0xFF00u, 0xFFu, 0u, px0);
        init_demo_surface(&m1, 2u, 2u,  8, 32u, DDPF_RGB, 0xFF0000u, 0xFF00u, 0xFFu, 0u, px1);
        init_demo_surface(&m2, 1u, 1u,  4, 32u, DDPF_RGB, 0xFF0000u, 0xFF00u, 0xFFu, 0u, px2);
        m0.caps |= DDSCAPS_MIPMAP | DDSCAPS_COMPLEX; m0.mip_count = 3u; m0.next_mip = &m1;
        m1.caps |= DDSCAPS_MIPMAP; m1.next_mip = &m2;
        m2.caps |= DDSCAPS_MIPMAP; m2.next_mip = NULL;

        if (IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ADDRESS, D3DTADDRESS_WRAP) != D3D_OK ||
            IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_SELECTARG1) != D3D_OK ||
            IDirect3DDevice7_SetTexture(dev, 0u, &m0.iface) != D3D_OK ||
            m0.refcount != 2 || m1.refcount != 1 || m2.refcount != 1) {
            return 0;
        }

        /* Bad mip chain (cyclic & incomplete) must fail atomically leaving m0 live. */
        init_demo_surface(&bad_m0, 4u, 4u, 16, 32u, DDPF_RGB, 0xFF0000u, 0xFF00u, 0xFFu, 0u, px0);
        init_demo_surface(&bad_m1, 2u, 2u,  8, 32u, DDPF_RGB, 0xFF0000u, 0xFF00u, 0xFFu, 0u, px1);
        bad_m0.caps |= DDSCAPS_MIPMAP | DDSCAPS_COMPLEX; bad_m0.mip_count = 3u; bad_m0.next_mip = &bad_m1;
        bad_m1.caps |= DDSCAPS_MIPMAP; bad_m1.next_mip = &bad_m0; /* cycle */
        if (SUCCEEDED(IDirect3DDevice7_SetTexture(dev, 0u, &bad_m0.iface)) ||
            bad_m0.refcount != 1 || bad_m1.refcount != 1) {
            return 0;
        }
        bad_m1.next_mip = NULL; /* declared 3, only 2 attached */
        if (SUCCEEDED(IDirect3DDevice7_SetTexture(dev, 0u, &bad_m0.iface)) ||
            bad_m0.refcount != 1 || bad_m1.refcount != 1 || m0.refcount != 2) {
            return 0;
        }

        /* 8x8 quad with U,V in [0, 8]: 4*8 / 8 = 4 texels/px -> level 2 (Blue) with MIPFILTER=POINT,
         * level 0 (Red) with MIPFILTER=NONE. */
        init_tl_vertex_uv(&q[0], 10.0f, 18.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 0.0f, 8.0f);
        init_tl_vertex_uv(&q[1], 10.0f, 10.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 0.0f, 0.0f);
        init_tl_vertex_uv(&q[2], 18.0f, 18.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 8.0f, 8.0f);
        init_tl_vertex_uv(&q[3], 18.0f, 10.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 8.0f, 0.0f);
        if (IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MIPFILTER, D3DTFP_POINT) != D3D_OK ||
            IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
            IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, q, 4u, 0u) != D3D_OK ||
            IDirect3DDevice7_EndScene(dev) != D3D_OK ||
            G9D3DReadPixel(dev, 14u, 14u, &p) != D3D_OK || p != 0xFF0000FFu) {
            return 0;
        }

        /* Negative LOD bias (-1.0f) shifts 4 texels/px -> 2 texels/px -> level 1 (Green). */
        bias.f = -1.0f;
        if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_MIPMAPLODBIAS, bias.u) != D3D_OK ||
            IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
            IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, q, 4u, 0u) != D3D_OK ||
            IDirect3DDevice7_EndScene(dev) != D3D_OK ||
            G9D3DReadPixel(dev, 14u, 14u, &p) != D3D_OK || p != 0xFF00FF00u) {
            return 0;
        }
        bias.f = 0.0f;
        if (IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MIPMAPLODBIAS, bias.u) != D3D_OK) {
            return 0;
        }

        /* Magnified quad (40x40, UV [0,1]): level 0 (Red), then MAXMIPLEVEL=1 forces Green. */
        init_tl_vertex_uv(&q[0], 10.0f, 50.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 0.0f, 1.0f);
        init_tl_vertex_uv(&q[1], 10.0f, 10.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 0.0f, 0.0f);
        init_tl_vertex_uv(&q[2], 50.0f, 50.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 1.0f, 1.0f);
        init_tl_vertex_uv(&q[3], 50.0f, 10.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 1.0f, 0.0f);
        if (IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
            IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, q, 4u, 0u) != D3D_OK ||
            IDirect3DDevice7_EndScene(dev) != D3D_OK ||
            G9D3DReadPixel(dev, 30u, 30u, &p) != D3D_OK || p != 0xFFFF0000u ||
            IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MAXMIPLEVEL, 1u) != D3D_OK ||
            IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
            IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, q, 4u, 0u) != D3D_OK ||
            IDirect3DDevice7_EndScene(dev) != D3D_OK ||
            G9D3DReadPixel(dev, 30u, 30u, &p) != D3D_OK || p != 0xFF00FF00u) {
            return 0;
        }

        /* IDirect3DDevice7::Load copies both level 0 and attached level 1 & refreshes bound tex0. */
        init_demo_surface(&src_m0, 4u, 4u, 16, 32u, DDPF_RGB, 0xFF0000u, 0xFF00u, 0xFFu, 0u, spx0);
        init_demo_surface(&src_m1, 2u, 2u,  8, 32u, DDPF_RGB, 0xFF0000u, 0xFF00u, 0xFFu, 0u, spx1);
        src_m0.caps |= DDSCAPS_MIPMAP | DDSCAPS_COMPLEX; src_m0.mip_count = 2u; src_m0.next_mip = &src_m1;
        src_m1.caps |= DDSCAPS_MIPMAP; src_m1.next_mip = NULL;
        if (IDirect3DDevice7_Load(dev, &m0.iface, NULL, &src_m0.iface, NULL, 0u) != D3D_OK ||
            IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
            IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, q, 4u, 0u) != D3D_OK ||
            IDirect3DDevice7_EndScene(dev) != D3D_OK ||
            G9D3DReadPixel(dev, 30u, 30u, &p) != D3D_OK || p != 0xFFFF00FFu ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREMIN, D3DFILTER_NEAREST) != D3D_OK ||
            IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MAXMIPLEVEL, 0u) != D3D_OK ||
            IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
            IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, q, 4u, 0u) != D3D_OK ||
            IDirect3DDevice7_EndScene(dev) != D3D_OK ||
            G9D3DReadPixel(dev, 30u, 30u, &p) != D3D_OK || p != 0xFF00FFFFu ||
            IDirect3DDevice7_SetTexture(dev, 0u, NULL) != D3D_OK ||
            m0.refcount != 1 || m1.refcount != 1 || m2.refcount != 1 ||
            src_m0.refcount != 1 || src_m1.refcount != 1) {
            return 0;
        }
    }

    /* 5. 16-bit A4R4G4B4 & A1R5G5B5 decoding + TEXTUREFACTOR + DESTCOLOR/ZERO blend. */
    {
        DemoSurface7 tex4444, tex1555;
        WORD px4444[4] = { 0x8F00u, 0x8F00u, 0x8F00u, 0x8F00u }; /* A=0x88, R=0xFF, G=0, B=0 */
        WORD px1555[4] = { 0x03E0u, 0x83E0u, 0x03E0u, 0x83E0u }; /* left A=0, right A=255 Green */
        init_demo_surface(&tex4444, 2u, 2u, 4, 16u, DDPF_RGB | DDPF_ALPHAPIXELS,
                          0x0F00u, 0x00F0u, 0x000Fu, 0xF000u, px4444);
        init_demo_surface(&tex1555, 2u, 2u, 4, 16u, DDPF_RGB | DDPF_ALPHAPIXELS,
                          0x7C00u, 0x03E0u, 0x001Fu, 0x8000u, px1555);
        init_tl_vertex_uv(&q[0], 10.0f, 50.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 0.0f, 1.0f);
        init_tl_vertex_uv(&q[1], 10.0f, 10.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 0.0f, 0.0f);
        init_tl_vertex_uv(&q[2], 50.0f, 50.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 1.0f, 1.0f);
        init_tl_vertex_uv(&q[3], 50.0f, 10.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 1.0f, 0.0f);
        if (IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_TARGET, 0xFF0000FFu, 1.0f, 0u) != D3D_OK ||
            IDirect3DDevice7_SetTexture(dev, 0u, &tex4444.iface) != D3D_OK ||
            IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_SELECTARG1) != D3D_OK ||
            IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_BOTHSRCALPHA) != D3D_OK ||
            IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
            IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, q, 4u, 0u) != D3D_OK ||
            IDirect3DDevice7_EndScene(dev) != D3D_OK ||
            G9D3DReadPixel(dev, 30u, 30u, &p) != D3D_OK ||
            chan_r(p) < 130 || chan_r(p) > 142 || chan_b(p) < 113 || chan_b(p) > 125) {
            return 0;
        }
        /* A1R5G5B5 alpha cutout + TFACTOR tinting + DESTCOLOR/ZERO multiply. */
        if (IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_TARGET, 0xFF808080u, 1.0f, 0u) != D3D_OK ||
            IDirect3DDevice7_SetTexture(dev, 0u, &tex1555.iface) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHATESTENABLE, TRUE) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHAFUNC, D3DCMP_GREATER) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHAREF, 128u) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, 0xFF808080u) != D3D_OK ||
            IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_MODULATE) != D3D_OK ||
            IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG2, D3DTA_TFACTOR) != D3D_OK ||
            IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
            IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_TLVERTEX, q, 4u, 0u) != D3D_OK ||
            IDirect3DDevice7_EndScene(dev) != D3D_OK ||
            G9D3DReadPixel(dev, 20u, 30u, &p) != D3D_OK || p != 0xFF808080u ||
            G9D3DReadPixel(dev, 40u, 30u, &p) != D3D_OK ||
            chan_r(p) > 2 || chan_g(p) < 126 || chan_g(p) > 130 || chan_b(p) > 2) {
            return 0;
        }
        /* Restore states & release 16-bit textures. */
        if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHATESTENABLE, FALSE) != D3D_OK ||
            IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG2, D3DTA_CURRENT) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, 0xFFFFFFFFu) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA) != D3D_OK ||
            IDirect3DDevice7_SetTexture(dev, 0u, NULL) != D3D_OK ||
            tex4444.refcount != 1 || tex1555.refcount != 1) {
            return 0;
        }
    }

    /* 6. Vertex fog (EXP + RANGEFOG), user clip plane, ComputeSphereVisibility, StateBlocks. */
    {
        DWORD sb_all = 0u, sb_rec = 0u;
        float clip_plane[4] = { 1.0f, 0.0f, 0.0f, 0.0f }; /* Keep x >= 0 */
        D3DVECTOR sph_c[2];
        float sph_r[2] = { 0.25f, 0.25f };
        DWORD sph_vis[2] = { 0u, 0u };
        union { float f; DWORD u; } dens;
        struct { float x, y, z; DWORD color; } v[4];
        WORD idx[6] = { 0u, 1u, 2u, 0u, 2u, 3u };
        DWORD val = 0u;

        if (IDirect3DDevice7_CreateStateBlock(dev, D3DSBT_ALL, &sb_all) != D3D_OK || sb_all == 0u) {
            return 0;
        }
        if (IDirect3DDevice7_BeginStateBlock(dev) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGENABLE, TRUE) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGCOLOR, 0x000000FFu) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGVERTEXMODE, D3DFOG_EXP) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_RANGEFOGENABLE, TRUE) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, FALSE) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE) != D3D_OK ||
            IDirect3DDevice7_SetClipPlane(dev, 0u, clip_plane) != D3D_OK ||
            IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CLIPPLANEENABLE, 1u) != D3D_OK) {
            return 0;
        }
        /* Recording must not mutate live FOGENABLE yet. */
        if (IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_FOGENABLE, &val) != D3D_OK || val != 0u ||
            IDirect3DDevice7_EndStateBlock(dev, &sb_rec) != D3D_OK || sb_rec == 0u ||
            IDirect3DDevice7_ApplyStateBlock(dev, sb_rec) != D3D_OK ||
            IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_FOGENABLE, &val) != D3D_OK || val != 1u) {
            return 0;
        }
        dens.f = 1.0f;
        if (IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGDENSITY, dens.u) != D3D_OK) {
            return 0;
        }
        /* Quad [-1..1]x[-1..1] at z=0.5 (Red): clip plane x>=0 removes left half;
         * right half has EXP range fog blending toward Blue. */
        v[0].x = -1.0f; v[0].y =  1.0f; v[0].z = 0.5f; v[0].color = 0xFFFF0000u;
        v[1].x =  1.0f; v[1].y =  1.0f; v[1].z = 0.5f; v[1].color = 0xFFFF0000u;
        v[2].x =  1.0f; v[2].y = -1.0f; v[2].z = 0.5f; v[2].color = 0xFFFF0000u;
        v[3].x = -1.0f; v[3].y = -1.0f; v[3].z = 0.5f; v[3].color = 0xFFFF0000u;
        if (IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_TARGET, 0xFF102030u, 1.0f, 0u) != D3D_OK ||
            IDirect3DDevice7_BeginScene(dev) != D3D_OK ||
            IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST,
                                                  D3DFVF_XYZ | D3DFVF_DIFFUSE,
                                                  v, 4u, idx, 6u, 0u) != D3D_OK ||
            IDirect3DDevice7_EndScene(dev) != D3D_OK ||
            G9D3DReadPixel(dev, 80u, 120u, &p) != D3D_OK || p != 0xFF102030u ||
            G9D3DReadPixel(dev, 240u, 120u, &p) != D3D_OK ||
            chan_r(p) < 60 || chan_r(p) > 150 || chan_b(p) < 100 || chan_b(p) > 195) {
            return 0;
        }

        /* ComputeSphereVisibility checks inside vs clipped by user clip plane 0. */
        sph_c[0].x =  0.5f; sph_c[0].y = 0.0f; sph_c[0].z = 0.5f;
        sph_c[1].x = -0.5f; sph_c[1].y = 0.0f; sph_c[1].z = 0.5f;
        if (IDirect3DDevice7_ComputeSphereVisibility(dev, sph_c, sph_r, 2u, 0u, sph_vis) != D3D_OK ||
            sph_vis[0] != 0u ||
            (sph_vis[1] & (D3DSTATUS_CLIPUNIONGEN0 | D3DSTATUS_CLIPINTERSECTIONGEN0)) !=
                (D3DSTATUS_CLIPUNIONGEN0 | D3DSTATUS_CLIPINTERSECTIONGEN0)) {
            return 0;
        }

        if (IDirect3DDevice7_ApplyStateBlock(dev, sb_all) != D3D_OK ||
            IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_FOGENABLE, &val) != D3D_OK || val != 0u ||
            IDirect3DDevice7_DeleteStateBlock(dev, sb_rec) != D3D_OK ||
            IDirect3DDevice7_DeleteStateBlock(dev, sb_all) != D3D_OK) {
            return 0;
        }
    }
    return 1;
}

void WINAPI WinMainCRTStartup(void) {
    HINSTANCE hinst = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    RECT wr;
    HWND hwnd = NULL;
    HDC hdc = NULL;
    IDirect3DDevice7 *dev = NULL;
    IDirect3DDevice7 *dev2 = NULL;
    int com_ok = 0;
    int val_ok = 0;
    int draw_ok = 0;
    int pix_ok = 0;
    int pres_ok = 0;
    int life_ok = 0;
    int all_ok = 0;

    g_data_anchor ^= 1u;
    com1_write("[G9D3D] start\r\n");

    zero_bytes(&wc, (DWORD)sizeof(wc));
    wc.lpfnWndProc = demo_wndproc;
    wc.hInstance = hinst;
    wc.lpszClassName = "G9XD3DDemoWnd";
    RegisterClassA(&wc);

    wr.left = 0;
    wr.top = 0;
    wr.right = (LONG)DEMO_W;
    wr.bottom = (LONG)DEMO_H;
    AdjustWindowRect(&wr, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);

    hwnd = CreateWindowExA(
        0u,
        "G9XD3DDemoWnd",
        "Glass9x D3D7 Demo",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        32, 32,
        wr.right - wr.left, wr.bottom - wr.top,
        NULL, NULL, hinst, NULL);
    if (hwnd != NULL) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd);
        hdc = GetDC(hwnd);
    }

    if (G9D3DCreateDevice7(DEMO_W, DEMO_H, &dev) == D3D_OK && dev != NULL) {
        com_ok = check_com_and_caps(dev);
        com1_write(com_ok ? "[G9D3D] com pass\r\n" : "[G9D3D] com fail\r\n");

        val_ok = check_validation_and_unsupported(dev);
        com1_write(val_ok ? "[G9D3D] validation pass\r\n" : "[G9D3D] validation fail\r\n");

        draw_ok = render_demo_scene(dev);
        com1_write(draw_ok ? "[G9D3D] draw pass\r\n" : "[G9D3D] draw fail\r\n");

        if (draw_ok) {
            pix_ok = verify_demo_pixels(dev);
        }
        com1_write(pix_ok ? "[G9D3D] pixels pass\r\n" : "[G9D3D] pixels fail\r\n");

        if (draw_ok && hdc != NULL) {
            pres_ok = (G9D3DPresent(dev, hdc, 0, 0) == D3D_OK);
            GdiFlush();
        }
        com1_write(pres_ok ? "[G9D3D] present pass\r\n" : "[G9D3D] present fail\r\n");

        if (has_flag("hold") && hwnd != NULL) {
            DWORD t;
            MSG msg;
            for (t = 0u; t < 20u; ++t) {
                while (PeekMessageA(&msg, NULL, 0u, 0u, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageA(&msg);
                }
                Sleep(100u);
            }
        }

        if (has_flag("ext")) {
            if (!verify_extended_features(dev)) {
                pix_ok = 0;
            }
        }

        if (IDirect3DDevice7_Release(dev) == 0u) {
            dev = NULL;
            if (G9D3DCreateDevice7(64u, 64u, &dev2) == D3D_OK && dev2 != NULL &&
                IDirect3DDevice7_Release(dev2) == 0u) {
                life_ok = 1;
            }
        }
        com1_write(life_ok ? "[G9D3D] lifecycle pass\r\n" : "[G9D3D] lifecycle fail\r\n");
    } else {
        com1_write("[G9D3D] create fail\r\n");
    }

    if (hdc != NULL && hwnd != NULL) {
        ReleaseDC(hwnd, hdc);
    }
    if (hwnd != NULL) {
        DestroyWindow(hwnd);
    }

    all_ok = com_ok && val_ok && draw_ok && pix_ok && pres_ok && life_ok;
    com1_write(all_ok ? "[G9D3D] PASS\r\n" : "[G9D3D] FAIL\r\n");
    com1_write("[G9D3D] done\r\n");
    ExitProcess(all_ok ? 0u : 1u);
}
