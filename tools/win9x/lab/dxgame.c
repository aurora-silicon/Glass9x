/*
 * DXGAME.EXE - Standard Win32 i486 Direct3D 7 game-path E2E probe.
 *
 * Uses only normal -lddraw -ldxguid and Win32 imports (no CRT, no private
 * Glass9x headers or entry points), modeled on the capabilities and structure
 * of tools/win9x/lab/dxclient.c.
 *
 * Verifies:
 *   1. Legacy DirectDrawCreate -> QueryInterface(IID_IDirectDraw7) bootstrap
 *   2. IDirect3D7::EnumDevices and HAL CreateDevice validation
 *   3. D3D7 XYZRHW textured / Z-rejected / alpha-blended baseline + Lock readback
 *   4. LIGHTING=FALSE, default identity matrices, Set/GetTransform, and
 *      D3D7 MultiplyTransform pre-multiply order (New = M * Current)
 *   5. Full World * View * Projection LH perspective pipeline, foreshortening,
 *      coplanar LESS vs LESSEQUAL, and ZWRITEENABLE=FALSE transparent pass
 *   6. Custom sub-viewport (dwX/dwY/dwWidth/dwHeight + dvMinZ/dvMaxZ) & clipping
 *   7. Homogeneous 3D frustum clipping (w<=0 near, far, off-frustum reject)
 *   8. DrawIndexedPrimitive (TRIANGLELIST, TRIANGLESTRIP, TRIANGLEFAN),
 *      CULLMODE (CCW/CW/NONE), and SHADEMODE (FLAT/GOURAUD) on XYZ|DIFFUSE
 *   9. Multi-frame real game state transitions (3D XYZ <-> 2D textured XYZRHW)
 *  10. Rejected/invalid API calls, atomic pre-validation, and recovery
 *  11. Clean COM teardown and second DirectDrawCreateEx lifecycle
 *
 * Independent phases continue after failed assertions where reasonable; any
 * failed assertion forces [DXGAME] FAIL and exit code 1 (no fake success).
 * See tools/win9x/lab/dxgame.md for the pre-implementation failure-mode analysis.
 */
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
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d3d.h>

#define RT_W       96u
#define RT_H       64u
#define BG_DARK    0xFF102030u
#define BG_DARK_24 0x00102030u
#define BG_F2      0xFF081018u
#define BG_F2_24   0x00081018u

typedef struct {
    float x, y, z, rhw;
    DWORD color;
    float u, v;
} TlVert;

typedef struct {
    float x, y, z;
    DWORD color;
} XyzVert;

/* Compile-time FVF layout checks. */
typedef char dxgame_chk_tl_size[(sizeof(TlVert) == 28u) ? 1 : -1];
typedef char dxgame_chk_xyz_size[(sizeof(XyzVert) == 16u) ? 1 : -1];
typedef char dxgame_chk_xyz_color[(__builtin_offsetof(XyzVert, color) == 12u) ? 1 : -1];
typedef char dxgame_chk_mat_size[(sizeof(D3DMATRIX) == 64u) ? 1 : -1];

/* Non-zero initialized writable global ensures non-zero PE32 BaseOfData. */
static volatile DWORD g_data_anchor = 0x47584437u;
static int g_emit_com1 = 0;
static DWORD g_phase_pass = 0u;
static DWORD g_phase_fail = 0u;

static const GUID g_guid_bogus = {
    0x13572468u, 0x9ACFu, 0x4B21u,
    { 0x82u, 0x34u, 0x56u, 0x78u, 0x9Au, 0xBCu, 0xDEu, 0xF1u }
};

/* =========================================================================
 * Freestanding memory, math, GUID, and sanitized COM1 logging helpers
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

static void log_str(const char *s) {
    if (!g_emit_com1) {
        return;
    }
    for (; *s; ++s) {
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s), "d"((WORD)0x3f8));
    }
}

static void log_u32(DWORD val) {
    char buf[12];
    int n = 0;
    if (val == 0u) {
        log_str("0");
        return;
    }
    while (val != 0u && n < 11) {
        buf[n++] = (char)('0' + (val % 10u));
        val /= 10u;
    }
    while (n > 0) {
        char ch[2];
        ch[0] = buf[--n];
        ch[1] = '\0';
        log_str(ch);
    }
}

static void log_hex_digits(DWORD val, int digits) {
    static const char hex[] = "0123456789ABCDEF";
    char buf[11];
    int i;
    buf[0] = '0';
    buf[1] = 'x';
    for (i = 0; i < digits; ++i) {
        int shift = (digits - 1 - i) * 4;
        buf[2 + i] = hex[(val >> shift) & 0xFu];
    }
    buf[2 + digits] = '\0';
    log_str(buf);
}

static void log_fail_msg(const char *phase, const char *detail) {
    log_str("[DXGAME] ");
    log_str(phase);
    log_str(" fail ");
    log_str(detail);
    log_str("\r\n");
}

static void log_fail_hr(const char *phase, const char *detail, HRESULT hr) {
    log_str("[DXGAME] ");
    log_str(phase);
    log_str(" fail ");
    log_str(detail);
    log_str(" hr=");
    log_hex_digits((DWORD)hr, 8);
    log_str("\r\n");
}

static void log_fail_px(
    const char *phase,
    const char *detail,
    DWORD x,
    DWORD y,
    DWORD exp_rgb,
    DWORD got_rgb)
{
    log_str("[DXGAME] ");
    log_str(phase);
    log_str(" fail ");
    log_str(detail);
    log_str(" (");
    log_u32(x);
    log_str(",");
    log_u32(y);
    log_str(") exp=");
    log_hex_digits(exp_rgb & 0x00FFFFFFu, 6);
    log_str(" got=");
    log_hex_digits(got_rgb & 0x00FFFFFFu, 6);
    log_str("\r\n");
}

static void record_phase(const char *phase, int ok) {
    if (ok) {
        ++g_phase_pass;
        log_str("[DXGAME] ");
        log_str(phase);
        log_str(" pass\r\n");
    } else {
        ++g_phase_fail;
    }
}

static float make_nan(void) {
    union {
        DWORD u;
        float f;
    } bits;
    bits.u = 0x7FC00000u;
    return bits.f;
}

static int float_near(float a, float b, float eps) {
    float d = a - b;
    if (d < 0.0f) {
        d = -d;
    }
    return d <= eps;
}

/* =========================================================================
 * D3DMATRIX helpers (Direct3D 7 row-vector convention: v' = v * M)
 * ========================================================================= */

static void mat_identity(D3DMATRIX *m) {
    zero_bytes(m, (DWORD)sizeof(*m));
    m->_11 = 1.0f;
    m->_22 = 1.0f;
    m->_33 = 1.0f;
    m->_44 = 1.0f;
}

static void mat_translate(D3DMATRIX *m, float tx, float ty, float tz) {
    mat_identity(m);
    m->_41 = tx;
    m->_42 = ty;
    m->_43 = tz;
}

static void mat_scale(D3DMATRIX *m, float sx, float sy, float sz) {
    mat_identity(m);
    m->_11 = sx;
    m->_22 = sy;
    m->_33 = sz;
}

/* Exact +90 deg Z rotation for row vectors: (x, y) -> (-y, +x). */
static void mat_rot_z90(D3DMATRIX *m) {
    mat_identity(m);
    m->_11 =  0.0f;
    m->_12 =  1.0f;
    m->_21 = -1.0f;
    m->_22 =  0.0f;
}

/* Left-handed perspective projection: x_c = sx*x, y_c = sy*y, z_c = Q*(z-zn), w_c = z. */
static void mat_persp_lh(D3DMATRIX *m, float sx, float sy, float zn, float zf) {
    float q = zf / (zf - zn);
    zero_bytes(m, (DWORD)sizeof(*m));
    m->_11 = sx;
    m->_22 = sy;
    m->_33 = q;
    m->_34 = 1.0f;
    m->_43 = -q * zn;
}

static int mat_near_equal(const D3DMATRIX *a, const D3DMATRIX *b, float eps) {
    const float *fa = &a->_11;
    const float *fb = &b->_11;
    int i;
    for (i = 0; i < 16; ++i) {
        if (!float_near(fa[i], fb[i], eps)) {
            return 0;
        }
    }
    return 1;
}

/* =========================================================================
 * Render target readback & geometry emission helpers
 * ========================================================================= */

static int lock_rt_ro(IDirectDrawSurface7 *rt, DDSURFACEDESC2 *lock, const char *phase) {
    HRESULT hr;
    zero_bytes(lock, (DWORD)sizeof(*lock));
    lock->dwSize = (DWORD)sizeof(*lock);
    hr = IDirectDrawSurface7_Lock(rt, NULL, lock, DDLOCK_READONLY | DDLOCK_WAIT, NULL);
    if (FAILED(hr)) {
        log_fail_hr(phase, "rt_lock", hr);
        return 0;
    }
    if (lock->lpSurface == NULL || lock->lPitch < (LONG)(RT_W * 4u)) {
        log_fail_msg(phase, "rt_lock_desc");
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
        return 0;
    }
    return 1;
}

static DWORD sample_locked(const DDSURFACEDESC2 *lock, DWORD x, DWORD y) {
    const BYTE *row = (const BYTE *)lock->lpSurface + y * (DWORD)lock->lPitch;
    return ((const DWORD *)row)[x] & 0x00FFFFFFu;
}

static int expect_px(
    const DDSURFACEDESC2 *lock,
    const char *phase,
    const char *detail,
    DWORD x,
    DWORD y,
    DWORD exp_rgb)
{
    DWORD got = sample_locked(lock, x, y);
    if (got != (exp_rgb & 0x00FFFFFFu)) {
        log_fail_px(phase, detail, x, y, exp_rgb, got);
        return 0;
    }
    return 1;
}

static void init_xyz(XyzVert *v, float x, float y, float z, DWORD color) {
    v->x = x;
    v->y = y;
    v->z = z;
    v->color = color;
}

static void init_tl(
    TlVert *v,
    float x,
    float y,
    float z,
    float rhw,
    DWORD color,
    float u,
    float vcoord)
{
    v->x = x;
    v->y = y;
    v->z = z;
    v->rhw = rhw;
    v->color = color;
    v->u = u;
    v->v = vcoord;
}

/* Draw CW unlit XYZ|DIFFUSE quad [x0..x1] x [y0..y1] (y1 > y0 in NDC/world). */
static HRESULT draw_xyz_quad(
    IDirect3DDevice7 *dev,
    float x0,
    float x1,
    float y0,
    float y1,
    float z,
    DWORD color)
{
    XyzVert v[4];
    static WORD idx[6] = { 0u, 1u, 2u, 0u, 2u, 3u };
    init_xyz(&v[0], x0, y1, z, color); /* TL */
    init_xyz(&v[1], x1, y1, z, color); /* TR */
    init_xyz(&v[2], x1, y0, z, color); /* BR */
    init_xyz(&v[3], x0, y0, z, color); /* BL */
    return IDirect3DDevice7_DrawIndexedPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, v, 4u, idx, 6u, 0u);
}

/* Draw CW screen-space XYZRHW|DIFFUSE quad [x0..x1) x [y0..y1) (y1 > y0 down). */
static HRESULT draw_tl_quad(
    IDirect3DDevice7 *dev,
    float x0,
    float x1,
    float y0,
    float y1,
    float z,
    DWORD color,
    float u0,
    float u1,
    float v0,
    float v1,
    int textured)
{
    TlVert v[4];
    static WORD idx[6] = { 0u, 1u, 2u, 0u, 2u, 3u };
    DWORD fvf = textured
        ? (DWORD)(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)
        : (DWORD)(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    if (textured) {
        init_tl(&v[0], x0, y0, z, 1.0f, color, u0, v0);
        init_tl(&v[1], x1, y0, z, 1.0f, color, u1, v0);
        init_tl(&v[2], x1, y1, z, 1.0f, color, u1, v1);
        init_tl(&v[3], x0, y1, z, 1.0f, color, u0, v1);
        return IDirect3DDevice7_DrawIndexedPrimitive(
            dev, D3DPT_TRIANGLELIST, fvf, v, 4u, idx, 6u, 0u);
    } else {
        struct { float x, y, z, rhw; DWORD color; } u[4];
        u[0].x = x0; u[0].y = y0; u[0].z = z; u[0].rhw = 1.0f; u[0].color = color;
        u[1].x = x1; u[1].y = y0; u[1].z = z; u[1].rhw = 1.0f; u[1].color = color;
        u[2].x = x1; u[2].y = y1; u[2].z = z; u[2].rhw = 1.0f; u[2].color = color;
        u[3].x = x0; u[3].y = y1; u[3].z = z; u[3].rhw = 1.0f; u[3].color = color;
        return IDirect3DDevice7_DrawIndexedPrimitive(
            dev, D3DPT_TRIANGLELIST, fvf, u, 4u, idx, 6u, 0u);
    }
}

static HRESULT reset_baseline_state(IDirect3DDevice7 *dev, DWORD clear_color) {
    D3DVIEWPORT7 vp;
    D3DMATRIX ident;
    HRESULT hr;

    /* End any dangling scene from a prior failed phase without failing here. */
    (void)IDirect3DDevice7_EndScene(dev);

    vp.dwX = 0u;
    vp.dwY = 0u;
    vp.dwWidth = RT_W;
    vp.dwHeight = RT_H;
    vp.dvMinZ = 0.0f;
    vp.dvMaxZ = 1.0f;
    hr = IDirect3DDevice7_SetViewport(dev, &vp);
    if (FAILED(hr)) {
        return hr;
    }

    mat_identity(&ident);
    (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &ident);
    (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &ident);
    (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &ident);

    (void)IDirect3DDevice7_SetTexture(dev, 0u, NULL);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, FALSE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_CCW);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_FALSE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);

    return IDirect3DDevice7_Clear(
        dev, 0u, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, clear_color, 1.0f, 0u);
}

/* =========================================================================
 * Phase 1: Legacy DirectDrawCreate -> QueryInterface(IID_IDirectDraw7)
 * ========================================================================= */

/* Detect legacy version negotiation before the D3D7 game client starts.
 * Surface v1/2/3 take the short description. v4 and v7 take the long one.
 * Releasing the original interfaces must leave the queried views usable. */
static int probe_legacy_surfaces(HWND hwnd) {
    IDirectDraw *dd = NULL;
    IDirectDraw2 *dd2 = NULL;
    IDirectDrawSurface *s1 = NULL;
    IDirectDrawSurface2 *s2 = NULL;
    IDirectDrawSurface3 *s3 = NULL;
    IDirectDrawSurface4 *s4 = NULL;
    IDirectDrawSurface7 *s7 = NULL;
    IUnknown *first = NULL, *last = NULL;
    struct { DDSURFACEDESC d; DWORD sentinel; } small;
    DDSURFACEDESC2 full;
    DDSCAPS caps = { DDSCAPS_VIDEOMEMORY };
    DWORD total = 0, available = 0;
    int ok = 0;
    HRESULT hr;
#define LEGACY_CALL(call) do { hr = (call); if (FAILED(hr)) { \
        log_fail_hr("legacy", #call, hr); goto done; } } while (0)
    IDirectDraw7 *game = NULL;
    IDirectDrawSurface7 *front = NULL;
    DDSURFACEDESC2 desc;
    RECT pixel = { 1, 1, 2, 2 };
    GUID primary = {0};
    LEGACY_CALL(DirectDrawCreate(&primary, &dd, NULL));
    LEGACY_CALL(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2));
    LEGACY_CALL(IDirectDraw2_GetAvailableVidMem(dd2, &caps, &total, &available));
    if (total == 0 || available > total) goto done;
    LEGACY_CALL(IDirectDraw2_SetCooperativeLevel(dd2, hwnd, DDSCL_NORMAL));
    zero_bytes(&small, sizeof(small));
    small.d.dwSize = sizeof(small.d);
    small.sentinel = 0x64db9814u;
    small.d.dwFlags = DDSD_CAPS;
    small.d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    LEGACY_CALL(IDirectDraw_CreateSurface(dd, &small.d, &s1, NULL));
    LEGACY_CALL(IDirectDrawSurface_QueryInterface(s1, &IID_IDirectDrawSurface3, (void **)&s3));
    LEGACY_CALL(IDirectDrawSurface3_QueryInterface(s3, &IID_IDirectDrawSurface4, (void **)&s4));
    LEGACY_CALL(IDirectDrawSurface4_QueryInterface(s4, &IID_IDirectDrawSurface7, (void **)&s7));
    LEGACY_CALL(IDirectDrawSurface_QueryInterface(s1, &IID_IUnknown, (void **)&first));
    LEGACY_CALL(IDirectDrawSurface7_QueryInterface(s7, &IID_IUnknown, (void **)&last));
    if (first != last) goto done;
    IUnknown_Release(first); first = NULL;
    IUnknown_Release(last); last = NULL;
    IDirectDrawSurface_Release(s1); s1 = NULL;
    IDirectDrawSurface7_Release(s7); s7 = NULL;
    LEGACY_CALL(IDirectDrawSurface3_GetSurfaceDesc(s3, &small.d));
    zero_bytes(&full, sizeof(full));
    full.dwSize = sizeof(full);
    LEGACY_CALL(IDirectDrawSurface4_GetSurfaceDesc(s4, &full));
    if (small.sentinel != 0x64db9814u || small.d.dwSize != sizeof(small.d) ||
        full.dwSize != sizeof(full) || small.d.dwWidth != full.dwWidth ||
        small.d.dwHeight != full.dwHeight || full.dwWidth == 0 ||
        !(small.d.ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE)) goto done;
    /* Retain the windowed discovery surface while the renderer goes
     * fullscreen through a second DirectDraw object. A locked primary
     * cannot be handed off, and releasing it must not tear down the game. */
    LEGACY_CALL(DirectDrawCreateEx(NULL, (void **)&game, &IID_IDirectDraw7, NULL));
    LEGACY_CALL(IDirectDraw7_SetCooperativeLevel(game, hwnd,
        DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    LEGACY_CALL(IDirectDraw7_SetDisplayMode(game, 320, 240, 32, 0, 0));
    zero_bytes(&desc, sizeof(desc));
    desc.dwSize = sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    desc.dwBackBufferCount = 1;
    desc.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP |
                          DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
    LEGACY_CALL(IDirectDrawSurface4_Lock(s4, &pixel, &full, DDLOCK_WRITEONLY, NULL));
    if (!full.lpSurface) goto done;
    *(DWORD *)full.lpSurface = 0xff56789au;
    hr = IDirectDraw7_CreateSurface(game, &desc, &front, NULL);
    if (hr != DDERR_SURFACEBUSY || front) goto done;
    LEGACY_CALL(IDirectDrawSurface4_Unlock(s4, &pixel));
    LEGACY_CALL(IDirectDraw7_CreateSurface(game, &desc, &front, NULL));
    LEGACY_CALL(IDirectDrawSurface4_Lock(s4, &pixel, &full, DDLOCK_READONLY, NULL));
    if (!full.lpSurface || (*(DWORD *)full.lpSurface & 0xffffffu) != 0x56789au)
        goto done;
    LEGACY_CALL(IDirectDrawSurface4_Unlock(s4, &pixel));
    IDirectDrawSurface3_Release(s3); s3 = NULL;
    IDirectDrawSurface4_Release(s4); s4 = NULL;
    LEGACY_CALL(IDirectDrawSurface7_GetSurfaceDesc(front, &full));
    if (full.dwWidth != 320u || full.dwHeight != 240u) goto done;
    IDirectDrawSurface7_Release(front); front = NULL;
    LEGACY_CALL(IDirectDraw7_RestoreDisplayMode(game));
    IDirectDraw7_Release(game); game = NULL;
    log_str("[DXGAME] handoff pass\r\n");
    zero_bytes(&small.d, sizeof(small.d));
    small.d.dwSize = sizeof(small.d);
    small.d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    small.d.dwWidth = 16; small.d.dwHeight = 8;
    small.d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    LEGACY_CALL(IDirectDraw2_CreateSurface(dd2, &small.d, &s1, NULL));
    LEGACY_CALL(IDirectDrawSurface_QueryInterface(s1, &IID_IDirectDrawSurface2, (void **)&s2));
    LEGACY_CALL(IDirectDrawSurface2_QueryInterface(s2, &IID_IDirectDrawSurface7, (void **)&s7));
    IDirectDraw_Release(dd); dd = NULL;
    IDirectDraw2_Release(dd2); dd2 = NULL;
    LEGACY_CALL(IDirectDrawSurface2_Lock(s2, NULL, &small.d, DDLOCK_WAIT, NULL));
    if (!small.d.lpSurface || small.d.lPitch < 64 || small.sentinel != 0x64db9814u)
        goto done;
    *(DWORD *)small.d.lpSurface = 0xff346c89u;
    LEGACY_CALL(IDirectDrawSurface2_Unlock(s2, small.d.lpSurface));
    LEGACY_CALL(IDirectDrawSurface7_Lock(s7, NULL, &full, DDLOCK_READONLY | DDLOCK_WAIT, NULL));
    ok = full.lpSurface && (*(DWORD *)full.lpSurface & 0xffffffu) == 0x346c89u;
    if (FAILED(IDirectDrawSurface7_Unlock(s7, NULL))) ok = 0;
done:
    if (front) IDirectDrawSurface7_Release(front);
    if (game) IDirectDraw7_Release(game);
    if (first) IUnknown_Release(first);
    if (last) IUnknown_Release(last);
    if (s7) IDirectDrawSurface7_Release(s7);
    if (s4) IDirectDrawSurface4_Release(s4);
    if (s3) IDirectDrawSurface3_Release(s3);
    if (s2) IDirectDrawSurface2_Release(s2);
    if (s1) IDirectDrawSurface_Release(s1);
    if (dd2) IDirectDraw2_Release(dd2);
    if (dd) IDirectDraw_Release(dd);
#undef LEGACY_CALL
    if (ok) log_str("[DXGAME] legacy pass\r\n");
    else log_fail_msg("legacy", "surface_views");
    return ok;
}

static int phase_bootstrap(HWND hwnd, IDirectDraw7 **out_dd, IDirect3D7 **out_d3d) {
    static const char P[] = "bootstrap";
    IDirectDraw *dd1 = NULL;
    IDirectDraw *bad_dd1 = (IDirectDraw *)1;
    IDirectDraw7 *dd = NULL;
    IDirect3D7 *d3d = NULL;
    IUnknown *unk = NULL;
    IDirectDrawSurface7 *early_surf = (IDirectDrawSurface7 *)1;
    DDSURFACEDESC2 desc;
    void *bad_qi = (void *)1;
    GUID bogus;
    HRESULT hr;
    int ok = 1;

    *out_dd = NULL;
    *out_d3d = NULL;
    copy_bytes(&bogus, &g_guid_bogus, (DWORD)sizeof(GUID));

    /* Negative checks on legacy DirectDrawCreate. */
    hr = DirectDrawCreate(NULL, &bad_dd1, (IUnknown *)1);
    if (SUCCEEDED(hr) || bad_dd1 != NULL) {
        log_fail_hr(P, "ddcreate_outer", hr);
        ok = 0;
    }
    hr = DirectDrawCreate(NULL, NULL, NULL);
    if (SUCCEEDED(hr)) {
        log_fail_hr(P, "ddcreate_null_out", hr);
        ok = 0;
    }
    bad_dd1 = (IDirectDraw *)1;
    hr = DirectDrawCreate(&bogus, &bad_dd1, NULL);
    if (SUCCEEDED(hr) || bad_dd1 != NULL) {
        log_fail_hr(P, "ddcreate_bogus_guid", hr);
        ok = 0;
    }

    /* Real legacy DirectDrawCreate -> QI(IID_IDirectDraw7) -> Release(dd1). */
    hr = DirectDrawCreate(NULL, &dd1, NULL);
    if (FAILED(hr) || dd1 == NULL) {
        log_fail_hr(P, "DirectDrawCreate", hr);
        ok = 0;
    } else {
        ULONG r_add = IDirectDraw_AddRef(dd1);
        ULONG r_rel = IDirectDraw_Release(dd1);
        if (r_add <= r_rel || r_rel == 0u) {
            log_fail_msg(P, "dd1_refcount");
            ok = 0;
        }
        hr = IDirectDraw_QueryInterface(dd1, &g_guid_bogus, &bad_qi);
        if (SUCCEEDED(hr) || bad_qi != NULL) {
            log_fail_hr(P, "dd1_qi_bogus", hr);
            ok = 0;
        }
        hr = IDirectDraw_QueryInterface(dd1, &IID_IDirectDraw7, (void **)&dd);
        if (FAILED(hr) || dd == NULL) {
            log_fail_hr(P, "dd1_qi_dd7", hr);
            ok = 0;
        }
        /* Releasing legacy IDirectDraw must leave IDirectDraw7 fully alive. */
        (void)IDirectDraw_Release(dd1);
        dd1 = NULL;
    }

    if (dd != NULL) {
        /* CreateSurface before SetCooperativeLevel must fail cleanly. */
        zero_bytes(&desc, (DWORD)sizeof(desc));
        desc.dwSize = (DWORD)sizeof(desc);
        desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
        desc.dwWidth = 32u;
        desc.dwHeight = 32u;
        desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
        hr = IDirectDraw7_CreateSurface(dd, &desc, &early_surf, NULL);
        if (SUCCEEDED(hr) || early_surf != NULL) {
            log_fail_hr(P, "early_create_surface", hr);
            if (early_surf != NULL) {
                IDirectDrawSurface7_Release(early_surf);
            }
            ok = 0;
        }

        hr = IDirectDraw7_SetCooperativeLevel(dd, hwnd, DDSCL_NORMAL);
        if (FAILED(hr)) {
            log_fail_hr(P, "SetCooperativeLevel", hr);
            ok = 0;
        }

        hr = IDirectDraw7_QueryInterface(dd, &IID_IUnknown, (void **)&unk);
        if (FAILED(hr) || unk == NULL) {
            log_fail_hr(P, "dd7_qi_iunknown", hr);
            ok = 0;
        } else {
            (void)unk->lpVtbl->Release(unk);
        }

        hr = IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d);
        if (FAILED(hr) || d3d == NULL) {
            log_fail_hr(P, "dd7_qi_d3d7", hr);
            ok = 0;
        }
    }

    record_phase(P, ok);

    /* If legacy bootstrap failed, attempt DirectDrawCreateEx solely so
     * independent D3D7 phases can still run (g_phase_fail remains non-zero). */
    if (dd == NULL || d3d == NULL) {
        if (d3d != NULL) {
            IDirect3D7_Release(d3d);
            d3d = NULL;
        }
        if (dd != NULL) {
            IDirectDraw7_Release(dd);
            dd = NULL;
        }
        log_str("[DXGAME] fallback DirectDrawCreateEx for remaining phases\r\n");
        if (SUCCEEDED(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL)) &&
            dd != NULL &&
            SUCCEEDED(IDirectDraw7_SetCooperativeLevel(dd, hwnd, DDSCL_NORMAL)) &&
            SUCCEEDED(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d)) &&
            d3d != NULL) {
            *out_dd = dd;
            *out_d3d = d3d;
        } else {
            if (dd != NULL) {
                IDirectDraw7_Release(dd);
            }
        }
    } else {
        *out_dd = dd;
        *out_d3d = d3d;
    }

    return ok;
}

