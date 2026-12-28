/*
 * G9XD3D.DLL - Original Glass9x Win32 i486 Direct3D 7 fixed-function
 * transform, clipping, viewport, and TL rasterization frontend backed by
 * G9XGPU.DLL.
 *
 * Exposes a real IDirect3DDevice7 COM vtable (49 stdcall slots matching the
 * Direct3D 7 ABI). Supports unlit untransformed XYZ FVFs (including normal
 * attributes and D3DLVERTEX/D3DVERTEX), pre-transformed XYZRHW FVFs,
 * interleaved and strided indexed/non-indexed triangle draws, World/View/
 * Projection transforms (Set/Get/Multiply), arbitrary viewports and depth
 * ranges, exact D3D7 homogeneous 6-plane frustum clipping, sub-viewport 2D
 * clipping/clearing, 16-bit Z buffering, alpha blending, and single-stage
 * material, directional, point and spot lighting, point and linear textures, and vertex fog.
 * Unsupported features (including
 * lines/points, multi-texturing, stencil, table fog, and vertex buffers) fail
 * honestly with explicit Direct3D/DirectDraw HRESULTs.
 */
#include "g9xd3d.h"
#include "g9xd3d_pipe.h"
#include "../g9xgpu.h"
#include "../rgb565.h"
#include "../sampling.h"

#define G9D3D_TEX_MAX_PITCH 65536u
#define G9D3D_MAX_STAGES    8u
#define G9D3D_MAX_PRIMS     65535u

enum {
    G9D3D_COLOR_OPAQUE      = 0u,
    G9D3D_COLOR_FULL_ARGB   = 1u,
    G9D3D_COLOR_WHITE_ALPHA = 2u
};

enum {
    G9D3D_TEXFMT_NONE     = 0u,
    G9D3D_TEXFMT_A8R8G8B8 = 1u,
    G9D3D_TEXFMT_X8R8G8B8 = 2u,
    G9D3D_TEXFMT_A8B8G8R8 = 3u,
    G9D3D_TEXFMT_X8B8G8R8 = 4u,
    G9D3D_TEXFMT_RGB565 = 5u
};

typedef struct G9D3DTlVert {
    float sx;
    float sy;
    float sz;
    float rhw, fog;
    DWORD color;
    float tu;
    float tv;
} G9D3DTlVert;

typedef struct G9D3DXyzVert {
    float x;
    float y;
    float z;
    DWORD color;
    float tu;
    float tv;
} G9D3DXyzVert;

typedef struct G9D3DVertexSource {
    const BYTE *interleaved;
    const D3DDRAWPRIMITIVESTRIDEDDATA *strided;
} G9D3DVertexSource;

typedef struct G9D3DDrawState {
    unsigned g9_flags;
    DWORD color_mode;
    DWORD z_never;
} G9D3DDrawState;

/* Compile-time ABI layout checks against <d3dtypes.h>, <ddraw.h>, and <g9xgpu.h>. */
typedef char g9d3d_chk_tlvertex_size[(sizeof(D3DTLVERTEX) == 32u) ? 1 : -1];
typedef char g9d3d_chk_tl_color_off[(__builtin_offsetof(D3DTLVERTEX, color) == 16u) ? 1 : -1];
typedef char g9d3d_chk_tl_spec_off[(__builtin_offsetof(D3DTLVERTEX, specular) == 20u) ? 1 : -1];
typedef char g9d3d_chk_tl_tu_off[(__builtin_offsetof(D3DTLVERTEX, tu) == 24u) ? 1 : -1];
typedef char g9d3d_chk_tl_tv_off[(__builtin_offsetof(D3DTLVERTEX, tv) == 28u) ? 1 : -1];
typedef char g9d3d_chk_vertex_size[(sizeof(D3DVERTEX) == 32u) ? 1 : -1];
typedef char g9d3d_chk_v_nx_off[(__builtin_offsetof(D3DVERTEX, nx) == 12u) ? 1 : -1];
typedef char g9d3d_chk_v_tu_off[(__builtin_offsetof(D3DVERTEX, tu) == 24u) ? 1 : -1];
typedef char g9d3d_chk_v_tv_off[(__builtin_offsetof(D3DVERTEX, tv) == 28u) ? 1 : -1];
typedef char g9d3d_chk_lvertex_size[(sizeof(D3DLVERTEX) == 32u) ? 1 : -1];
typedef char g9d3d_chk_lv_res_off[(__builtin_offsetof(D3DLVERTEX, dwReserved) == 12u) ? 1 : -1];
typedef char g9d3d_chk_lv_color_off[(__builtin_offsetof(D3DLVERTEX, color) == 16u) ? 1 : -1];
typedef char g9d3d_chk_lv_tu_off[(__builtin_offsetof(D3DLVERTEX, tu) == 24u) ? 1 : -1];
typedef char g9d3d_chk_matrix_size[(sizeof(D3DMATRIX) == 64u) ? 1 : -1];
typedef char g9d3d_chk_viewport7_size[(sizeof(D3DVIEWPORT7) == 24u) ? 1 : -1];
typedef char g9d3d_chk_g9vertex_size[(sizeof(G9Vertex) == 16u) ? 1 : -1];
typedef char g9d3d_chk_g9vertexex_size[(sizeof(G9VertexEx) == 24u) ? 1 : -1];
typedef char g9d3d_chk_ddpf_size[(sizeof(DDPIXELFORMAT) == 32u) ? 1 : -1];
#if defined(__i386__)
typedef char g9d3d_chk_ddsd2_size[(sizeof(DDSURFACEDESC2) == 124u) ? 1 : -1];
typedef char g9d3d_chk_vtbl_slots[(sizeof(IDirect3DDevice7Vtbl) == 49u * sizeof(void *)) ? 1 : -1];
#endif

typedef struct G9D3DDevice7 {
    IDirect3DDevice7 iface;
    volatile LONG refcount;
    DWORD active;
    DWORD in_scene;
    DWORD width;
    DWORD height;
    D3DVIEWPORT7 viewport;
    D3DMATRIX mat_world;
    D3DMATRIX mat_view;
    D3DMATRIX mat_proj;
    D3DMATRIX mat_wvp;
    DWORD wvp_dirty;
    DWORD cull_mode;
    DWORD shade_mode;
    DWORD fill_mode;
    DWORD z_enable;
    DWORD z_write_enable;
    DWORD z_func;
    DWORD alpha_blend_enable;
    DWORD alpha_test, alpha_ref, alpha_func;
    DWORD src_blend;
    DWORD dest_blend;
    DWORD clipping;
    DWORD lighting, ambient, normalize, color_vertex;
    DWORD diffuse_source, ambient_source, emissive_source;
    D3DMATERIAL7 material;
    D3DLIGHT7 lights[G9D3D_LIGHTS];
    DWORD defined, enabled;
    double to_light[G9D3D_LIGHTS][3];
    double spot_inner[G9D3D_LIGHTS], spot_outer[G9D3D_LIGHTS];
    IDirectDrawSurface7 *tex0;
    DWORD tex0_w;
    DWORD tex0_h;
    DWORD tex0_has_alpha;
    DWORD tss_colorop;
    DWORD tss_colorarg1;
    DWORD tss_colorarg2;
    DWORD tss_alphaop;
    DWORD tss_alphaarg1;
    DWORD tss_alphaarg2;
    DWORD tss_address_u;
    DWORD tss_address_v;
    DWORD perspective, fog_enable, fog_color, fog_mode;
    float fog_start, fog_end;
    DWORD tss_magfilter;
    DWORD tss_minfilter;
    DWORD tss_mipfilter;
} G9D3DDevice7;

/* Non-zero initialized writable global guarantees a non-zero PE32 BaseOfData. */
static volatile DWORD g_data_anchor = 0x37443347u;

/* Scratch buffers in .bss so uploads and clipping never probe stack > 4 KiB. */
static unsigned g_tex_upload[G9D3D_MAX_TEX_DIM * G9D3D_MAX_TEX_DIM];
static G9D3DClipVert g_clip_a[G9D3D_CLIP_MAX_VERTS];
static G9D3DClipVert g_clip_b[G9D3D_CLIP_MAX_VERTS];
static G9D3DScreenVert g_scr_a[G9D3D_SCR_MAX_VERTS];
static G9D3DScreenVert g_scr_b[G9D3D_SCR_MAX_VERTS];

static const GUID g_iid_iunknown = G9D3D_IID_IUNKNOWN_INIT;
static const GUID g_iid_idirect3ddevice7 = G9D3D_IID_IDIRECT3DDEVICE7_INIT;
/* Original Glass9x D3D7 device identifier reported by GetCaps. */
static const GUID g_clsid_g9d3d7 = {
    0x47394433u, 0x4437u, 0x4739u,
    { 0x98u, 0x01u, 0x47u, 0x39u, 0x44u, 0x33u, 0x44u, 0x37u }
};

static G9D3DDevice7 g_device;
static const IDirect3DDevice7Vtbl g_device_vtbl;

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

/*
 * Exact i486 atomic add returning the new value. Avoids the Windows 95
 * InterlockedIncrement/InterlockedDecrement quirk where only the sign of
 * the return value is guaranteed.
 */
static ULONG atomic_add_u32(volatile LONG *ptr, LONG delta) {
#if defined(__i386__)
    LONG old_val = delta;
    __asm__ __volatile__(
        "lock xaddl %0, %1"
        : "+r"(old_val), "+m"(*ptr)
        :
        : "memory", "cc"
    );
    return (ULONG)(old_val + delta);
#else
    return (ULONG)__sync_add_and_fetch(ptr, delta);
#endif
}

static G9D3DDevice7 *device_from_iface(IDirect3DDevice7 *iface) {
    if (iface != &g_device.iface || g_device.active == 0u || g_device.refcount <= 0) {
        return NULL;
    }
    return &g_device;
}

#include "g9xd3d_lighting.h"

static int is_full_viewport(const G9D3DDevice7 *dev) {
    return (dev->viewport.dwX == 0u &&
            dev->viewport.dwY == 0u &&
            dev->viewport.dwWidth == dev->width &&
            dev->viewport.dwHeight == dev->height) ? 1 : 0;
}

static int ensure_wvp(G9D3DDevice7 *dev) {
    D3DMATRIX wv;
    if (dev->wvp_dirty == 0u) {
        return g9d3d_mat_is_finite(&dev->mat_wvp);
    }
    if (!g9d3d_mat_mul(&wv, &dev->mat_world, &dev->mat_view)) {
        return 0;
    }
    if (!g9d3d_mat_mul(&dev->mat_wvp, &wv, &dev->mat_proj)) {
        return 0;
    }
    dev->wvp_dirty = 0u;
    return 1;
}

static void read_tl_vertex(
    const G9D3DVertexSource *src,
    DWORD index,
    const G9D3DFvfLayout *layout,
    G9D3DTlVert *out)
{
    const BYTE *p = src->interleaved + index * layout->stride;
    float pos[4];
    float uv[2];
    DWORD color = 0xFFFFFFFFu;

    copy_bytes(pos, p, 16u);
    out->sx = pos[0];
    out->sy = pos[1];
    out->sz = pos[2];
    out->rhw = pos[3];
    out->fog = layout->has_specular ? p[layout->specular_off+3] / 255.0f : 1.0f;

    if (layout->has_diffuse != 0u) {
        copy_bytes(&color, p + layout->diffuse_off, 4u);
    }
    out->color = color;

    if (layout->has_uv != 0u) {
        copy_bytes(uv, p + layout->uv_off, 8u);
        out->tu = uv[0];
        out->tv = uv[1];
    } else {
        out->tu = 0.0f;
        out->tv = 0.0f;
    }
}

static int read_xyz_vertex(
    const G9D3DLighting *lit,
    const G9D3DVertexSource *src,
    DWORD index,
    const G9D3DFvfLayout *layout,
    G9D3DXyzVert *out)
{
    float pos[3];
    float uv[2];
    DWORD color = 0xFFFFFFFFu;

    if (src->strided != NULL) {
        const D3DDRAWPRIMITIVESTRIDEDDATA *sd = src->strided;
        const BYTE *pos_ptr = (const BYTE *)sd->position.lpvData +
                              index * sd->position.dwStride;
        copy_bytes(pos, pos_ptr, 12u);
        if (layout->has_diffuse != 0u) {
            const BYTE *col_ptr = (const BYTE *)sd->diffuse.lpvData +
                                  index * sd->diffuse.dwStride;
            copy_bytes(&color, col_ptr, 4u);
        }
        if (layout->has_uv != 0u) {
            const BYTE *uv_ptr = (const BYTE *)sd->textureCoords[0].lpvData +
                                 index * sd->textureCoords[0].dwStride;
            copy_bytes(uv, uv_ptr, 8u);
            out->tu = uv[0];
            out->tv = uv[1];
        } else {
            out->tu = 0.0f;
            out->tv = 0.0f;
        }
    } else {
        const BYTE *p = src->interleaved + index * layout->stride;
        copy_bytes(pos, p, 12u);
        if (layout->has_diffuse != 0u) {
            copy_bytes(&color, p + layout->diffuse_off, 4u);
        }
        if (layout->has_uv != 0u) {
            copy_bytes(uv, p + layout->uv_off, 8u);
            out->tu = uv[0];
            out->tv = uv[1];
        } else {
            out->tu = 0.0f;
            out->tv = 0.0f;
        }
    }

    out->x = pos[0];
    out->y = pos[1];
    out->z = pos[2];
    out->color = color;
    if (!lit) return 1;
    const BYTE *normal = src->strided
        ? (const BYTE *)src->strided->normal.lpvData + index * src->strided->normal.dwStride
        : src->interleaved + index * layout->stride + layout->normal_off;
    return shade_xyz(lit, normal, layout->has_diffuse != 0u, out);
}

static int validate_uv_pair(float tu, float tv) {
    if (!g9d3d_float_is_finite(tu) || !g9d3d_float_is_finite(tv)) {
        return 0;
    }
    if (tu < -G9D3D_UV_LIMIT || tu > G9D3D_UV_LIMIT ||
        tv < -G9D3D_UV_LIMIT || tv > G9D3D_UV_LIMIT) {
        return 0;
    }
    return 1;
}