/* =========================================================================
 * Phase 2: Device Enumeration & CreateDevice Validation
 * ========================================================================= */

typedef struct {
    DWORD count;
    int bad_strings;
    int found_hal;
    D3DDEVICEDESC7 hal_desc;
} EnumDevCtx;

static HRESULT CALLBACK enum_devices_cb(
    LPSTR desc_str,
    LPSTR name_str,
    LPD3DDEVICEDESC7 desc,
    LPVOID ctx)
{
    EnumDevCtx *ec = (EnumDevCtx *)ctx;
    ++ec->count;
    if (desc_str == NULL || desc_str[0] == '\0' ||
        name_str == NULL || name_str[0] == '\0' ||
        desc == NULL) {
        ec->bad_strings = 1;
        return (HRESULT)D3DENUMRET_OK;
    }
    if (guid_equal(&desc->deviceGUID, &IID_IDirect3DHALDevice)) {
        ec->found_hal = 1;
        copy_bytes(&ec->hal_desc, desc, (DWORD)sizeof(D3DDEVICEDESC7));
    }
    return (HRESULT)D3DENUMRET_OK;
}

static HRESULT CALLBACK enum_cancel_cb(
    LPSTR desc_str,
    LPSTR name_str,
    LPD3DDEVICEDESC7 desc,
    LPVOID ctx)
{
    DWORD *count = (DWORD *)ctx;
    (void)desc_str;
    (void)name_str;
    (void)desc;
    ++(*count);
    return (HRESULT)D3DENUMRET_CANCEL;
}

/* Use the format offered by the HAL, as a fullscreen renderer would. */
static HRESULT CALLBACK choose_d16(DDPIXELFORMAT *format, void *ctx) {
    if (format->dwFlags != DDPF_ZBUFFER || format->dwZBufferBitDepth != 16 ||
        format->dwZBitMask != 0xffffu) return D3DENUMRET_OK;
    *(DDPIXELFORMAT *)ctx = *format;
    return D3DENUMRET_CANCEL;
}

static int attach_d16(IDirectDraw7 *dd, IDirect3D7 *d3d, IDirectDrawSurface7 *rt) {
    IDirectDrawSurface7 *depth = NULL, *got = NULL;
    DDSURFACEDESC2 desc;
    DDSCAPS2 caps;
    int ok = 0;
    zero_bytes(&desc, sizeof(desc));
    zero_bytes(&caps, sizeof(caps));
    caps.dwCaps = DDSCAPS_ZBUFFER;
    desc.dwSize = sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    desc.ddsCaps.dwCaps = DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY;
    desc.dwWidth = RT_W;
    desc.dwHeight = RT_H;
    if (FAILED(IDirect3D7_EnumZBufferFormats(d3d, &IID_IDirect3DHALDevice,
        choose_d16, &desc.ddpfPixelFormat)) || !desc.ddpfPixelFormat.dwSize)
        goto done;
    desc.ddpfPixelFormat.dwZBufferBitDepth = 24;
    if (SUCCEEDED(IDirectDraw7_CreateSurface(dd, &desc, &depth, NULL)) || depth)
        goto done;
    desc.ddpfPixelFormat.dwZBufferBitDepth = 16;
    desc.dwHeight--;
    if (FAILED(IDirectDraw7_CreateSurface(dd, &desc, &depth, NULL))) goto done;
    if (SUCCEEDED(IDirectDrawSurface7_AddAttachedSurface(rt, depth))) goto done;
    IDirectDrawSurface7_Release(depth); depth = NULL;
    desc.dwHeight++;
    if (FAILED(IDirectDraw7_CreateSurface(dd, &desc, &depth, NULL))) goto done;
    if (FAILED(IDirectDrawSurface7_AddAttachedSurface(rt, depth)) ||
        SUCCEEDED(IDirectDrawSurface7_AddAttachedSurface(rt, depth))) goto done;
    if (FAILED(IDirectDrawSurface7_DeleteAttachedSurface(rt, 0, depth)) ||
        SUCCEEDED(IDirectDrawSurface7_GetAttachedSurface(rt, &caps, &got)) || got)
        goto done;
    if (FAILED(IDirectDrawSurface7_AddAttachedSurface(rt, depth))) goto done;
    IDirectDrawSurface7_Release(depth); depth = NULL;
    if (FAILED(IDirectDrawSurface7_GetAttachedSurface(rt, &caps, &got))) goto done;
    if (FAILED(IDirectDrawSurface7_GetSurfaceDesc(got, &desc)) ||
        desc.dwWidth != RT_W || desc.dwHeight != RT_H || desc.lPitch != RT_W * 2 ||
        desc.ddpfPixelFormat.dwFlags != DDPF_ZBUFFER ||
        SUCCEEDED(IDirectDrawSurface7_Lock(got, NULL, &desc, DDLOCK_WAIT, NULL)))
        goto done;
    ok = 1;
done:
    if (depth) IDirectDrawSurface7_Release(depth);
    if (got) IDirectDrawSurface7_Release(got);
    return ok;
}

static int phase_enum_dev(
    IDirectDraw7 *dd,
    IDirect3D7 *d3d,
    IDirectDrawSurface7 **out_rt,
    IDirect3DDevice7 **out_dev)
{
    static const char P[] = "enum_dev";
    EnumDevCtx ec;
    DWORD cancel_count = 0u;
    DDSURFACEDESC2 desc;
    IDirectDrawSurface7 *plain = NULL;
    IDirectDrawSurface7 *rt = NULL;
    IDirectDrawSurface7 *got_rt = NULL;
    IDirect3D7 *got_d3d = NULL;
    IDirect3DDevice7 *bad_dev = (IDirect3DDevice7 *)1;
    IDirect3DDevice7 *dev = NULL;
    D3DDEVICEDESC7 caps;
    D3DVIEWPORT7 vp;
    HRESULT hr;
    int ok = 1;

    *out_rt = NULL;
    *out_dev = NULL;

    hr = IDirect3D7_EnumDevices(d3d, NULL, NULL);
    if (SUCCEEDED(hr)) {
        log_fail_hr(P, "enum_null_cb", hr);
        ok = 0;
    }

    zero_bytes(&ec, (DWORD)sizeof(ec));
    hr = IDirect3D7_EnumDevices(d3d, enum_devices_cb, &ec);
    if (FAILED(hr) || ec.count == 0u || ec.bad_strings || !ec.found_hal) {
        log_fail_hr(P, "enum_hal_missing", hr);
        ok = 0;
    } else {
        DWORD need_zcmp = (DWORD)(D3DPCMPCAPS_LESS | D3DPCMPCAPS_LESSEQUAL);
        if ((ec.hal_desc.dwDevCaps & D3DDEVCAPS_DRAWPRIMTLVERTEX) == 0u ||
            (ec.hal_desc.dwDeviceRenderBitDepth & DDBD_32) == 0u ||
            (ec.hal_desc.dpcTriCaps.dwRasterCaps & D3DPRASTERCAPS_ZTEST) == 0u ||
            (ec.hal_desc.dpcTriCaps.dwZCmpCaps & need_zcmp) != need_zcmp ||
            ec.hal_desc.dwMaxTextureWidth < 64u ||
            ec.hal_desc.dwMaxTextureHeight < 64u) {
            log_fail_msg(P, "enum_hal_caps");
            ok = 0;
        }
    }

    hr = IDirect3D7_EnumDevices(d3d, enum_cancel_cb, &cancel_count);
    if (FAILED(hr) || cancel_count != 1u) {
        log_fail_hr(P, "enum_cancel", hr);
        ok = 0;
    }

    /* Create plain non-3D offscreen surface and 96x64 3D render target. */
    zero_bytes(&desc, (DWORD)sizeof(desc));
    desc.dwSize = (DWORD)sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    desc.dwWidth = 32u;
    desc.dwHeight = 32u;
    desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    hr = IDirectDraw7_CreateSurface(dd, &desc, &plain, NULL);
    if (FAILED(hr) || plain == NULL) {
        log_fail_hr(P, "create_plain", hr);
        ok = 0;
    }

    zero_bytes(&desc, (DWORD)sizeof(desc));
    desc.dwSize = (DWORD)sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    desc.dwWidth = RT_W;
    desc.dwHeight = RT_H;
    desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE;
    hr = IDirectDraw7_CreateSurface(dd, &desc, &rt, NULL);
    if (FAILED(hr) || rt == NULL) {
        log_fail_hr(P, "create_rt", hr);
        if (plain != NULL) {
            IDirectDrawSurface7_Release(plain);
        }
        record_phase(P, 0);
        return 0;
    }

    if (!attach_d16(dd, d3d, rt)) {
        log_fail_msg(P, "depth_attachment");
        ok = 0;
    } else {
        log_str("[DXGAME] d16 pass\r\n");
    }

    /* Negative CreateDevice checks before creating the real HAL device. */
    hr = IDirect3D7_CreateDevice(d3d, &g_guid_bogus, rt, &bad_dev);
    if (SUCCEEDED(hr) || bad_dev != NULL) {
        log_fail_hr(P, "create_bogus_clsid", hr);
        if (bad_dev != NULL) {
            IDirect3DDevice7_Release(bad_dev);
        }
        ok = 0;
    }
    if (plain != NULL) {
        bad_dev = (IDirect3DDevice7 *)1;
        hr = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, plain, &bad_dev);
        if (SUCCEEDED(hr) || bad_dev != NULL) {
            log_fail_hr(P, "create_no_3dcap", hr);
            if (bad_dev != NULL) {
                IDirect3DDevice7_Release(bad_dev);
            }
            ok = 0;
        }
        IDirectDrawSurface7_Release(plain);
        plain = NULL;
    }
    bad_dev = (IDirect3DDevice7 *)1;
    hr = IDirect3D7_CreateDevice(d3d, NULL, rt, &bad_dev);
    if (SUCCEEDED(hr) || bad_dev != NULL) {
        log_fail_hr(P, "create_null_clsid", hr);
        ok = 0;
    }

    /* Real HAL device creation. */
    hr = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, rt, &dev);
    if (FAILED(hr) || dev == NULL) {
        log_fail_hr(P, "CreateDevice_HAL", hr);
        IDirectDrawSurface7_Release(rt);
        record_phase(P, 0);
        return 0;
    }

    zero_bytes(&caps, (DWORD)sizeof(caps));
    hr = IDirect3DDevice7_GetCaps(dev, &caps);
    if (FAILED(hr) || !guid_equal(&caps.deviceGUID, &IID_IDirect3DHALDevice) ||
        (caps.dwDevCaps & D3DDEVCAPS_DRAWPRIMTLVERTEX) == 0u) {
        log_fail_hr(P, "dev_GetCaps", hr);
        ok = 0;
    }

    hr = IDirect3DDevice7_GetRenderTarget(dev, &got_rt);
    if (FAILED(hr) || got_rt != rt) {
        log_fail_hr(P, "GetRenderTarget", hr);
        ok = 0;
    }
    if (got_rt != NULL) {
        IDirectDrawSurface7_Release(got_rt);
    }

    hr = IDirect3DDevice7_GetDirect3D(dev, &got_d3d);
    if (FAILED(hr) || got_d3d == NULL) {
        log_fail_hr(P, "GetDirect3D", hr);
        ok = 0;
    }
    if (got_d3d != NULL) {
        IDirect3D7_Release(got_d3d);
    }

    zero_bytes(&vp, (DWORD)sizeof(vp));
    hr = IDirect3DDevice7_GetViewport(dev, &vp);
    if (FAILED(hr) || vp.dwX != 0u || vp.dwY != 0u ||
        vp.dwWidth != RT_W || vp.dwHeight != RT_H ||
        !float_near(vp.dvMinZ, 0.0f, 1e-5f) ||
        !float_near(vp.dvMaxZ, 1.0f, 1e-5f)) {
        log_fail_hr(P, "default_viewport", hr);
        ok = 0;
    }

    *out_rt = rt;
    *out_dev = dev;
    record_phase(P, ok);
    return ok;
}

/* =========================================================================
 * Phase 3: XYZRHW Texture + Depth Rejection + Alpha Blend + Lock Readback
 * (Preserves and extends dxclient.c's proven HAL path)
 * ========================================================================= */

static HRESULT draw_rhw_full_tri(IDirect3DDevice7 *dev, DWORD color, float z) {
    TlVert v[3];
    init_tl(&v[0],   0.0f,   0.0f, z, 1.0f, color, 0.0f, 0.0f);
    init_tl(&v[1], 192.0f,   0.0f, z, 1.0f, color, 2.0f, 0.0f);
    init_tl(&v[2],   0.0f, 128.0f, z, 1.0f, color, 0.0f, 2.0f);
    return IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST,
        D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1, v, 3u, 0u);
}

/* Lit geometry must use material state before clipping. The two halves
 * share normals, but the second draw has the light disabled. */