static int validate_tl_vertex(const G9D3DTlVert *v, DWORD check_uv) {
    if (!g9d3d_float_is_finite(v->sx) || !g9d3d_float_is_finite(v->sy) ||
        !g9d3d_float_is_finite(v->sz) || !g9d3d_float_is_finite(v->rhw)) {
        return 0;
    }
    if (v->sx < -G9D3D_COORD_LIMIT || v->sx > G9D3D_COORD_LIMIT) {
        return 0;
    }
    if (v->sy < -G9D3D_COORD_LIMIT || v->sy > G9D3D_COORD_LIMIT) {
        return 0;
    }
    if (v->sz < 0.0f || v->sz > 1.0f) {
        return 0;
    }
    if (!(v->rhw > 0.0f)) {
        return 0;
    }
    if (check_uv != 0u && !validate_uv_pair(v->tu, v->tv)) {
        return 0;
    }
    return 1;
}

static int validate_xyz_vertex(
    const D3DMATRIX *wvp,
    const G9D3DXyzVert *v,
    DWORD check_uv)
{
    float clip[4];
    if (!g9d3d_float_is_finite(v->x) ||
        !g9d3d_float_is_finite(v->y) ||
        !g9d3d_float_is_finite(v->z)) {
        return 0;
    }
    g9d3d_mat_transform_xyz(wvp, v->x, v->y, v->z, clip);
    if (!g9d3d_float_is_finite(clip[0]) || !g9d3d_float_is_finite(clip[1]) ||
        !g9d3d_float_is_finite(clip[2]) || !g9d3d_float_is_finite(clip[3])) {
        return 0;
    }
    if (check_uv != 0u && !validate_uv_pair(v->tu, v->tv)) {
        return 0;
    }
    return 1;
}

static unsigned opaque_argb(D3DCOLOR c) {
    return 0xFF000000u | ((unsigned)c & 0x00FFFFFFu);
}

static unsigned format_vertex_argb(D3DCOLOR c, DWORD color_mode) {
    if (color_mode == G9D3D_COLOR_FULL_ARGB) {
        return (unsigned)c;
    }
    if (color_mode == G9D3D_COLOR_WHITE_ALPHA) {
        return ((unsigned)c & 0xFF000000u) | 0x00FFFFFFu;
    }
    return opaque_argb(c);
}

static int ta_is_diffuse(DWORD arg) {
    return (arg == D3DTA_DIFFUSE || arg == D3DTA_CURRENT);
}

static int ta_is_texture(DWORD arg) {
    return (arg == D3DTA_TEXTURE);
}

static HRESULT validate_tex_arg(DWORD arg) {
    DWORD sel = arg & (DWORD)D3DTA_SELECTMASK;
    DWORD mods = arg & ~(DWORD)D3DTA_SELECTMASK;

    if ((mods & ~(DWORD)(D3DTA_COMPLEMENT | D3DTA_ALPHAREPLICATE)) != 0u ||
        sel > (DWORD)D3DTA_SPECULAR) {
        return DDERR_INVALIDPARAMS;
    }
    if (mods != 0u || sel == (DWORD)D3DTA_TFACTOR || sel == (DWORD)D3DTA_SPECULAR) {
        return DDERR_UNSUPPORTED;
    }
    return D3D_OK;
}

static HRESULT validate_tex_op(DWORD op) {
    if (op == (DWORD)D3DTOP_DISABLE || op == (DWORD)D3DTOP_SELECTARG1 ||
        op == (DWORD)D3DTOP_SELECTARG2 || op == (DWORD)D3DTOP_MODULATE) {
        return D3D_OK;
    }
    if (op >= (DWORD)D3DTOP_DISABLE && op <= (DWORD)D3DTOP_DOTPRODUCT3) {
        return DDERR_UNSUPPORTED;
    }
    return DDERR_INVALIDPARAMS;
}

static HRESULT validate_tex_address(DWORD addr) {
    if (addr == (DWORD)D3DTADDRESS_WRAP || addr == (DWORD)D3DTADDRESS_CLAMP) {
        return D3D_OK;
    }
    if (addr == (DWORD)D3DTADDRESS_MIRROR || addr == (DWORD)D3DTADDRESS_BORDER) {
        return DDERR_UNSUPPORTED;
    }
    return DDERR_INVALIDPARAMS;
}

static DWORD classify_tex_pixel_format(const DDPIXELFORMAT *pf) {
    DWORD flags;
    DWORD has_alpha;

    if (pf->dwSize != 0u && pf->dwSize != (DWORD)sizeof(DDPIXELFORMAT)) {
        return G9D3D_TEXFMT_NONE;
    }
    if (g9_is565(pf)) return G9D3D_TEXFMT_RGB565;
    flags = pf->dwFlags;
    if ((flags & DDPF_RGB) == 0u ||
        (flags & ~(DWORD)(DDPF_RGB | DDPF_ALPHAPIXELS)) != 0u ||
        pf->dwRGBBitCount != 32u) {
        return G9D3D_TEXFMT_NONE;
    }
    has_alpha = ((flags & DDPF_ALPHAPIXELS) != 0u) ? 1u : 0u;

    if (pf->dwRBitMask == 0x00FF0000u &&
        pf->dwGBitMask == 0x0000FF00u &&
        pf->dwBBitMask == 0x000000FFu) {
        if (has_alpha != 0u) {
            return (pf->dwRGBAlphaBitMask == 0xFF000000u)
                ? G9D3D_TEXFMT_A8R8G8B8 : G9D3D_TEXFMT_NONE;
        }
        return G9D3D_TEXFMT_X8R8G8B8;
    }

    if (pf->dwRBitMask == 0x000000FFu &&
        pf->dwGBitMask == 0x0000FF00u &&
        pf->dwBBitMask == 0x00FF0000u) {
        if (has_alpha != 0u) {
            return (pf->dwRGBAlphaBitMask == 0xFF000000u)
                ? G9D3D_TEXFMT_A8B8G8R8 : G9D3D_TEXFMT_NONE;
        }
        return G9D3D_TEXFMT_X8B8G8R8;
    }

    return G9D3D_TEXFMT_NONE;
}

static HRESULT resolve_draw_state(const G9D3DDevice7 *dev, G9D3DDrawState *out) {
    enum {
        C_DIFFUSE  = 0u,
        C_TEXTURE  = 1u,
        C_MODULATE = 2u
    };
    enum {
        A_DIFFUSE  = 0u,
        A_TEXTURE  = 1u,
        A_MODULATE = 2u
    };
    unsigned flags = 0u;
    DWORD color_mode = G9D3D_COLOR_OPAQUE;
    DWORD z_never = 0u;
    DWORD blend_active = 0u;
    DWORD c_mode = C_DIFFUSE;
    DWORD a_mode = A_DIFFUSE;

    if (dev->z_enable == D3DZB_TRUE) {
        if (dev->z_func == (DWORD)D3DCMP_NEVER) {
            z_never = 1u;
        } else {
            if (dev->z_func != (DWORD)D3DCMP_ALWAYS)
                flags |= G9_ZCOMPARE(dev->z_func - (DWORD)D3DCMP_NEVER);
            /* D3DCMP_ALWAYS omits G9_ZTEST so every pixel passes. */
            if (dev->z_write_enable != 0u) {
                flags |= G9_ZWRITE;
            }
        }
    }

    if (dev->alpha_blend_enable != 0u) {
        if (dev->src_blend == (DWORD)D3DBLEND_SRCALPHA &&
            dev->dest_blend == (DWORD)D3DBLEND_INVSRCALPHA) {
            flags |= G9_BLEND;
            blend_active = 1u;
        } else if (dev->src_blend == D3DBLEND_ONE && dev->dest_blend == D3DBLEND_ONE) {
            flags |= G9_ADD;
        } else if (dev->src_blend == D3DBLEND_ZERO &&
                   dev->dest_blend == D3DBLEND_INVSRCCOLOR) {
            flags |= G9_INV_SRC_COLOR;
        } else if (dev->src_blend == D3DBLEND_ZERO && dev->dest_blend == D3DBLEND_SRCCOLOR) {
            flags |= G9_MULTIPLY;
        } else if (dev->src_blend == (DWORD)D3DBLEND_ONE &&
                   dev->dest_blend == (DWORD)D3DBLEND_ZERO) {
            /* Standard D3D7 default blend pair: exact opaque overwrite. */
            blend_active = 0u;
        } else {
            return DDERR_UNSUPPORTED;
        }
    }

    if (dev->tss_colorop != (DWORD)D3DTOP_DISABLE) {
        if (dev->tss_colorop == (DWORD)D3DTOP_MODULATE) {
            if ((ta_is_texture(dev->tss_colorarg1) && ta_is_diffuse(dev->tss_colorarg2)) ||
                (ta_is_diffuse(dev->tss_colorarg1) && ta_is_texture(dev->tss_colorarg2))) {
                c_mode = C_MODULATE;
            } else {
                return D3DERR_UNSUPPORTEDCOLORARG;
            }
        } else if (dev->tss_colorop == (DWORD)D3DTOP_SELECTARG1) {
            if (ta_is_texture(dev->tss_colorarg1)) {
                c_mode = C_TEXTURE;
            } else if (ta_is_diffuse(dev->tss_colorarg1)) {
                c_mode = C_DIFFUSE;
            } else {
                return D3DERR_UNSUPPORTEDCOLORARG;
            }
        } else if (dev->tss_colorop == (DWORD)D3DTOP_SELECTARG2) {
            if (ta_is_texture(dev->tss_colorarg2)) {
                c_mode = C_TEXTURE;
            } else if (ta_is_diffuse(dev->tss_colorarg2)) {
                c_mode = C_DIFFUSE;
            } else {
                return D3DERR_UNSUPPORTEDCOLORARG;
            }
        } else {
            return D3DERR_UNSUPPORTEDCOLOROPERATION;
        }

        if (dev->tss_alphaop == (DWORD)D3DTOP_DISABLE) {
            a_mode = A_DIFFUSE;
        } else if (dev->tss_alphaop == (DWORD)D3DTOP_MODULATE) {
            if ((ta_is_texture(dev->tss_alphaarg1) && ta_is_diffuse(dev->tss_alphaarg2)) ||
                (ta_is_diffuse(dev->tss_alphaarg1) && ta_is_texture(dev->tss_alphaarg2))) {
                a_mode = A_MODULATE;
            } else {
                return D3DERR_UNSUPPORTEDALPHAARG;
            }
        } else if (dev->tss_alphaop == (DWORD)D3DTOP_SELECTARG1) {
            if (ta_is_texture(dev->tss_alphaarg1)) {
                a_mode = A_TEXTURE;
            } else if (ta_is_diffuse(dev->tss_alphaarg1)) {
                a_mode = A_DIFFUSE;
            } else {
                return D3DERR_UNSUPPORTEDALPHAARG;
            }
        } else if (dev->tss_alphaop == (DWORD)D3DTOP_SELECTARG2) {
            if (ta_is_texture(dev->tss_alphaarg2)) {
                a_mode = A_TEXTURE;
            } else if (ta_is_diffuse(dev->tss_alphaarg2)) {
                a_mode = A_DIFFUSE;
            } else {
                return D3DERR_UNSUPPORTEDALPHAARG;
            }
        } else {
            return D3DERR_UNSUPPORTEDALPHAOPERATION;
        }
    }

    if (dev->alpha_test)
        flags |= G9_ALPHA(dev->alpha_func - (DWORD)D3DCMP_NEVER, dev->alpha_ref);
    /* Preserve the combiner alpha even with blending disabled. */
    int needs_alpha = dev->alpha_test || blend_active;
    if (dev->tex0 != NULL && dev->tss_colorop != (DWORD)D3DTOP_DISABLE) {
        if (c_mode == C_DIFFUSE) {
            if (!needs_alpha) {
                color_mode = G9D3D_COLOR_OPAQUE;
            } else if (a_mode == A_DIFFUSE) {
                color_mode = G9D3D_COLOR_FULL_ARGB;
            } else {
                return D3DERR_UNSUPPORTEDALPHAOPERATION;
            }
        } else if (c_mode == C_TEXTURE) {
            flags |= G9_TEX;
            if (!needs_alpha || a_mode == A_TEXTURE) {
                flags |= G9_REPLACE;
                color_mode = G9D3D_COLOR_OPAQUE;
            } else if (a_mode == A_MODULATE ||
                       (a_mode == A_DIFFUSE && dev->tex0_has_alpha == 0u)) {
                /* Modulate with white RGB + diffuse alpha: RGB = texRGB, A = texA * diffA. */
                color_mode = G9D3D_COLOR_WHITE_ALPHA;
            } else {
                return D3DERR_UNSUPPORTEDALPHAOPERATION;
            }
        } else {
            /* C_MODULATE */
            flags |= G9_TEX;
            if (!needs_alpha || a_mode == A_TEXTURE) {
                /* Force vertex alpha = 0xFF so modulate yields texRGB * diffRGB and texA. */
                color_mode = G9D3D_COLOR_OPAQUE;
            } else if (a_mode == A_MODULATE ||
                       (a_mode == A_DIFFUSE && dev->tex0_has_alpha == 0u)) {
                color_mode = G9D3D_COLOR_FULL_ARGB;
            } else {
                return D3DERR_UNSUPPORTEDALPHAOPERATION;
            }
        }

        if ((flags & G9_TEX) != 0u) {
            if (dev->tss_address_u == (DWORD)D3DTADDRESS_WRAP) {
                flags |= G9_REPEAT_U;
            }
            if (dev->tss_address_v == (DWORD)D3DTADDRESS_WRAP) {
                flags |= G9_REPEAT_V;
            }
        }
    } else {
        color_mode = (needs_alpha)
            ? G9D3D_COLOR_FULL_ARGB : G9D3D_COLOR_OPAQUE;
    }

    out->g9_flags = flags;
    out->color_mode = color_mode;
    out->z_never = z_never;
    return D3D_OK;
}