static int probe_material(IDirect3DDevice7 *dev, IDirectDrawSurface7 *rt) {
    D3DMATERIAL7 m, saved;
    D3DLIGHT7 light, got;
    D3DVERTEX l[3], r[3];
    DDSURFACEDESC2 lock;
    BOOL enabled;
    int pass = 0;
    HRESULT hr;
#define LIT(call) do { hr = (call); if (FAILED(hr)) { \
    log_fail_hr("material", #call, hr); goto done; } } while (0)
    zero_bytes(&m, sizeof(m));
    zero_bytes(&light, sizeof(light));
    zero_bytes(l, sizeof(l));
    m.diffuse.r = m.diffuse.a = 1.0f;
    m.emissive.b = 1.0f;
    light.dltType = D3DLIGHT_DIRECTIONAL;
    light.dcvDiffuse.r = light.dcvDiffuse.g = light.dcvDiffuse.b = 1.0f;
    light.dvDirection.z = 1.0f;
    LIT(reset_baseline_state(dev, 0xff122436u));
    LIT(IDirect3DDevice7_SetMaterial(dev, &m));
    m.diffuse.r = make_nan();
    if (SUCCEEDED(IDirect3DDevice7_SetMaterial(dev, &m))) goto done;
    LIT(IDirect3DDevice7_GetMaterial(dev, &saved));
    if (saved.diffuse.r != 1.0f || saved.emissive.b != 1.0f) goto done;
    LIT(IDirect3DDevice7_SetLight(dev, 0, &light));
    LIT(IDirect3DDevice7_GetLight(dev, 0, &got));
    if (got.dltType != D3DLIGHT_DIRECTIONAL || got.dvDirection.z != 1.0f) goto done;
    LIT(IDirect3DDevice7_LightEnable(dev, 0, TRUE));
    LIT(IDirect3DDevice7_GetLightEnable(dev, 0, &enabled));
    if (!enabled) goto done;
    LIT(IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, TRUE));
    LIT(IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE));
    l[0].x = -1.0f; l[0].y = -1.0f;
    l[1].x = -0.5f; l[1].y = 1.0f;
    l[2].x = 0.0f; l[2].y = -1.0f;
    for (int i = 0; i < 3; ++i) {
        l[i].z = 0.5f; l[i].nz = -1.0f;
        r[i] = l[i]; r[i].x += 1.0f;
    }
    LIT(IDirect3DDevice7_BeginScene(dev));
    hr = IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_VERTEX, l, 3, 0);
    if (SUCCEEDED(hr)) hr = IDirect3DDevice7_LightEnable(dev, 0, FALSE);
    if (SUCCEEDED(hr)) hr = IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST,
                                                          D3DFVF_VERTEX, r, 3, 0);
    if (FAILED(IDirect3DDevice7_EndScene(dev))) goto done;
    if (FAILED(hr)) {
        log_fail_hr("material", "draw", hr);
        goto done;
    }
    if (!lock_rt_ro(rt, &lock, "material")) goto done;
    pass = expect_px(&lock, "material", "lit", 24, 32, 0xff00ffu) &&
           expect_px(&lock, "material", "unlit", 72, 32, 0x0000ffu) &&
           expect_px(&lock, "material", "outside", 48, 4, 0x122436u);
    if (FAILED(IDirectDrawSurface7_Unlock(rt, NULL))) pass = 0;
    if (!pass) goto done;
    pass = 0;
    /* Every vertex is one unit from the point light. Constant + linear
     * attenuation is 1 + 2, yielding red 85 plus blue emission. */
    zero_bytes(&light, sizeof(light));
    light.dltType = D3DLIGHT_POINT;
    light.dcvDiffuse.r = 1.0f;
    light.dvPosition.z = 0.5f;
    light.dvRange = 2.0f;
    light.dvAttenuation0 = 1.0f;
    light.dvAttenuation1 = 2.0f;
    LIT(IDirect3DDevice7_SetLight(dev, 0, &light));
    light.dvAttenuation1 = -2.0f;
    if (SUCCEEDED(IDirect3DDevice7_SetLight(dev, 0, &light))) goto done;
    LIT(IDirect3DDevice7_LightEnable(dev, 0, TRUE));
    zero_bytes(l, sizeof(l));
    l[0].x = -1.0f; l[0].nx = 1.0f;
    l[1].y =  1.0f; l[1].ny = -1.0f;
    l[2].x =  1.0f; l[2].nx = -1.0f;
    l[0].z = l[1].z = l[2].z = 0.5f;
    LIT(IDirect3DDevice7_BeginScene(dev));
    hr = IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_VERTEX, l, 3, 0);
    if (FAILED(IDirect3DDevice7_EndScene(dev)) || FAILED(hr)) goto done;
    if (!lock_rt_ro(rt, &lock, "material")) goto done;
    pass = expect_px(&lock, "material", "attenuation", 48, 22, 0x5500ffu);
    if (FAILED(IDirectDrawSurface7_Unlock(rt, NULL))) pass = 0;
    if (pass) log_str("[DXGAME] point pass\r\n");
    if (!pass) goto done;
    pass = 0;
    /* At 45 degrees the cosine interpolation and diffuse term are both
     * sqrt(1/2), giving half red. Reversing the cone leaves only emission. */
    light.dltType = D3DLIGHT_SPOT;
    light.dvAttenuation1 = 0.0f;
    light.dvPosition.z = 1.5f;
    light.dvDirection.z = -1.0f;
    light.dvTheta = 0.0f;
    light.dvPhi = 3.14159265f;
    light.dvFalloff = 1.0f;
    for (unsigned step = 0; step < 2; ++step) {
        LIT(IDirect3DDevice7_SetLight(dev, 0, &light));
        LIT(IDirect3DDevice7_BeginScene(dev));
        hr = IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_VERTEX, l, 3, 0);
        if (FAILED(IDirect3DDevice7_EndScene(dev)) || FAILED(hr)) goto done;
        if (!lock_rt_ro(rt, &lock, "material")) goto done;
        DWORD sample = sample_locked(&lock, 48, 22);
        if (FAILED(IDirectDrawSurface7_Unlock(rt, NULL))) goto done;
        if (step == 0 ? (sample != 0x7f00ffu && sample != 0x8000ffu) : sample != 0x0000ffu)
            goto done;
        light.dvDirection.z = 1.0f;
    }
    pass = 1;
    log_str("[DXGAME] spot pass\r\n");
done:
    (void)IDirect3DDevice7_LightEnable(dev, 0, FALSE);
    (void)reset_baseline_state(dev, 0u);
    if (pass) log_str("[DXGAME] material pass\r\n");
    else log_fail_msg("material", "lighting_state");
    return pass;
#undef LIT
}

static int phase_xyzrhw(
    IDirectDraw7 *dd,
    IDirectDrawSurface7 *rt,
    IDirect3DDevice7 *dev,
    IDirectDrawSurface7 **out_tex)
{
    static const char P[] = "xyzrhw";
    DDSURFACEDESC2 desc, lock;
    IDirectDrawSurface7 *tex = NULL;
    IDirectDrawSurface7 *got_tex = NULL;
    RECT sub;
    HRESULT hr;
    int ok = 1;

    *out_tex = NULL;

    zero_bytes(&desc, (DWORD)sizeof(desc));
    desc.dwSize = (DWORD)sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    desc.dwWidth = 2u;
    desc.dwHeight = 2u;
    desc.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
    desc.ddsCaps.dwCaps2 = DDSCAPS2_TEXTUREMANAGE;
    hr = IDirectDraw7_CreateSurface(dd, &desc, &tex, NULL);
    if (FAILED(hr) || tex == NULL) {
        log_fail_hr(P, "create_tex", hr);
        record_phase(P, 0);
        return 0;
    }

    DDSCAPS2 actual_caps;
    zero_bytes(&actual_caps, sizeof(actual_caps));
    if (FAILED(IDirectDrawSurface7_GetCaps(tex, &actual_caps)) ||
        !(actual_caps.dwCaps2 & DDSCAPS2_TEXTUREMANAGE)) {
        log_fail_msg(P, "managed_texture_caps");
        ok = 0;
    }

    zero_bytes(&lock, (DWORD)sizeof(lock));
    lock.dwSize = (DWORD)sizeof(lock);
    hr = IDirectDrawSurface7_Lock(tex, NULL, &lock, DDLOCK_WAIT, NULL);
    if (FAILED(hr) || lock.lpSurface == NULL) {
        log_fail_hr(P, "lock_tex", hr);
        IDirectDrawSurface7_Release(tex);
        record_phase(P, 0);
        return 0;
    }
    {
        DWORD *r0 = (DWORD *)lock.lpSurface;
        DWORD *r1 = (DWORD *)((BYTE *)r0 + (DWORD)lock.lPitch);
        r0[0] = 0xFFFF0000u; r0[1] = 0xFF00FF00u;
        r1[0] = 0xFF0000FFu; r1[1] = 0xFFFFFFFFu;
    }
    hr = IDirectDrawSurface7_Unlock(tex, NULL);
    if (FAILED(hr)) {
        log_fail_hr(P, "unlock_tex", hr);
        ok = 0;
    }

    *out_tex = tex;

    hr = IDirect3DDevice7_Clear(
        dev, 0u, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0u, 1.0f, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "clear", hr); ok = 0; }

    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_cull", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_zen", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_zwrite", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
    if (FAILED(hr)) { log_fail_hr(P, "rs_zfunc", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_blend_off", hr); ok = 0; }

    hr = IDirect3DDevice7_BeginScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "BeginScene", hr); ok = 0; }

    hr = IDirect3DDevice7_SetTexture(dev, 0u, tex);
    if (FAILED(hr)) { log_fail_hr(P, "SetTexture", hr); ok = 0; }

    hr = IDirect3DDevice7_GetTexture(dev, 0u, &got_tex);
    if (FAILED(hr) || got_tex != tex) {
        log_fail_hr(P, "GetTexture", hr);
        ok = 0;
    }
    if (got_tex != NULL) {
        IDirectDrawSurface7_Release(got_tex);
    }

    /* Pass 1: Textured oversized XYZRHW triangle clipped to 96x64 at z=0.5. */
    hr = draw_rhw_full_tri(dev, 0xFFFFFFFFu, 0.5f);
    if (FAILED(hr)) { log_fail_hr(P, "draw_tex", hr); ok = 0; }

    /* Pass 2: Occluded black draw at z=0.75 (must be Z-rejected by LESS). */
    hr = IDirect3DDevice7_SetTexture(dev, 0u, NULL);
    if (FAILED(hr)) { log_fail_hr(P, "SetTexture_NULL", hr); ok = 0; }
    hr = draw_rhw_full_tri(dev, 0xFF000000u, 0.75f);
    if (FAILED(hr)) { log_fail_hr(P, "draw_occluded", hr); ok = 0; }

    /* Pass 3: Blended 50% red draw at z=0.25. */
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
    if (FAILED(hr)) { log_fail_hr(P, "rs_srcblend", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    if (FAILED(hr)) { log_fail_hr(P, "rs_dstblend", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_blend_on", hr); ok = 0; }
    hr = draw_rhw_full_tri(dev, 0x80FF0000u, 0.25f);
    if (FAILED(hr)) { log_fail_hr(P, "draw_blend", hr); ok = 0; }

    hr = IDirect3DDevice7_EndScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "EndScene", hr); ok = 0; }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "tl_red",   12u,  8u, 0x00FF0000u);
        ok &= expect_px(&lock, P, "tr_blend", 84u,  8u, 0x00807F00u);
        ok &= expect_px(&lock, P, "bl_blend", 12u, 56u, 0x0080007Fu);
        ok &= expect_px(&lock, P, "br_blend", 84u, 56u, 0x00FF7F7Fu);
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "rt_unlock", hr); ok = 0; }
    } else {
        ok = 0;
    }

    /* Sub-rect Lock readback check: (80,52)+(4,4) == (84,56) == 0xFF7F7F. */
    sub.left = 80; sub.top = 52; sub.right = 88; sub.bottom = 60;
    zero_bytes(&lock, (DWORD)sizeof(lock));
    lock.dwSize = (DWORD)sizeof(lock);
    hr = IDirectDrawSurface7_Lock(rt, &sub, &lock, DDLOCK_READONLY | DDLOCK_WAIT, NULL);
    if (FAILED(hr) || lock.lpSurface == NULL) {
        log_fail_hr(P, "subrect_lock", hr);
        ok = 0;
    } else {
        ok &= expect_px(&lock, P, "subrect_br", 4u, 4u, 0x00FF7F7Fu);
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "subrect_unlock", hr); ok = 0; }
    }

    record_phase(P, ok);
    return ok;
}

/* =========================================================================
 * Phase 4: LIGHTING=FALSE, Default Identity, Set/GetTransform, and
 *          D3D7 MultiplyTransform Pre-Multiply Order (Matrix + Pixel Check)
 * ========================================================================= */

static int phase_xform_state(IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "xform_state";
    D3DMATRIX ident, got, mW, mV, mP, mT, mS, mR, exp_m;
    DDSURFACEDESC2 lock;
    DWORD val = 0xDEADBEEFu;
    HRESULT hr;
    int ok = 1;

    mat_identity(&ident);

    /* Explicit LIGHTING=FALSE required for unlit XYZ|DIFFUSE. */
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, FALSE);
    if (FAILED(hr)) { log_fail_hr(P, "set_lighting_false", hr); ok = 0; }
    hr = IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_LIGHTING, &val);
    if (FAILED(hr) || val != 0u) {
        log_fail_hr(P, "get_lighting_false", hr);
        ok = 0;
    }

    /* Fresh device transform defaults must be identity for W, V, P. */
    hr = IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_WORLD, &got);
    if (FAILED(hr) || !mat_near_equal(&got, &ident, 1e-5f)) {
        log_fail_hr(P, "default_world_ident", hr);
        ok = 0;
    }
    hr = IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_VIEW, &got);
    if (FAILED(hr) || !mat_near_equal(&got, &ident, 1e-5f)) {
        log_fail_hr(P, "default_view_ident", hr);
        ok = 0;
    }
    hr = IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &got);
    if (FAILED(hr) || !mat_near_equal(&got, &ident, 1e-5f)) {
        log_fail_hr(P, "default_proj_ident", hr);
        ok = 0;
    }

    /* Set distinct asymmetric matrices into W, V, P; verify zero aliasing/transpose. */
    mat_identity(&mW);
    mW._12 = 0.25f; mW._21 = -0.5f; mW._41 = 1.5f; mW._42 = -2.25f; mW._43 = 3.0f;
    mat_identity(&mV);
    mV._13 = 0.75f; mV._31 = -0.125f; mV._41 = -4.0f; mV._43 = 5.5f;
    mat_persp_lh(&mP, 1.5f, 2.0f, 1.0f, 5.0f);

    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mW);
    if (FAILED(hr)) { log_fail_hr(P, "set_world", hr); ok = 0; }
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &mV);
    if (FAILED(hr)) { log_fail_hr(P, "set_view", hr); ok = 0; }
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &mP);
    if (FAILED(hr)) { log_fail_hr(P, "set_proj", hr); ok = 0; }

    zero_bytes(&got, (DWORD)sizeof(got));
    hr = IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_WORLD, &got);
    if (FAILED(hr) || !mat_near_equal(&got, &mW, 1e-5f)) {
        log_fail_hr(P, "roundtrip_world", hr);
        ok = 0;
    }
    zero_bytes(&got, (DWORD)sizeof(got));
    hr = IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_VIEW, &got);
    if (FAILED(hr) || !mat_near_equal(&got, &mV, 1e-5f)) {
        log_fail_hr(P, "roundtrip_view", hr);
        ok = 0;
    }
    zero_bytes(&got, (DWORD)sizeof(got));
    hr = IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &got);
    if (FAILED(hr) || !mat_near_equal(&got, &mP, 1e-5f)) {
        log_fail_hr(P, "roundtrip_proj", hr);
        ok = 0;
    }

    /* Reset cleanly and render 4 non-overlapping MultiplyTransform order tests. */
    hr = reset_baseline_state(dev, BG_DARK);
    if (FAILED(hr)) { log_fail_hr(P, "reset", hr); ok = 0; }

    hr = IDirect3DDevice7_BeginScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "BeginScene", hr); ok = 0; }

    /* Order 1 (WORLD): Set T(+0.5,0,0), Multiply S(0.5,0.5,1) => New = S * T (_41=+0.5). */
    mat_translate(&mT, 0.5f, 0.0f, 0.0f);
    mat_scale(&mS, 0.5f, 0.5f, 1.0f);
    mat_scale(&exp_m, 0.5f, 0.5f, 1.0f);
    exp_m._41 = 0.5f;
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mT);
    if (FAILED(hr)) { log_fail_hr(P, "o1_set", hr); ok = 0; }
    hr = IDirect3DDevice7_MultiplyTransform(dev, D3DTRANSFORMSTATE_WORLD, &mS);
    if (FAILED(hr)) { log_fail_hr(P, "o1_mul", hr); ok = 0; }
    hr = IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_WORLD, &got);
    if (FAILED(hr) || !mat_near_equal(&got, &exp_m, 1e-5f)) {
        log_fail_hr(P, "o1_order_ST", hr);
        ok = 0;
    }
    /* Local [-0.25,0.25]^2 -> NDC [0.375,0.625]x[-0.125,0.125] -> [66..78)x[28..36). */
    hr = draw_xyz_quad(dev, -0.25f, 0.25f, -0.25f, 0.25f, 0.5f, 0xFF20E040u);
    if (FAILED(hr)) { log_fail_hr(P, "o1_draw", hr); ok = 0; }

    /* Order 2 (WORLD): Set S(0.5,0.5,1), Multiply T(-0.5,0,0) => New = T * S (_41=-0.25). */
    mat_translate(&mT, -0.5f, 0.0f, 0.0f);
    mat_scale(&exp_m, 0.5f, 0.5f, 1.0f);
    exp_m._41 = -0.25f;
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mS);
    if (FAILED(hr)) { log_fail_hr(P, "o2_set", hr); ok = 0; }
    hr = IDirect3DDevice7_MultiplyTransform(dev, D3DTRANSFORMSTATE_WORLD, &mT);
    if (FAILED(hr)) { log_fail_hr(P, "o2_mul", hr); ok = 0; }
    hr = IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_WORLD, &got);
    if (FAILED(hr) || !mat_near_equal(&got, &exp_m, 1e-5f)) {
        log_fail_hr(P, "o2_order_TS", hr);
        ok = 0;
    }
    /* Local [-0.25,0.25]^2 -> NDC [-0.375,-0.125]x[-0.125,0.125] -> [30..42)x[28..36). */
    hr = draw_xyz_quad(dev, -0.25f, 0.25f, -0.25f, 0.25f, 0.5f, 0xFFE08020u);
    if (FAILED(hr)) { log_fail_hr(P, "o2_draw", hr); ok = 0; }

    /* Order 3 (VIEW): WORLD=I, Set VIEW=T(0,+0.5,0), Multiply VIEW by Rz(+90).
     * Pre-multiply Rz(+90) * T(0,+0.5,0) maps (x,y) -> (-y, x+0.5). */
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &ident);
    if (FAILED(hr)) { log_fail_hr(P, "o3_world", hr); ok = 0; }
    mat_translate(&mT, 0.0f, 0.5f, 0.0f);
    mat_rot_z90(&mR);
    mat_rot_z90(&exp_m);
    exp_m._42 = 0.5f;
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &mT);
    if (FAILED(hr)) { log_fail_hr(P, "o3_set", hr); ok = 0; }
    hr = IDirect3DDevice7_MultiplyTransform(dev, D3DTRANSFORMSTATE_VIEW, &mR);
    if (FAILED(hr)) { log_fail_hr(P, "o3_mul", hr); ok = 0; }
    hr = IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_VIEW, &got);
    if (FAILED(hr) || !mat_near_equal(&got, &exp_m, 1e-5f)) {
        log_fail_hr(P, "o3_order_RT", hr);
        ok = 0;
    }
    /* Local [0.125,0.375]x[-0.125,0.125] -> NDC [-0.125,0.125]x[0.625,0.875] -> [42..54)x[4..12). */
    hr = draw_xyz_quad(dev, 0.125f, 0.375f, -0.125f, 0.125f, 0.5f, 0xFF20D0E0u);
    if (FAILED(hr)) { log_fail_hr(P, "o3_draw", hr); ok = 0; }

    /* Order 4 (PROJECTION): W=V=I, Set PROJ=T(0,-0.5,0), Multiply PROJ by S(1,0.5,1).
     * Pre-multiply S * T has _22=0.5, _42=-0.5 (not -0.25). */
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &ident);
    if (FAILED(hr)) { log_fail_hr(P, "o4_view", hr); ok = 0; }
    mat_translate(&mT, 0.0f, -0.5f, 0.0f);
    mat_scale(&mS, 1.0f, 0.5f, 1.0f);
    mat_scale(&exp_m, 1.0f, 0.5f, 1.0f);
    exp_m._42 = -0.5f;
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &mT);
    if (FAILED(hr)) { log_fail_hr(P, "o4_set", hr); ok = 0; }
    hr = IDirect3DDevice7_MultiplyTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &mS);
    if (FAILED(hr)) { log_fail_hr(P, "o4_mul", hr); ok = 0; }
    hr = IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &got);
    if (FAILED(hr) || !mat_near_equal(&got, &exp_m, 1e-5f)) {
        log_fail_hr(P, "o4_order_proj", hr);
        ok = 0;
    }
    /* Local [-0.25,0.25]^2 -> NDC [-0.25,0.25]x[-0.625,-0.375] -> [36..60)x[44..52). */
    hr = draw_xyz_quad(dev, -0.25f, 0.25f, -0.25f, 0.25f, 0.5f, 0xFFE020E0u);
    if (FAILED(hr)) { log_fail_hr(P, "o4_draw", hr); ok = 0; }

    hr = IDirect3DDevice7_EndScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "EndScene", hr); ok = 0; }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "o1_hit_ST",       72u, 32u, 0x0020E040u);
        ok &= expect_px(&lock, P, "o1_miss_wrongTS", 60u, 32u, BG_DARK_24);
        ok &= expect_px(&lock, P, "o2_hit_TS",       36u, 32u, 0x00E08020u);
        ok &= expect_px(&lock, P, "o2_miss_wrongST", 24u, 32u, BG_DARK_24);
        ok &= expect_px(&lock, P, "o3_hit_viewRT",   48u,  8u, 0x0020D0E0u);
        ok &= expect_px(&lock, P, "o3_miss_transp",  48u, 24u, BG_DARK_24);
        ok &= expect_px(&lock, P, "o3_miss_wrongTR", 24u, 24u, BG_DARK_24);
        ok &= expect_px(&lock, P, "o4_hit_projST",   48u, 48u, 0x00E020E0u);
        ok &= expect_px(&lock, P, "o4_miss_wrongTS", 48u, 40u, BG_DARK_24);
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "rt_unlock", hr); ok = 0; }
    } else {
        ok = 0;
    }

    record_phase(P, ok);
    return ok;
}

/* =========================================================================
 * Phase 5: World * View * Projection LH Perspective + Foreshortening +
 *          Depth (LESS / LESSEQUAL / ZWRITEENABLE=FALSE Transparent Pass)
 * ========================================================================= */

static int phase_wvp_persp(IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "wvp_persp";
    D3DMATRIX mW, mV, mP;
    DDSURFACEDESC2 lock;
    HRESULT hr;
    int ok = 1;

    hr = reset_baseline_state(dev, BG_DARK);
    if (FAILED(hr)) { log_fail_hr(P, "reset", hr); ok = 0; }

    /* Camera at world (0,0,-2) looking +Z => VIEW = T(0,0,+2).
     * LH Perspective: zn=1, zf=5, Q=1.25. */
    mat_translate(&mV, 0.0f, 0.0f, 2.0f);
    mat_persp_lh(&mP, 1.0f, 1.0f, 1.0f, 5.0f);
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &mV);
    if (FAILED(hr)) { log_fail_hr(P, "set_view", hr); ok = 0; }
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &mP);
    if (FAILED(hr)) { log_fail_hr(P, "set_proj", hr); ok = 0; }

    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_zen", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_zwrite", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
    if (FAILED(hr)) { log_fail_hr(P, "rs_zfunc", hr); ok = 0; }

    hr = IDirect3DDevice7_BeginScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "BeginScene", hr); ok = 0; }

    /* 1. Quad A (Mid, Red): z_view=2.0, z_ndc=0.625, screen [24..72)x[16..48). */
    mat_identity(&mW);
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mW);
    if (FAILED(hr)) { log_fail_hr(P, "quadA_w", hr); ok = 0; }
    hr = draw_xyz_quad(dev, -1.0f, 1.0f, -1.0f, 1.0f, 0.0f, 0xFFFF0000u);
    if (FAILED(hr)) { log_fail_hr(P, "quadA_draw", hr); ok = 0; }

    /* 2. Quad B (Far, Green): z_view=4.0, z_ndc=0.9375, screen [60..84)x[24..40). */
    mat_translate(&mW, 2.0f, 0.0f, 2.0f);
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mW);
    if (FAILED(hr)) { log_fail_hr(P, "quadB_w", hr); ok = 0; }
    hr = draw_xyz_quad(dev, -1.0f, 1.0f, -1.0f, 1.0f, 0.0f, 0xFF00FF00u);
    if (FAILED(hr)) { log_fail_hr(P, "quadB_draw", hr); ok = 0; }

    /* 3. Quad C (Near, Blue): z_view=1.25, z_ndc=0.25, screen [24..48)x[24..40). */
    mat_scale(&mW, 0.3125f, 0.3125f, 1.0f);
    mW._41 = -0.3125f;
    mW._43 = -0.75f;
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mW);
    if (FAILED(hr)) { log_fail_hr(P, "quadC_w", hr); ok = 0; }
    hr = draw_xyz_quad(dev, -1.0f, 1.0f, -1.0f, 1.0f, 0.0f, 0xFF0000FFu);
    if (FAILED(hr)) { log_fail_hr(P, "quadC_draw", hr); ok = 0; }

    /* 4. Coplanar equal-Z (z_view=2.0, z_ndc=0.625): LESS rejects, LESSEQUAL accepts. */
    mat_identity(&mW);
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mW);
    if (FAILED(hr)) { log_fail_hr(P, "coplanar_w", hr); ok = 0; }
    hr = draw_xyz_quad(dev, 0.0f, 0.5f, 0.375f, 0.875f, 0.0f, 0xFFE0E020u);
    if (FAILED(hr)) { log_fail_hr(P, "coplanar_less", hr); ok = 0; }

    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    if (FAILED(hr)) { log_fail_hr(P, "rs_lequal", hr); ok = 0; }
    hr = draw_xyz_quad(dev, 0.0f, 0.5f, -0.875f, -0.375f, 0.0f, 0xFFE0E020u);
    if (FAILED(hr)) { log_fail_hr(P, "coplanar_lequal", hr); ok = 0; }

    /* 5. Translucent 3D pass: z_view=1.5 (z_ndc=0.4167), ZWRITEENABLE=FALSE, BLEND=TRUE.
     * Screen [24..72)x[28..36): occluded by Quad C (0.25), blends over Quad A (0.625). */
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
    if (FAILED(hr)) { log_fail_hr(P, "rs_less2", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, FALSE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_zwrite_off", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_blend_on", hr); ok = 0; }
    mat_translate(&mW, 0.0f, 0.0f, -0.5f);
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mW);
    if (FAILED(hr)) { log_fail_hr(P, "trans_w", hr); ok = 0; }
    hr = draw_xyz_quad(dev, -0.75f, 0.75f, -0.1875f, 0.1875f, 0.0f, 0x800000FFu);
    if (FAILED(hr)) { log_fail_hr(P, "trans_draw", hr); ok = 0; }

    /* 6. Opaque 3D draw at z_view=1.75 (z_ndc=0.5357), screen [60..72)x[28..36).
     * Proves Step 5 did NOT write 0.4167 into Z-buffer (0.5357 < 0.625 must pass). */
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_blend_off", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_zwrite_on", hr); ok = 0; }
    mat_translate(&mW, 0.0f, 0.0f, -0.25f);
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mW);
    if (FAILED(hr)) { log_fail_hr(P, "zwproof_w", hr); ok = 0; }
    hr = draw_xyz_quad(dev, 0.4375f, 0.875f, -0.21875f, 0.21875f, 0.0f, 0xFF00FFFFu);
    if (FAILED(hr)) { log_fail_hr(P, "zwproof_draw", hr); ok = 0; }

    hr = IDirect3DDevice7_EndScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "EndScene", hr); ok = 0; }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "near_blue",       36u, 32u, 0x000000FFu);
        ok &= expect_px(&lock, P, "equal_z_less",    54u, 22u, 0x00FF0000u);
        ok &= expect_px(&lock, P, "equal_z_lequal",  54u, 42u, 0x00E0E020u);
        ok &= expect_px(&lock, P, "trans_blend",     54u, 32u, 0x007F0080u);
        ok &= expect_px(&lock, P, "zwrite_off_ok",   66u, 32u, 0x0000FFFFu);
        ok &= expect_px(&lock, P, "mid_occludes_far",66u, 38u, 0x00FF0000u);
        ok &= expect_px(&lock, P, "far_visible",     78u, 32u, 0x0000FF00u);
        ok &= expect_px(&lock, P, "persp_shrink_hi", 78u, 20u, BG_DARK_24);
        ok &= expect_px(&lock, P, "persp_shrink_lo", 78u, 44u, BG_DARK_24);
        ok &= expect_px(&lock, P, "bg_untouched",    10u, 10u, BG_DARK_24);
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "rt_unlock", hr); ok = 0; }
    } else {
        ok = 0;
    }

    record_phase(P, ok);
    return ok;
}

/* =========================================================================
 * Phase 6: Custom Sub-Viewport, 4-Edge Clipping, dvMinZ/dvMaxZ Mapping &
 *          Invalid Viewport Rejection
 * ========================================================================= */

static int phase_viewport(IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "viewport";
    D3DVIEWPORT7 vp_full, vp_sub, vp_bad, vp_got;
    DDSURFACEDESC2 lock;
    HRESULT hr;
    int ok = 1;

    hr = reset_baseline_state(dev, BG_DARK);
    if (FAILED(hr)) { log_fail_hr(P, "reset", hr); ok = 0; }

    vp_full.dwX = 0u; vp_full.dwY = 0u;
    vp_full.dwWidth = RT_W; vp_full.dwHeight = RT_H;
    vp_full.dvMinZ = 0.0f; vp_full.dvMaxZ = 1.0f;

    /* Invalid viewport calls must fail and leave active viewport intact. */
    if (SUCCEEDED(IDirect3DDevice7_SetViewport(dev, NULL))) {
        log_fail_msg(P, "set_null"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_GetViewport(dev, NULL))) {
        log_fail_msg(P, "get_null"); ok = 0;
    }

    copy_bytes(&vp_bad, &vp_full, (DWORD)sizeof(vp_bad)); vp_bad.dwWidth = 0u;
    if (SUCCEEDED(IDirect3DDevice7_SetViewport(dev, &vp_bad))) {
        log_fail_msg(P, "zero_w"); ok = 0;
    }
    copy_bytes(&vp_bad, &vp_full, (DWORD)sizeof(vp_bad)); vp_bad.dwHeight = 0u;
    if (SUCCEEDED(IDirect3DDevice7_SetViewport(dev, &vp_bad))) {
        log_fail_msg(P, "zero_h"); ok = 0;
    }
    copy_bytes(&vp_bad, &vp_full, (DWORD)sizeof(vp_bad)); vp_bad.dwX = 80u; vp_bad.dwWidth = 32u;
    if (SUCCEEDED(IDirect3DDevice7_SetViewport(dev, &vp_bad))) {
        log_fail_msg(P, "oob_x"); ok = 0;
    }
    copy_bytes(&vp_bad, &vp_full, (DWORD)sizeof(vp_bad)); vp_bad.dwY = 48u; vp_bad.dwHeight = 32u;
    if (SUCCEEDED(IDirect3DDevice7_SetViewport(dev, &vp_bad))) {
        log_fail_msg(P, "oob_y"); ok = 0;
    }
    copy_bytes(&vp_bad, &vp_full, (DWORD)sizeof(vp_bad)); vp_bad.dvMinZ = 0.8f; vp_bad.dvMaxZ = 0.2f;
    if (SUCCEEDED(IDirect3DDevice7_SetViewport(dev, &vp_bad))) {
        log_fail_msg(P, "min_gt_max_z"); ok = 0;
    }
    copy_bytes(&vp_bad, &vp_full, (DWORD)sizeof(vp_bad)); vp_bad.dvMinZ = -0.25f;
    if (SUCCEEDED(IDirect3DDevice7_SetViewport(dev, &vp_bad))) {
        log_fail_msg(P, "neg_min_z"); ok = 0;
    }
    copy_bytes(&vp_bad, &vp_full, (DWORD)sizeof(vp_bad)); vp_bad.dvMaxZ = 1.25f;
    if (SUCCEEDED(IDirect3DDevice7_SetViewport(dev, &vp_bad))) {
        log_fail_msg(P, "gt1_max_z"); ok = 0;
    }
    copy_bytes(&vp_bad, &vp_full, (DWORD)sizeof(vp_bad)); vp_bad.dvMinZ = make_nan();
    if (SUCCEEDED(IDirect3DDevice7_SetViewport(dev, &vp_bad))) {
        log_fail_msg(P, "nan_min_z"); ok = 0;
    }

    zero_bytes(&vp_got, (DWORD)sizeof(vp_got));
    hr = IDirect3DDevice7_GetViewport(dev, &vp_got);
    if (FAILED(hr) || vp_got.dwX != 0u || vp_got.dwY != 0u ||
        vp_got.dwWidth != RT_W || vp_got.dwHeight != RT_H ||
        !float_near(vp_got.dvMinZ, 0.0f, 1e-5f) ||
        !float_near(vp_got.dvMaxZ, 1.0f, 1e-5f)) {
        log_fail_hr(P, "preserved_full_vp", hr);
        ok = 0;
    }

    /* Set sub-viewport [24..72) x [16..48), Z in [0.25, 0.75]. */
    vp_sub.dwX = 24u; vp_sub.dwY = 16u;
    vp_sub.dwWidth = 48u; vp_sub.dwHeight = 32u;
    vp_sub.dvMinZ = 0.25f; vp_sub.dvMaxZ = 0.75f;
    hr = IDirect3DDevice7_SetViewport(dev, &vp_sub);
    if (FAILED(hr)) {
        log_fail_hr(P, "set_sub_vp", hr);
        record_phase(P, 0);
        return 0;
    }

    zero_bytes(&vp_got, (DWORD)sizeof(vp_got));
    hr = IDirect3DDevice7_GetViewport(dev, &vp_got);
    if (FAILED(hr) || vp_got.dwX != 24u || vp_got.dwY != 16u ||
        vp_got.dwWidth != 48u || vp_got.dwHeight != 32u ||
        !float_near(vp_got.dvMinZ, 0.25f, 1e-5f) ||
        !float_near(vp_got.dvMaxZ, 0.75f, 1e-5f)) {
        log_fail_hr(P, "get_sub_vp", hr);
        ok = 0;
    }

    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_zen", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    if (FAILED(hr)) { log_fail_hr(P, "rs_zwrite", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
    if (FAILED(hr)) { log_fail_hr(P, "rs_zfunc", hr); ok = 0; }

    hr = IDirect3DDevice7_BeginScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "BeginScene", hr); ok = 0; }

    /* Oversized left quad x in [-2,0], y in [-2,2], z_ndc=0.0 => sz=0.25, [24..48)x[16..48). */
    hr = draw_xyz_quad(dev, -2.0f, 0.0f, -2.0f, 2.0f, 0.0f, 0xFFDD2222u);
    if (FAILED(hr)) { log_fail_hr(P, "draw_vp_left", hr); ok = 0; }

    /* Oversized right quad x in [0,2], y in [-2,2], z_ndc=0.75 => sz=0.625, [48..72)x[16..48). */
    hr = draw_xyz_quad(dev, 0.0f, 2.0f, -2.0f, 2.0f, 0.75f, 0xFF22DD22u);
    if (FAILED(hr)) { log_fail_hr(P, "draw_vp_right", hr); ok = 0; }

    /* Restore full viewport WITHOUT clearing Z, then bracket dvMinZ/dvMaxZ via XYZRHW. */
    hr = IDirect3DDevice7_SetViewport(dev, &vp_full);
    if (FAILED(hr)) { log_fail_hr(P, "restore_full_vp", hr); ok = 0; }

    /* Left half (sz=0.25): 0.125 must pass (Blue), 0.375 must fail (stays Red). */
    hr = draw_tl_quad(dev, 28.0f, 44.0f, 20.0f, 28.0f, 0.125f, 0xFF2244EEu,
                      0.0f, 0.0f, 0.0f, 0.0f, 0);
    if (FAILED(hr)) { log_fail_hr(P, "probe_minz_pass", hr); ok = 0; }
    hr = draw_tl_quad(dev, 28.0f, 44.0f, 36.0f, 44.0f, 0.375f, 0xFFFFFFFFu,
                      0.0f, 0.0f, 0.0f, 0.0f, 0);
    if (FAILED(hr)) { log_fail_hr(P, "probe_minz_fail", hr); ok = 0; }

    /* Right half (sz=0.625): 0.50 must pass (Yellow), 0.6875 must fail (stays Green). */
    hr = draw_tl_quad(dev, 52.0f, 68.0f, 20.0f, 28.0f, 0.50f, 0xFFEEEE22u,
                      0.0f, 0.0f, 0.0f, 0.0f, 0);
    if (FAILED(hr)) { log_fail_hr(P, "probe_maxz_pass", hr); ok = 0; }
    hr = draw_tl_quad(dev, 52.0f, 68.0f, 36.0f, 44.0f, 0.6875f, 0xFFFFFFFFu,
                      0.0f, 0.0f, 0.0f, 0.0f, 0);
    if (FAILED(hr)) { log_fail_hr(P, "probe_maxz_fail", hr); ok = 0; }

    hr = IDirect3DDevice7_EndScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "EndScene", hr); ok = 0; }

    if (lock_rt_ro(rt, &lock, P)) {
        /* 4-edge viewport clip margins must stay untouched BG. */
        ok &= expect_px(&lock, P, "margin_left_far",   12u, 32u, BG_DARK_24);
        ok &= expect_px(&lock, P, "margin_left_near",  21u, 32u, BG_DARK_24);
        ok &= expect_px(&lock, P, "margin_right_near", 75u, 32u, BG_DARK_24);
        ok &= expect_px(&lock, P, "margin_right_far",  84u, 32u, BG_DARK_24);
        ok &= expect_px(&lock, P, "margin_top_far",    36u,  8u, BG_DARK_24);
        ok &= expect_px(&lock, P, "margin_top_near",   60u, 13u, BG_DARK_24);
        ok &= expect_px(&lock, P, "margin_bot_near",   36u, 51u, BG_DARK_24);
        ok &= expect_px(&lock, P, "margin_bot_far",    60u, 56u, BG_DARK_24);

        /* dvMinZ & dvMaxZ Z-range verification inside sub-viewport. */
        ok &= expect_px(&lock, P, "minz_0125_beats_025",  36u, 24u, 0x002244EEu);
        ok &= expect_px(&lock, P, "minz_0375_loses_025",  36u, 40u, 0x00DD2222u);
        ok &= expect_px(&lock, P, "maxz_050_beats_0625",  60u, 24u, 0x00EEEE22u);
        ok &= expect_px(&lock, P, "maxz_06875_loses_0625",60u, 40u, 0x0022DD22u);
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "rt_unlock", hr); ok = 0; }
    } else {
        ok = 0;
    }

    record_phase(P, ok);
    return ok;
}

/* =========================================================================
 * Phase 7: Homogeneous 3D Frustum Clipping (Trivial Rejects, w<=0 Near
 *          Plane 1-Behind & 2-Behind Straddles, Far Plane Straddle)
 * ========================================================================= */