static HRESULT emit_raw_triangle_unculled(
    const G9D3DDevice7 *dev,
    const G9D3DDrawState *state,
    const G9D3DTlVert *a,
    const G9D3DTlVert *b,
    const G9D3DTlVert *c,
    D3DCOLOR provoking_color)
{
    unsigned c0, c1, c2;

    if (dev->shade_mode == D3DSHADE_FLAT) {
        unsigned flat = format_vertex_argb(provoking_color, state->color_mode);
        c0 = flat;
        c1 = flat;
        c2 = flat;
    } else {
        c0 = format_vertex_argb(a->color, state->color_mode);
        c1 = format_vertex_argb(b->color, state->color_mode);
        c2 = format_vertex_argb(c->color, state->color_mode);
    }

    /* Preserve exact legacy g9_triangle path whenever state is default. */
    if (state->g9_flags == 0u && !dev->fog_enable) {
        G9Vertex tri[3];
        tri[0].x = a->sx; tri[0].y = a->sy; tri[0].z = a->sz; tri[0].argb = c0;
        tri[1].x = b->sx; tri[1].y = b->sy; tri[1].z = b->sz; tri[1].argb = c1;
        tri[2].x = c->sx; tri[2].y = c->sy; tri[2].z = c->sz; tri[2].argb = c2;
        if (!g9_triangle(tri)) {
            return DDERR_GENERIC;
        }
        return D3D_OK;
    }

    {
        G9VertexEx tri[3];
        int use_uv = ((state->g9_flags & G9_TEX) != 0u);
        tri[0].x = a->sx; tri[0].y = a->sy; tri[0].z = a->sz; tri[0].argb = c0;
        tri[0].u = use_uv ? g9d3d_clampf(a->tu, -G9D3D_UV_LIMIT, G9D3D_UV_LIMIT) : 0.0f;
        tri[0].v = use_uv ? g9d3d_clampf(a->tv, -G9D3D_UV_LIMIT, G9D3D_UV_LIMIT) : 0.0f;
        tri[1].x = b->sx; tri[1].y = b->sy; tri[1].z = b->sz; tri[1].argb = c1;
        tri[1].u = use_uv ? g9d3d_clampf(b->tu, -G9D3D_UV_LIMIT, G9D3D_UV_LIMIT) : 0.0f;
        tri[1].v = use_uv ? g9d3d_clampf(b->tv, -G9D3D_UV_LIMIT, G9D3D_UV_LIMIT) : 0.0f;
        tri[2].x = c->sx; tri[2].y = c->sy; tri[2].z = c->sz; tri[2].argb = c2;
        tri[2].u = use_uv ? g9d3d_clampf(c->tu, -G9D3D_UV_LIMIT, G9D3D_UV_LIMIT) : 0.0f;
        tri[2].v = use_uv ? g9d3d_clampf(c->tv, -G9D3D_UV_LIMIT, G9D3D_UV_LIMIT) : 0.0f;
        const float rhw[] = {a->rhw,b->rhw,c->rhw};
        const float fog[] = {a->fog,b->fog,c->fog};
        if (!g9_sampled(tri, state->g9_flags, dev->perspective ? rhw : NULL,
                        dev->tex0_w, dev->tex0_h, dev->tss_magfilter == D3DTFG_LINEAR,
                        dev->tss_minfilter == D3DTFN_LINEAR,
                        dev->fog_enable ? fog : NULL, dev->fog_color)) {
            return DDERR_GENERIC;
        }
    }
    return D3D_OK;
}

static HRESULT emit_screen_polygon(
    const G9D3DDevice7 *dev,
    const G9D3DDrawState *state,
    const G9D3DScreenVert *poly,
    DWORD count,
    D3DCOLOR provoking_color,
    int clamp_vp)
{
    double area2;
    float vx0 = (float)dev->viewport.dwX;
    float vy0 = (float)dev->viewport.dwY;
    float vx1 = (float)(dev->viewport.dwX + dev->viewport.dwWidth);
    float vy1 = (float)(dev->viewport.dwY + dev->viewport.dwHeight);
    DWORD i;

    if (count < 3u) {
        return D3D_OK;
    }

    /* Screen-space coordinates have +X right and +Y down:
     * area2 > 0 is clockwise (D3D default front face);
     * area2 < 0 is counter-clockwise (culled by default D3DCULL_CCW). */
    area2 = g9d3d_poly_signed_area2(poly, count);
    if (!g9d3d_float_is_finite((float)area2) || area2 == 0.0) {
        return D3D_OK;
    }
    if (dev->cull_mode == D3DCULL_CCW && area2 < 0.0) {
        return D3D_OK;
    }
    if (dev->cull_mode == D3DCULL_CW && area2 > 0.0) {
        return D3D_OK;
    }

    for (i = 1u; i + 1u < count; ++i) {
        const G9D3DScreenVert *sv0 = &poly[0];
        const G9D3DScreenVert *sv1 = &poly[i];
        const G9D3DScreenVert *sv2 = &poly[i + 1u];
        G9D3DTlVert t0, t1, t2;
        double cross;
        HRESULT hr;

        t0.sx = clamp_vp ? g9d3d_clampf(sv0->sx, vx0, vx1) : sv0->sx;
        t0.sy = clamp_vp ? g9d3d_clampf(sv0->sy, vy0, vy1) : sv0->sy;
        t0.sz = g9d3d_clampf(sv0->sz, 0.0f, 1.0f);
        t0.rhw = sv0->rhw;
        t0.fog = sv0->fog;
        t0.color = g9d3d_pack_argb_f(sv0->a, sv0->r, sv0->g, sv0->b);
        t0.tu = sv0->tu;
        t0.tv = sv0->tv;

        t1.sx = clamp_vp ? g9d3d_clampf(sv1->sx, vx0, vx1) : sv1->sx;
        t1.sy = clamp_vp ? g9d3d_clampf(sv1->sy, vy0, vy1) : sv1->sy;
        t1.sz = g9d3d_clampf(sv1->sz, 0.0f, 1.0f);
        t1.rhw = sv1->rhw;
        t1.fog = sv1->fog;
        t1.color = g9d3d_pack_argb_f(sv1->a, sv1->r, sv1->g, sv1->b);
        t1.tu = sv1->tu;
        t1.tv = sv1->tv;

        t2.sx = clamp_vp ? g9d3d_clampf(sv2->sx, vx0, vx1) : sv2->sx;
        t2.sy = clamp_vp ? g9d3d_clampf(sv2->sy, vy0, vy1) : sv2->sy;
        t2.sz = g9d3d_clampf(sv2->sz, 0.0f, 1.0f);
        t2.rhw = sv2->rhw;
        t2.fog = sv2->fog;
        t2.color = g9d3d_pack_argb_f(sv2->a, sv2->r, sv2->g, sv2->b);
        t2.tu = sv2->tu;
        t2.tv = sv2->tv;

        cross = ((double)t1.sx - (double)t0.sx) * ((double)t2.sy - (double)t0.sy) -
                ((double)t1.sy - (double)t0.sy) * ((double)t2.sx - (double)t0.sx);
        if (cross == 0.0 ||
            (area2 > 0.0 && cross < 0.0) ||
            (area2 < 0.0 && cross > 0.0)) {
            continue;
        }
        hr = emit_raw_triangle_unculled(dev, state, &t0, &t1, &t2, provoking_color);
        if (FAILED(hr)) {
            return hr;
        }
    }
    return D3D_OK;
}

static void tl_to_screen_vert(const G9D3DTlVert *v, G9D3DScreenVert *out) {
    out->sx = v->sx;
    out->sy = v->sy;
    out->sz = v->sz;
    out->fog = v->fog;
    out->rhw = v->rhw;
    g9d3d_unpack_argb_f(v->color, &out->a, &out->r, &out->g, &out->b);
    out->tu = v->tu;
    out->tv = v->tv;
}

static HRESULT submit_tl_triangle(
    const G9D3DDevice7 *dev,
    const G9D3DDrawState *state,
    const G9D3DTlVert *a,
    const G9D3DTlVert *b,
    const G9D3DTlVert *c,
    D3DCOLOR provoking_color)
{
    double cross = ((double)b->sx - (double)a->sx) * ((double)c->sy - (double)a->sy) -
                   ((double)b->sy - (double)a->sy) * ((double)c->sx - (double)a->sx);

    if (!g9d3d_float_is_finite((float)cross) || cross == 0.0) {
        return D3D_OK;
    }
    if (dev->cull_mode == D3DCULL_CCW && cross < 0.0) {
        return D3D_OK;
    }
    if (dev->cull_mode == D3DCULL_CW && cross > 0.0) {
        return D3D_OK;
    }

    /* Full-target viewport preserves the exact 1-draw TL path (no polygon splitting);
     * the G9XGPU rasterizer already clips pixels to [0, width) x [0, height). */
    if (is_full_viewport(dev)) {
        return emit_raw_triangle_unculled(dev, state, a, b, c, provoking_color);
    }

    {
        float vx0 = (float)dev->viewport.dwX;
        float vy0 = (float)dev->viewport.dwY;
        float vx1 = (float)(dev->viewport.dwX + dev->viewport.dwWidth);
        float vy1 = (float)(dev->viewport.dwY + dev->viewport.dwHeight);
        const G9D3DScreenVert *poly = NULL;
        DWORD count;

        if (a->sx >= vx0 && a->sx <= vx1 && a->sy >= vy0 && a->sy <= vy1 &&
            b->sx >= vx0 && b->sx <= vx1 && b->sy >= vy0 && b->sy <= vy1 &&
            c->sx >= vx0 && c->sx <= vx1 && c->sy >= vy0 && c->sy <= vy1) {
            return emit_raw_triangle_unculled(dev, state, a, b, c, provoking_color);
        }

        tl_to_screen_vert(a, &g_scr_a[0]);
        tl_to_screen_vert(b, &g_scr_a[1]);
        tl_to_screen_vert(c, &g_scr_a[2]);
        count = g9d3d_clip_polygon_2d(g_scr_a, g_scr_b, 3u,
                                      (double)vx0, (double)vy0,
                                      (double)vx1, (double)vy1, &poly);
        if (count < 3u) {
            return D3D_OK;
        }
        return emit_screen_polygon(dev, state, poly, count, provoking_color, 1);
    }
}

static void xyz_to_clip_vert(
    const D3DMATRIX *wvp,
    const G9D3DXyzVert *v,
    G9D3DClipVert *out)
{
    float clip[4];
    g9d3d_mat_transform_xyz(wvp, v->x, v->y, v->z, clip);
    out->x = clip[0];
    out->y = clip[1];
    out->z = clip[2];
    out->w = clip[3];
    out->fog = 1.0f;
    g9d3d_unpack_argb_f(v->color, &out->a, &out->r, &out->g, &out->b);
    out->tu = v->tu;
    out->tv = v->tv;
}

static HRESULT submit_xyz_triangle(
    const G9D3DDevice7 *dev,
    const G9D3DDrawState *state,
    const G9D3DXyzVert *v0,
    const G9D3DXyzVert *v1,
    const G9D3DXyzVert *v2,
    D3DCOLOR provoking_color,
    DWORD draw_flags)
{
    G9D3DClipVert c0, c1, c2;
    DWORD o0, o1, o2;
    int do_clip;
    int all_inside;
    const G9D3DClipVert *clipped = NULL;
    DWORD count;

    xyz_to_clip_vert(&dev->mat_wvp, v0, &c0);
    xyz_to_clip_vert(&dev->mat_wvp, v1, &c1);
    xyz_to_clip_vert(&dev->mat_wvp, v2, &c2);
    if (dev->fog_enable && dev->fog_mode == D3DFOG_LINEAR) {
        D3DMATRIX wv;
        const G9D3DXyzVert *input[] = {v0,v1,v2};
        G9D3DClipVert *clip[] = {&c0,&c1,&c2};
        if (!g9d3d_mat_mul(&wv,&dev->mat_world,&dev->mat_view)) return DDERR_INVALIDPARAMS;
        for (unsigned i=0; i<3; ++i) {
            float eye[4];
            g9d3d_mat_transform_xyz(&wv,input[i]->x,input[i]->y,input[i]->z,eye);
            float z = eye[2] < 0 ? -eye[2] : eye[2];
            clip[i]->fog = dev->fog_end == dev->fog_start ? (float)(z < dev->fog_end) :
                g9d3d_clampf((dev->fog_end-z)/(dev->fog_end-dev->fog_start),0,1);
        }
    }

    o0 = g9d3d_clip_outcode(&c0);
    o1 = g9d3d_clip_outcode(&c1);
    o2 = g9d3d_clip_outcode(&c2);
    if ((o0 & o1 & o2) != 0u) {
        return D3D_OK;
    }

    do_clip = (dev->clipping != 0u && (draw_flags & D3DDP_DONOTCLIP) == 0u) ? 1 : 0;
    all_inside = ((o0 | o1 | o2) == 0u &&
                  c0.w > G9D3D_W_MIN &&
                  c1.w > G9D3D_W_MIN &&
                  c2.w > G9D3D_W_MIN) ? 1 : 0;

    if (all_inside) {
        g9d3d_copy_clip_vert(&g_clip_a[0], &c0);
        g9d3d_copy_clip_vert(&g_clip_a[1], &c1);
        g9d3d_copy_clip_vert(&g_clip_a[2], &c2);
        if (!g9d3d_project_to_viewport(g_clip_a, 3u, &dev->viewport, 1, g_scr_a)) {
            return D3D_OK;
        }
        return emit_screen_polygon(dev, state, g_scr_a, 3u, provoking_color, 1);
    }

    /* When clipping is disabled by the caller, fast-path triangles whose Z and W
     * are valid and whose screen coordinates stay inside the viewport/guardband;
     * otherwise clip safely so G9XGPU never receives invalid Z or out-of-range Q4. */
    if (!do_clip &&
        c0.w > G9D3D_W_MIN && c1.w > G9D3D_W_MIN && c2.w > G9D3D_W_MIN &&
        ((o0 | o1 | o2) & 3u) == 0u) {
        g9d3d_copy_clip_vert(&g_clip_a[0], &c0);
        g9d3d_copy_clip_vert(&g_clip_a[1], &c1);
        g9d3d_copy_clip_vert(&g_clip_a[2], &c2);
        if (g9d3d_project_to_viewport(g_clip_a, 3u, &dev->viewport, 0, g_scr_a)) {
            int in_guard = 1;
            DWORD k;
            for (k = 0u; k < 3u; ++k) {
                if (g_scr_a[k].sx < -G9D3D_COORD_LIMIT || g_scr_a[k].sx > G9D3D_COORD_LIMIT ||
                    g_scr_a[k].sy < -G9D3D_COORD_LIMIT || g_scr_a[k].sy > G9D3D_COORD_LIMIT ||
                    g_scr_a[k].sz < 0.0f || g_scr_a[k].sz > 1.0f) {
                    in_guard = 0;
                    break;
                }
            }
            if (in_guard && is_full_viewport(dev)) {
                return emit_screen_polygon(dev, state, g_scr_a, 3u, provoking_color, 0);
            }
        }
    }

    g9d3d_copy_clip_vert(&g_clip_a[0], &c0);
    g9d3d_copy_clip_vert(&g_clip_a[1], &c1);
    g9d3d_copy_clip_vert(&g_clip_a[2], &c2);
    count = g9d3d_clip_polygon_frustum(g_clip_a, g_clip_b, 3u, &clipped);
    if (count < 3u) {
        return D3D_OK;
    }
    if (!g9d3d_project_to_viewport(clipped, count, &dev->viewport, 1, g_scr_a)) {
        return D3D_OK;
    }
    return emit_screen_polygon(dev, state, g_scr_a, count, provoking_color, 1);
}