static int phase_clipping(IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "clipping";
    D3DMATRIX mP;
    DDSURFACEDESC2 lock;
    XyzVert tri[3];
    HRESULT hr;
    int ok = 1;

    /* Sub-pass 1: Completely outside frustum under CULL_NONE -> ZERO pixels. */
    hr = reset_baseline_state(dev, BG_DARK);
    if (FAILED(hr)) { log_fail_hr(P, "reset1", hr); ok = 0; }
    mat_persp_lh(&mP, 1.0f, 1.0f, 1.0f, 5.0f);
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &mP);
    if (FAILED(hr)) { log_fail_hr(P, "set_proj1", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    if (FAILED(hr)) { log_fail_hr(P, "cull_none", hr); ok = 0; }

    hr = IDirect3DDevice7_BeginScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "begin1", hr); ok = 0; }

    /* Behind camera (z=-2, w=-2 < 0). */
    init_xyz(&tri[0], -4.0f, -4.0f, -2.0f, 0xFFFFFFFFu);
    init_xyz(&tri[1],  4.0f, -4.0f, -2.0f, 0xFFFFFFFFu);
    init_xyz(&tri[2],  0.0f,  4.0f, -2.0f, 0xFFFFFFFFu);
    hr = IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "rej_behind_cam", hr); ok = 0; }

    /* In front of near plane (z=0.5, z_c=-0.625 < 0, w=+0.5). */
    init_xyz(&tri[0], -2.0f, -2.0f, 0.5f, 0xFFFFFFFFu);
    init_xyz(&tri[1],  2.0f, -2.0f, 0.5f, 0xFFFFFFFFu);
    init_xyz(&tri[2],  0.0f,  2.0f, 0.5f, 0xFFFFFFFFu);
    hr = IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "rej_before_near", hr); ok = 0; }

    /* Beyond far plane (z=8, z_c=8.75 > w=8). */
    init_xyz(&tri[0], -10.0f, -10.0f, 8.0f, 0xFFFFFFFFu);
    init_xyz(&tri[1],  10.0f, -10.0f, 8.0f, 0xFFFFFFFFu);
    init_xyz(&tri[2],   0.0f,  10.0f, 8.0f, 0xFFFFFFFFu);
    hr = IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "rej_beyond_far", hr); ok = 0; }

    /* Outside right, left, top, bottom clip planes at z=2 (w=2). */
    init_xyz(&tri[0], 3.0f,  1.0f, 2.0f, 0xFFFFFFFFu);
    init_xyz(&tri[1], 5.0f, -1.0f, 2.0f, 0xFFFFFFFFu);
    init_xyz(&tri[2], 3.0f, -1.0f, 2.0f, 0xFFFFFFFFu);
    if (FAILED(IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u))) {
        log_fail_msg(P, "rej_right"); ok = 0;
    }
    init_xyz(&tri[0], -5.0f,  1.0f, 2.0f, 0xFFFFFFFFu);
    init_xyz(&tri[1], -3.0f,  1.0f, 2.0f, 0xFFFFFFFFu);
    init_xyz(&tri[2], -3.0f, -1.0f, 2.0f, 0xFFFFFFFFu);
    if (FAILED(IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u))) {
        log_fail_msg(P, "rej_left"); ok = 0;
    }
    init_xyz(&tri[0], -1.0f, 3.0f, 2.0f, 0xFFFFFFFFu);
    init_xyz(&tri[1],  1.0f, 3.0f, 2.0f, 0xFFFFFFFFu);
    init_xyz(&tri[2],  0.0f, 5.0f, 2.0f, 0xFFFFFFFFu);
    if (FAILED(IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u))) {
        log_fail_msg(P, "rej_top"); ok = 0;
    }
    init_xyz(&tri[0], -1.0f, -5.0f, 2.0f, 0xFFFFFFFFu);
    init_xyz(&tri[1],  1.0f, -3.0f, 2.0f, 0xFFFFFFFFu);
    init_xyz(&tri[2], -1.0f, -3.0f, 2.0f, 0xFFFFFFFFu);
    if (FAILED(IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u))) {
        log_fail_msg(P, "rej_bottom"); ok = 0;
    }

    hr = IDirect3DDevice7_EndScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "end1", hr); ok = 0; }

    /* Full scan of all 96x64 pixels: zero stray pixels allowed. */
    if (lock_rt_ro(rt, &lock, P)) {
        DWORD x, y;
        int stray = 0;
        for (y = 0u; y < RT_H && !stray; ++y) {
            for (x = 0u; x < RT_W; ++x) {
                DWORD got = sample_locked(&lock, x, y);
                if (got != BG_DARK_24) {
                    log_fail_px(P, "trivial_reject_stray", x, y, BG_DARK_24, got);
                    stray = 1;
                    ok = 0;
                    break;
                }
            }
        }
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "unlock1", hr); ok = 0; }
    } else {
        ok = 0;
    }

    /* Sub-pass 2: Near-plane straddles (w=-1 behind camera) under CULL_CCW. */
    hr = reset_baseline_state(dev, BG_DARK);
    if (FAILED(hr)) { log_fail_hr(P, "reset2", hr); ok = 0; }
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &mP);
    if (FAILED(hr)) { log_fail_hr(P, "set_proj2", hr); ok = 0; }

    hr = IDirect3DDevice7_BeginScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "begin2", hr); ok = 0; }

    /* A. 1 vertex behind camera (w=-1), 2 inside (z=3) -> clipped 4-vert trapezoid
     *    (12,32)-(84,32)-(72,48)-(24,48) in Red. */
    init_xyz(&tri[0],  0.0f,  1.5f, -1.0f, 0xFFE03030u);
    init_xyz(&tri[1],  1.5f, -1.5f,  3.0f, 0xFFE03030u);
    init_xyz(&tri[2], -1.5f, -1.5f,  3.0f, 0xFFE03030u);
    hr = IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "near_1behind", hr); ok = 0; }

    /* B. 2 vertices behind camera (w=-1), 1 inside (z=3) -> clipped triangle
     *    (48,4)-(72,24)-(24,24) in Green. */
    init_xyz(&tri[0],  0.0f,  2.625f,  3.0f, 0xFF30E030u);
    init_xyz(&tri[1],  1.0f, -2.125f, -1.0f, 0xFF30E030u);
    init_xyz(&tri[2], -1.0f, -2.125f, -1.0f, 0xFF30E030u);
    hr = IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "near_2behind", hr); ok = 0; }

    hr = IDirect3DDevice7_EndScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "end2", hr); ok = 0; }

    if (lock_rt_ro(rt, &lock, P)) {
        /* All 4 interior corners of clipped quad verify both split triangles emitted. */
        ok &= expect_px(&lock, P, "near1_tl",     28u, 36u, 0x00E03030u);
        ok &= expect_px(&lock, P, "near1_tr",     68u, 36u, 0x00E03030u);
        ok &= expect_px(&lock, P, "near1_bl",     32u, 44u, 0x00E03030u);
        ok &= expect_px(&lock, P, "near1_br",     64u, 44u, 0x00E03030u);
        ok &= expect_px(&lock, P, "near1_center", 48u, 40u, 0x00E03030u);
        ok &= expect_px(&lock, P, "near1_below",  48u, 56u, BG_DARK_24);
        /* Clipped 2-behind triangle & gap between the two near clip boundaries. */
        ok &= expect_px(&lock, P, "near2_in",     48u, 16u, 0x0030E030u);
        ok &= expect_px(&lock, P, "near_gap",     48u, 28u, BG_DARK_24);
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "unlock2", hr); ok = 0; }
    } else {
        ok = 0;
    }

    /* Sub-pass 3: Far-plane straddle (z=2 inside, z=8 beyond zf=5) under CULL_CCW. */
    hr = reset_baseline_state(dev, BG_DARK);
    if (FAILED(hr)) { log_fail_hr(P, "reset3", hr); ok = 0; }
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &mP);
    if (FAILED(hr)) { log_fail_hr(P, "set_proj3", hr); ok = 0; }

    hr = IDirect3DDevice7_BeginScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "begin3", hr); ok = 0; }

    /* Clipped at z=5 (t=0.5): (48,8)-(72,32)-(24,32) in Blue. */
    init_xyz(&tri[0],  0.0f,  1.5f, 2.0f, 0xFF3050F0u);
    init_xyz(&tri[1],  5.0f, -1.5f, 8.0f, 0xFF3050F0u);
    init_xyz(&tri[2], -5.0f, -1.5f, 8.0f, 0xFF3050F0u);
    hr = IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "far_straddle", hr); ok = 0; }

    hr = IDirect3DDevice7_EndScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "end3", hr); ok = 0; }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "far_in",      48u, 22u, 0x003050F0u);
        ok &= expect_px(&lock, P, "far_out_mid", 48u, 36u, BG_DARK_24);
        ok &= expect_px(&lock, P, "far_out_bot", 48u, 48u, BG_DARK_24);
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "unlock3", hr); ok = 0; }
    } else {
        ok = 0;
    }

    record_phase(P, ok);
    return ok;
}

/* =========================================================================
 * Phase 8: DrawIndexedPrimitive (LIST / STRIP / FAN), CULLMODE (CCW / CW /
 *          NONE), and SHADEMODE (FLAT / GOURAUD) on XYZ|DIFFUSE
 * ========================================================================= */

static int phase_indexed_prim(IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "indexed_prim";
    XyzVert pool[12];
    XyzVert tri[3];
    static WORD idx_list[6]  = { 3u, 2u, 1u, 3u, 1u, 0u };
    static WORD idx_strip[4] = { 7u, 6u, 5u, 4u };
    static WORD idx_fan[4]   = { 8u, 9u, 10u, 11u };
    DDSURFACEDESC2 lock;
    HRESULT hr;
    int ok = 1;

    hr = reset_baseline_state(dev, BG_DARK);
    if (FAILED(hr)) { log_fail_hr(P, "reset", hr); ok = 0; }

    /* Q1 Top-Left [6..42)x[4..28): Red indexed TRIANGLELIST (scrambled order). */
    init_xyz(&pool[0], -0.875f, 0.125f, 0.5f, 0xFFE02020u); /* BL */
    init_xyz(&pool[1], -0.125f, 0.125f, 0.5f, 0xFFE02020u); /* BR */
    init_xyz(&pool[2], -0.125f, 0.875f, 0.5f, 0xFFE02020u); /* TR */
    init_xyz(&pool[3], -0.875f, 0.875f, 0.5f, 0xFFE02020u); /* TL */

    /* Q2 Top-Right [54..90)x[4..28): Green indexed TRIANGLESTRIP (TL,TR,BL,BR). */
    init_xyz(&pool[4],  0.875f, 0.125f, 0.5f, 0xFF20E020u); /* BR */
    init_xyz(&pool[5],  0.125f, 0.125f, 0.5f, 0xFF20E020u); /* BL */
    init_xyz(&pool[6],  0.875f, 0.875f, 0.5f, 0xFF20E020u); /* TR */
    init_xyz(&pool[7],  0.125f, 0.875f, 0.5f, 0xFF20E020u); /* TL */

    /* Q3 Bottom-Left [6..42)x[36..60): Blue indexed TRIANGLEFAN (TL,TR,BR,BL). */
    init_xyz(&pool[8],  -0.875f, -0.125f, 0.5f, 0xFF2040F0u); /* TL */
    init_xyz(&pool[9],  -0.125f, -0.125f, 0.5f, 0xFF2040F0u); /* TR */
    init_xyz(&pool[10], -0.125f, -0.875f, 0.5f, 0xFF2040F0u); /* BR */
    init_xyz(&pool[11], -0.875f, -0.875f, 0.5f, 0xFF2040F0u); /* BL */

    hr = IDirect3DDevice7_BeginScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "BeginScene", hr); ok = 0; }

    hr = IDirect3DDevice7_DrawIndexedPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, pool, 12u, idx_list, 6u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "draw_idx_list", hr); ok = 0; }

    hr = IDirect3DDevice7_DrawIndexedPrimitive(
        dev, D3DPT_TRIANGLESTRIP, D3DFVF_XYZ | D3DFVF_DIFFUSE, pool, 12u, idx_strip, 4u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "draw_idx_strip", hr); ok = 0; }

    hr = IDirect3DDevice7_DrawIndexedPrimitive(
        dev, D3DPT_TRIANGLEFAN, D3DFVF_XYZ | D3DFVF_DIFFUSE, pool, 12u, idx_fan, 4u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "draw_idx_fan", hr); ok = 0; }

    /* Q4 left [54..66)x[36..60): disjoint CULLMODE CCW vs CW checks.
     * Top half [54..66)x[36..48): CCW white triangle under CULL_CCW (must stay BG). */
    init_xyz(&tri[0], 0.125f, -0.125f, 0.5f, 0xFFFFFFFFu); /* (54, 36) */
    init_xyz(&tri[1], 0.125f, -0.5f,   0.5f, 0xFFFFFFFFu); /* (54, 48) */
    init_xyz(&tri[2], 0.375f, -0.5f,   0.5f, 0xFFFFFFFFu); /* (66, 48) */
    hr = IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "cull_ccw_draw", hr); ok = 0; }

    /* Bottom half [54..66)x[48..60) under CULL_CW: CW white culled, CCW magenta drawn. */
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_CW);
    if (FAILED(hr)) { log_fail_hr(P, "set_cull_cw", hr); ok = 0; }
    {
        XyzVert cw_tri[3];
        init_xyz(&cw_tri[0], 0.125f, -0.5f,   0.5f, 0xFFFFFFFFu); /* (54, 48) */
        init_xyz(&cw_tri[1], 0.375f, -0.5f,   0.5f, 0xFFFFFFFFu); /* (66, 48) */
        init_xyz(&cw_tri[2], 0.375f, -0.875f, 0.5f, 0xFFFFFFFFu); /* (66, 60) */
        hr = IDirect3DDevice7_DrawPrimitive(
            dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, cw_tri, 3u, 0u);
        if (FAILED(hr)) { log_fail_hr(P, "cull_cw_culled", hr); ok = 0; }
    }
    init_xyz(&tri[0], 0.125f, -0.5f,   0.5f, 0xFFE020E0u); /* (54, 48) */
    init_xyz(&tri[1], 0.125f, -0.875f, 0.5f, 0xFFE020E0u); /* (54, 60) */
    init_xyz(&tri[2], 0.375f, -0.875f, 0.5f, 0xFFE020E0u); /* (66, 60) */
    hr = IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "cull_cw_vis", hr); ok = 0; }

    /* Q4 right [72..90)x[36..60): FLAT vs GOURAUD shading under CULL_NONE. */
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    if (FAILED(hr)) { log_fail_hr(P, "set_cull_none", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
    if (FAILED(hr)) { log_fail_hr(P, "set_flat", hr); ok = 0; }
    init_xyz(&tri[0], 0.6875f, -0.125f, 0.5f, 0xFFFF0000u); /* (81, 36) Red */
    init_xyz(&tri[1], 0.875f,  -0.5f,   0.5f, 0xFF00FF00u); /* (90, 48) Green */
    init_xyz(&tri[2], 0.5f,    -0.5f,   0.5f, 0xFF0000FFu); /* (72, 48) Blue */
    hr = IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "draw_flat", hr); ok = 0; }

    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD);
    if (FAILED(hr)) { log_fail_hr(P, "set_gouraud", hr); ok = 0; }
    init_xyz(&tri[0], 0.6875f, -0.5f,   0.5f, 0xFFFF0000u); /* (81, 48) Red */
    init_xyz(&tri[1], 0.875f,  -0.875f, 0.5f, 0xFF00FF00u); /* (90, 60) Green */
    init_xyz(&tri[2], 0.5f,    -0.875f, 0.5f, 0xFF0000FFu); /* (72, 60) Blue */
    hr = IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, tri, 3u, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "draw_gouraud", hr); ok = 0; }

    hr = IDirect3DDevice7_EndScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "EndScene", hr); ok = 0; }

    if (lock_rt_ro(rt, &lock, P)) {
        DWORD gp;
        DWORD r, g, b;
        ok &= expect_px(&lock, P, "list_tri0",     34u, 10u, 0x00E02020u);
        ok &= expect_px(&lock, P, "list_tri1",     14u, 22u, 0x00E02020u);
        ok &= expect_px(&lock, P, "strip_even",    64u, 10u, 0x0020E020u);
        ok &= expect_px(&lock, P, "strip_odd_flip",80u, 22u, 0x0020E020u);
        ok &= expect_px(&lock, P, "fan_wedge0",    32u, 42u, 0x002040F0u);
        ok &= expect_px(&lock, P, "fan_wedge1",    16u, 54u, 0x002040F0u);
        ok &= expect_px(&lock, P, "cull_ccw_cull", 57u, 44u, BG_DARK_24);
        ok &= expect_px(&lock, P, "cull_cw_vis",   57u, 57u, 0x00E020E0u);
        ok &= expect_px(&lock, P, "cull_cw_cull",  63u, 51u, BG_DARK_24);
        ok &= expect_px(&lock, P, "shade_flat",    81u, 44u, 0x00FF0000u);

        gp = sample_locked(&lock, 81u, 56u);
        r = (gp >> 16) & 0xFFu;
        g = (gp >> 8) & 0xFFu;
        b = gp & 0xFFu;
        if (r < 40u || r > 140u || g < 40u || g > 140u || b < 40u || b > 140u) {
            log_fail_px(P, "shade_gouraud", 81u, 56u, 0x00555555u, gp);
            ok = 0;
        }
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "rt_unlock", hr); ok = 0; }
    } else {
        ok = 0;
    }

    record_phase(P, ok);
    return ok;
}

/* =========================================================================
 * Phase 9: Multi-Frame Real Game Loop Transitions
 *          Frame 1: 3D XYZ World (Z ON) -> 2D Textured XYZRHW HUD (Z OFF)
 *          Frame 2: Clear Z+Target -> Back to Untextured 3D XYZ at Farther Z
 * ========================================================================= */

static int phase_game_loop(
    IDirectDrawSurface7 *rt,
    IDirect3DDevice7 *dev,
    IDirectDrawSurface7 *tex)
{
    static const char P[] = "game_loop";
    D3DMATRIX mW, mV, mP;
    DDSURFACEDESC2 lock;
    HRESULT hr;
    int ok = 1;

    /* ---- Frame 1 ---- */
    hr = reset_baseline_state(dev, BG_DARK);
    if (FAILED(hr)) { log_fail_hr(P, "f1_reset", hr); ok = 0; }

    mat_identity(&mW);
    mat_translate(&mV, 0.0f, 0.0f, 2.0f);
    mat_persp_lh(&mP, 1.0f, 1.0f, 1.0f, 5.0f);
    (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mW);
    (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &mV);
    (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &mP);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);

    hr = IDirect3DDevice7_BeginScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "f1_begin", hr); ok = 0; }

    /* Pass 1: 3D opaque Red world quad at z_view=2.0 (z_ndc=0.625), [24..72)x[16..48). */
    hr = draw_xyz_quad(dev, -1.0f, 1.0f, -1.0f, 1.0f, 0.0f, 0xFFFF0000u);
    if (FAILED(hr)) { log_fail_hr(P, "f1_3d_world", hr); ok = 0; }

    /* Pass 2: 2D textured XYZRHW HUD overlay with ZENABLE=FALSE at z=0.9 (farther than 0.625).
     * Active W/V/P matrices MUST NOT affect XYZRHW. */
    if (tex != NULL) {
        hr = IDirect3DDevice7_SetTexture(dev, 0u, tex);
        if (FAILED(hr)) { log_fail_hr(P, "f1_set_tex", hr); ok = 0; }
        hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_FALSE);
        if (FAILED(hr)) { log_fail_hr(P, "f1_zen_off", hr); ok = 0; }
        hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
        if (FAILED(hr)) { log_fail_hr(P, "f1_cull_none", hr); ok = 0; }

        /* HUD overlap [24..36)x[16..28) samples Green texel (u=0.75, v=0.25). */
        hr = draw_tl_quad(dev, 24.0f, 36.0f, 16.0f, 28.0f, 0.9f, 0xFFFFFFFFu,
                          0.75f, 0.75f, 0.25f, 0.25f, 1);
        if (FAILED(hr)) { log_fail_hr(P, "f1_hud_overlap", hr); ok = 0; }

        /* HUD corner badge [4..16)x[4..16) samples Blue texel (u=0.25, v=0.75). */
        hr = draw_tl_quad(dev, 4.0f, 16.0f, 4.0f, 16.0f, 0.9f, 0xFFFFFFFFu,
                          0.25f, 0.25f, 0.75f, 0.75f, 1);
        if (FAILED(hr)) { log_fail_hr(P, "f1_hud_badge", hr); ok = 0; }
    } else {
        log_fail_msg(P, "missing_tex");
        ok = 0;
    }

    hr = IDirect3DDevice7_EndScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "f1_end", hr); ok = 0; }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "f1_hud_badge",   10u, 10u, 0x000000FFu);
        ok &= expect_px(&lock, P, "f1_hud_over_3d", 30u, 22u, 0x0000FF00u);
        ok &= expect_px(&lock, P, "f1_3d_intact",   56u, 32u, 0x00FF0000u);
        ok &= expect_px(&lock, P, "f1_bg",          84u, 54u, BG_DARK_24);
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "f1_unlock", hr); ok = 0; }
    } else {
        ok = 0;
    }

    /* ---- Frame 2: Back to Untextured 3D XYZ at Farther Z after Clear ---- */
    hr = IDirect3DDevice7_Clear(
        dev, 0u, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, BG_F2, 1.0f, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "f2_clear", hr); ok = 0; }

    hr = IDirect3DDevice7_SetTexture(dev, 0u, NULL);
    if (FAILED(hr)) { log_fail_hr(P, "f2_unbind_tex", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    if (FAILED(hr)) { log_fail_hr(P, "f2_zen_on", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    if (FAILED(hr)) { log_fail_hr(P, "f2_zwrite", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
    if (FAILED(hr)) { log_fail_hr(P, "f2_zfunc", hr); ok = 0; }
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_CCW);
    if (FAILED(hr)) { log_fail_hr(P, "f2_cull_ccw", hr); ok = 0; }

    /* Move object to z_view=4.0 (z_ndc=0.9375, farther than Frame 1's 0.625). */
    mat_translate(&mW, 0.0f, 0.0f, 2.0f);
    hr = IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &mW);
    if (FAILED(hr)) { log_fail_hr(P, "f2_world", hr); ok = 0; }

    hr = IDirect3DDevice7_BeginScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "f2_begin", hr); ok = 0; }

    /* Covers [36..60)x[24..40) in solid Blue (untextured). */
    hr = draw_xyz_quad(dev, -1.0f, 1.0f, -1.0f, 1.0f, 0.0f, 0xFF2060FFu);
    if (FAILED(hr)) { log_fail_hr(P, "f2_draw", hr); ok = 0; }

    hr = IDirect3DDevice7_EndScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "f2_end", hr); ok = 0; }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "f2_far_3d_pass", 48u, 32u, 0x002060FFu);
        ok &= expect_px(&lock, P, "f2_old_hud_clr", 30u, 22u, BG_F2_24);
        ok &= expect_px(&lock, P, "f2_old_bdg_clr", 10u, 10u, BG_F2_24);
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "f2_unlock", hr); ok = 0; }
    } else {
        ok = 0;
    }

    record_phase(P, ok);
    return ok;
}

/* =========================================================================
 * Phase 10: Real-Game Error Paths, Atomic Pre-Validation & Recovery
 * ========================================================================= */

static int phase_error_paths(IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "error_paths";
    D3DMATRIX ident, tmp;
    DDSURFACEDESC2 lock, lock2;
    XyzVert v[4];
    TlVert bad_tl[3];
    static WORD bad_idx[6] = { 0u, 1u, 2u, 0u, 2u, 99u };
    DWORD rs_val = 0u;
    int lighting_accepted = 0;
    HRESULT hr;
    int ok = 1;

    mat_identity(&ident);
    hr = reset_baseline_state(dev, BG_DARK);
    if (FAILED(hr)) { log_fail_hr(P, "reset", hr); ok = 0; }

    /* Center white triangle for atomic pre-validation test. */
    init_xyz(&v[0],  0.0f,  0.5f, 0.5f, 0xFFFFFFFFu);
    init_xyz(&v[1],  0.5f, -0.5f, 0.5f, 0xFFFFFFFFu);
    init_xyz(&v[2], -0.5f, -0.5f, 0.5f, 0xFFFFFFFFu);
    init_xyz(&v[3],  0.0f,  0.0f, 0.5f, 0xFFFFFFFFu);

    /* Out-of-scene rejections. */
    if (SUCCEEDED(IDirect3DDevice7_EndScene(dev))) {
        log_fail_msg(P, "end_outside_scene"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, v, 3u, 0u))) {
        log_fail_msg(P, "draw_outside_scene"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_DrawIndexedPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, v, 3u, bad_idx, 3u, 0u))) {
        log_fail_msg(P, "drawidx_outside_scene"); ok = 0;
    }

    /* Invalid Clear arguments. */
    if (SUCCEEDED(IDirect3DDevice7_Clear(dev, 0u, NULL, 0u, 0u, 1.0f, 0u))) {
        log_fail_msg(P, "clear_zero_flags"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_ZBUFFER, 0u, 1.5f, 0u))) {
        log_fail_msg(P, "clear_z_gt1"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_ZBUFFER, 0u, make_nan(), 0u))) {
        log_fail_msg(P, "clear_z_nan"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_Clear(dev, 1u, NULL, D3DCLEAR_TARGET, 0u, 1.0f, 0u))) {
        log_fail_msg(P, "clear_null_rects"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_Clear(dev, 0u, NULL, D3DCLEAR_STENCIL, 0u, 1.0f, 0u))) {
        log_fail_msg(P, "clear_stencil"); ok = 0;
    }

    /* Invalid Transform / Stage / Surface Lock rejections. */
    if (SUCCEEDED(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, NULL))) {
        log_fail_msg(P, "set_xform_null"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_WORLD, NULL))) {
        log_fail_msg(P, "get_xform_null"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_MultiplyTransform(dev, D3DTRANSFORMSTATE_WORLD, NULL))) {
        log_fail_msg(P, "mul_xform_null"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_SetTransform(dev, (D3DTRANSFORMSTATETYPE)0, &ident))) {
        log_fail_msg(P, "set_xform_state0"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_SetTransform(dev, (D3DTRANSFORMSTATETYPE)0x7FFF, &ident))) {
        log_fail_msg(P, "set_xform_bad_state"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_GetTransform(dev, (D3DTRANSFORMSTATETYPE)0x7FFF, &tmp))) {
        log_fail_msg(P, "get_xform_bad_state"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_MultiplyTransform(dev, (D3DTRANSFORMSTATETYPE)0x7FFF, &ident))) {
        log_fail_msg(P, "mul_xform_bad_state"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_SetTexture(dev, 8u, NULL))) {
        log_fail_msg(P, "set_tex_stage8"); ok = 0;
    }

    if (SUCCEEDED(IDirectDrawSurface7_Unlock(rt, NULL))) {
        log_fail_msg(P, "unlock_not_locked"); ok = 0;
    }
    zero_bytes(&lock, (DWORD)sizeof(lock));
    lock.dwSize = (DWORD)sizeof(lock);
    if (SUCCEEDED(IDirectDrawSurface7_Lock(
        rt, NULL, &lock, DDLOCK_READONLY | DDLOCK_WRITEONLY | DDLOCK_WAIT, NULL))) {
        log_fail_msg(P, "lock_ro_wo");
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
        ok = 0;
    }
    if (lock_rt_ro(rt, &lock, P)) {
        zero_bytes(&lock2, (DWORD)sizeof(lock2));
        lock2.dwSize = (DWORD)sizeof(lock2);
        if (SUCCEEDED(IDirectDrawSurface7_Lock(
            rt, NULL, &lock2, DDLOCK_READONLY | DDLOCK_WAIT, NULL))) {
            log_fail_msg(P, "double_lock");
            ok = 0;
        }
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
    } else {
        ok = 0;
    }

    /* In-scene rejections, atomic mid-batch failure, LIGHTING=TRUE probe, recovery. */
    hr = IDirect3DDevice7_BeginScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "BeginScene", hr); ok = 0; }

    if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
        log_fail_msg(P, "nested_begin"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, NULL, 3u, 0u))) {
        log_fail_msg(P, "draw_null_verts"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, v, 2u, 0u))) {
        log_fail_msg(P, "draw_count_2"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_DrawPrimitive(
        dev, (D3DPRIMITIVETYPE)99, D3DFVF_XYZ | D3DFVF_DIFFUSE, v, 3u, 0u))) {
        log_fail_msg(P, "draw_bad_primtype"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, 0u, v, 3u, 0u))) {
        log_fail_msg(P, "draw_fvf_zero"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_XYZRHW | D3DFVF_DIFFUSE, v, 3u, 0u))) {
        log_fail_msg(P, "draw_fvf_conflict"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_DrawIndexedPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, v, 4u, NULL, 3u, 0u))) {
        log_fail_msg(P, "drawidx_null_idx"); ok = 0;
    }

    /* Invalid XYZRHW coordinates (z > 1 and NaN) must fail cleanly. */
    init_tl(&bad_tl[0], 10.0f, 10.0f, 1.5f, 1.0f, 0xFFFFFFFFu, 0.0f, 0.0f);
    init_tl(&bad_tl[1], 30.0f, 10.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 0.0f, 0.0f);
    init_tl(&bad_tl[2], 20.0f, 30.0f, 0.5f, 1.0f, 0xFFFFFFFFu, 0.0f, 0.0f);
    if (SUCCEEDED(IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1,
        bad_tl, 3u, 0u))) {
        log_fail_msg(P, "tl_bad_z"); ok = 0;
    }
    bad_tl[0].z = 0.5f;
    bad_tl[0].x = make_nan();
    if (SUCCEEDED(IDirect3DDevice7_DrawPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1,
        bad_tl, 3u, 0u))) {
        log_fail_msg(P, "tl_nan_x"); ok = 0;
    }

    /* Mid-batch out-of-bounds index: MUST fail AND draw zero pixels of tri 0. */
    if (SUCCEEDED(IDirect3DDevice7_DrawIndexedPrimitive(
        dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, v, 4u, bad_idx, 6u, 0u))) {
        log_fail_msg(P, "oob_index_accepted"); ok = 0;
    }

    /* NaN XYZ vertex: must either fail cleanly or clip away with zero corruption. */
    {
        XyzVert nan_v[3];
        init_xyz(&nan_v[0], make_nan(), 0.0f, 0.5f, 0xFFFFFFFFu);
        init_xyz(&nan_v[1], 0.9f, -0.9f, 0.5f, 0xFFFFFFFFu);
        init_xyz(&nan_v[2], 0.4f, -0.9f, 0.5f, 0xFFFFFFFFu);
        (void)IDirect3DDevice7_DrawPrimitive(
            dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, nan_v, 3u, 0u);
    }

    /* LIGHTING=TRUE truthfulness: either SetRenderState fails without mutating
     * state, or XYZ draw fails / lights to black (never silently draws unlit red). */
    hr = IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, TRUE);
    if (FAILED(hr)) {
        if (FAILED(IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_LIGHTING, &rs_val)) ||
            rs_val != 0u) {
            log_fail_msg(P, "lighting_mutated_on_fail"); ok = 0;
        }
    } else {
        lighting_accepted = 1;
        if (FAILED(IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_LIGHTING, &rs_val)) ||
            rs_val == 0u) {
            log_fail_msg(P, "lighting_get_mismatch"); ok = 0;
        }
        /* Probe [66..84)x[12..24) with bright Red; must NOT draw unlit 0xFF0000. */
        (void)draw_xyz_quad(dev, 0.375f, 0.75f, 0.25f, 0.625f, 0.5f, 0xFFFF0000u);
        if (FAILED(IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, FALSE))) {
            log_fail_msg(P, "lighting_restore_false"); ok = 0;
        }
    }

    /* Recovery draw in the SAME scene after all rejected calls: Green [12..30)x[12..24). */
    hr = draw_xyz_quad(dev, -0.75f, -0.375f, 0.25f, 0.625f, 0.5f, 0xFF20E040u);
    if (FAILED(hr)) { log_fail_hr(P, "post_error_draw", hr); ok = 0; }

    hr = IDirect3DDevice7_EndScene(dev);
    if (FAILED(hr)) { log_fail_hr(P, "EndScene", hr); ok = 0; }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "atomic_no_partial", 48u, 32u, BG_DARK_24);
        ok &= expect_px(&lock, P, "nan_xyz_no_corrupt", 76u, 54u, BG_DARK_24);
        ok &= expect_px(&lock, P, "recovery_green",    21u, 18u, 0x0020E040u);
        if (lighting_accepted) {
            DWORD lp = sample_locked(&lock, 75u, 18u);
            if (lp == 0x00FF0000u) {
                log_fail_px(P, "lighting_silent_unlit", 75u, 18u, BG_DARK_24, lp);
                ok = 0;
            }
        }
        hr = IDirectDrawSurface7_Unlock(rt, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "rt_unlock", hr); ok = 0; }
    } else {
        ok = 0;
    }

    record_phase(P, ok);
    return ok;
}

/* =========================================================================
 * Phase 11: Clean COM Teardown & Second DirectDrawCreateEx Lifecycle
 * ========================================================================= */

static int phase_lifecycle(
    HWND hwnd,
    IDirectDraw7 **p_dd,
    IDirect3D7 **p_d3d,
    IDirectDrawSurface7 **p_rt,
    IDirectDrawSurface7 **p_tex,
    IDirect3DDevice7 **p_dev)
{
    static const char P[] = "lifecycle";
    IDirectDraw7 *dd2 = NULL;
    IDirect3D7 *d3d2 = NULL;
    IDirectDrawSurface7 *rt2 = NULL;
    IDirect3DDevice7 *dev2 = NULL;
    DDSURFACEDESC2 desc, lock;
    HRESULT hr;
    int ok = 1;

    if (*p_dev != NULL) {
        (void)IDirect3DDevice7_SetTexture(*p_dev, 0u, NULL);
        if (IDirect3DDevice7_Release(*p_dev) != 0u) {
            log_fail_msg(P, "rel_dev1_nonzero"); ok = 0;
        }
        *p_dev = NULL;
    }
    if (*p_tex != NULL) {
        if (IDirectDrawSurface7_Release(*p_tex) != 0u) {
            log_fail_msg(P, "rel_tex1_nonzero"); ok = 0;
        }
        *p_tex = NULL;
    }
    if (*p_rt != NULL) {
        if (IDirectDrawSurface7_Release(*p_rt) != 0u) {
            log_fail_msg(P, "rel_rt1_nonzero"); ok = 0;
        }
        *p_rt = NULL;
    }
    if (*p_d3d != NULL) {
        (void)IDirect3D7_Release(*p_d3d);
        *p_d3d = NULL;
    }
    if (*p_dd != NULL) {
        if (IDirectDraw7_Release(*p_dd) != 0u) {
            log_fail_msg(P, "rel_dd1_nonzero"); ok = 0;
        }
        *p_dd = NULL;
    }

    /* Fresh second instance via standard DirectDrawCreateEx. */
    hr = DirectDrawCreateEx(NULL, (void **)&dd2, &IID_IDirectDraw7, NULL);
    if (FAILED(hr) || dd2 == NULL) {
        log_fail_hr(P, "dd2_createex", hr);
        record_phase(P, 0);
        return 0;
    }
    hr = IDirectDraw7_SetCooperativeLevel(dd2, hwnd, DDSCL_NORMAL);
    if (FAILED(hr)) { log_fail_hr(P, "dd2_coop", hr); ok = 0; }

    hr = IDirectDraw7_QueryInterface(dd2, &IID_IDirect3D7, (void **)&d3d2);
    if (FAILED(hr) || d3d2 == NULL) {
        log_fail_hr(P, "dd2_qi_d3d7", hr);
        IDirectDraw7_Release(dd2);
        record_phase(P, 0);
        return 0;
    }

    zero_bytes(&desc, (DWORD)sizeof(desc));
    desc.dwSize = (DWORD)sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    desc.dwWidth = 64u;
    desc.dwHeight = 64u;
    desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE;
    hr = IDirectDraw7_CreateSurface(dd2, &desc, &rt2, NULL);
    if (FAILED(hr) || rt2 == NULL) {
        log_fail_hr(P, "dd2_create_rt", hr);
        IDirect3D7_Release(d3d2);
        IDirectDraw7_Release(dd2);
        record_phase(P, 0);
        return 0;
    }

    hr = IDirect3D7_CreateDevice(d3d2, &IID_IDirect3DHALDevice, rt2, &dev2);
    if (FAILED(hr) || dev2 == NULL) {
        log_fail_hr(P, "dd2_create_dev", hr);
        IDirectDrawSurface7_Release(rt2);
        IDirect3D7_Release(d3d2);
        IDirectDraw7_Release(dd2);
        record_phase(P, 0);
        return 0;
    }

    hr = IDirect3DDevice7_SetRenderState(dev2, D3DRENDERSTATE_LIGHTING, FALSE);
    if (FAILED(hr)) { log_fail_hr(P, "dd2_lighting", hr); ok = 0; }
    hr = IDirect3DDevice7_Clear(
        dev2, 0u, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF000000u, 1.0f, 0u);
    if (FAILED(hr)) { log_fail_hr(P, "dd2_clear", hr); ok = 0; }

    hr = IDirect3DDevice7_BeginScene(dev2);
    if (FAILED(hr)) { log_fail_hr(P, "dd2_begin", hr); ok = 0; }
    /* Center [-0.5,0.5]^2 on 64x64 => [16..48)x[16..48) in Cyan. */
    hr = draw_xyz_quad(dev2, -0.5f, 0.5f, -0.5f, 0.5f, 0.5f, 0xFF00E0E0u);
    if (FAILED(hr)) { log_fail_hr(P, "dd2_draw", hr); ok = 0; }
    hr = IDirect3DDevice7_EndScene(dev2);
    if (FAILED(hr)) { log_fail_hr(P, "dd2_end", hr); ok = 0; }

    zero_bytes(&lock, (DWORD)sizeof(lock));
    lock.dwSize = (DWORD)sizeof(lock);
    hr = IDirectDrawSurface7_Lock(rt2, NULL, &lock, DDLOCK_READONLY | DDLOCK_WAIT, NULL);
    if (FAILED(hr) || lock.lpSurface == NULL || lock.lPitch < (LONG)(64u * 4u)) {
        log_fail_hr(P, "dd2_lock", hr);
        ok = 0;
    } else {
        ok &= expect_px(&lock, P, "dd2_center", 32u, 32u, 0x0000E0E0u);
        ok &= expect_px(&lock, P, "dd2_corner",  4u,  4u, 0x00000000u);
        hr = IDirectDrawSurface7_Unlock(rt2, NULL);
        if (FAILED(hr)) { log_fail_hr(P, "dd2_unlock", hr); ok = 0; }
    }

    if (IDirect3DDevice7_Release(dev2) != 0u) {
        log_fail_msg(P, "rel_dev2_nonzero"); ok = 0;
    }
    if (IDirectDrawSurface7_Release(rt2) != 0u) {
        log_fail_msg(P, "rel_rt2_nonzero"); ok = 0;
    }
    (void)IDirect3D7_Release(d3d2);
    if (IDirectDraw7_Release(dd2) != 0u) {
        log_fail_msg(P, "rel_dd2_nonzero"); ok = 0;
    }

    record_phase(P, ok);
    return ok;
}

/* =========================================================================
 * Opt-in /compat Direct3D 7 Compatibility E2E Suite (independent of default)
 * ========================================================================= */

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
                if (ca != cb) break;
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

static DWORD float_to_dw(float f) {
    union { float fv; DWORD dv; } u;
    u.fv = f;
    return u.dv;
}

static int expect_px_tol(
    const DDSURFACEDESC2 *lock,
    const char *phase,
    const char *detail,
    DWORD x,
    DWORD y,
    DWORD exp_rgb,
    int tol)
{
    DWORD got = sample_locked(lock, x, y);
    int dr = (int)((got >> 16) & 255u) - (int)((exp_rgb >> 16) & 255u);
    int dg = (int)((got >> 8) & 255u) - (int)((exp_rgb >> 8) & 255u);
    int db = (int)(got & 255u) - (int)(exp_rgb & 255u);
    if (dr < -tol || dr > tol || dg < -tol || dg > tol || db < -tol || db > tol) {
        log_fail_px(phase, detail, x, y, exp_rgb, got);
        return 0;
    }
    return 1;
}

static HRESULT reset_compat_state(IDirect3DDevice7 *dev, DWORD clear_color) {
    D3DMATRIX ident;
    HRESULT hr = reset_baseline_state(dev, clear_color);
    mat_identity(&ident);
    (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_TEXTURE0, &ident);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZBIAS, 0u);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHATESTENABLE, FALSE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGENABLE, FALSE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGVERTEXMODE, D3DFOG_NONE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_RANGEFOGENABLE, FALSE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGSTART, float_to_dw(0.0f));
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGEND, float_to_dw(1.0f));
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGDENSITY, float_to_dw(1.0f));
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, 0xFFFFFFFFu);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CLIPPLANEENABLE, 0u);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_MODULATE);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG2, D3DTA_CURRENT);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ALPHAARG2, D3DTA_CURRENT);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_TEXCOORDINDEX, 0u);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ADDRESS, D3DTADDRESS_WRAP);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MAGFILTER, D3DTFG_POINT);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MINFILTER, D3DTFN_POINT);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MIPFILTER, D3DTFP_NONE);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MAXMIPLEVEL, 0u);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MIPMAPLODBIAS, float_to_dw(0.0f));
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    return hr;
}

static IDirectDrawSurface7 *make_compat_tex2x2(
    IDirectDraw7 *dd,
    DWORD c00,
    DWORD c10,
    DWORD c01,
    DWORD c11,
    int with_alpha)
{
    DDSURFACEDESC2 desc, lock;
    IDirectDrawSurface7 *tex = NULL;

    zero_bytes(&desc, (DWORD)sizeof(desc));
    desc.dwSize = (DWORD)sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    desc.dwWidth = 2u;
    desc.dwHeight = 2u;
    desc.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
    desc.ddpfPixelFormat.dwSize = (DWORD)sizeof(DDPIXELFORMAT);
    desc.ddpfPixelFormat.dwFlags = with_alpha ? (DWORD)(DDPF_RGB | DDPF_ALPHAPIXELS) : DDPF_RGB;
    desc.ddpfPixelFormat.dwRGBBitCount = 32u;
    desc.ddpfPixelFormat.dwRBitMask = 0x00FF0000u;
    desc.ddpfPixelFormat.dwGBitMask = 0x0000FF00u;
    desc.ddpfPixelFormat.dwBBitMask = 0x000000FFu;
    desc.ddpfPixelFormat.dwRGBAlphaBitMask = with_alpha ? 0xFF000000u : 0u;

    if (FAILED(IDirectDraw7_CreateSurface(dd, &desc, &tex, NULL)) || tex == NULL) {
        return NULL;
    }
    zero_bytes(&lock, (DWORD)sizeof(lock));
    lock.dwSize = (DWORD)sizeof(lock);
    if (FAILED(IDirectDrawSurface7_Lock(tex, NULL, &lock, DDLOCK_WAIT, NULL)) ||
        lock.lpSurface == NULL) {
        IDirectDrawSurface7_Release(tex);
        return NULL;
    }
    {
        DWORD *r0 = (DWORD *)lock.lpSurface;
        DWORD *r1 = (DWORD *)((BYTE *)r0 + (DWORD)lock.lPitch);
        r0[0] = c00; r0[1] = c10;
        r1[0] = c01; r1[1] = c11;
    }
    if (FAILED(IDirectDrawSurface7_Unlock(tex, NULL))) {
        IDirectDrawSurface7_Release(tex);
        return NULL;
    }
    return tex;
}