static HRESULT draw_triangles(
    G9D3DDevice7 *dev,
    D3DPRIMITIVETYPE primitive_type,
    DWORD fvf,
    const G9D3DVertexSource *src,
    DWORD vertex_count,
    const WORD *indices,
    DWORD elem_count,
    DWORD flags)
{
    const DWORD allowed_flags = (DWORD)(
        D3DDP_WAIT | D3DDP_OUTOFORDER | D3DDP_DONOTCLIP |
        D3DDP_DONOTUPDATEEXTENTS | D3DDP_DONOTLIGHT);
    G9D3DFvfLayout layout;
    G9D3DDrawState state;
    int is_strided = (src->strided != NULL) ? 1 : 0;
    DWORD prim_count;
    DWORD check_uv;
    HRESULT hr;
    DWORD i;

    if (dev->in_scene == 0u) {
        return D3DERR_SCENE_NOT_IN_SCENE;
    }
    if ((flags & ~allowed_flags) != 0u) {
        return DDERR_INVALIDPARAMS;
    }
    switch (primitive_type) {
    case D3DPT_TRIANGLELIST:
    case D3DPT_TRIANGLESTRIP:
    case D3DPT_TRIANGLEFAN:
        break;
    case D3DPT_POINTLIST:
    case D3DPT_LINELIST:
    case D3DPT_LINESTRIP:
        return DDERR_UNSUPPORTED;
    default:
        return D3DERR_INVALIDPRIMITIVETYPE;
    }

    if (!g9d3d_decode_fvf(fvf, is_strided, &layout)) {
        return D3DERR_INVALIDVERTEXFORMAT;
    }

    if (is_strided != 0) {
        const D3DDRAWPRIMITIVESTRIDEDDATA *sd = src->strided;
        if (sd == NULL || sd->position.lpvData == NULL) {
            return DDERR_INVALIDPARAMS;
        }
        if (layout.has_normal != 0u && sd->normal.lpvData == NULL) {
            return DDERR_INVALIDPARAMS;
        }
        if (layout.has_diffuse != 0u && sd->diffuse.lpvData == NULL) {
            return DDERR_INVALIDPARAMS;
        }
        if (layout.has_specular != 0u && sd->specular.lpvData == NULL) {
            return DDERR_INVALIDPARAMS;
        }
        if (layout.has_uv != 0u && sd->textureCoords[0].lpvData == NULL) {
            return DDERR_INVALIDPARAMS;
        }
    } else if (src->interleaved == NULL) {
        return DDERR_INVALIDPARAMS;
    }

    if (vertex_count == 0u) {
        return DDERR_INVALIDPARAMS;
    }
    if (vertex_count > G9D3D_MAX_VERTICES) {
        return D3DERR_TOOMANYVERTICES;
    }
    if (elem_count < 3u) {
        return DDERR_INVALIDPARAMS;
    }
    if (elem_count > G9D3D_MAX_INDICES) {
        return D3DERR_TOOMANYPRIMITIVES;
    }
    if (primitive_type == D3DPT_TRIANGLELIST) {
        if ((elem_count % 3u) != 0u) {
            return DDERR_INVALIDPARAMS;
        }
        prim_count = elem_count / 3u;
    } else {
        prim_count = elem_count - 2u;
    }
    if (prim_count > G9D3D_MAX_PRIMS) {
        return D3DERR_TOOMANYPRIMITIVES;
    }

    G9D3DLighting prepared;
    const G9D3DLighting *lit = NULL;
    if (!layout.is_transformed && dev->lighting && !(flags & D3DDP_DONOTLIGHT)) {
        if (!layout.has_normal) return DDERR_UNSUPPORTED;
        if (!prepare_lighting(&prepared, dev)) return DDERR_INVALIDPARAMS;
        lit = &prepared;
    }

    hr = resolve_draw_state(dev, &state);
    if (FAILED(hr)) {
        return hr;
    }
    if (layout.is_transformed == 0u && !ensure_wvp(dev)) {
        return D3DERR_INVALIDMATRIX;
    }

    check_uv = ((state.g9_flags & G9_TEX) != 0u && layout.has_uv != 0u) ? 1u : 0u;

    /* Atomic pre-validation pass so bad indices or vertices never partially draw. */
    for (i = 0u; i < elem_count; ++i) {
        DWORD vidx = (indices != NULL) ? (DWORD)indices[i] : i;
        if (vidx >= vertex_count) {
            return DDERR_INVALIDPARAMS;
        }
        if (layout.is_transformed != 0u) {
            G9D3DTlVert v;
            read_tl_vertex(src, vidx, &layout, &v);
            if (!validate_tl_vertex(&v, check_uv)) {
                return DDERR_INVALIDPARAMS;
            }
        } else {
            G9D3DXyzVert v;
            if (!read_xyz_vertex(lit, src, vidx, &layout, &v) ||
                !validate_xyz_vertex(&dev->mat_wvp, &v, check_uv)) {
                return DDERR_INVALIDPARAMS;
            }
        }
    }

    if (state.z_never != 0u) {
        return D3D_OK;
    }

    if (layout.is_transformed != 0u) {
        if (primitive_type == D3DPT_TRIANGLELIST) {
            for (i = 0u; i < elem_count; i += 3u) {
                G9D3DTlVert v0, v1, v2;
                DWORD i0 = (indices != NULL) ? (DWORD)indices[i] : i;
                DWORD i1 = (indices != NULL) ? (DWORD)indices[i + 1u] : (i + 1u);
                DWORD i2 = (indices != NULL) ? (DWORD)indices[i + 2u] : (i + 2u);
                read_tl_vertex(src, i0, &layout, &v0);
                read_tl_vertex(src, i1, &layout, &v1);
                read_tl_vertex(src, i2, &layout, &v2);
                hr = submit_tl_triangle(dev, &state, &v0, &v1, &v2, v0.color);
                if (FAILED(hr)) {
                    return hr;
                }
            }
        } else if (primitive_type == D3DPT_TRIANGLESTRIP) {
            for (i = 0u; i + 2u < elem_count; ++i) {
                G9D3DTlVert v0, v1, v2;
                DWORD i0 = (indices != NULL) ? (DWORD)indices[i] : i;
                DWORD i1 = (indices != NULL) ? (DWORD)indices[i + 1u] : (i + 1u);
                DWORD i2 = (indices != NULL) ? (DWORD)indices[i + 2u] : (i + 2u);
                read_tl_vertex(src, i0, &layout, &v0);
                if ((i & 1u) == 0u) {
                    read_tl_vertex(src, i1, &layout, &v1);
                    read_tl_vertex(src, i2, &layout, &v2);
                } else {
                    /* Odd strip triangles reverse winding; provoking vertex stays v[i]. */
                    read_tl_vertex(src, i2, &layout, &v1);
                    read_tl_vertex(src, i1, &layout, &v2);
                }
                hr = submit_tl_triangle(dev, &state, &v0, &v1, &v2, v0.color);
                if (FAILED(hr)) {
                    return hr;
                }
            }
        } else {
            /* D3DPT_TRIANGLEFAN: hub v[0], wedge (v[0], v[i+1], v[i+2]), provoking v[i+1]. */
            G9D3DTlVert hub;
            DWORD i0 = (indices != NULL) ? (DWORD)indices[0] : 0u;
            read_tl_vertex(src, i0, &layout, &hub);
            for (i = 0u; i + 2u < elem_count; ++i) {
                G9D3DTlVert v1, v2;
                DWORD i1 = (indices != NULL) ? (DWORD)indices[i + 1u] : (i + 1u);
                DWORD i2 = (indices != NULL) ? (DWORD)indices[i + 2u] : (i + 2u);
                read_tl_vertex(src, i1, &layout, &v1);
                read_tl_vertex(src, i2, &layout, &v2);
                hr = submit_tl_triangle(dev, &state, &hub, &v1, &v2, v1.color);
                if (FAILED(hr)) {
                    return hr;
                }
            }
        }
    } else {
        if (primitive_type == D3DPT_TRIANGLELIST) {
            for (i = 0u; i < elem_count; i += 3u) {
                G9D3DXyzVert v0, v1, v2;
                DWORD i0 = (indices != NULL) ? (DWORD)indices[i] : i;
                DWORD i1 = (indices != NULL) ? (DWORD)indices[i + 1u] : (i + 1u);
                DWORD i2 = (indices != NULL) ? (DWORD)indices[i + 2u] : (i + 2u);
                read_xyz_vertex(lit, src, i0, &layout, &v0);
                read_xyz_vertex(lit, src, i1, &layout, &v1);
                read_xyz_vertex(lit, src, i2, &layout, &v2);
                hr = submit_xyz_triangle(dev, &state, &v0, &v1, &v2, v0.color, flags);
                if (FAILED(hr)) {
                    return hr;
                }
            }
        } else if (primitive_type == D3DPT_TRIANGLESTRIP) {
            for (i = 0u; i + 2u < elem_count; ++i) {
                G9D3DXyzVert v0, v1, v2;
                DWORD i0 = (indices != NULL) ? (DWORD)indices[i] : i;
                DWORD i1 = (indices != NULL) ? (DWORD)indices[i + 1u] : (i + 1u);
                DWORD i2 = (indices != NULL) ? (DWORD)indices[i + 2u] : (i + 2u);
                read_xyz_vertex(lit, src, i0, &layout, &v0);
                if ((i & 1u) == 0u) {
                    read_xyz_vertex(lit, src, i1, &layout, &v1);
                    read_xyz_vertex(lit, src, i2, &layout, &v2);
                } else {
                    read_xyz_vertex(lit, src, i2, &layout, &v1);
                    read_xyz_vertex(lit, src, i1, &layout, &v2);
                }
                hr = submit_xyz_triangle(dev, &state, &v0, &v1, &v2, v0.color, flags);
                if (FAILED(hr)) {
                    return hr;
                }
            }
        } else {
            G9D3DXyzVert hub;
            DWORD i0 = (indices != NULL) ? (DWORD)indices[0] : 0u;
            read_xyz_vertex(lit, src, i0, &layout, &hub);
            for (i = 0u; i + 2u < elem_count; ++i) {
                G9D3DXyzVert v1, v2;
                DWORD i1 = (indices != NULL) ? (DWORD)indices[i + 1u] : (i + 1u);
                DWORD i2 = (indices != NULL) ? (DWORD)indices[i + 2u] : (i + 2u);
                read_xyz_vertex(lit, src, i1, &layout, &v1);
                read_xyz_vertex(lit, src, i2, &layout, &v2);
                hr = submit_xyz_triangle(dev, &state, &hub, &v1, &v2, v1.color, flags);
                if (FAILED(hr)) {
                    return hr;
                }
            }
        }
    }

    return D3D_OK;
}

static HRESULT clear_subrect(
    DWORD x0,
    DWORD y0,
    DWORD x1,
    DWORD y1,
    DWORD flags,
    D3DCOLOR color,
    float z)
{
    int want_color = ((flags & D3DCLEAR_TARGET) != 0u) ? 1 : 0;
    int want_depth = ((flags & D3DCLEAR_ZBUFFER) != 0u) ? 1 : 0;

    if (x0 >= x1 || y0 >= y1) {
        return D3D_OK;
    }
    if (want_color && !want_depth) {
        if (!g9_blit((unsigned)x0, (unsigned)y0,
                     (unsigned)(x1 - x0), (unsigned)(y1 - y0),
                     opaque_argb(color), NULL, 0u)) {
            return DDERR_GENERIC;
        }
        return D3D_OK;
    }
    {
        G9VertexEx t1[3], t2[3];
        unsigned clear_flags = want_color ? (unsigned)G9_ZWRITE
                                          : (unsigned)(G9_ZWRITE | G9_BLEND);
        unsigned clear_col = want_color ? opaque_argb(color) : 0x00000000u;
        float fx0 = (float)x0;
        float fy0 = (float)y0;
        float fx1 = (float)x1;
        float fy1 = (float)y1;

        t1[0].x = fx0; t1[0].y = fy0; t1[0].z = z; t1[0].argb = clear_col; t1[0].u = 0.0f; t1[0].v = 0.0f;
        t1[1].x = fx1; t1[1].y = fy0; t1[1].z = z; t1[1].argb = clear_col; t1[1].u = 0.0f; t1[1].v = 0.0f;
        t1[2].x = fx1; t1[2].y = fy1; t1[2].z = z; t1[2].argb = clear_col; t1[2].u = 0.0f; t1[2].v = 0.0f;

        t2[0].x = fx0; t2[0].y = fy0; t2[0].z = z; t2[0].argb = clear_col; t2[0].u = 0.0f; t2[0].v = 0.0f;
        t2[1].x = fx1; t2[1].y = fy1; t2[1].z = z; t2[1].argb = clear_col; t2[1].u = 0.0f; t2[1].v = 0.0f;
        t2[2].x = fx0; t2[2].y = fy1; t2[2].z = z; t2[2].argb = clear_col; t2[2].u = 0.0f; t2[2].v = 0.0f;

        if (!g9_triangle_ex(t1, clear_flags) || !g9_triangle_ex(t2, clear_flags)) {
            return DDERR_GENERIC;
        }
    }
    return D3D_OK;
}

static HRESULT resolve_transform_slot(
    G9D3DDevice7 *dev,
    D3DTRANSFORMSTATETYPE state,
    D3DMATRIX **out_slot)
{
    *out_slot = NULL;
    switch (state) {
    case D3DTRANSFORMSTATE_WORLD:
        *out_slot = &dev->mat_world;
        return D3D_OK;
    case D3DTRANSFORMSTATE_VIEW:
        *out_slot = &dev->mat_view;
        return D3D_OK;
    case D3DTRANSFORMSTATE_PROJECTION:
        *out_slot = &dev->mat_proj;
        return D3D_OK;
    case D3DTRANSFORMSTATE_WORLD1:
    case D3DTRANSFORMSTATE_WORLD2:
    case D3DTRANSFORMSTATE_WORLD3:
    case D3DTRANSFORMSTATE_TEXTURE0:
    case D3DTRANSFORMSTATE_TEXTURE1:
    case D3DTRANSFORMSTATE_TEXTURE2:
    case D3DTRANSFORMSTATE_TEXTURE3:
    case D3DTRANSFORMSTATE_TEXTURE4:
    case D3DTRANSFORMSTATE_TEXTURE5:
    case D3DTRANSFORMSTATE_TEXTURE6:
    case D3DTRANSFORMSTATE_TEXTURE7:
        return DDERR_UNSUPPORTED;
    default:
        return DDERR_INVALIDPARAMS;
    }
}