static int compat_fog(IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "compat_fog";
    D3DDEVICEDESC7 caps;
    DDSURFACEDESC2 lock;
    D3DMATRIX mV, mP;
    DWORD val = 0u;
    int ok = 1;

    if (FAILED(IDirect3DDevice7_GetCaps(dev, &caps)) ||
        (caps.dpcTriCaps.dwRasterCaps & (D3DPRASTERCAPS_FOGVERTEX | D3DPRASTERCAPS_FOGRANGE)) !=
            (D3DPRASTERCAPS_FOGVERTEX | D3DPRASTERCAPS_FOGRANGE) ||
        (caps.dpcTriCaps.dwRasterCaps & D3DPRASTERCAPS_FOGTABLE) != 0u ||
        (caps.dpcTriCaps.dwShadeCaps & (D3DPSHADECAPS_FOGGOURAUD | D3DPSHADECAPS_FOGFLAT)) !=
            (D3DPSHADECAPS_FOGGOURAUD | D3DPSHADECAPS_FOGFLAT)) {
        log_fail_msg(P, "caps");
        ok = 0;
    }

    /* Table fog must honestly fail; negative density must fail. */
    if (SUCCEEDED(IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGTABLEMODE, D3DFOG_LINEAR))) {
        log_fail_msg(P, "table_fog_accepted"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGDENSITY, float_to_dw(-0.5f)))) {
        log_fail_msg(P, "neg_density"); ok = 0;
    }
    if (FAILED(IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_FOGDENSITY, &val)) ||
        val != float_to_dw(1.0f)) {
        log_fail_msg(P, "default_density"); ok = 0;
    }

    /* 1. EXP fog (density=ln(2)=0.693147 at z=1 => f=0.5) & EXP2 fog (density=sqrt(ln2)=0.832555 => f=0.5). */
    if (FAILED(reset_compat_state(dev, BG_DARK))) ok = 0;
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGENABLE, TRUE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGCOLOR, 0x000000FFu);

    /* Left half: EXP at eye z=1.0 -> Red(255,0,0) blended 50% with Blue(0,0,255) = (128,0,127). */
    mat_translate(&mV, 0.0f, 0.0f, 1.0f);
    mat_persp_lh(&mP, 1.0f, 1.0f, 0.5f, 4.0f);
    (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &mV);
    (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &mP);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGVERTEXMODE, D3DFOG_EXP);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGDENSITY, float_to_dw(0.693147f));
    if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
        (void)draw_xyz_quad(dev, -0.9f, -0.1f, -0.5f, 0.5f, 0.0f, 0xFFFF0000u);
        /* Right half: EXP2 at eye z=1.0, density=0.832555 => f=0.5 -> Green blended 50% with Blue = (0,128,127). */
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGVERTEXMODE, D3DFOG_EXP2);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGDENSITY, float_to_dw(0.832555f));
        (void)draw_xyz_quad(dev, 0.1f, 0.9f, -0.5f, 0.5f, 0.0f, 0xFF00FF00u);
        (void)IDirect3DDevice7_EndScene(dev);
    } else {
        ok = 0;
    }
    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px_tol(&lock, P, "exp_fog",  24u, 32u, 0x0080007Fu, 3);
        ok &= expect_px_tol(&lock, P, "exp2_fog", 72u, 32u, 0x0000807Fu, 3);
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
    } else {
        ok = 0;
    }

    /* 2. Range fog vs Z fog: with VIEW = T(2,0,1), quad x in [-0.5,0.5] has eye.x in [1.5,2.5],
     * eye.z = 1.0, so |z| = 1.0 <= start(1.0) (f=1 -> pure Red) while Euclidean range >= 1.805 >= end(1.5)
     * (f=0 -> pure Blue) at all four vertices. */
    if (FAILED(reset_compat_state(dev, BG_DARK))) ok = 0;
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGENABLE, TRUE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGCOLOR, 0x000000FFu);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGVERTEXMODE, D3DFOG_LINEAR);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGSTART, float_to_dw(1.0f));
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGEND, float_to_dw(1.5f));
    mat_translate(&mV, 2.0f, 0.0f, 1.0f);
    mat_identity(&mP);
    mP._41 = -2.0f; /* Map eye x=2 back to NDC x=0 */
    mP._33 = 0.5f; mP._43 = 0.0f; /* z_eye=1 -> z_ndc=0.5 */
    (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &mV);
    (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &mP);
    if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_RANGEFOGENABLE, FALSE);
        (void)draw_xyz_quad(dev, -0.5f, 0.5f, 0.1f, 0.8f, 0.0f, 0xFFFF0000u); /* Top: |z|=1 -> Red */
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_RANGEFOGENABLE, TRUE);
        (void)draw_xyz_quad(dev, -0.5f, 0.5f, -0.8f, -0.1f, 0.0f, 0xFFFF0000u); /* Bottom: range>=1.8 -> Blue */
        (void)IDirect3DDevice7_EndScene(dev);
    } else {
        ok = 0;
    }
    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px_tol(&lock, P, "zfog_top",     48u, 18u, 0x00FF0000u, 2);
        ok &= expect_px_tol(&lock, P, "rangefog_bot", 48u, 46u, 0x000000FFu, 2);
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
    } else {
        ok = 0;
    }

    /* 3. D3DLVERTEX (XYZ|SPECULAR) fog when FOGVERTEXMODE=NONE + D3DSHADE_FLAT fog. */
    if (FAILED(reset_compat_state(dev, BG_DARK))) ok = 0;
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGENABLE, TRUE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGCOLOR, 0x0000FF00u);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_FOGVERTEXMODE, D3DFOG_NONE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
    {
        D3DLVERTEX tri[3];
        zero_bytes(tri, (DWORD)sizeof(tri));
        /* Provoking v0 has fog=0x80 (50% green fog over Red => ~0x807F00); v1,v2 have fog=0xFF. */
        tri[0].x = -0.8f; tri[0].y =  0.8f; tri[0].z = 0.5f; tri[0].color = 0xFFFF0000u; tri[0].specular = 0x80000000u;
        tri[1].x =  0.8f; tri[1].y =  0.8f; tri[1].z = 0.5f; tri[1].color = 0xFFFF0000u; tri[1].specular = 0xFF000000u;
        tri[2].x =  0.8f; tri[2].y = -0.8f; tri[2].z = 0.5f; tri[2].color = 0xFFFF0000u; tri[2].specular = 0xFF000000u;
        if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
            (void)IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_LVERTEX, tri, 3u, 0u);
            (void)IDirect3DDevice7_EndScene(dev);
        } else {
            ok = 0;
        }
    }
    if (lock_rt_ro(rt, &lock, P)) {
        /* Near v1/v2 corner (76, 36) must STILL have provoking v0's 50% fog under D3DSHADE_FLAT. */
        ok &= expect_px_tol(&lock, P, "flat_lvertex_fog", 76u, 36u, 0x00807F00u, 3);
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
    } else {
        ok = 0;
    }

    record_phase(P, ok);
    return ok;
}

static int compat_stage(IDirectDraw7 *dd, IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "compat_stage";
    IDirectDrawSurface7 *tex_xrgb = NULL;
    IDirectDrawSurface7 *tex_argb = NULL;
    DDSURFACEDESC2 lock;
    DWORD passes = 0u;
    int ok = 1;

    tex_xrgb = make_compat_tex2x2(dd, 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0x00FFFFFFu, 0);
    tex_argb = make_compat_tex2x2(dd, 0x80FFFFFFu, 0x80FFFFFFu, 0x80FFFFFFu, 0x80FFFFFFu, 1);
    if (!tex_xrgb || !tex_argb) {
        if (tex_xrgb) IDirectDrawSurface7_Release(tex_xrgb);
        if (tex_argb) IDirectDrawSurface7_Release(tex_argb);
        log_fail_msg(P, "create_tex");
        record_phase(P, 0);
        return 0;
    }

    if (FAILED(reset_compat_state(dev, 0xFF000000u))) ok = 0;
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);

    /* Negative truthfulness checks: texture complement & RGBA alpha discard must fail. */
    if (SUCCEEDED(IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG1,
                                                        D3DTA_TEXTURE | D3DTA_COMPLEMENT))) {
        log_fail_msg(P, "tex_comp_accepted"); ok = 0;
    }
    (void)IDirect3DDevice7_SetTexture(dev, 0u, tex_argb);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
    if (SUCCEEDED(IDirect3DDevice7_ValidateDevice(dev, &passes)) || passes != 0u) {
        log_fail_msg(P, "rgba_alpha_discard"); ok = 0;
    }

    /* 1. Untextured SELECTARG1(TFACTOR) & COMPLEMENT(DIFFUSE) & ALPHAREPLICATE(DIFFUSE). */
    if (FAILED(reset_compat_state(dev, 0xFF000000u))) ok = 0;
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, 0x804080C0u);
    if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
        /* Q1 [0..32)x[0..32): untextured SELECTARG1(TFACTOR) -> 0x4080C0. */
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG1, D3DTA_TFACTOR);
        (void)draw_tl_quad(dev, 0.0f, 32.0f, 0.0f, 32.0f, 0.5f, 0xFFFF0000u, 0, 1, 0, 1, 0);

        /* Q2 [32..64)x[0..32): COMPLEMENT(DIFFUSE=0xFF204060) -> 0xDFBF9F. */
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG1, D3DTA_DIFFUSE | D3DTA_COMPLEMENT);
        (void)draw_tl_quad(dev, 32.0f, 64.0f, 0.0f, 32.0f, 0.5f, 0xFF204060u, 0, 1, 0, 1, 0);

        /* Q3 [64..96)x[0..32): ALPHAREPLICATE(DIFFUSE=0x60FF0000) -> 0x606060. */
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG1, D3DTA_DIFFUSE | D3DTA_ALPHAREPLICATE);
        (void)draw_tl_quad(dev, 64.0f, 96.0f, 0.0f, 32.0f, 0.5f, 0x60FF0000u, 0, 1, 0, 1, 0);

        /* Q4 [0..32)x[32..64): Textured MODULATE(TEX=White, TFACTOR=0x804080C0) + ALPHA=SELECT(TFACTOR=0x80) over black -> 0x204060. */
        (void)IDirect3DDevice7_SetTexture(dev, 0u, tex_xrgb);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_MODULATE);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG2, D3DTA_TFACTOR);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
        (void)draw_tl_quad(dev, 0.0f, 32.0f, 32.0f, 64.0f, 0.5f, 0xFFFFFFFFu, 0.75f, 0.75f, 0.75f, 0.75f, 1);

        /* Q5 [32..64)x[32..64): Legacy TEXTUREMAPBLEND=DECAL ignores dark diffuse (0xFF202020) -> pure Red (0xFF0000). */
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_DECAL);
        (void)draw_tl_quad(dev, 32.0f, 64.0f, 32.0f, 64.0f, 0.5f, 0xFF202020u, 0.25f, 0.25f, 0.25f, 0.25f, 1);

        /* Q6 [64..96)x[32..64): RGBA tex (A=0x80) * TFACTOR alpha (0x80) = 0x40 (~25%) over black -> 0x404040. */
        (void)IDirect3DDevice7_SetTexture(dev, 0u, tex_argb);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_ALPHAARG2, D3DTA_TFACTOR);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
        (void)draw_tl_quad(dev, 64.0f, 96.0f, 32.0f, 64.0f, 0.5f, 0xFFFFFFFFu, 0.25f, 0.25f, 0.25f, 0.25f, 1);

        (void)IDirect3DDevice7_EndScene(dev);
    } else {
        ok = 0;
    }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "tfactor_select",   16u, 16u, 0x004080C0u);
        ok &= expect_px(&lock, P, "diff_complement",  48u, 16u, 0x00DFBF9Fu);
        ok &= expect_px(&lock, P, "diff_alpharep",    80u, 16u, 0x00606060u);
        ok &= expect_px_tol(&lock, P, "tex_tf_blend", 16u, 48u, 0x00204060u, 2);
        ok &= expect_px(&lock, P, "legacy_decal",     48u, 48u, 0x00FF0000u);
        ok &= expect_px_tol(&lock, P, "rgba_tf_mod",  80u, 48u, 0x00404040u, 2);
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
    } else {
        ok = 0;
    }

    (void)IDirect3DDevice7_SetTexture(dev, 0u, NULL);
    IDirectDrawSurface7_Release(tex_argb);
    IDirectDrawSurface7_Release(tex_xrgb);
    record_phase(P, ok);
    return ok;
}

static int compat_texgen(IDirectDraw7 *dd, IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "compat_texgen";
    IDirectDrawSurface7 *tex = NULL;
    DDSURFACEDESC2 lock;
    D3DMATRIX mT;
    int ok = 1;

    /* (0,0)=Red, (1,0)=Green, (0,1)=Blue, (1,1)=White. */
    tex = make_compat_tex2x2(dd, 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0x00FFFFFFu, 0);
    if (!tex) {
        log_fail_msg(P, "create_tex");
        record_phase(P, 0);
        return 0;
    }

    if (FAILED(reset_compat_state(dev, BG_DARK))) ok = 0;
    if (SUCCEEDED(IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_TEXTURETRANSFORMFLAGS,
                                                        D3DTTFF_COUNT3 | D3DTTFF_PROJECTED))) {
        log_fail_msg(P, "projected_accepted"); ok = 0;
    }

    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    (void)IDirect3DDevice7_SetTexture(dev, 0u, tex);
    (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_SELECTARG1);

    if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
        /* 1. Interleaved XYZ|DIFFUSE|TEX2: UV0=(0.25,0.25)[Red], UV1=(0.75,0.25)[Green]. */
        struct { float x, y, z; DWORD color; float u0, v0, u1, v1; } v2[4];
        static WORD idx[6] = { 0u, 1u, 2u, 0u, 2u, 3u };
        DWORD fvf2 = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX2;

        v2[0].x = -0.95f; v2[0].y =  0.9f; v2[0].z = 0.5f; v2[0].color = ~0u;
        v2[1].x = -0.55f; v2[1].y =  0.9f; v2[1].z = 0.5f; v2[1].color = ~0u;
        v2[2].x = -0.55f; v2[2].y =  0.1f; v2[2].z = 0.5f; v2[2].color = ~0u;
        v2[3].x = -0.95f; v2[3].y =  0.1f; v2[3].z = 0.5f; v2[3].color = ~0u;
        for (int i = 0; i < 4; ++i) {
            v2[i].u0 = 0.25f; v2[i].v0 = 0.25f;
            v2[i].u1 = 0.75f; v2[i].v1 = 0.25f;
        }
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_TEXCOORDINDEX, 0u);
        (void)IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, fvf2, v2, 4u, idx, 6u, 0u);

        for (int i = 0; i < 4; ++i) v2[i].x += 0.5f;
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_TEXCOORDINDEX, 1u);
        (void)IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, fvf2, v2, 4u, idx, 6u, 0u);

        /* 2. TEXTURE0 2D transform: shift UV0=(0.25,0.25) by (_31=0, _32=+0.5) -> (0.25,0.75)[Blue]. */
        for (int i = 0; i < 4; ++i) v2[i].x += 0.5f;
        mat_identity(&mT);
        mT._32 = 0.5f; /* 2D translation lives in row 3 in Direct3D 7 */
        (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_TEXTURE0, &mT);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_TEXCOORDINDEX, 0u);
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
        (void)IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, fvf2, v2, 4u, idx, 6u, 0u);

        /* 3. CAMERASPACENORMAL sphere-map: normal (0.5, -0.5, 0) * (0.5, -0.5) + (0.5, 0.5) = (0.75, 0.75)[White]. */
        {
            D3DVERTEX vn[4];
            zero_bytes(vn, (DWORD)sizeof(vn));
            vn[0].x = -0.95f; vn[0].y = -0.1f; vn[0].z = 0.5f;
            vn[1].x = -0.15f; vn[1].y = -0.1f; vn[1].z = 0.5f;
            vn[2].x = -0.15f; vn[2].y = -0.9f; vn[2].z = 0.5f;
            vn[3].x = -0.95f; vn[3].y = -0.9f; vn[3].z = 0.5f;
            for (int i = 0; i < 4; ++i) { vn[i].nx = 0.5f; vn[i].ny = -0.5f; vn[i].nz = 0.0f; }
            mat_identity(&mT);
            mT._11 = 0.5f; mT._22 = -0.5f; mT._41 = 0.5f; mT._42 = 0.5f;
            (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_TEXTURE0, &mT);
            (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACENORMAL);
            (void)IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_VERTEX, vn, 4u, idx, 6u, 0u);

            /* 4. CAMERASPACEPOSITION: pos=(0.5, 0.5, 0.5) * (0.5, 0.5) + (0.5, 0) = (0.75, 0.25)[Green]. */
            vn[0].x =  0.15f; vn[0].y = -0.1f; vn[0].z = 0.5f;
            vn[1].x =  0.95f; vn[1].y = -0.1f; vn[1].z = 0.5f;
            vn[2].x =  0.95f; vn[2].y = -0.9f; vn[2].z = 0.5f;
            vn[3].x =  0.15f; vn[3].y = -0.9f; vn[3].z = 0.5f;
            mat_identity(&mT);
            mT._11 = 0.0f; mT._22 = 0.0f; mT._31 = 1.5f; mT._32 = 0.5f; /* u=0.75, v=0.25 from z=0.5 */
            (void)IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_TEXTURE0, &mT);
            (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
            (void)IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_VERTEX, vn, 4u, idx, 6u, 0u);
        }

        (void)IDirect3DDevice7_EndScene(dev);
    } else {
        ok = 0;
    }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "uv_set0_red",   12u, 16u, 0x00FF0000u);
        ok &= expect_px(&lock, P, "uv_set1_green", 36u, 16u, 0x0000FF00u);
        ok &= expect_px(&lock, P, "tex0_xform_bl", 60u, 16u, 0x000000FFu);
        ok &= expect_px(&lock, P, "tci_normal_wh", 22u, 48u, 0x00FFFFFFu);
        ok &= expect_px(&lock, P, "tci_pos_green", 74u, 48u, 0x0000FF00u);
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
    } else {
        ok = 0;
    }

    (void)IDirect3DDevice7_SetTexture(dev, 0u, NULL);
    IDirectDrawSurface7_Release(tex);
    record_phase(P, ok);
    return ok;
}

static int compat_blend_zbias(IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "compat_blend_zbias";
    DDSURFACEDESC2 lock;
    DWORD passes = 0u;
    int ok = 1;

    if (FAILED(reset_compat_state(dev, 0xFF80C040u))) ok = 0;
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);

    /* ZBIAS > 16 must fail; (ZERO, ONE) with ALPHATEST must fail ValidateDevice. */
    if (SUCCEEDED(IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZBIAS, 17u))) {
        log_fail_msg(P, "zbias_17"); ok = 0;
    }
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_ZERO);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE);
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHATESTENABLE, TRUE);
    if (SUCCEEDED(IDirect3DDevice7_ValidateDevice(dev, &passes))) {
        log_fail_msg(P, "zero_one_alphatest"); ok = 0;
    }
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHATESTENABLE, FALSE);

    if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
        /* 1. Left [0..32): DESTCOLOR / ZERO multiplies 0x80C040 by 0x8080FF -> 0x406040. */
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_DESTCOLOR);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ZERO);
        (void)draw_tl_quad(dev, 0.0f, 32.0f, 0.0f, 64.0f, 0.5f, 0xFF8080FFu, 0, 1, 0, 1, 0);

        /* 2. Mid [32..64): (ZERO, ONE) depth-only prepass at z=0.3 preserves 0x80C040,
         *    then opaque Red at z=0.5 under LESS is occluded by that written z=0.3. */
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_ZERO);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE);
        (void)draw_tl_quad(dev, 32.0f, 64.0f, 0.0f, 64.0f, 0.3f, 0xFFFFFFFFu, 0, 1, 0, 1, 0);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
        (void)draw_tl_quad(dev, 32.0f, 64.0f, 0.0f, 64.0f, 0.5f, 0xFFFF0000u, 0, 1, 0, 1, 0);

        /* 3. Right [64..96): ZBIAS coplanar test at z=0.5 under D3DCMP_LESS:
         *    base Red, coplanar Green with ZBIAS=0 loses (top), coplanar Blue with ZBIAS=2 wins (bottom). */
        (void)draw_tl_quad(dev, 64.0f, 96.0f, 0.0f, 64.0f, 0.5f, 0xFFFF0000u, 0, 1, 0, 1, 0);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZBIAS, 0u);
        (void)draw_tl_quad(dev, 64.0f, 96.0f, 0.0f, 32.0f, 0.5f, 0xFF00FF00u, 0, 1, 0, 1, 0);
        (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZBIAS, 2u);
        (void)draw_tl_quad(dev, 64.0f, 96.0f, 32.0f, 64.0f, 0.5f, 0xFF0000FFu, 0, 1, 0, 1, 0);

        (void)IDirect3DDevice7_EndScene(dev);
    } else {
        ok = 0;
    }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px_tol(&lock, P, "destcolor_zero", 16u, 32u, 0x00406040u, 2);
        ok &= expect_px(&lock, P, "depth_only_keep",    48u, 32u, 0x0080C040u);
        ok &= expect_px(&lock, P, "zbias0_loses",       80u, 16u, 0x00FF0000u);
        ok &= expect_px(&lock, P, "zbias2_wins",        80u, 48u, 0x000000FFu);
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
    } else {
        ok = 0;
    }

    record_phase(P, ok);
    return ok;
}

static int compat_clip_sphere(IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "compat_clip_sphere";
    DDSURFACEDESC2 lock;
    float plane[4] = { 1.0f, 0.0f, 0.0f, 0.0f }; /* x >= 0 */
    float got_plane[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float bad_plane[4];
    D3DVECTOR centers[3];
    float radii[3] = { 0.25f, 0.5f, 0.25f };
    DWORD vis[3] = { 0u, 0u, 0u };
    int ok = 1;

    if (FAILED(reset_compat_state(dev, BG_DARK))) ok = 0;
    bad_plane[0] = make_nan(); bad_plane[1] = 0.0f; bad_plane[2] = 0.0f; bad_plane[3] = 0.0f;
    if (SUCCEEDED(IDirect3DDevice7_SetClipPlane(dev, 6u, plane)) ||
        SUCCEEDED(IDirect3DDevice7_SetClipPlane(dev, 0u, bad_plane))) {
        log_fail_msg(P, "bad_clip_plane"); ok = 0;
    }

    if (FAILED(IDirect3DDevice7_SetClipPlane(dev, 0u, plane)) ||
        FAILED(IDirect3DDevice7_GetClipPlane(dev, 0u, got_plane)) ||
        !float_near(got_plane[0], 1.0f, 1e-5f) ||
        FAILED(IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CLIPPLANEENABLE, 1u))) {
        log_fail_msg(P, "set_clip_plane"); ok = 0;
    }

    if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
        (void)draw_xyz_quad(dev, -0.8f, 0.8f, -0.8f, 0.8f, 0.5f, 0xFF20E080u);
        (void)IDirect3DDevice7_EndScene(dev);
    } else {
        ok = 0;
    }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "clipped_left_bg", 24u, 32u, BG_DARK_24);
        ok &= expect_px(&lock, P, "kept_right_quad", 72u, 32u, 0x0020E080u);
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
    } else {
        ok = 0;
    }

    /* Sphere 0 inside; Sphere 1 straddles x=0 (GEN0 union only); Sphere 2 outside right + GEN0. */
    centers[0].x =  0.5f; centers[0].y = 0.0f; centers[0].z = 0.5f;
    centers[1].x =  0.0f; centers[1].y = 0.0f; centers[1].z = 0.5f;
    centers[2].x = -2.0f; centers[2].y = 0.0f; centers[2].z = 0.5f;
    if (FAILED(IDirect3DDevice7_ComputeSphereVisibility(dev, centers, radii, 3u, 0u, vis)) ||
        vis[0] != 0u ||
        (vis[1] & D3DSTATUS_CLIPUNIONGEN0) == 0u ||
        (vis[1] & D3DSTATUS_CLIPINTERSECTIONGEN0) != 0u ||
        (vis[2] & (D3DSTATUS_CLIPUNIONLEFT | D3DSTATUS_CLIPINTERSECTIONLEFT |
                   D3DSTATUS_CLIPUNIONGEN0 | D3DSTATUS_CLIPINTERSECTIONGEN0)) !=
            (D3DSTATUS_CLIPUNIONLEFT | D3DSTATUS_CLIPINTERSECTIONLEFT |
             D3DSTATUS_CLIPUNIONGEN0 | D3DSTATUS_CLIPINTERSECTIONGEN0)) {
        log_fail_msg(P, "sphere_vis"); ok = 0;
    }

    record_phase(P, ok);
    return ok;
}

static int compat_stateblock_load(IDirectDraw7 *dd, IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "compat_stateblock";
    IDirectDrawSurface7 *tex_dst = NULL;
    IDirectDrawSurface7 *tex_src = NULL;
    DDSURFACEDESC2 lock;
    DWORD sb_all = 0u, sb_rec = 0u, val = 0u;
    int ok = 1;

    tex_dst = make_compat_tex2x2(dd, 0x00FF0000u, 0x00FF0000u, 0x00FF0000u, 0x00FF0000u, 0);
    tex_src = make_compat_tex2x2(dd, 0x0000FF00u, 0x000000FFu, 0x00FFFF00u, 0x0000FFFFu, 0);
    if (!tex_dst || !tex_src) {
        if (tex_dst) IDirectDrawSurface7_Release(tex_dst);
        if (tex_src) IDirectDrawSurface7_Release(tex_src);
        log_fail_msg(P, "create_tex");
        record_phase(P, 0);
        return 0;
    }

    if (FAILED(reset_compat_state(dev, BG_DARK))) ok = 0;
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);

    if (SUCCEEDED(IDirect3DDevice7_ApplyStateBlock(dev, 0u)) ||
        SUCCEEDED(IDirect3DDevice7_EndStateBlock(dev, &sb_rec))) {
        log_fail_msg(P, "invalid_sb_guard"); ok = 0;
    }

    /* Capture initial baseline in sb_all, then record a custom block setting tex_dst + SELECTARG1. */
    if (FAILED(IDirect3DDevice7_CreateStateBlock(dev, D3DSBT_ALL, &sb_all)) || sb_all == 0u) {
        log_fail_msg(P, "create_sb_all"); ok = 0;
    }
    if (FAILED(IDirect3DDevice7_BeginStateBlock(dev)) ||
        SUCCEEDED(IDirect3DDevice7_BeginStateBlock(dev)) ||
        FAILED(IDirect3DDevice7_SetTexture(dev, 0u, tex_dst)) ||
        FAILED(IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_SELECTARG1)) ||
        FAILED(IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, 0xFF112233u))) {
        log_fail_msg(P, "record_sb"); ok = 0;
    }
    /* Recording must not have modified live TEXTUREFACTOR. */
    if (FAILED(IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, &val)) ||
        val != 0xFFFFFFFFu ||
        FAILED(IDirect3DDevice7_EndStateBlock(dev, &sb_rec)) || sb_rec == 0u) {
        log_fail_msg(P, "end_sb"); ok = 0;
    }

    if (FAILED(IDirect3DDevice7_ApplyStateBlock(dev, sb_rec)) ||
        FAILED(IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, &val)) ||
        val != 0xFF112233u) {
        log_fail_msg(P, "apply_sb"); ok = 0;
    }

    /* Draw left half with Red tex_dst, then Load tex_src into tex_dst (auto-refreshes bound tex0) & draw right half. */
    if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
        (void)draw_tl_quad(dev, 0.0f, 48.0f, 0.0f, 64.0f, 0.5f, 0xFFFFFFFFu, 0.25f, 0.25f, 0.25f, 0.25f, 1);
        (void)IDirect3DDevice7_EndScene(dev);
    } else {
        ok = 0;
    }
    if (FAILED(IDirect3DDevice7_Load(dev, tex_dst, NULL, tex_src, NULL, 0u))) {
        log_fail_msg(P, "device_load"); ok = 0;
    }
    if (SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
        (void)draw_tl_quad(dev, 48.0f, 96.0f, 0.0f, 64.0f, 0.5f, 0xFFFFFFFFu, 0.25f, 0.25f, 0.25f, 0.25f, 1);
        (void)IDirect3DDevice7_EndScene(dev);
    } else {
        ok = 0;
    }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "sb_before_load", 24u, 32u, 0x00FF0000u);
        ok &= expect_px(&lock, P, "sb_after_load",  72u, 32u, 0x0000FF00u);
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
    } else {
        ok = 0;
    }

    /* Restore baseline via sb_all and clean up state blocks. */
    if (sb_all != 0u &&
        (FAILED(IDirect3DDevice7_ApplyStateBlock(dev, sb_all)) ||
         FAILED(IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, &val)) ||
         val != 0xFFFFFFFFu)) {
        log_fail_msg(P, "restore_sb_all"); ok = 0;
    }
    if (sb_rec != 0u && FAILED(IDirect3DDevice7_DeleteStateBlock(dev, sb_rec))) ok = 0;
    if (sb_all != 0u && FAILED(IDirect3DDevice7_DeleteStateBlock(dev, sb_all))) ok = 0;
    if (sb_rec != 0u && SUCCEEDED(IDirect3DDevice7_ApplyStateBlock(dev, sb_rec))) ok = 0;

    IDirectDrawSurface7_Release(tex_src);
    IDirectDrawSurface7_Release(tex_dst);
    record_phase(P, ok);
    return ok;
}

static int compat_mipmap(IDirectDraw7 *dd, IDirectDrawSurface7 *rt, IDirect3DDevice7 *dev) {
    static const char P[] = "compat_mipmap";
    DDSURFACEDESC2 desc, lock;
    IDirectDrawSurface7 *mip0 = NULL;
    IDirectDrawSurface7 *mip1 = NULL;
    DDSCAPS2 caps;
    DWORD val = 0u;
    HRESULT hr;
    int ok = 1;

    if (FAILED(reset_compat_state(dev, BG_DARK))) ok = 0;
    (void)IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);

    /* Validate D3D7 mipmap stage states regardless of DDRAW surface chain support. */
    if (FAILED(IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MIPFILTER, D3DTFP_POINT)) ||
        FAILED(IDirect3DDevice7_GetTextureStageState(dev, 0u, D3DTSS_MIPFILTER, &val)) ||
        val != (DWORD)D3DTFP_POINT ||
        SUCCEEDED(IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MIPFILTER, D3DTFP_LINEAR)) ||
        FAILED(IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MAXMIPLEVEL, 1u)) ||
        FAILED(IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MIPMAPLODBIAS, float_to_dw(1.0f))) ||
        FAILED(IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MAXMIPLEVEL, 0u)) ||
        FAILED(IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MIPMAPLODBIAS, float_to_dw(0.0f)))) {
        log_fail_msg(P, "mip_state_validation");
        ok = 0;
    }

    zero_bytes(&desc, (DWORD)sizeof(desc));
    desc.dwSize = (DWORD)sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_MIPMAPCOUNT;
    desc.dwWidth = 4u;
    desc.dwHeight = 4u;
    desc.dwMipMapCount = 2u;
    desc.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX | DDSCAPS_SYSTEMMEMORY;
    hr = IDirectDraw7_CreateSurface(dd, &desc, &mip0, NULL);
    if (hr == DDERR_NOMIPMAPHW) {
        /* Current DDRAW.DLL does not yet create DDSCAPS_MIPMAP chains; verify single-level
         * texture still draws cleanly under D3DTFP_POINT and report honest skip. */
        IDirectDrawSurface7 *single = make_compat_tex2x2(
            dd, 0x00FF0000u, 0x00FF0000u, 0x00FF0000u, 0x00FF0000u, 0);
        if (!single ||
            FAILED(IDirect3DDevice7_SetTexture(dev, 0u, single)) ||
            FAILED(IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_SELECTARG1)) ||
            FAILED(IDirect3DDevice7_BeginScene(dev)) ||
            FAILED(draw_tl_quad(dev, 0.0f, 32.0f, 0.0f, 32.0f, 0.5f, 0xFFFFFFFFu, 0, 1, 0, 1, 1)) ||
            FAILED(IDirect3DDevice7_EndScene(dev))) {
            ok = 0;
        } else if (lock_rt_ro(rt, &lock, P)) {
            ok &= expect_px(&lock, P, "single_level_mippoint", 16u, 16u, 0x00FF0000u);
            (void)IDirectDrawSurface7_Unlock(rt, NULL);
        } else {
            ok = 0;
        }
        (void)IDirect3DDevice7_SetTexture(dev, 0u, NULL);
        if (single) IDirectDrawSurface7_Release(single);
        if (ok) {
            ++g_phase_pass;
            log_str("[DXGAME] compat_mipmap skip ddraw_nomipmaphw\r\n");
        } else {
            ++g_phase_fail;
            log_fail_msg(P, "single_level_fallback");
        }
        return ok;
    }

    if (FAILED(hr) || mip0 == NULL) {
        log_fail_hr(P, "create_mip_chain", hr);
        record_phase(P, 0);
        return 0;
    }

    zero_bytes(&caps, (DWORD)sizeof(caps));
    caps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP;
    if (FAILED(IDirectDrawSurface7_GetAttachedSurface(mip0, &caps, &mip1)) || mip1 == NULL) {
        IDirectDrawSurface7_Release(mip0);
        log_fail_msg(P, "get_mip1");
        record_phase(P, 0);
        return 0;
    }

    /* Fill level 0 (4x4 Red) and level 1 (2x2 Green). */
    zero_bytes(&lock, (DWORD)sizeof(lock));
    lock.dwSize = (DWORD)sizeof(lock);
    if (SUCCEEDED(IDirectDrawSurface7_Lock(mip0, NULL, &lock, DDLOCK_WAIT, NULL))) {
        for (DWORD y = 0u; y < 4u; ++y) {
            DWORD *row = (DWORD *)((BYTE *)lock.lpSurface + y * (DWORD)lock.lPitch);
            for (DWORD x = 0u; x < 4u; ++x) row[x] = 0xFFFF0000u;
        }
        (void)IDirectDrawSurface7_Unlock(mip0, NULL);
    } else {
        ok = 0;
    }
    zero_bytes(&lock, (DWORD)sizeof(lock));
    lock.dwSize = (DWORD)sizeof(lock);
    if (SUCCEEDED(IDirectDrawSurface7_Lock(mip1, NULL, &lock, DDLOCK_WAIT, NULL))) {
        for (DWORD y = 0u; y < 2u; ++y) {
            DWORD *row = (DWORD *)((BYTE *)lock.lpSurface + y * (DWORD)lock.lPitch);
            for (DWORD x = 0u; x < 2u; ++x) row[x] = 0xFF00FF00u;
        }
        (void)IDirectDrawSurface7_Unlock(mip1, NULL);
    } else {
        ok = 0;
    }

    if (SUCCEEDED(IDirect3DDevice7_SetTexture(dev, 0u, mip0)) &&
        SUCCEEDED(IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_COLOROP, D3DTOP_SELECTARG1)) &&
        SUCCEEDED(IDirect3DDevice7_BeginScene(dev))) {
        /* Left: magnified 32x32 UV[0..1] -> level 0 Red. */
        (void)draw_tl_quad(dev, 0.0f, 32.0f, 0.0f, 32.0f, 0.5f, 0xFFFFFFFFu, 0, 1, 0, 1, 1);
        /* Mid: minified 8x8 UV[0..4] (2 texels/px) -> level 1 Green. */
        (void)draw_tl_quad(dev, 40.0f, 48.0f, 0.0f, 8.0f, 0.5f, 0xFFFFFFFFu, 0, 4, 0, 4, 1);
        /* Right: magnified 32x32 with MAXMIPLEVEL=1 -> forced level 1 Green. */
        (void)IDirect3DDevice7_SetTextureStageState(dev, 0u, D3DTSS_MAXMIPLEVEL, 1u);
        (void)draw_tl_quad(dev, 60.0f, 92.0f, 0.0f, 32.0f, 0.5f, 0xFFFFFFFFu, 0, 1, 0, 1, 1);
        (void)IDirect3DDevice7_EndScene(dev);
    } else {
        ok = 0;
    }

    if (lock_rt_ro(rt, &lock, P)) {
        ok &= expect_px(&lock, P, "mip0_red",     16u, 16u, 0x00FF0000u);
        ok &= expect_px(&lock, P, "mip1_green",   44u,  4u, 0x0000FF00u);
        ok &= expect_px(&lock, P, "maxmip_green", 76u, 16u, 0x0000FF00u);
        (void)IDirectDrawSurface7_Unlock(rt, NULL);
    } else {
        ok = 0;
    }

    (void)IDirect3DDevice7_SetTexture(dev, 0u, NULL);
    IDirectDrawSurface7_Release(mip1);
    IDirectDrawSurface7_Release(mip0);
    record_phase(P, ok);
    return ok;
}

static DWORD run_compat_suite(HWND hwnd) {
    IDirectDraw7 *dd = NULL;
    IDirect3D7 *d3d = NULL;
    IDirectDrawSurface7 *rt = NULL;
    IDirect3DDevice7 *dev = NULL;
    DDSURFACEDESC2 desc;

    log_str("[DXGAME] compat start\r\n");
    if (SUCCEEDED(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL)) && dd != NULL &&
        SUCCEEDED(IDirectDraw7_SetCooperativeLevel(dd, hwnd, DDSCL_NORMAL)) &&
        SUCCEEDED(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d)) && d3d != NULL) {
        zero_bytes(&desc, (DWORD)sizeof(desc));
        desc.dwSize = (DWORD)sizeof(desc);
        desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
        desc.dwWidth = RT_W;
        desc.dwHeight = RT_H;
        desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE;
        if (SUCCEEDED(IDirectDraw7_CreateSurface(dd, &desc, &rt, NULL)) && rt != NULL &&
            attach_d16(dd, d3d, rt) &&
            SUCCEEDED(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, rt, &dev)) && dev != NULL) {
            (void)compat_fog(rt, dev);
            (void)compat_stage(dd, rt, dev);
            (void)compat_texgen(dd, rt, dev);
            (void)compat_blend_zbias(rt, dev);
            (void)compat_clip_sphere(rt, dev);
            (void)compat_stateblock_load(dd, rt, dev);
            (void)compat_mipmap(dd, rt, dev);
            IDirect3DDevice7_Release(dev);
        } else {
            log_fail_msg("compat", "init_device");
            ++g_phase_fail;
        }
        if (rt != NULL) IDirectDrawSurface7_Release(rt);
        IDirect3D7_Release(d3d);
        IDirectDraw7_Release(dd);
    } else {
        log_fail_msg("compat", "init_ddraw");
        ++g_phase_fail;
    }

    log_str("[DXGAME] compat_summary pass=");
    log_u32(g_phase_pass);
    log_str(" fail=");
    log_u32(g_phase_fail);
    log_str("\r\n");

    if (g_phase_fail == 0u && g_phase_pass == 7u) {
        log_str("[DXGAME] compat PASS\r\n");
        return 0u;
    }
    log_str("[DXGAME] compat FAIL\r\n");
    return 1u;
}

/* =========================================================================
 * No-CRT Entry Point
 * ========================================================================= */

void WINAPI WinMainCRTStartup(void) {
    HWND hwnd;
    IDirectDraw7 *dd = NULL;
    IDirect3D7 *d3d = NULL;
    IDirectDrawSurface7 *rt = NULL;
    IDirectDrawSurface7 *tex = NULL;
    IDirect3DDevice7 *dev = NULL;

    g_data_anchor ^= 1u;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    g_emit_com1 = is_win9x();

    if (has_flag("compat")) {
        DWORD code;
        hwnd = CreateWindowA(
            "STATIC", "DXGAME", WS_POPUP, 0, 0, (int)RT_W, (int)RT_H,
            NULL, NULL, GetModuleHandleA(NULL), NULL);
        if (hwnd == NULL) {
            log_fail_msg("compat", "CreateWindowA");
            log_str("[DXGAME] compat FAIL\r\n");
            ExitProcess(1u);
        }
        code = run_compat_suite(hwnd);
        DestroyWindow(hwnd);
        ExitProcess(code);
    }

    log_str("[DXGAME] start\r\n");

    hwnd = CreateWindowA(
        "STATIC", "DXGAME", WS_POPUP, 0, 0, (int)RT_W, (int)RT_H,
        NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (hwnd == NULL) {
        log_fail_msg("init", "CreateWindowA");
        ++g_phase_fail;
    } else {
        if (!probe_legacy_surfaces(hwnd)) ++g_phase_fail;
        (void)phase_bootstrap(hwnd, &dd, &d3d);
        if (dd != NULL && d3d != NULL) {
            (void)phase_enum_dev(dd, d3d, &rt, &dev);
            if (rt != NULL && dev != NULL) {
                if (!probe_material(dev, rt)) ++g_phase_fail;
                (void)phase_xyzrhw(dd, rt, dev, &tex);
                (void)phase_xform_state(rt, dev);
                (void)phase_wvp_persp(rt, dev);
                (void)phase_viewport(rt, dev);
                (void)phase_clipping(rt, dev);
                (void)phase_indexed_prim(rt, dev);
                (void)phase_game_loop(rt, dev, tex);
                (void)phase_error_paths(rt, dev);
            } else {
                log_fail_msg("suite", "device_unavailable");
                ++g_phase_fail;
            }
            (void)phase_lifecycle(hwnd, &dd, &d3d, &rt, &tex, &dev);
        } else {
            log_fail_msg("suite", "ddraw_unavailable");
            ++g_phase_fail;
        }
        DestroyWindow(hwnd);
    }

    log_str("[DXGAME] summary pass=");
    log_u32(g_phase_pass);
    log_str(" fail=");
    log_u32(g_phase_fail);
    log_str("\r\n");

    if (g_phase_fail == 0u && g_phase_pass == 11u) {
        log_str("[DXGAME] PASS\r\n");
        ExitProcess(0u);
    }
    log_str("[DXGAME] FAIL\r\n");
    ExitProcess(1u);
}