/* =========================================================================
 * IUnknown methods (slots 0..2)
 * ========================================================================= */

static HRESULT STDMETHODCALLTYPE dev_QueryInterface(
    IDirect3DDevice7 *This,
    REFIID riid,
    void **ppvObject)
{
    G9D3DDevice7 *dev;

    if (ppvObject == NULL) {
        return E_POINTER;
    }
    *ppvObject = NULL;

    dev = device_from_iface(This);
    if (dev == NULL || riid == NULL) {
        return E_INVALIDARG;
    }

    if (guid_equal(riid, &g_iid_iunknown) || guid_equal(riid, &g_iid_idirect3ddevice7)) {
        atomic_add_u32(&dev->refcount, 1);
        *ppvObject = This;
        return S_OK;
    }

    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE dev_AddRef(IDirect3DDevice7 *This) {
    G9D3DDevice7 *dev = device_from_iface(This);
    if (dev == NULL) {
        return 0u;
    }
    return atomic_add_u32(&dev->refcount, 1);
}

static ULONG STDMETHODCALLTYPE dev_Release(IDirect3DDevice7 *This) {
    G9D3DDevice7 *dev = device_from_iface(This);
    ULONG remaining;

    if (dev == NULL) {
        return 0u;
    }
    remaining = atomic_add_u32(&dev->refcount, -1);
    if (remaining == 0u) {
        IDirectDrawSurface7 *tex = dev->tex0;
        dev->tex0 = NULL;
        dev->tex0_w = 0u;
        dev->tex0_h = 0u;
        dev->tex0_has_alpha = 0u;
        dev->in_scene = 0u;
        dev->active = 0u;
        dev->width = 0u;
        dev->height = 0u;
        if (tex != NULL) {
            IDirectDrawSurface7_Release(tex);
        }
        g9_end();
    }
    return remaining;
}

/* =========================================================================
 * Implemented IDirect3DDevice7 methods
 * ========================================================================= */

static HRESULT STDMETHODCALLTYPE dev_GetCaps(IDirect3DDevice7 *This, D3DDEVICEDESC7 *desc) {
    G9D3DDevice7 *dev = device_from_iface(This);

    if (dev == NULL || desc == NULL) {
        return DDERR_INVALIDPARAMS;
    }

    zero_bytes(desc, (DWORD)sizeof(*desc));
    desc->dwDevCaps =
        D3DDEVCAPS_FLOATTLVERTEX |
        D3DDEVCAPS_TLVERTEXSYSTEMMEMORY |
        D3DDEVCAPS_TEXTURESYSTEMMEMORY |
        D3DDEVCAPS_DRAWPRIMTLVERTEX |
        D3DDEVCAPS_DRAWPRIMITIVES2 |
        D3DDEVCAPS_HWRASTERIZATION;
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
    desc->dwMaxTextureRepeat = 32u;
    desc->dwMaxAnisotropy = 1u;
    desc->dwFVFCaps = 1u;
    desc->dwTextureOpCaps =
        D3DTEXOPCAPS_DISABLE | D3DTEXOPCAPS_SELECTARG1 |
        D3DTEXOPCAPS_SELECTARG2 | D3DTEXOPCAPS_MODULATE;
    desc->wMaxTextureBlendStages = 1u;
    desc->wMaxSimultaneousTextures = 1u;
    desc->dwMaxActiveLights = G9D3D_LIGHTS;
    desc->dvMaxVertexW = 0.0f;
    desc->wMaxUserClipPlanes = 0u;
    desc->wMaxVertexBlendMatrices = 0u;
    desc->dwVertexProcessingCaps = 0u;
    copy_bytes(&desc->deviceGUID, &g_clsid_g9d3d7, (DWORD)sizeof(GUID));
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_EnumTextureFormats(
    IDirect3DDevice7 *This,
    LPD3DENUMPIXELFORMATSCALLBACK cb,
    void *ctx)
{
    G9D3DDevice7 *dev = device_from_iface(This);
    DDPIXELFORMAT pf;

    if (dev == NULL || cb == NULL) {
        return DDERR_INVALIDPARAMS;
    }

    /* 1. 32-bit A8R8G8B8 */
    zero_bytes(&pf, (DWORD)sizeof(pf));
    pf.dwSize = (DWORD)sizeof(pf);
    pf.dwFlags = DDPF_RGB | DDPF_ALPHAPIXELS;
    pf.dwRGBBitCount = 32u;
    pf.dwRBitMask = 0x00FF0000u;
    pf.dwGBitMask = 0x0000FF00u;
    pf.dwBBitMask = 0x000000FFu;
    pf.dwRGBAlphaBitMask = 0xFF000000u;
    if (cb(&pf, ctx) == (HRESULT)D3DENUMRET_CANCEL) {
        return D3D_OK;
    }

    /* 2. 32-bit X8R8G8B8 */
    zero_bytes(&pf, (DWORD)sizeof(pf));
    pf.dwSize = (DWORD)sizeof(pf);
    pf.dwFlags = DDPF_RGB;
    pf.dwRGBBitCount = 32u;
    pf.dwRBitMask = 0x00FF0000u;
    pf.dwGBitMask = 0x0000FF00u;
    pf.dwBBitMask = 0x000000FFu;
    pf.dwRGBAlphaBitMask = 0u;
    if (cb(&pf, ctx) == (HRESULT)D3DENUMRET_CANCEL) return D3D_OK;
    zero_bytes(&pf, (DWORD)sizeof(pf));
    pf.dwSize = (DWORD)sizeof(pf);
    pf.dwFlags = DDPF_RGB;
    pf.dwRGBBitCount = 16u;
    pf.dwRBitMask = 0xf800u;
    pf.dwGBitMask = 0x07e0u;
    pf.dwBBitMask = 31u;
    (void)cb(&pf, ctx);
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_BeginScene(IDirect3DDevice7 *This) {
    G9D3DDevice7 *dev = device_from_iface(This);

    if (dev == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (dev->in_scene != 0u) {
        return D3DERR_SCENE_IN_SCENE;
    }
    dev->in_scene = 1u;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_EndScene(IDirect3DDevice7 *This) {
    G9D3DDevice7 *dev = device_from_iface(This);

    if (dev == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (dev->in_scene == 0u) {
        return D3DERR_SCENE_NOT_IN_SCENE;
    }
    dev->in_scene = 0u;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_Clear(
    IDirect3DDevice7 *This,
    DWORD count,
    D3DRECT *rects,
    DWORD flags,
    D3DCOLOR color,
    D3DVALUE z,
    DWORD stencil)
{
    const DWORD all_clear = (DWORD)(D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL);
    G9D3DDevice7 *dev = device_from_iface(This);
    LONG vp_x0, vp_y0, vp_x1, vp_y1;
    DWORD i;

    (void)stencil;

    if (dev == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (flags == 0u || (flags & ~all_clear) != 0u) {
        return DDERR_INVALIDPARAMS;
    }
    if ((flags & D3DCLEAR_STENCIL) != 0u) {
        return D3DERR_STENCILBUFFER_NOTPRESENT;
    }
    if ((flags & D3DCLEAR_ZBUFFER) != 0u) {
        if (!g9d3d_float_is_finite(z) || z < 0.0f || z > 1.0f) {
            return DDERR_INVALIDPARAMS;
        }
    }
    if ((count == 0u && rects != NULL) || (count > 0u && rects == NULL)) {
        return DDERR_INVALIDPARAMS;
    }

    vp_x0 = (LONG)dev->viewport.dwX;
    vp_y0 = (LONG)dev->viewport.dwY;
    vp_x1 = (LONG)(dev->viewport.dwX + dev->viewport.dwWidth);
    vp_y1 = (LONG)(dev->viewport.dwY + dev->viewport.dwHeight);

    if (count == 0u) {
        if (is_full_viewport(dev)) {
            if ((flags & D3DCLEAR_TARGET) != 0u) {
                if (!g9_clear(opaque_argb(color))) {
                    return DDERR_GENERIC;
                }
            }
            if ((flags & D3DCLEAR_ZBUFFER) != 0u) {
                if (!g9_depth_clear((float)z)) {
                    return DDERR_GENERIC;
                }
            }
            return D3D_OK;
        }
        return clear_subrect((DWORD)vp_x0, (DWORD)vp_y0,
                             (DWORD)vp_x1, (DWORD)vp_y1,
                             flags, color, (float)z);
    }

    /* Validate all rectangles atomically before executing any clear. */
    for (i = 0u; i < count; ++i) {
        if (rects[i].x1 >= rects[i].x2 || rects[i].y1 >= rects[i].y2) {
            return DDERR_INVALIDPARAMS;
        }
    }

    for (i = 0u; i < count; ++i) {
        LONG rx0 = rects[i].x1;
        LONG ry0 = rects[i].y1;
        LONG rx1 = rects[i].x2;
        LONG ry1 = rects[i].y2;
        HRESULT hr;

        if (rx0 < vp_x0) rx0 = vp_x0;
        if (ry0 < vp_y0) ry0 = vp_y0;
        if (rx1 > vp_x1) rx1 = vp_x1;
        if (ry1 > vp_y1) ry1 = vp_y1;
        if (rx0 >= rx1 || ry0 >= ry1) {
            continue;
        }

        if (rx0 == 0 && ry0 == 0 &&
            rx1 == (LONG)dev->width && ry1 == (LONG)dev->height) {
            if ((flags & D3DCLEAR_TARGET) != 0u) {
                if (!g9_clear(opaque_argb(color))) {
                    return DDERR_GENERIC;
                }
            }
            if ((flags & D3DCLEAR_ZBUFFER) != 0u) {
                if (!g9_depth_clear((float)z)) {
                    return DDERR_GENERIC;
                }
            }
        } else {
            hr = clear_subrect((DWORD)rx0, (DWORD)ry0,
                               (DWORD)rx1, (DWORD)ry1,
                               flags, color, (float)z);
            if (FAILED(hr)) {
                return hr;
            }
        }
    }
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_SetTransform(
    IDirect3DDevice7 *This,
    D3DTRANSFORMSTATETYPE state,
    D3DMATRIX *matrix)
{
    G9D3DDevice7 *dev = device_from_iface(This);
    D3DMATRIX *slot = NULL;
    HRESULT hr;

    if (dev == NULL || matrix == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    hr = resolve_transform_slot(dev, state, &slot);
    if (FAILED(hr)) {
        return hr;
    }
    if (!g9d3d_mat_is_finite(matrix)) {
        return D3DERR_INVALIDMATRIX;
    }
    g9d3d_mat_copy(slot, matrix);
    dev->wvp_dirty = 1u;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_GetTransform(
    IDirect3DDevice7 *This,
    D3DTRANSFORMSTATETYPE state,
    D3DMATRIX *matrix)
{
    G9D3DDevice7 *dev = device_from_iface(This);
    D3DMATRIX *slot = NULL;
    HRESULT hr;

    if (dev == NULL || matrix == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    hr = resolve_transform_slot(dev, state, &slot);
    if (FAILED(hr)) {
        return hr;
    }
    g9d3d_mat_copy(matrix, slot);
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_MultiplyTransform(
    IDirect3DDevice7 *This,
    D3DTRANSFORMSTATETYPE state,
    D3DMATRIX *matrix)
{
    G9D3DDevice7 *dev = device_from_iface(This);
    D3DMATRIX *slot = NULL;
    HRESULT hr;

    if (dev == NULL || matrix == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    hr = resolve_transform_slot(dev, state, &slot);
    if (FAILED(hr)) {
        return hr;
    }
    if (!g9d3d_mat_is_finite(matrix)) {
        return D3DERR_INVALIDMATRIX;
    }
    /* Direct3D 7 MultiplyTransform pre-multiplies: New = matrix * Current. */
    if (!g9d3d_mat_mul(slot, matrix, slot)) {
        return D3DERR_INVALIDMATRIX;
    }
    dev->wvp_dirty = 1u;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_SetViewport(IDirect3DDevice7 *This, D3DVIEWPORT7 *data) {
    G9D3DDevice7 *dev = device_from_iface(This);

    if (dev == NULL || data == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (!g9d3d_float_is_finite(data->dvMinZ) || !g9d3d_float_is_finite(data->dvMaxZ) ||
        data->dvMinZ < 0.0f || data->dvMaxZ > 1.0f || data->dvMinZ > data->dvMaxZ) {
        return DDERR_INVALIDPARAMS;
    }
    if (data->dwWidth == 0u || data->dwHeight == 0u ||
        data->dwX >= dev->width || data->dwY >= dev->height ||
        data->dwWidth > dev->width - data->dwX ||
        data->dwHeight > dev->height - data->dwY) {
        return DDERR_INVALIDPARAMS;
    }
    dev->viewport.dwX = data->dwX;
    dev->viewport.dwY = data->dwY;
    dev->viewport.dwWidth = data->dwWidth;
    dev->viewport.dwHeight = data->dwHeight;
    dev->viewport.dvMinZ = data->dvMinZ;
    dev->viewport.dvMaxZ = data->dvMaxZ;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_GetViewport(IDirect3DDevice7 *This, D3DVIEWPORT7 *data) {
    G9D3DDevice7 *dev = device_from_iface(This);

    if (dev == NULL || data == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    data->dwX = dev->viewport.dwX;
    data->dwY = dev->viewport.dwY;
    data->dwWidth = dev->viewport.dwWidth;
    data->dwHeight = dev->viewport.dwHeight;
    data->dvMinZ = dev->viewport.dvMinZ;
    data->dvMaxZ = dev->viewport.dvMaxZ;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_SetRenderState(
    IDirect3DDevice7 *This,
    D3DRENDERSTATETYPE state,
    DWORD value)
{
    G9D3DDevice7 *dev = device_from_iface(This);

    if (dev == NULL) {
        return DDERR_INVALIDPARAMS;
    }

    switch (state) {
    case D3DRENDERSTATE_CULLMODE:
        if (value == D3DCULL_NONE || value == D3DCULL_CW || value == D3DCULL_CCW) {
            dev->cull_mode = value;
            return D3D_OK;
        }
        return DDERR_INVALIDPARAMS;

    case D3DRENDERSTATE_SHADEMODE:
        if (value == D3DSHADE_FLAT || value == D3DSHADE_GOURAUD) {
            dev->shade_mode = value;
            return D3D_OK;
        }
        if (value == D3DSHADE_PHONG) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;

    case D3DRENDERSTATE_FILLMODE:
        if (value == D3DFILL_SOLID) {
            dev->fill_mode = value;
            return D3D_OK;
        }
        if (value == D3DFILL_POINT || value == D3DFILL_WIREFRAME) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;

    case D3DRENDERSTATE_ZENABLE:
        if (value == D3DZB_FALSE || value == D3DZB_TRUE) {
            dev->z_enable = value;
            return D3D_OK;
        }
        if (value == D3DZB_USEW) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;

    case D3DRENDERSTATE_ZWRITEENABLE:
        dev->z_write_enable = (value != 0u) ? 1u : 0u;
        return D3D_OK;

    case D3DRENDERSTATE_ZFUNC:
        if (value < D3DCMP_NEVER || value > D3DCMP_ALWAYS)
            return DDERR_INVALIDPARAMS;
        dev->z_func = value;
        return D3D_OK;

    case D3DRENDERSTATE_ALPHATESTENABLE:
        dev->alpha_test = value != 0u ? 1u : 0u;
        return D3D_OK;
    case D3DRENDERSTATE_ALPHAREF:
        dev->alpha_ref = value & 255u;
        return D3D_OK;
    case D3DRENDERSTATE_ALPHAFUNC:
        if (value < D3DCMP_NEVER || value > D3DCMP_ALWAYS)
            return DDERR_INVALIDPARAMS;
        dev->alpha_func = value;
        return D3D_OK;
    case D3DRENDERSTATE_ALPHABLENDENABLE:
        dev->alpha_blend_enable = (value != 0u) ? 1u : 0u;
        return D3D_OK;

    case D3DRENDERSTATE_SRCBLEND:
        if (value == D3DBLEND_ZERO || value == D3DBLEND_ONE ||
            value == D3DBLEND_SRCALPHA) {
            dev->src_blend = value;
            return D3D_OK;
        }
        if (value >= (DWORD)D3DBLEND_ZERO && value <= (DWORD)D3DBLEND_BOTHINVSRCALPHA) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;

    case D3DRENDERSTATE_DESTBLEND:
        if (value == D3DBLEND_ZERO || value == D3DBLEND_ONE ||
            value == D3DBLEND_SRCCOLOR || value == D3DBLEND_INVSRCCOLOR || value == D3DBLEND_INVSRCALPHA) {
            dev->dest_blend = value;
            return D3D_OK;
        }
        if (value >= (DWORD)D3DBLEND_ZERO && value <= (DWORD)D3DBLEND_BOTHINVSRCALPHA) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;

    case D3DRENDERSTATE_CLIPPING:
        dev->clipping = (value != 0u) ? 1u : 0u;
        return D3D_OK;

    case D3DRENDERSTATE_LIGHTING:
        dev->lighting = (value != 0u) ? 1u : 0u;
        return D3D_OK;

    case D3DRENDERSTATE_TEXTUREADDRESS: {
        HRESULT hr = validate_tex_address(value);
        if (SUCCEEDED(hr)) {
            dev->tss_address_u = value;
            dev->tss_address_v = value;
        }
        return hr;
    }

    case D3DRENDERSTATE_TEXTUREADDRESSU: {
        HRESULT hr = validate_tex_address(value);
        if (SUCCEEDED(hr)) {
            dev->tss_address_u = value;
        }
        return hr;
    }

    case D3DRENDERSTATE_TEXTUREADDRESSV: {
        HRESULT hr = validate_tex_address(value);
        if (SUCCEEDED(hr)) {
            dev->tss_address_v = value;
        }
        return hr;
    }

    case D3DRENDERSTATE_TEXTUREPERSPECTIVE:
        dev->perspective = !!value;
        return D3D_OK;
    case D3DRENDERSTATE_FOGENABLE:
        dev->fog_enable = !!value;
        return D3D_OK;
    case D3DRENDERSTATE_FOGCOLOR:
        dev->fog_color = value;
        return D3D_OK;
    case D3DRENDERSTATE_FOGSTART:
    case D3DRENDERSTATE_FOGEND: {
        float distance;
        copy_bytes(&distance, &value, 4);
        if (!g9d3d_float_is_finite(distance)) return DDERR_INVALIDPARAMS;
        if (state == D3DRENDERSTATE_FOGSTART) dev->fog_start = distance;
        else dev->fog_end = distance;
        return D3D_OK;
    }
    case D3DRENDERSTATE_FOGVERTEXMODE:
        if (value != D3DFOG_NONE && value != D3DFOG_LINEAR)
            return value > D3DFOG_LINEAR ? DDERR_INVALIDPARAMS : DDERR_UNSUPPORTED;
        dev->fog_mode = value;
        return D3D_OK;
    case D3DRENDERSTATE_FOGTABLEMODE:
        if (value == (DWORD)D3DFOG_NONE) {
            return D3D_OK;
        }
        if (value <= (DWORD)D3DFOG_LINEAR) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;

    case D3DRENDERSTATE_ANTIALIAS:
        if (value == (DWORD)D3DANTIALIAS_NONE) {
            return D3D_OK;
        }
        if (value <= (DWORD)D3DANTIALIAS_SORTINDEPENDENT) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;

    case D3DRENDERSTATE_VERTEXBLEND:
        if (value == (DWORD)D3DVBLEND_DISABLE) {
            return D3D_OK;
        }
        if (value <= (DWORD)D3DVBLEND_3WEIGHTS) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;

    case D3DRENDERSTATE_ZBIAS:
        if (value == 0u) {
            return D3D_OK;
        }
        return (value <= 16u) ? DDERR_UNSUPPORTED : DDERR_INVALIDPARAMS;

    case D3DRENDERSTATE_COLORVERTEX:
        dev->color_vertex = value != 0u;
        return D3D_OK;
    case D3DRENDERSTATE_AMBIENT:
        dev->ambient = value;
        return D3D_OK;
    case D3DRENDERSTATE_NORMALIZENORMALS:
        dev->normalize = value != 0u;
        return D3D_OK;
    case D3DRENDERSTATE_DIFFUSEMATERIALSOURCE:
        if (value != D3DMCS_MATERIAL && value != D3DMCS_COLOR1) return DDERR_UNSUPPORTED;
        dev->diffuse_source = value;
        return D3D_OK;
    case D3DRENDERSTATE_AMBIENTMATERIALSOURCE:
        if (value != D3DMCS_MATERIAL && value != D3DMCS_COLOR1) return DDERR_UNSUPPORTED;
        dev->ambient_source = value;
        return D3D_OK;
    case D3DRENDERSTATE_EMISSIVEMATERIALSOURCE:
        if (value != D3DMCS_MATERIAL && value != D3DMCS_COLOR1) return DDERR_UNSUPPORTED;
        dev->emissive_source = value;
        return D3D_OK;
    case D3DRENDERSTATE_RANGEFOGENABLE:
    case D3DRENDERSTATE_STENCILENABLE:
    case D3DRENDERSTATE_SPECULARENABLE:
    case D3DRENDERSTATE_COLORKEYENABLE:
    case D3DRENDERSTATE_COLORKEYBLENDENABLE:
    case D3DRENDERSTATE_DITHERENABLE:
    case D3DRENDERSTATE_EDGEANTIALIAS:
    case D3DRENDERSTATE_STIPPLEDALPHA:
    case D3DRENDERSTATE_EXTENTS:
    case D3DRENDERSTATE_CLIPPLANEENABLE:
    case D3DRENDERSTATE_WRAP0:
    case D3DRENDERSTATE_WRAP1:
    case D3DRENDERSTATE_WRAP2:
    case D3DRENDERSTATE_WRAP3:
    case D3DRENDERSTATE_WRAP4:
    case D3DRENDERSTATE_WRAP5:
    case D3DRENDERSTATE_WRAP6:
    case D3DRENDERSTATE_WRAP7:
        return (value == 0u) ? D3D_OK : DDERR_UNSUPPORTED;

    default:
        return DDERR_UNSUPPORTED;
    }
}

static HRESULT STDMETHODCALLTYPE dev_GetRenderState(
    IDirect3DDevice7 *This,
    D3DRENDERSTATETYPE state,
    LPDWORD value)
{
    G9D3DDevice7 *dev = device_from_iface(This);

    if (dev == NULL || value == NULL) {
        return DDERR_INVALIDPARAMS;
    }

    switch (state) {
    case D3DRENDERSTATE_CULLMODE:
        *value = dev->cull_mode;
        return D3D_OK;
    case D3DRENDERSTATE_SHADEMODE:
        *value = dev->shade_mode;
        return D3D_OK;
    case D3DRENDERSTATE_FILLMODE:
        *value = dev->fill_mode;
        return D3D_OK;
    case D3DRENDERSTATE_ZENABLE:
        *value = dev->z_enable;
        return D3D_OK;
    case D3DRENDERSTATE_ZWRITEENABLE:
        *value = dev->z_write_enable;
        return D3D_OK;
    case D3DRENDERSTATE_ZFUNC:
        *value = dev->z_func;
        return D3D_OK;
    case D3DRENDERSTATE_ALPHATESTENABLE:
        *value = dev->alpha_test;
        return D3D_OK;
    case D3DRENDERSTATE_ALPHAREF:
        *value = dev->alpha_ref;
        return D3D_OK;
    case D3DRENDERSTATE_ALPHAFUNC:
        *value = dev->alpha_func;
        return D3D_OK;
    case D3DRENDERSTATE_ALPHABLENDENABLE:
        *value = dev->alpha_blend_enable;
        return D3D_OK;
    case D3DRENDERSTATE_SRCBLEND:
        *value = dev->src_blend;
        return D3D_OK;
    case D3DRENDERSTATE_DESTBLEND:
        *value = dev->dest_blend;
        return D3D_OK;
    case D3DRENDERSTATE_CLIPPING:
        *value = dev->clipping;
        return D3D_OK;
    case D3DRENDERSTATE_LIGHTING:
        *value = dev->lighting;
        return D3D_OK;
    case D3DRENDERSTATE_TEXTUREADDRESS:
    case D3DRENDERSTATE_TEXTUREADDRESSU:
        *value = dev->tss_address_u;
        return D3D_OK;
    case D3DRENDERSTATE_TEXTUREADDRESSV:
        *value = dev->tss_address_v;
        return D3D_OK;
    case D3DRENDERSTATE_COLORVERTEX:
        *value = dev->color_vertex;
        return D3D_OK;
    case D3DRENDERSTATE_AMBIENT:
        *value = dev->ambient;
        return D3D_OK;
    case D3DRENDERSTATE_NORMALIZENORMALS:
        *value = dev->normalize;
        return D3D_OK;
    case D3DRENDERSTATE_DIFFUSEMATERIALSOURCE:
        *value = dev->diffuse_source;
        return D3D_OK;
    case D3DRENDERSTATE_AMBIENTMATERIALSOURCE:
        *value = dev->ambient_source;
        return D3D_OK;
    case D3DRENDERSTATE_EMISSIVEMATERIALSOURCE:
        *value = dev->emissive_source;
        return D3D_OK;
    case D3DRENDERSTATE_TEXTUREPERSPECTIVE: *value = dev->perspective; return D3D_OK;
    case D3DRENDERSTATE_FOGENABLE: *value = dev->fog_enable; return D3D_OK;
    case D3DRENDERSTATE_FOGCOLOR: *value = dev->fog_color; return D3D_OK;
    case D3DRENDERSTATE_FOGVERTEXMODE: *value = dev->fog_mode; return D3D_OK;
    case D3DRENDERSTATE_FOGSTART: copy_bytes(value, &dev->fog_start, 4); return D3D_OK;
    case D3DRENDERSTATE_FOGEND: copy_bytes(value, &dev->fog_end, 4); return D3D_OK;
    case D3DRENDERSTATE_FOGTABLEMODE:
    case D3DRENDERSTATE_ANTIALIAS:
    case D3DRENDERSTATE_VERTEXBLEND:
    case D3DRENDERSTATE_ZBIAS:
    case D3DRENDERSTATE_RANGEFOGENABLE:
    case D3DRENDERSTATE_STENCILENABLE:
    case D3DRENDERSTATE_SPECULARENABLE:
    case D3DRENDERSTATE_COLORKEYENABLE:
    case D3DRENDERSTATE_COLORKEYBLENDENABLE:
    case D3DRENDERSTATE_DITHERENABLE:
    case D3DRENDERSTATE_EDGEANTIALIAS:
    case D3DRENDERSTATE_STIPPLEDALPHA:
    case D3DRENDERSTATE_EXTENTS:
    case D3DRENDERSTATE_CLIPPLANEENABLE:
    case D3DRENDERSTATE_WRAP0:
    case D3DRENDERSTATE_WRAP1:
    case D3DRENDERSTATE_WRAP2:
    case D3DRENDERSTATE_WRAP3:
    case D3DRENDERSTATE_WRAP4:
    case D3DRENDERSTATE_WRAP5:
    case D3DRENDERSTATE_WRAP6:
    case D3DRENDERSTATE_WRAP7:
        *value = 0u;
        return D3D_OK;
    default:
        return DDERR_UNSUPPORTED;
    }
}

static HRESULT STDMETHODCALLTYPE dev_DrawPrimitive(
    IDirect3DDevice7 *This,
    D3DPRIMITIVETYPE primitive_type,
    DWORD fvf,
    void *vertices,
    DWORD vertex_count,
    DWORD flags)
{
    G9D3DDevice7 *dev = device_from_iface(This);
    G9D3DVertexSource src;

    if (dev == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    src.interleaved = (const BYTE *)vertices;
    src.strided = NULL;
    return draw_triangles(dev, primitive_type, fvf, &src, vertex_count,
                          NULL, vertex_count, flags);
}

static HRESULT STDMETHODCALLTYPE dev_DrawIndexedPrimitive(
    IDirect3DDevice7 *This,
    D3DPRIMITIVETYPE primitive_type,
    DWORD fvf,
    void *vertices,
    DWORD vertex_count,
    WORD *indices,
    DWORD index_count,
    DWORD flags)
{
    G9D3DDevice7 *dev = device_from_iface(This);
    G9D3DVertexSource src;

    if (dev == NULL || indices == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    src.interleaved = (const BYTE *)vertices;
    src.strided = NULL;
    return draw_triangles(dev, primitive_type, fvf, &src, vertex_count,
                          indices, index_count, flags);
}

static HRESULT STDMETHODCALLTYPE dev_DrawPrimitiveStrided(
    IDirect3DDevice7 *This,
    D3DPRIMITIVETYPE primitive_type,
    DWORD fvf,
    D3DDRAWPRIMITIVESTRIDEDDATA *strided_data,
    DWORD vertex_count,
    DWORD flags)
{
    G9D3DDevice7 *dev = device_from_iface(This);
    G9D3DVertexSource src;

    if (dev == NULL || strided_data == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    src.interleaved = NULL;
    src.strided = strided_data;
    return draw_triangles(dev, primitive_type, fvf, &src, vertex_count,
                          NULL, vertex_count, flags);
}

static HRESULT STDMETHODCALLTYPE dev_DrawIndexedPrimitiveStrided(
    IDirect3DDevice7 *This,
    D3DPRIMITIVETYPE primitive_type,
    DWORD fvf,
    D3DDRAWPRIMITIVESTRIDEDDATA *strided_data,
    DWORD vertex_count,
    WORD *indices,
    DWORD index_count,
    DWORD flags)
{
    G9D3DDevice7 *dev = device_from_iface(This);
    G9D3DVertexSource src;

    if (dev == NULL || strided_data == NULL || indices == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    src.interleaved = NULL;
    src.strided = strided_data;
    return draw_triangles(dev, primitive_type, fvf, &src, vertex_count,
                          indices, index_count, flags);
}

static HRESULT STDMETHODCALLTYPE dev_ValidateDevice(
    IDirect3DDevice7 *This,
    LPDWORD lpdwPasses)
{
    G9D3DDevice7 *dev = device_from_iface(This);
    G9D3DDrawState state;
    HRESULT hr;

    if (dev == NULL || lpdwPasses == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    hr = resolve_draw_state(dev, &state);
    if (FAILED(hr)) {
        *lpdwPasses = 0u;
        return hr;
    }
    *lpdwPasses = 1u;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_GetTexture(
    IDirect3DDevice7 *This,
    DWORD stage,
    IDirectDrawSurface7 **surface)
{
    G9D3DDevice7 *dev = device_from_iface(This);

    if (surface == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    *surface = NULL;
    if (dev == NULL || stage >= G9D3D_MAX_STAGES) {
        return DDERR_INVALIDPARAMS;
    }
    if (stage != 0u) {
        return DDERR_UNSUPPORTED;
    }
    if (dev->tex0 != NULL) {
        IDirectDrawSurface7_AddRef(dev->tex0);
        *surface = dev->tex0;
    }
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_SetTexture(
    IDirect3DDevice7 *This,
    DWORD stage,
    IDirectDrawSurface7 *surface)
{
    G9D3DDevice7 *dev = device_from_iface(This);
    DDSURFACEDESC2 ddsd;
    DDSURFACEDESC2 lock_desc;
    DWORD fmt;
    DWORD w, h;
    DWORD has_alpha;
    LONG pitch;
    DWORD x, y;
    const BYTE *src_base;
    IDirectDrawSurface7 *old_tex;
    HRESULT hr;

    if (dev == NULL || stage >= G9D3D_MAX_STAGES) {
        return DDERR_INVALIDPARAMS;
    }
    if (stage != 0u) {
        return DDERR_UNSUPPORTED;
    }

    if (surface == NULL) {
        old_tex = dev->tex0;
        dev->tex0 = NULL;
        dev->tex0_w = 0u;
        dev->tex0_h = 0u;
        dev->tex0_has_alpha = 0u;
        if (old_tex != NULL) {
            IDirectDrawSurface7_Release(old_tex);
        }
        return D3D_OK;
    }

    if (surface->lpVtbl == NULL) {
        return DDERR_INVALIDPARAMS;
    }

    zero_bytes(&ddsd, (DWORD)sizeof(ddsd));
    ddsd.dwSize = (DWORD)sizeof(ddsd);
    hr = IDirectDrawSurface7_GetSurfaceDesc(surface, &ddsd);
    if (FAILED(hr)) {
        return hr;
    }

    if ((ddsd.dwFlags & (DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT)) !=
        (DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT)) {
        return DDERR_INVALIDPARAMS;
    }
    if ((ddsd.dwFlags & DDSD_MIPMAPCOUNT) != 0u && ddsd.dwMipMapCount > 1u) {
        return DDERR_UNSUPPORTED;
    }
    if ((ddsd.dwFlags & DDSD_CAPS) != 0u) {
        if ((ddsd.ddsCaps.dwCaps2 & DDSCAPS2_CUBEMAP) != 0u) {
            return DDERR_UNSUPPORTED;
        }
        if ((ddsd.ddsCaps.dwCaps & DDSCAPS_ZBUFFER) != 0u) {
            return DDERR_INVALIDPARAMS;
        }
    }

    w = ddsd.dwWidth;
    h = ddsd.dwHeight;
    if (w == 0u || h == 0u || w > G9D3D_MAX_TEX_DIM || h > G9D3D_MAX_TEX_DIM) {
        return D3DERR_TEXTURE_BADSIZE;
    }

    fmt = classify_tex_pixel_format(&ddsd.ddpfPixelFormat);
    if (fmt == G9D3D_TEXFMT_NONE) {
        return D3DERR_WRONGTEXTUREFORMAT;
    }
    has_alpha = (fmt == G9D3D_TEXFMT_A8R8G8B8 || fmt == G9D3D_TEXFMT_A8B8G8R8) ? 1u : 0u;

    zero_bytes(&lock_desc, (DWORD)sizeof(lock_desc));
    lock_desc.dwSize = (DWORD)sizeof(lock_desc);
    hr = IDirectDrawSurface7_Lock(surface, NULL, &lock_desc,
                                  (DWORD)(DDLOCK_READONLY | DDLOCK_WAIT), NULL);
    if (FAILED(hr)) {
        return hr;
    }

    DWORD bpp = fmt == G9D3D_TEXFMT_RGB565 ? 2u : 4u;
    if ((lock_desc.dwFlags & DDSD_PITCH) != 0u || lock_desc.lPitch != 0) {
        pitch = lock_desc.lPitch;
    } else if ((ddsd.dwFlags & DDSD_PITCH) != 0u) {
        pitch = ddsd.lPitch;
    } else {
        pitch = (LONG)(w * bpp);
    }

    if (lock_desc.lpSurface == NULL ||
        pitch < (LONG)(w * bpp) ||
        (DWORD)pitch > G9D3D_TEX_MAX_PITCH) {
        (void)IDirectDrawSurface7_Unlock(surface, NULL);
        return DDERR_INVALIDPARAMS;
    }

    src_base = (const BYTE *)lock_desc.lpSurface;
    for (y = 0u; y < h; ++y) {
        const BYTE *row = src_base + y * (DWORD)pitch;
        unsigned *dst_row = &g_tex_upload[y * w];
        for (x = 0u; x < w; ++x) {
            const BYTE *p = row + x * bpp;
            if (fmt == G9D3D_TEXFMT_RGB565) {
                dst_row[x] = g9_unpack565((unsigned)p[0] | ((unsigned)p[1]<<8));
                continue;
            }
            unsigned px = (unsigned)p[0] |
                          ((unsigned)p[1] << 8) |
                          ((unsigned)p[2] << 16) |
                          ((unsigned)p[3] << 24);
            if (fmt == G9D3D_TEXFMT_A8R8G8B8) {
                dst_row[x] = px;
            } else if (fmt == G9D3D_TEXFMT_X8R8G8B8) {
                dst_row[x] = 0xFF000000u | (px & 0x00FFFFFFu);
            } else if (fmt == G9D3D_TEXFMT_A8B8G8R8) {
                dst_row[x] = (px & 0xFF00FF00u) |
                             ((px & 0x000000FFu) << 16) |
                             ((px & 0x00FF0000u) >> 16);
            } else {
                dst_row[x] = 0xFF000000u |
                             (px & 0x0000FF00u) |
                             ((px & 0x000000FFu) << 16) |
                             ((px & 0x00FF0000u) >> 16);
            }
        }
    }

    hr = IDirectDrawSurface7_Unlock(surface, NULL);
    if (FAILED(hr)) {
        return hr;
    }

    if (!g9_texture((unsigned)w, (unsigned)h, g_tex_upload)) {
        return DDERR_GENERIC;
    }

    /* AddRef new texture before releasing old texture so self-rebind is safe. */
    IDirectDrawSurface7_AddRef(surface);
    old_tex = dev->tex0;
    dev->tex0 = surface;
    dev->tex0_w = w;
    dev->tex0_h = h;
    dev->tex0_has_alpha = has_alpha;
    if (old_tex != NULL) {
        IDirectDrawSurface7_Release(old_tex);
    }
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_GetTextureStageState(
    IDirect3DDevice7 *This,
    DWORD stage,
    D3DTEXTURESTAGESTATETYPE type,
    LPDWORD state)
{
    G9D3DDevice7 *dev = device_from_iface(This);

    if (dev == NULL || state == NULL || stage >= G9D3D_MAX_STAGES) {
        return DDERR_INVALIDPARAMS;
    }
    if (stage != 0u) {
        if (type == D3DTSS_COLOROP || type == D3DTSS_ALPHAOP) {
            *state = (DWORD)D3DTOP_DISABLE;
            return D3D_OK;
        }
        return DDERR_UNSUPPORTED;
    }

    switch (type) {
    case D3DTSS_COLOROP:
        *state = dev->tss_colorop;
        return D3D_OK;
    case D3DTSS_COLORARG1:
        *state = dev->tss_colorarg1;
        return D3D_OK;
    case D3DTSS_COLORARG2:
        *state = dev->tss_colorarg2;
        return D3D_OK;
    case D3DTSS_ALPHAOP:
        *state = dev->tss_alphaop;
        return D3D_OK;
    case D3DTSS_ALPHAARG1:
        *state = dev->tss_alphaarg1;
        return D3D_OK;
    case D3DTSS_ALPHAARG2:
        *state = dev->tss_alphaarg2;
        return D3D_OK;
    case D3DTSS_TEXCOORDINDEX:
        *state = 0u;
        return D3D_OK;
    case D3DTSS_ADDRESS:
    case D3DTSS_ADDRESSU:
        *state = dev->tss_address_u;
        return D3D_OK;
    case D3DTSS_ADDRESSV:
        *state = dev->tss_address_v;
        return D3D_OK;
    case D3DTSS_MAGFILTER:
        *state = dev->tss_magfilter;
        return D3D_OK;
    case D3DTSS_MINFILTER:
        *state = dev->tss_minfilter;
        return D3D_OK;
    case D3DTSS_MIPFILTER:
        *state = dev->tss_mipfilter;
        return D3D_OK;
    case D3DTSS_MAXMIPLEVEL:
        *state = 0u;
        return D3D_OK;
    case D3DTSS_MAXANISOTROPY:
        *state = 1u;
        return D3D_OK;
    case D3DTSS_TEXTURETRANSFORMFLAGS:
        *state = (DWORD)D3DTTFF_DISABLE;
        return D3D_OK;
    case D3DTSS_BUMPENVMAT00:
    case D3DTSS_BUMPENVMAT01:
    case D3DTSS_BUMPENVMAT10:
    case D3DTSS_BUMPENVMAT11:
    case D3DTSS_BORDERCOLOR:
    case D3DTSS_MIPMAPLODBIAS:
    case D3DTSS_BUMPENVLSCALE:
    case D3DTSS_BUMPENVLOFFSET:
        return DDERR_UNSUPPORTED;
    default:
        return DDERR_INVALIDPARAMS;
    }
}

static HRESULT STDMETHODCALLTYPE dev_SetTextureStageState(
    IDirect3DDevice7 *This,
    DWORD stage,
    D3DTEXTURESTAGESTATETYPE type,
    DWORD state)
{
    G9D3DDevice7 *dev = device_from_iface(This);
    HRESULT hr;

    if (dev == NULL || stage >= G9D3D_MAX_STAGES) {
        return DDERR_INVALIDPARAMS;
    }
    if (stage != 0u) {
        if ((type == D3DTSS_COLOROP || type == D3DTSS_ALPHAOP) &&
            state == (DWORD)D3DTOP_DISABLE) {
            return D3D_OK;
        }
        return DDERR_UNSUPPORTED;
    }

    switch (type) {
    case D3DTSS_COLOROP:
        hr = validate_tex_op(state);
        if (SUCCEEDED(hr)) {
            dev->tss_colorop = state;
        }
        return hr;

    case D3DTSS_COLORARG1:
        hr = validate_tex_arg(state);
        if (SUCCEEDED(hr)) {
            dev->tss_colorarg1 = state;
        }
        return hr;

    case D3DTSS_COLORARG2:
        hr = validate_tex_arg(state);
        if (SUCCEEDED(hr)) {
            dev->tss_colorarg2 = state;
        }
        return hr;

    case D3DTSS_ALPHAOP:
        hr = validate_tex_op(state);
        if (SUCCEEDED(hr)) {
            dev->tss_alphaop = state;
        }
        return hr;

    case D3DTSS_ALPHAARG1:
        hr = validate_tex_arg(state);
        if (SUCCEEDED(hr)) {
            dev->tss_alphaarg1 = state;
        }
        return hr;

    case D3DTSS_ALPHAARG2:
        hr = validate_tex_arg(state);
        if (SUCCEEDED(hr)) {
            dev->tss_alphaarg2 = state;
        }
        return hr;

    case D3DTSS_TEXCOORDINDEX: {
        DWORD idx = state & 0x0000FFFFu;
        DWORD gen = state & 0xFFFF0000u;
        if (state == 0u) {
            return D3D_OK;
        }
        if (idx < G9D3D_MAX_STAGES &&
            (gen == D3DTSS_TCI_PASSTHRU ||
             gen == D3DTSS_TCI_CAMERASPACENORMAL ||
             gen == D3DTSS_TCI_CAMERASPACEPOSITION ||
             gen == D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR)) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;
    }

    case D3DTSS_ADDRESS:
        hr = validate_tex_address(state);
        if (SUCCEEDED(hr)) {
            dev->tss_address_u = state;
            dev->tss_address_v = state;
        }
        return hr;

    case D3DTSS_ADDRESSU:
        hr = validate_tex_address(state);
        if (SUCCEEDED(hr)) {
            dev->tss_address_u = state;
        }
        return hr;

    case D3DTSS_ADDRESSV:
        hr = validate_tex_address(state);
        if (SUCCEEDED(hr)) {
            dev->tss_address_v = state;
        }
        return hr;

    case D3DTSS_MAGFILTER:
        if (state == (DWORD)D3DTFG_POINT || state == (DWORD)D3DTFG_LINEAR) {
            dev->tss_magfilter = state;
            return D3D_OK;
        }
        if (state >= (DWORD)D3DTFG_POINT && state <= (DWORD)D3DTFG_ANISOTROPIC) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;

    case D3DTSS_MINFILTER:
        if (state == (DWORD)D3DTFN_POINT || state == (DWORD)D3DTFN_LINEAR) {
            dev->tss_minfilter = state;
            return D3D_OK;
        }
        if (state >= (DWORD)D3DTFN_POINT && state <= (DWORD)D3DTFN_ANISOTROPIC) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;

    case D3DTSS_MIPFILTER:
        if (state == (DWORD)D3DTFP_NONE) {
            dev->tss_mipfilter = state;
            return D3D_OK;
        }
        if (state >= (DWORD)D3DTFP_NONE && state <= (DWORD)D3DTFP_LINEAR) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;

    case D3DTSS_MAXMIPLEVEL:
        return (state == 0u) ? D3D_OK : DDERR_UNSUPPORTED;

    case D3DTSS_MAXANISOTROPY:
        if (state == 1u) {
            return D3D_OK;
        }
        return (state == 0u) ? DDERR_INVALIDPARAMS : DDERR_UNSUPPORTED;

    case D3DTSS_TEXTURETRANSFORMFLAGS: {
        DWORD count = state & ~(DWORD)D3DTTFF_PROJECTED;
        if (state == (DWORD)D3DTTFF_DISABLE) {
            return D3D_OK;
        }
        if (count <= (DWORD)D3DTTFF_COUNT4) {
            return DDERR_UNSUPPORTED;
        }
        return DDERR_INVALIDPARAMS;
    }

    case D3DTSS_BUMPENVMAT00:
    case D3DTSS_BUMPENVMAT01:
    case D3DTSS_BUMPENVMAT10:
    case D3DTSS_BUMPENVMAT11:
    case D3DTSS_BORDERCOLOR:
    case D3DTSS_MIPMAPLODBIAS:
    case D3DTSS_BUMPENVLSCALE:
    case D3DTSS_BUMPENVLOFFSET:
        return DDERR_UNSUPPORTED;

    default:
        return DDERR_INVALIDPARAMS;
    }
}

/* =========================================================================
 * Explicitly unsupported IDirect3DDevice7 methods (exact stdcall signatures)
 * ========================================================================= */

static HRESULT STDMETHODCALLTYPE dev_GetDirect3D(IDirect3DDevice7 *This, IDirect3D7 **d3d) {
    (void)This;
    if (d3d != NULL) {
        *d3d = NULL;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_SetRenderTarget(
    IDirect3DDevice7 *This,
    IDirectDrawSurface7 *surface,
    DWORD flags)
{
    (void)This; (void)surface; (void)flags;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_GetRenderTarget(
    IDirect3DDevice7 *This,
    IDirectDrawSurface7 **surface)
{
    (void)This;
    if (surface != NULL) {
        *surface = NULL;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_BeginStateBlock(IDirect3DDevice7 *This) {
    (void)This;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_EndStateBlock(IDirect3DDevice7 *This, LPDWORD handle) {
    (void)This;
    if (handle != NULL) {
        *handle = 0u;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_PreLoad(IDirect3DDevice7 *This, IDirectDrawSurface7 *surface) {
    (void)This; (void)surface;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_SetClipStatus(
    IDirect3DDevice7 *This,
    D3DCLIPSTATUS *clip_status)
{
    (void)This; (void)clip_status;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_GetClipStatus(
    IDirect3DDevice7 *This,
    D3DCLIPSTATUS *clip_status)
{
    (void)This; (void)clip_status;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_DrawPrimitiveVB(
    IDirect3DDevice7 *This,
    D3DPRIMITIVETYPE primitive_type,
    struct IDirect3DVertexBuffer7 *vb,
    DWORD start_vertex,
    DWORD vertex_count,
    DWORD flags)
{
    (void)This; (void)primitive_type; (void)vb;
    (void)start_vertex; (void)vertex_count; (void)flags;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_DrawIndexedPrimitiveVB(
    IDirect3DDevice7 *This,
    D3DPRIMITIVETYPE primitive_type,
    struct IDirect3DVertexBuffer7 *vb,
    DWORD start_vertex,
    DWORD vertex_count,
    WORD *indices,
    DWORD index_count,
    DWORD flags)
{
    (void)This; (void)primitive_type; (void)vb;
    (void)start_vertex; (void)vertex_count; (void)indices;
    (void)index_count; (void)flags;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_ComputeSphereVisibility(
    IDirect3DDevice7 *This,
    D3DVECTOR *centers,
    D3DVALUE *radii,
    DWORD sphere_count,
    DWORD flags,
    DWORD *ret)
{
    (void)This; (void)centers; (void)radii; (void)sphere_count; (void)flags; (void)ret;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_ApplyStateBlock(IDirect3DDevice7 *This, DWORD handle) {
    (void)This; (void)handle;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_CaptureStateBlock(IDirect3DDevice7 *This, DWORD handle) {
    (void)This; (void)handle;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_DeleteStateBlock(IDirect3DDevice7 *This, DWORD handle) {
    (void)This; (void)handle;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_CreateStateBlock(
    IDirect3DDevice7 *This,
    D3DSTATEBLOCKTYPE type,
    LPDWORD handle)
{
    (void)This; (void)type;
    if (handle != NULL) {
        *handle = 0u;
    }
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_Load(
    IDirect3DDevice7 *This,
    IDirectDrawSurface7 *dst_surface,
    POINT *dst_point,
    IDirectDrawSurface7 *src_surface,
    RECT *src_rect,
    DWORD flags)
{
    (void)This; (void)dst_surface; (void)dst_point;
    (void)src_surface; (void)src_rect; (void)flags;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_SetClipPlane(
    IDirect3DDevice7 *This,
    DWORD idx,
    D3DVALUE *plane_eq)
{
    (void)This; (void)idx; (void)plane_eq;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_GetClipPlane(
    IDirect3DDevice7 *This,
    DWORD idx,
    D3DVALUE *plane_eq)
{
    (void)This; (void)idx; (void)plane_eq;
    return DDERR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dev_GetInfo(
    IDirect3DDevice7 *This,
    DWORD info_id,
    void *info,
    DWORD info_size)
{
    (void)This; (void)info_id; (void)info; (void)info_size;
    return DDERR_UNSUPPORTED;
}

/* Complete 49-entry Direct3D 7 IDirect3DDevice7 COM vtable. */
static const IDirect3DDevice7Vtbl g_device_vtbl = {
    dev_QueryInterface,
    dev_AddRef,
    dev_Release,
    dev_GetCaps,
    dev_EnumTextureFormats,
    dev_BeginScene,
    dev_EndScene,
    dev_GetDirect3D,
    dev_SetRenderTarget,
    dev_GetRenderTarget,
    dev_Clear,
    dev_SetTransform,
    dev_GetTransform,
    dev_SetViewport,
    dev_MultiplyTransform,
    dev_GetViewport,
    dev_SetMaterial,
    dev_GetMaterial,
    dev_SetLight,
    dev_GetLight,
    dev_SetRenderState,
    dev_GetRenderState,
    dev_BeginStateBlock,
    dev_EndStateBlock,
    dev_PreLoad,
    dev_DrawPrimitive,
    dev_DrawIndexedPrimitive,
    dev_SetClipStatus,
    dev_GetClipStatus,
    dev_DrawPrimitiveStrided,
    dev_DrawIndexedPrimitiveStrided,
    dev_DrawPrimitiveVB,
    dev_DrawIndexedPrimitiveVB,
    dev_ComputeSphereVisibility,
    dev_GetTexture,
    dev_SetTexture,
    dev_GetTextureStageState,
    dev_SetTextureStageState,
    dev_ValidateDevice,
    dev_ApplyStateBlock,
    dev_CaptureStateBlock,
    dev_DeleteStateBlock,
    dev_CreateStateBlock,
    dev_Load,
    dev_LightEnable,
    dev_GetLightEnable,
    dev_SetClipPlane,
    dev_GetClipPlane,
    dev_GetInfo
};

/* =========================================================================
 * Glass9x D3D7 Factory, Present, Readback, and DLL Entry Point
 * ========================================================================= */

HRESULT WINAPI G9D3DCreateDevice7(DWORD width, DWORD height, IDirect3DDevice7 **ppDevice) {
    if (ppDevice == NULL) {
        return E_POINTER;
    }
    *ppDevice = NULL;

    if (width == 0u || height == 0u ||
        width > G9D3D_MAX_WIDTH || height > G9D3D_MAX_HEIGHT) {
        return DDERR_INVALIDPARAMS;
    }
    if (g_device.active != 0u) {
        return D3DERR_INITFAILED;
    }
    if (!g9_begin((unsigned)width, (unsigned)height)) {
        return D3DERR_INITFAILED;
    }

    zero_bytes(&g_device, (DWORD)sizeof(g_device));
    g_device.iface.lpVtbl = (IDirect3DDevice7Vtbl *)&g_device_vtbl;
    g_device.refcount = 1;
    g_device.active = 1u;
    g_device.in_scene = 0u;
    g_device.width = width;
    g_device.height = height;
    g_device.viewport.dwX = 0u;
    g_device.viewport.dwY = 0u;
    g_device.viewport.dwWidth = width;
    g_device.viewport.dwHeight = height;
    g_device.viewport.dvMinZ = 0.0f;
    g_device.viewport.dvMaxZ = 1.0f;
    g9d3d_mat_identity(&g_device.mat_world);
    g9d3d_mat_identity(&g_device.mat_view);
    g9d3d_mat_identity(&g_device.mat_proj);
    g9d3d_mat_identity(&g_device.mat_wvp);
    g_device.wvp_dirty = 0u;
    g_device.cull_mode = D3DCULL_CCW;
    g_device.shade_mode = D3DSHADE_GOURAUD;
    g_device.fill_mode = D3DFILL_SOLID;
    g_device.z_enable = D3DZB_FALSE;
    g_device.z_write_enable = 1u;
    g_device.z_func = (DWORD)D3DCMP_LESSEQUAL;
    g_device.alpha_test = 0u;
    g_device.alpha_ref = 0u;
    g_device.alpha_func = D3DCMP_ALWAYS;
    g_device.alpha_blend_enable = 0u;
    g_device.src_blend = (DWORD)D3DBLEND_ONE;
    g_device.dest_blend = (DWORD)D3DBLEND_ZERO;
    g_device.perspective = 1u;
    g_device.fog_end = 1.0f;
    g_device.clipping = 1u;
    g_device.lighting = 1u;
    g_device.color_vertex = 1u;
    g_device.diffuse_source = D3DMCS_COLOR1;
    g_device.material.diffuse.r = g_device.material.diffuse.g = 1.0f;
    g_device.material.diffuse.b = g_device.material.diffuse.a = 1.0f;
    g_device.material.ambient = g_device.material.diffuse;
    g_device.tex0 = NULL;
    g_device.tex0_w = 0u;
    g_device.tex0_h = 0u;
    g_device.tex0_has_alpha = 0u;
    g_device.tss_colorop = (DWORD)D3DTOP_MODULATE;
    g_device.tss_colorarg1 = D3DTA_TEXTURE;
    g_device.tss_colorarg2 = D3DTA_CURRENT;
    g_device.tss_alphaop = (DWORD)D3DTOP_SELECTARG1;
    g_device.tss_alphaarg1 = D3DTA_TEXTURE;
    g_device.tss_alphaarg2 = D3DTA_CURRENT;
    g_device.tss_address_u = (DWORD)D3DTADDRESS_WRAP;
    g_device.tss_address_v = (DWORD)D3DTADDRESS_WRAP;
    g_device.tss_magfilter = (DWORD)D3DTFG_POINT;
    g_device.tss_minfilter = (DWORD)D3DTFN_POINT;
    g_device.tss_mipfilter = (DWORD)D3DTFP_NONE;

    *ppDevice = &g_device.iface;
    return D3D_OK;
}

HRESULT WINAPI G9D3DPresent(IDirect3DDevice7 *pDevice, HDC hdc, INT x, INT y) {
    G9D3DDevice7 *dev = device_from_iface(pDevice);

    if (dev == NULL) {
        return DDERR_INVALIDPARAMS;
    }
    if (dev->in_scene != 0u) {
        return D3DERR_SCENE_IN_SCENE;
    }
    if (!g9_present((void *)hdc, (int)x, (int)y)) {
        return DDERR_GENERIC;
    }
    return D3D_OK;
}

HRESULT WINAPI G9D3DReadPixel(
    IDirect3DDevice7 *pDevice,
    DWORD x,
    DWORD y,
    D3DCOLOR *pColor)
{
    G9D3DDevice7 *dev = device_from_iface(pDevice);
    unsigned argb = 0u;

    if (pColor == NULL) {
        return E_POINTER;
    }
    if (dev == NULL || x >= dev->width || y >= dev->height) {
        return DDERR_INVALIDPARAMS;
    }
    if (dev->in_scene != 0u) {
        return D3DERR_SCENE_IN_SCENE;
    }
    if (!g9_read((unsigned)x, (unsigned)y, &argb)) {
        return DDERR_GENERIC;
    }
    *pColor = (D3DCOLOR)argb;
    return D3D_OK;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_data_anchor ^= 1u;
        DisableThreadLibraryCalls(hinst);
    } else if (reason == DLL_PROCESS_DETACH) {
        /* Only call G9XGPU.DLL on explicit FreeLibrary (reserved == NULL).
         * Do not invoke external COM Release under the OS loader lock. */
        if (reserved == NULL && g_device.active != 0u) {
            g_device.tex0 = NULL;
            g_device.in_scene = 0u;
            g_device.active = 0u;
            g_device.refcount = 0;
            g9_end();
        }
    }
    return TRUE;
}
