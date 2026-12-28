/* Glass9x G9XGL.DLL: original app-local Win32 i486 OpenGL 1.1-style
 * fixed-function frontend backed dynamically by G9XGPU.DLL (../g9xgpu.h).
 *
 * Design boundaries:
 * - App-local DLL, NOT a system OPENGL32.DLL replacement.
 * - Freestanding / no CRT, pure i486 + x87, PE32 subsystem 4.0 (Win95/98/Me).
 * - One context per client process (matches G9XGPU.DLL backend constraint).
 * - Max surface 640x480, opaque 0xFFRRGGBB color buffer, 16-bit depth buffer
 *   (all eight comparisons), blending (lightmaps, addition, GL_SRC_ALPHA /
 *   GL_ONE_MINUS_SRC_ALPHA and GL_ONE / GL_ZERO), 2D RGBA textures up to
 *   131072 texels (nearest or linear filtering, perspective UVs, GL_REPEAT
 *   or GL_CLAMP/GL_CLAMP_TO_EDGE, GL_MODULATE or GL_REPLACE), and affine
 *   Gouraud/flat shaded triangles (and triangle-decomposed strips/fans/quads/
 *   polygons).
 * - Legacy untextured opaque non-depth draws continue to route through
 *   g9_triangle(); extended draws route through g9_triangle_ex().
 * - No stencil buffer or trilinear filtering. Unsupported operations return
 *   GL_INVALID_OPERATION (or GL_INVALID_ENUM for unknown enums).
 */
#define _GDI32_
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef WINVER
#define WINVER 0x0400
#endif

#include <windows.h>
#include <GL/gl.h>
#include "../g9xgpu.h"
#include "../sampling.h"
#include "g9xgl.h"
#include "arrays.h"

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

#define G9GL_MAX_W          640u
#define G9GL_MAX_H          480u
#define G9GL_MAX_TEX_SIZE   256u
#define G9GL_MAX_TEXTURES   2048u
#define G9GL_MV_STACK_MAX   32u
#define G9GL_PROJ_STACK_MAX 8u
#define G9GL_CLIP_MAX_VERTS 12u
#define G9GL_SCR_MAX_VERTS  16u

enum {
    G9GL_TEX_FMT_RGBA = 0,
    G9GL_TEX_FMT_RGB,
    G9GL_TEX_FMT_LUMINANCE,
    G9GL_TEX_FMT_LUMINANCE_ALPHA,
    G9GL_TEX_FMT_ALPHA
};

/* Non-const initialized global guarantees a non-zero PE32 BaseOfData,
 * required by the Windows 95/98/Me loader. */
static volatile DWORD g_data_anchor = 0x39474C31u;

typedef struct {
    float x, y, z, w;
    float r, g, b, a;
    float u, v;
} ClipVert;

typedef struct {
    float x, y, z;
    float r, g, b, a;
    float u, v, invw;
} ScreenVert;

/* Rectangular atlases can be up to 1024 pixels on one axis. */
#define G9GL_LEVELS 11
typedef struct {
    unsigned width, height;
    int internal_mode;
    GLint internal_format;
    unsigned *argb;
} G9GlLevel;

typedef struct {
    int used, instantiated;
    GLuint name;
    unsigned gen;
    G9GlLevel image[G9GL_LEVELS];
    GLenum wrap_s;
    GLenum wrap_t;
    GLenum min_filter;
    GLenum mag_filter;
} G9GlTexObj;

#define G9GL_CLIENT_DEPTH 16u
typedef struct {
    GLbitfield mask;
    G9GlClientArrayState arrays;
    GLint pack, unpack;
} G9ClientSlot;

typedef struct {
    unsigned client_depth;
    G9ClientSlot client_stack[G9GL_CLIENT_DEPTH];
    int allocated;
    int offscreen;
    int double_buffer;
    DWORD owner_thread;
    HDC hdc;

    unsigned fb_width;
    unsigned fb_height;

    /* Viewport (OpenGL bottom-left origin) & depth range */
    GLint vp_x, vp_y;
    GLsizei vp_w, vp_h;
    float depth_near, depth_far;

    /* Scissor (OpenGL bottom-left origin) */
    int scissor_enabled;
    GLint sc_x, sc_y;
    GLsizei sc_w, sc_h;

    /* Clear & current vertex attributes */
    float clear_rgba[4];
    unsigned clear_argb;
    float clear_depth;
    float cur_color[4];
    float cur_texcoord[4];
    float cur_normal[3];
    float cur_index;
    int cur_edge_flag;

    /* Client vertex array state (OpenGL 1.1 Section 2.8) */
    G9GlClientArrayState arrays;

    /* Depth state */
    int depth_test_enabled;
    int depth_mask;
    GLenum depth_func;

    /* Blend state */
    int alpha_test;
    GLenum alpha_func;
    GLfloat alpha_ref;
    int blend_enabled;
    GLenum blend_src;
    GLenum blend_dst;

    /* 2D texture state & object table (slot 0 is default texture name 0) */
    int tex2d_enabled;
    GLenum tex_env_mode;
    unsigned bound_tex_slot;
    GLuint next_tex_name;
    G9GlTexObj textures[G9GL_MAX_TEXTURES];
    int gpu_tex_valid;
    GLuint gpu_tex_name;
    unsigned gpu_tex_gen, gpu_tex_level;

    /* Culling & shading */
    int cull_enabled;
    GLenum cull_mode;
    GLenum front_face;
    GLenum shade_model;
    GLfloat line_width, point_size;

    /* Pixel pack & unpack alignment */
    GLint pack_alignment;
    GLint unpack_alignment;

    /* Matrix stacks (column-major 4x4) */
    GLenum matrix_mode;
    float mv_stack[G9GL_MV_STACK_MAX][16];
    unsigned mv_top;
    float proj_stack[G9GL_PROJ_STACK_MAX][16];
    unsigned proj_top;
    float mvp[16];
    int mvp_dirty;

    /* Immediate-mode primitive assembly */
    int in_begin;
    GLenum prim_mode;
    unsigned prim_count;
    unsigned strip_parity;
    ClipVert v_first;
    ClipVert v_buf[4];

    /* Latched OpenGL error */
    GLenum error;
} G9GlContext;

static void game_reset(void);
static int game_get(GLenum, GLfloat *);
static int game_enable(GLenum, int);
static int game_is_enabled(GLenum, int *);
static int game_submit_stippled_triangle(G9GlContext *, const ScreenVert *,
    const ScreenVert *, const ScreenVert *, float, float, float, float, unsigned, unsigned);
static void light_reset(void);
static int light_get(GLenum, GLfloat *);
static int light_enable(GLenum, int);
static inline int light_is_enabled(GLenum, GLboolean *);
static void light_vertex(G9GlContext *, ClipVert *, const float *, const float *);
static GLenum drawable_buffer(const G9GlContext *);
static G9GlContext g_ctx;
static G9GlContext *g_current;

/* Track last pixel format applied via wglSetPixelFormat (single-context scope).
 * g_in_gdi_pf_query prevents GDI32 <-> OPENGL32 recursion on Win9x when
 * g9xgl.c is linked into an app-local OPENGL32.DLL. */
static HDC g_pf_hdc;
static int g_pf_index;
static int g_pf_double_buffer;
static int g_in_gdi_pf_query;

/* ---- Freestanding memory & math helpers (no CRT, no libm, pure i486) ---- */

static void zero_bytes(void *ptr, unsigned n) {
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    unsigned i;
    for (i = 0u; i < n; i++)
        p[i] = 0u;
}

static void copy_mat(float *dst, const float *src) {
    unsigned i;
    for (i = 0u; i < 16u; i++)
        dst[i] = src[i];
}

static void identity_mat(float *m) {
    unsigned i;
    for (i = 0u; i < 16u; i++)
        m[i] = 0.0f;
    m[0] = 1.0f;
    m[5] = 1.0f;
    m[10] = 1.0f;
    m[15] = 1.0f;
}

/* Column-major 4x4 multiply: out = a * b (out may alias a or b). */
static void mul_mat(float *out, const float *a, const float *b) {
    float tmp[16];
    unsigned c, r, k;
    for (c = 0u; c < 4u; c++) {
        for (r = 0u; r < 4u; r++) {
            float sum = 0.0f;
            for (k = 0u; k < 4u; k++)
                sum += a[k * 4u + r] * b[c * 4u + k];
            tmp[c * 4u + r] = sum;
        }
    }
    copy_mat(out, tmp);
}

static float clamp01f(float v) {
    if (v <= 0.0f) return 0.0f;
    if (v >= 1.0f) return 1.0f;
    return v;
}

static int is_finite_f(float v) {
    return (v >= -1.0e30f) && (v <= 1.0e30f);
}

static unsigned float_to_u8(float v) {
    if (v <= 0.0f) return 0u;
    if (v >= 1.0f) return 255u;
    return (unsigned)(int)(v * 255.0f + 0.5f);
}

static unsigned pack_argb(float r, float g, float b) {
    unsigned ur = float_to_u8(r);
    unsigned ug = float_to_u8(g);
    unsigned ub = float_to_u8(b);
    return 0xFF000000u | (ur << 16) | (ug << 8) | ub;
}

static unsigned pack_argba(float r, float g, float b, float a) {
    unsigned ua = float_to_u8(a);
    unsigned ur = float_to_u8(r);
    unsigned ug = float_to_u8(g);
    unsigned ub = float_to_u8(b);
    return (ua << 24) | (ur << 16) | (ug << 8) | ub;
}

/* Pure C IEEE-754 single-precision sqrt via Newton-Raphson (no libm). */
static float g9_sqrtf(float x) {
    union { float f; unsigned u; } cvt;
    float y;
    unsigned i;
    if (!(x > 0.0f))
        return 0.0f;
    cvt.f = x;
    cvt.u = (cvt.u >> 1) + 0x1FC00000u;
    y = cvt.f;
    for (i = 0u; i < 5u; i++)
        y = 0.5f * (y + x / y);
    return y;
}

/* Exact quadrant-reduced degree sin/cos using double-precision Taylor series
 * on [-45, +45] degrees (max error < 1e-10; exact on 90-degree multiples). */
static void g9_sincos_deg(double deg, float *out_sin, float *out_cos) {
    static const double PI_OVER_180 = 0.01745329251994329577;
    double turns, rem, r, r2, s, c;
    int q;

    if (!(deg >= -1.0e12 && deg <= 1.0e12)) {
        *out_sin = 0.0f;
        *out_cos = 1.0f;
        return;
    }

    /* Reduce deg into [-180, 180] via integer number of 360-deg turns. */
    turns = deg / 360.0;
    if (turns >= 0.0)
        q = (int)(turns + 0.5);
    else
        q = (int)(turns - 0.5);
    rem = deg - (double)q * 360.0;

    /* Map rem in [-180, 180] into quadrant q in {0,1,2,3} and residual [-45, 45]. */
    q = 0;
    while (rem > 45.0) {
        rem -= 90.0;
        q = (q + 1) & 3;
    }
    while (rem < -45.0) {
        rem += 90.0;
        q = (q + 3) & 3;
    }

    r = rem * PI_OVER_180;
    r2 = r * r;
    s = r * (1.0 - r2 * ((1.0 / 6.0) - r2 * ((1.0 / 120.0) -
        r2 * ((1.0 / 5040.0) - r2 * ((1.0 / 362880.0) - r2 * (1.0 / 39916800.0))))));
    c = 1.0 - r2 * (0.5 - r2 * ((1.0 / 24.0) -
        r2 * ((1.0 / 720.0) - r2 * ((1.0 / 40320.0) - r2 * (1.0 / 3628800.0)))));

    switch (q) {
    case 0:
        *out_sin = (float)s;
        *out_cos = (float)c;
        break;
    case 1:
        *out_sin = (float)c;
        *out_cos = (float)(-s);
        break;
    case 2:
        *out_sin = (float)(-s);
        *out_cos = (float)(-c);
        break;
    default:
        *out_sin = (float)(-c);
        *out_cos = (float)s;
        break;
    }
}

/* ---- Context & error helpers ---- */

static G9GlContext *active_ctx(void) {
    if (!g_current || !g_current->allocated)
        return NULL;
    if (g_current->owner_thread != GetCurrentThreadId())
        return NULL;
    return g_current;
}

static void set_error(G9GlContext *ctx, GLenum err) {
    if (ctx && ctx->error == GL_NO_ERROR)
        ctx->error = err;
}

static float *current_matrix(G9GlContext *ctx) {
    if (ctx->matrix_mode == GL_PROJECTION)
        return ctx->proj_stack[ctx->proj_top];
    return ctx->mv_stack[ctx->mv_top];
}

static void update_mvp(G9GlContext *ctx) {
    if (ctx->mvp_dirty) {
        mul_mat(ctx->mvp,
                ctx->proj_stack[ctx->proj_top],
                ctx->mv_stack[ctx->mv_top]);
        ctx->mvp_dirty = 0;
    }
}

static void init_tex_obj(G9GlTexObj *tex, GLuint name) {
    zero_bytes(tex, (unsigned)sizeof(*tex));
    tex->used = 1;
    tex->name = name;
    tex->image[0].internal_mode = G9GL_TEX_FMT_RGBA;
    tex->wrap_s = GL_REPEAT;
    tex->wrap_t = GL_REPEAT;
    tex->min_filter = GL_NEAREST;
    tex->mag_filter = GL_NEAREST;
}

static void free_level(G9GlLevel *image) {
    if (image->argb) GlobalFree((HGLOBAL)image->argb);
    zero_bytes(image, (unsigned)sizeof(*image));
}

static void free_tex_pixels(G9GlTexObj *tex) {
    for (unsigned l=0; l<G9GL_LEVELS; ++l) free_level(&tex->image[l]);
}

static void free_all_textures(G9GlContext *ctx) {
    unsigned i;
    if (!ctx)
        return;
    for (i = 0u; i < G9GL_MAX_TEXTURES; i++) {
        free_tex_pixels(&ctx->textures[i]);
        ctx->textures[i].used = 0;
        ctx->textures[i].name = 0u;
    }
    ctx->bound_tex_slot = 0u;
    ctx->gpu_tex_valid = 0;
}

static int find_tex_slot(const G9GlContext *ctx, GLuint name) {
    unsigned i;
    if (name == 0u)
        return 0;
    for (i = 1u; i < G9GL_MAX_TEXTURES; i++) {
        if (ctx->textures[i].used && ctx->textures[i].name == name)
            return (int)i;
    }
    return -1;
}

static int alloc_tex_slot(G9GlContext *ctx, GLuint name) {
    unsigned i;
    for (i = 1u; i < G9GL_MAX_TEXTURES; i++) {
        if (!ctx->textures[i].used) {
            init_tex_obj(&ctx->textures[i], name);
            return (int)i;
        }
    }
    return -1;
}

static G9GlTexObj *bound_tex(G9GlContext *ctx) {
    return &ctx->textures[ctx->bound_tex_slot];
}

static void init_context_state(G9GlContext *ctx, unsigned w, unsigned h,
                               HDC hdc, int offscreen, int dbl) {
    zero_bytes(ctx, (unsigned)sizeof(*ctx));
    ctx->allocated = 1;
    ctx->offscreen = offscreen;
    ctx->double_buffer = dbl;
    ctx->owner_thread = GetCurrentThreadId();
    ctx->hdc = hdc;
    ctx->fb_width = w;
    ctx->fb_height = h;

    ctx->vp_x = 0;
    ctx->vp_y = 0;
    ctx->vp_w = (GLsizei)w;
    ctx->vp_h = (GLsizei)h;
    ctx->depth_near = 0.0f;
    ctx->depth_far = 1.0f;

    ctx->scissor_enabled = 0;
    ctx->sc_x = 0;
    ctx->sc_y = 0;
    ctx->sc_w = (GLsizei)w;
    ctx->sc_h = (GLsizei)h;

    ctx->clear_rgba[0] = 0.0f;
    ctx->clear_rgba[1] = 0.0f;
    ctx->clear_rgba[2] = 0.0f;
    ctx->clear_rgba[3] = 0.0f;
    ctx->clear_argb = 0xFF000000u;
    ctx->clear_depth = 1.0f;

    ctx->cur_color[0] = 1.0f;
    ctx->cur_color[1] = 1.0f;
    ctx->cur_color[2] = 1.0f;
    ctx->cur_color[3] = 1.0f;
    ctx->cur_texcoord[0] = 0.0f;
    ctx->cur_texcoord[1] = 0.0f;
    ctx->cur_texcoord[2] = 0.0f;
    ctx->cur_texcoord[3] = 1.0f;
    ctx->cur_normal[0] = 0.0f;
    ctx->cur_normal[1] = 0.0f;
    ctx->cur_normal[2] = 1.0f;
    ctx->cur_index = 1.0f;
    ctx->cur_edge_flag = 1;
    g9gl_arrays_init(&ctx->arrays);
    game_reset();
    light_reset();

    ctx->depth_test_enabled = 0;
    ctx->depth_mask = 1;
    ctx->depth_func = GL_LESS;

    ctx->alpha_func = GL_ALWAYS;
    ctx->blend_enabled = 0;
    ctx->blend_src = GL_ONE;
    ctx->blend_dst = GL_ZERO;

    ctx->tex2d_enabled = 0;
    ctx->tex_env_mode = GL_MODULATE;
    ctx->bound_tex_slot = 0u;
    ctx->next_tex_name = 1u;
    init_tex_obj(&ctx->textures[0], 0u);
    ctx->gpu_tex_valid = 0;

    ctx->cull_enabled = 0;
    ctx->cull_mode = GL_BACK;
    ctx->front_face = GL_CCW;
    ctx->shade_model = GL_SMOOTH;
    ctx->line_width = ctx->point_size = 1.0f;
    ctx->pack_alignment = 4;
    ctx->unpack_alignment = 4;

    ctx->matrix_mode = GL_MODELVIEW;
    identity_mat(ctx->mv_stack[0]);
    ctx->mv_top = 0u;
    identity_mat(ctx->proj_stack[0]);
    ctx->proj_top = 0u;
    identity_mat(ctx->mvp);
    ctx->mvp_dirty = 0;

    ctx->in_begin = 0;
    ctx->error = GL_NO_ERROR;
}

static int query_hdc_size(HDC hdc, unsigned *out_w, unsigned *out_h) {
    HWND hwnd;
    RECT rc;
    HGDIOBJ hbmp;
    BITMAP bm;
    int w = 0, h = 0;

    if (!hdc)
        return 0;

    hwnd = WindowFromDC(hdc);
    if (hwnd != NULL) {
        if (GetClientRect(hwnd, &rc)) {
            w = (int)(rc.right - rc.left);
            h = (int)(rc.bottom - rc.top);
        }
    } else {
        hbmp = GetCurrentObject(hdc, OBJ_BITMAP);
        if (hbmp != NULL) {
            zero_bytes(&bm, (unsigned)sizeof(bm));
            if (GetObjectA(hbmp, (int)sizeof(bm), &bm) >= (int)sizeof(bm) &&
                bm.bmWidth > 0 && bm.bmHeight > 0) {
                w = (int)bm.bmWidth;
                h = (int)bm.bmHeight;
            }
        }
        if (w <= 1 && h <= 1) {
            if (GetClipBox(hdc, &rc) != ERROR && rc.right > rc.left && rc.bottom > rc.top) {
                w = (int)(rc.right - rc.left);
                h = (int)(rc.bottom - rc.top);
            }
        }
    }

    if (w <= 0 || h <= 0 || (unsigned)w > G9GL_MAX_W || (unsigned)h > G9GL_MAX_H)
        return 0;

    *out_w = (unsigned)w;
    *out_h = (unsigned)h;
    return 1;
}

/* ---- Homogeneous 6-plane clipping & 2D screen/scissor clipping ---- */

static float clip_plane_dist(const ClipVert *v, unsigned plane) {
    switch (plane) {
    case 0u: return v->w + v->z; /* near:   z >= -w (clip first to eliminate w <= 0) */
    case 1u: return v->w - v->z; /* far:    z <=  w */
    case 2u: return v->w + v->x; /* left:   x >= -w */
    case 3u: return v->w - v->x; /* right:  x <=  w */
    case 4u: return v->w + v->y; /* bottom: y >= -w */
    default: return v->w - v->y; /* top:    y <=  w */
    }
}

static unsigned clip_outcode(const ClipVert *v) {
    unsigned code = 0u;
    if (v->w + v->x < 0.0f) code |= 1u;
    if (v->w - v->x < 0.0f) code |= 2u;
    if (v->w + v->y < 0.0f) code |= 4u;
    if (v->w - v->y < 0.0f) code |= 8u;
    if (v->w + v->z < 0.0f) code |= 16u;
    if (v->w - v->z < 0.0f) code |= 32u;
    return code;
}

static ClipVert lerp_clip_vert(const ClipVert *a, const ClipVert *b, float t) {
    ClipVert o;
    o.x = a->x + (b->x - a->x) * t;
    o.y = a->y + (b->y - a->y) * t;
    o.z = a->z + (b->z - a->z) * t;
    o.w = a->w + (b->w - a->w) * t;
    o.r = a->r + (b->r - a->r) * t;
    o.g = a->g + (b->g - a->g) * t;
    o.b = a->b + (b->b - a->b) * t;
    o.a = a->a + (b->a - a->a) * t;
    o.u = a->u + (b->u - a->u) * t;
    o.v = a->v + (b->v - a->v) * t;
    return o;
}

static unsigned clip_poly_plane(const ClipVert *in, unsigned in_count,
                                ClipVert *out, unsigned plane) {
    unsigned out_count = 0u;
    unsigned i;
    if (in_count < 3u)
        return 0u;
    for (i = 0u; i < in_count; i++) {
        const ClipVert *a = &in[i];
        const ClipVert *b = &in[(i + 1u < in_count) ? (i + 1u) : 0u];
        float da = clip_plane_dist(a, plane);
        float db = clip_plane_dist(b, plane);
        int in_a = (da >= 0.0f);
        int in_b = (db >= 0.0f);

        if (in_a && in_b) {
            if (out_count < G9GL_CLIP_MAX_VERTS)
                out[out_count++] = *b;
        } else if (in_a && !in_b) {
            float denom = da - db;
            float t = (denom > 0.0f) ? clamp01f(da / denom) : 0.0f;
            if (out_count < G9GL_CLIP_MAX_VERTS)
                out[out_count++] = lerp_clip_vert(a, b, t);
        } else if (!in_a && in_b) {
            float denom = db - da;
            float t = (denom > 0.0f) ? clamp01f(db / denom) : 0.0f;
            if (out_count < G9GL_CLIP_MAX_VERTS)
                out[out_count++] = lerp_clip_vert(b, a, t);
            if (out_count < G9GL_CLIP_MAX_VERTS)
                out[out_count++] = *b;
        }
    }
    return out_count;
}

static float screen_edge_dist(const ScreenVert *v, unsigned edge,
                              float cx0, float cx1, float cy0, float cy1) {
    switch (edge) {
    case 0u: return v->x - cx0;
    case 1u: return cx1 - v->x;
    case 2u: return v->y - cy0;
    default: return cy1 - v->y;
    }
}

static ScreenVert lerp_screen_vert(const ScreenVert *a, const ScreenVert *b, float t) {
    ScreenVert o;
    o.x = a->x + (b->x - a->x) * t;
    o.y = a->y + (b->y - a->y) * t;
    o.z = a->z + (b->z - a->z) * t;
    o.r = a->r + (b->r - a->r) * t;
    o.g = a->g + (b->g - a->g) * t;
    o.b = a->b + (b->b - a->b) * t;
    o.a = a->a + (b->a - a->a) * t;
    o.invw = a->invw + (b->invw - a->invw) * t;
    if (o.invw > 0.0f) t = (t * b->invw) / o.invw;
    o.u = a->u + (b->u - a->u) * t;
    o.v = a->v + (b->v - a->v) * t;
    return o;
}

static unsigned clip_screen_edge(const ScreenVert *in, unsigned in_count,
                                 ScreenVert *out, unsigned edge,
                                 float cx0, float cx1, float cy0, float cy1) {
    unsigned out_count = 0u;
    unsigned i;
    if (in_count < 3u)
        return 0u;
    for (i = 0u; i < in_count; i++) {
        const ScreenVert *a = &in[i];
        const ScreenVert *b = &in[(i + 1u < in_count) ? (i + 1u) : 0u];
        float da = screen_edge_dist(a, edge, cx0, cx1, cy0, cy1);
        float db = screen_edge_dist(b, edge, cx0, cx1, cy0, cy1);
        int in_a = (da >= 0.0f);
        int in_b = (db >= 0.0f);

        if (in_a && in_b) {
            if (out_count < G9GL_SCR_MAX_VERTS)
                out[out_count++] = *b;
        } else if (in_a && !in_b) {
            float denom = da - db;
            float t = (denom > 0.0f) ? clamp01f(da / denom) : 0.0f;
            if (out_count < G9GL_SCR_MAX_VERTS)
                out[out_count++] = lerp_screen_vert(a, b, t);
        } else if (!in_a && in_b) {
            float denom = db - da;
            float t = (denom > 0.0f) ? clamp01f(db / denom) : 0.0f;
            if (out_count < G9GL_SCR_MAX_VERTS)
                out[out_count++] = lerp_screen_vert(b, a, t);
            if (out_count < G9GL_SCR_MAX_VERTS)
                out[out_count++] = *b;
        }
    }
    return out_count;
}

static int compute_clip_box_g9(const G9GlContext *ctx,
                               float *cx0, float *cy0, float *cx1, float *cy1) {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = (float)ctx->fb_width;
    float y1 = (float)ctx->fb_height;

    if (ctx->scissor_enabled) {
        float sx0 = (float)ctx->sc_x;
        float sx1 = ((float)ctx->sc_x + (float)ctx->sc_w);
        /* OpenGL scissor bottom-left [sc_y, sc_y + sc_h] -> top-left [H - (sc_y + sc_h), H - sc_y] */
        float sy0 = (float)ctx->fb_height - ((float)ctx->sc_y + (float)ctx->sc_h);
        float sy1 = (float)ctx->fb_height - (float)ctx->sc_y;
        if (sx0 > x0) x0 = sx0;
        if (sy0 > y0) y0 = sy0;
        if (sx1 < x1) x1 = sx1;
        if (sy1 < y1) y1 = sy1;
    }

    if (!(x0 < x1 && y0 < y1))
        return 0;

    *cx0 = x0;
    *cy0 = y0;
    *cx1 = x1;
    *cy1 = y1;
    return 1;
}

/* Adjust out-of-range triangle UVs when exact modulo-1 shift (REPEAT) or
 * outside-interval clamp (CLAMP) preserves identical sampling within [-32, 32]. */
static void normalize_tri_uv_axis(float *c0, float *c1, float *c2, int repeat) {
    float lo = *c0, hi = *c0;
    if (*c1 < lo) lo = *c1;
    if (*c2 < lo) lo = *c2;
    if (*c1 > hi) hi = *c1;
    if (*c2 > hi) hi = *c2;
    if (lo >= -32.0f && hi <= 32.0f)
        return;
    if (repeat) {
        if ((hi - lo) <= 64.0f && lo > -1.0e7f && hi < 1.0e7f) {
            float mid = 0.5f * (lo + hi);
            int shift = (mid >= 0.0f) ? (int)(mid + 0.5f) : (int)(mid - 0.5f);
            float fshift = (float)shift;
            *c0 -= fshift;
            *c1 -= fshift;
            *c2 -= fshift;
        }
    } else {
        if (hi <= 0.0f) {
            *c0 = 0.0f;
            *c1 = 0.0f;
            *c2 = 0.0f;
        } else if (lo >= 1.0f) {
            *c0 = 1.0f;
            *c1 = 1.0f;
            *c2 = 1.0f;
        }
    }
}

static int sync_level(G9GlContext *ctx, const G9GlTexObj *tex, unsigned level) {
    const G9GlLevel *image=&tex->image[level];
    if (!image->argb) return 0;
    if (ctx->gpu_tex_valid && ctx->gpu_tex_level == level &&
        ctx->gpu_tex_name == tex->name && ctx->gpu_tex_gen == tex->gen)
        return 1;
    if (!g9_texture(image->width, image->height, image->argb))
        return 0;
    ctx->gpu_tex_valid = 1;
    ctx->gpu_tex_name = tex->name;
    ctx->gpu_tex_gen = tex->gen;
    ctx->gpu_tex_level = level;
    return 1;
}

static int sync_gpu_texture(G9GlContext *ctx, const G9GlTexObj *tex) {
    return tex && sync_level(ctx, tex, 0);
}

static int uses_mips(const G9GlTexObj *tex) {
    return tex->min_filter == GL_NEAREST_MIPMAP_NEAREST ||
           tex->min_filter == GL_LINEAR_MIPMAP_NEAREST;
}

static int complete_texture(const G9GlTexObj *tex) {
    const G9GlLevel *base=&tex->image[0];
    if (!base->argb) return 0;
    if (!uses_mips(tex)) return 1;
    unsigned w=base->width, h=base->height;
    for (unsigned i=1; w>1 || h>1; ++i) {
        w = w>1 ? w/2 : 1;
        h = h>1 ? h/2 : 1;
        const G9GlLevel *im=&tex->image[i];
        if (!im->argb || im->width!=w || im->height!=h ||
            im->internal_format!=base->internal_format) return 0;
    }
    return 1;
}

/* Nearest mip per triangle. The boundary between levels n and n+1
 * is rho^2 = 2 * 4^n, so no logarithm or CRT support is needed. */
static unsigned texture_level(const G9GlTexObj *tex, const G9VertexEx *tri) {
    if (!uses_mips(tex)) return 0;
    unsigned n=0;
    double rho2=g9_footprint2(tri,tex->image[0].width,tex->image[0].height);
    while (rho2>2.0 && n+1<G9GL_LEVELS &&
           (tex->image[n].width>1 || tex->image[n].height>1)) {
        ++n;
        rho2 *= 0.25;
    }
    return n;
}

/* Primitive paths share alpha, depth, blending and texturing state. */
static int fragment_flags(G9GlContext *ctx, unsigned *out) {
    unsigned flags = 0u;
    if (ctx->alpha_test && ctx->alpha_func != GL_ALWAYS)
        flags |= G9_ALPHA(ctx->alpha_func - GL_NEVER, float_to_u8(ctx->alpha_ref));

    /* Depth state -> G9XGPU flags. When GL_DEPTH_TEST is disabled, neither
     * depth testing nor depth writes occur (OpenGL 1.1 spec 4.1.5). */
    if (ctx->depth_test_enabled) {
        if (ctx->depth_func == GL_NEVER)
            return 0;
        if (ctx->depth_func != GL_ALWAYS)
            flags |= G9_ZCOMPARE(ctx->depth_func - GL_NEVER);
        /* GL_ALWAYS omits G9_ZTEST so every fragment passes. */
        if (ctx->depth_mask)
            flags |= G9_ZWRITE;
    }

    if (ctx->blend_enabled) {
        if (ctx->blend_src == GL_SRC_ALPHA) flags |= G9_BLEND;
        else if (ctx->blend_dst == GL_ONE) flags |= G9_ADD;
        else if (ctx->blend_dst == GL_SRC_COLOR) flags |= G9_MULTIPLY;
        else if (ctx->blend_dst == GL_ONE_MINUS_SRC_COLOR) flags |= G9_INV_SRC_COLOR;
    }

    if (ctx->tex2d_enabled) {
        const G9GlTexObj *tex = bound_tex(ctx);
        if (tex && complete_texture(tex)) {
            flags |= G9_TEX;
            if (ctx->tex_env_mode == GL_REPLACE)
                flags |= G9_REPLACE;
            if (tex->wrap_s == GL_REPEAT)
                flags |= G9_REPEAT_U;
            if (tex->wrap_t == GL_REPEAT)
                flags |= G9_REPEAT_V;
        }
    }

    *out = flags;
    return 1;
}

static int project_vertex(const G9GlContext *ctx, const ClipVert *v, ScreenVert *out) {
    if (!(v->w > 1.0e-30f) || !is_finite_f(v->w))
        return 0;
    float inv_w = 1.0f / v->w;
    out->invw = inv_w;
    out->x = (float)ctx->vp_x + (v->x * inv_w + 1.0f) * 0.5f * (float)ctx->vp_w;
    out->y = (float)ctx->fb_height -
        ((float)ctx->vp_y + (v->y * inv_w + 1.0f) * 0.5f * (float)ctx->vp_h);
    out->z = clamp01f(ctx->depth_near + (v->z * inv_w + 1.0f) * 0.5f *
                      (ctx->depth_far - ctx->depth_near));
    out->r = v->r; out->g = v->g; out->b = v->b; out->a = v->a;
    out->u = v->u; out->v = v->v;
    return is_finite_f(out->x) && is_finite_f(out->y) && is_finite_f(out->z);
}

static void submit_point(G9GlContext *, const ClipVert *);
static void submit_line(G9GlContext *, const ClipVert *, const ClipVert *);
static void game_line_stipple_reset(void);

static void submit_triangle(G9GlContext *ctx,
                            const ClipVert *c0,
                            const ClipVert *c1,
                            const ClipVert *c2,
                            const ClipVert *provoking) {
    ClipVert cbuf_a[G9GL_CLIP_MAX_VERTS];
    ClipVert cbuf_b[G9GL_CLIP_MAX_VERTS];
    ScreenVert sbuf_a[G9GL_SCR_MAX_VERTS];
    ScreenVert sbuf_b[G9GL_SCR_MAX_VERTS];
    const ClipVert *csrc;
    const ScreenVert *ssrc;
    unsigned count, i, plane, edge;
    unsigned o0, o1, o2;
    unsigned flags = 0u;
    float cx0, cy0, cx1, cy1;
    unsigned flat_argb = 0xFF000000u;
    int need_scr_clip = 0;

    if (ctx->vp_w <= 0 || ctx->vp_h <= 0)
        return;
    if (!compute_clip_box_g9(ctx, &cx0, &cy0, &cx1, &cy1))
        return;

    if (!fragment_flags(ctx, &flags))
        return;

    if (!is_finite_f(c0->x) || !is_finite_f(c0->y) || !is_finite_f(c0->z) || !is_finite_f(c0->w) ||
        !is_finite_f(c1->x) || !is_finite_f(c1->y) || !is_finite_f(c1->z) || !is_finite_f(c1->w) ||
        !is_finite_f(c2->x) || !is_finite_f(c2->y) || !is_finite_f(c2->z) || !is_finite_f(c2->w))
        return;

    if ((flags & G9_TEX) != 0u) {
        if (!is_finite_f(c0->u) || !is_finite_f(c0->v) ||
            !is_finite_f(c1->u) || !is_finite_f(c1->v) ||
            !is_finite_f(c2->u) || !is_finite_f(c2->v))
            return;
    }

    o0 = clip_outcode(c0);
    o1 = clip_outcode(c1);
    o2 = clip_outcode(c2);
    if ((o0 & o1 & o2) != 0u)
        return;

    cbuf_a[0] = *c0;
    cbuf_a[1] = *c1;
    cbuf_a[2] = *c2;
    count = 3u;
    csrc = cbuf_a;

    if ((o0 | o1 | o2) != 0u || !(c0->w > 0.0f && c1->w > 0.0f && c2->w > 0.0f)) {
        ClipVert *in_p = cbuf_a;
        ClipVert *out_p = cbuf_b;
        for (plane = 0u; plane < 6u && count >= 3u; plane++) {
            ClipVert *tmp;
            count = clip_poly_plane(in_p, count, out_p, plane);
            tmp = in_p;
            in_p = out_p;
            out_p = tmp;
        }
        if (count < 3u)
            return;
        csrc = in_p;
    }

    /* Perspective divide + viewport mapping -> G9XGPU top-left pixel-boundary coords. */
    for (i = 0u; i < count; i++) {
        ScreenVert *v = &sbuf_a[i];
        if (!project_vertex(ctx, &csrc[i], v))
            return;
        if (v->x < cx0 || v->x > cx1 || v->y < cy0 || v->y > cy1)
            need_scr_clip = 1;
    }

    /* Face culling in OpenGL window orientation (y-up, opposite of G9 top-left y-down). */
    if (ctx->cull_enabled) {
        float dx1 = sbuf_a[1].x - sbuf_a[0].x;
        float dy1 = sbuf_a[1].y - sbuf_a[0].y;
        float dx2 = sbuf_a[2].x - sbuf_a[0].x;
        float dy2 = sbuf_a[2].y - sbuf_a[0].y;
        float area_gl = -(dx1 * dy2 - dy1 * dx2);
        int is_front;

        if (ctx->cull_mode == GL_FRONT_AND_BACK || area_gl == 0.0f)
            return;
        is_front = (ctx->front_face == GL_CCW) ? (area_gl > 0.0f) : (area_gl < 0.0f);
        if ((ctx->cull_mode == GL_FRONT && is_front) ||
            (ctx->cull_mode == GL_BACK && !is_front))
            return;
    }

    ssrc = sbuf_a;
    if (need_scr_clip) {
        ScreenVert *in_s = sbuf_a;
        ScreenVert *out_s = sbuf_b;
        for (edge = 0u; edge < 4u && count >= 3u; edge++) {
            ScreenVert *tmp;
            count = clip_screen_edge(in_s, count, out_s, edge, cx0, cx1, cy0, cy1);
            tmp = in_s;
            in_s = out_s;
            out_s = tmp;
        }
        if (count < 3u)
            return;
        ssrc = in_s;
    }

    if (ctx->shade_model == GL_FLAT) {
        flat_argb = (flags == 0u)
                        ? pack_argb(provoking->r, provoking->g, provoking->b)
                        : pack_argba(provoking->r, provoking->g, provoking->b, provoking->a);
    }

    for (i = 1u; i + 1u < count; i++) {
        const ScreenVert *sv[3];
        unsigned k;

        sv[0] = &ssrc[0];
        sv[1] = &ssrc[i];
        sv[2] = &ssrc[i + 1u];
        if (game_submit_stippled_triangle(ctx, sv[0], sv[1], sv[2], cx0, cy0,
                                          cx1, cy1, flags, flat_argb))
            continue;

        if (flags == 0u) {
            G9Vertex tri[3];
            for (k = 0u; k < 3u; k++) {
                float tx = sv[k]->x;
                float ty = sv[k]->y;
                if (tx < cx0) tx = cx0;
                if (tx > cx1) tx = cx1;
                if (ty < cy0) ty = cy0;
                if (ty > cy1) ty = cy1;
                tri[k].x = tx;
                tri[k].y = ty;
                tri[k].z = clamp01f(sv[k]->z);
                tri[k].argb = (ctx->shade_model == GL_FLAT)
                                  ? flat_argb
                                  : pack_argb(sv[k]->r, sv[k]->g, sv[k]->b);
            }
            if (!g9_triangle(tri))
                set_error(ctx, GL_INVALID_OPERATION);
        } else {
            G9VertexEx tri[3];
            for (k = 0u; k < 3u; k++) {
                float tx = sv[k]->x;
                float ty = sv[k]->y;
                if (tx < cx0) tx = cx0;
                if (tx > cx1) tx = cx1;
                if (ty < cy0) ty = cy0;
                if (ty > cy1) ty = cy1;
                tri[k].x = tx;
                tri[k].y = ty;
                tri[k].z = clamp01f(sv[k]->z);
                tri[k].argb = (ctx->shade_model == GL_FLAT)
                                  ? flat_argb
                                  : pack_argba(sv[k]->r, sv[k]->g, sv[k]->b, sv[k]->a);
                tri[k].u = sv[k]->u;
                tri[k].v = sv[k]->v;
            }
            if ((flags & G9_TEX) != 0u) {
                normalize_tri_uv_axis(&tri[0].u, &tri[1].u, &tri[2].u,
                                      (flags & G9_REPEAT_U) != 0u);
                normalize_tri_uv_axis(&tri[0].v, &tri[1].v, &tri[2].v,
                                      (flags & G9_REPEAT_V) != 0u);
            }
            const float rhw[] = {sv[0]->invw, sv[1]->invw, sv[2]->invw};
            const G9GlTexObj *tex = bound_tex(ctx);
            unsigned level = (flags & G9_TEX) ? texture_level(tex,tri) : 0;
            if ((flags & G9_TEX) && !sync_level(ctx,tex,level)) {
                set_error(ctx, GL_INVALID_OPERATION);
                return;
            }
            if (!g9_sampled(tri, flags, rhw, tex->image[0].width, tex->image[0].height,
                            tex->mag_filter == GL_LINEAR, tex->min_filter == GL_LINEAR ||
                            tex->min_filter == GL_LINEAR_MIPMAP_NEAREST, NULL, 0))
                set_error(ctx, GL_INVALID_OPERATION);
        }
    }
}

static void emit_vertex(G9GlContext *ctx, float x, float y, float z, float w) {
    ClipVert v;
    const float *m;

    if (!ctx || !ctx->in_begin)
        return;

    m = ctx->mvp;
    v.x = m[0] * x + m[4] * y + m[8]  * z + m[12] * w;
    v.y = m[1] * x + m[5] * y + m[9]  * z + m[13] * w;
    v.z = m[2] * x + m[6] * y + m[10] * z + m[14] * w;
    v.w = m[3] * x + m[7] * y + m[11] * z + m[15] * w;
    v.r = clamp01f(ctx->cur_color[0]);
    v.g = clamp01f(ctx->cur_color[1]);
    v.b = clamp01f(ctx->cur_color[2]);
    v.a = clamp01f(ctx->cur_color[3]);
    const float object[4] = { x, y, z, w };
    light_vertex(ctx, &v, object, ctx->cur_normal);
    if (ctx->cur_texcoord[3] == 1.0f) {
        v.u = ctx->cur_texcoord[0];
        v.v = ctx->cur_texcoord[1];
    } else if (is_finite_f(ctx->cur_texcoord[3]) &&
               (ctx->cur_texcoord[3] > 1.0e-30f || ctx->cur_texcoord[3] < -1.0e-30f)) {
        float inv_q = 1.0f / ctx->cur_texcoord[3];
        v.u = ctx->cur_texcoord[0] * inv_q;
        v.v = ctx->cur_texcoord[1] * inv_q;
    } else {
        v.u = ctx->cur_texcoord[0];
        v.v = ctx->cur_texcoord[1];
    }

    switch (ctx->prim_mode) {
    case GL_POINTS:
        submit_point(ctx, &v);
        break;
    case GL_LINES:
        if (ctx->prim_count) {
            game_line_stipple_reset();
            submit_line(ctx, &ctx->v_buf[0], &v);
            ctx->prim_count = 0;
        } else {
            ctx->v_buf[0] = v;
            ctx->prim_count = 1;
        }
        break;
    case GL_LINE_LOOP:
    case GL_LINE_STRIP:
        if (ctx->prim_count == 0) {
            ctx->v_first = v;
            ctx->prim_count = 1;
        } else {
            submit_line(ctx, &ctx->v_buf[0], &v);
            ctx->prim_count = 2;
        }
        ctx->v_buf[0] = v;
        break;
    case GL_TRIANGLES:
        ctx->v_buf[ctx->prim_count++] = v;
        if (ctx->prim_count == 3u) {
            submit_triangle(ctx, &ctx->v_buf[0], &ctx->v_buf[1], &ctx->v_buf[2], &ctx->v_buf[2]);
            ctx->prim_count = 0u;
        }
        break;

    case GL_TRIANGLE_STRIP:
        if (ctx->prim_count < 2u) {
            ctx->v_buf[ctx->prim_count++] = v;
        } else {
            if (ctx->strip_parity == 0u)
                submit_triangle(ctx, &ctx->v_buf[0], &ctx->v_buf[1], &v, &v);
            else
                submit_triangle(ctx, &ctx->v_buf[1], &ctx->v_buf[0], &v, &v);
            ctx->strip_parity ^= 1u;
            ctx->v_buf[0] = ctx->v_buf[1];
            ctx->v_buf[1] = v;
        }
        break;

    case GL_TRIANGLE_FAN:
        if (ctx->prim_count == 0u) {
            ctx->v_first = v;
            ctx->prim_count = 1u;
        } else if (ctx->prim_count == 1u) {
            ctx->v_buf[0] = v;
            ctx->prim_count = 2u;
        } else {
            submit_triangle(ctx, &ctx->v_first, &ctx->v_buf[0], &v, &v);
            ctx->v_buf[0] = v;
        }
        break;

    case GL_POLYGON:
        if (ctx->prim_count == 0u) {
            ctx->v_first = v;
            ctx->prim_count = 1u;
        } else if (ctx->prim_count == 1u) {
            ctx->v_buf[0] = v;
            ctx->prim_count = 2u;
        } else {
            /* OpenGL 1.1 Table 2.6: provoking vertex for GL_POLYGON is vertex 0. */
            submit_triangle(ctx, &ctx->v_first, &ctx->v_buf[0], &v, &ctx->v_first);
            ctx->v_buf[0] = v;
        }
        break;

    case GL_QUADS:
        ctx->v_buf[ctx->prim_count++] = v;
        if (ctx->prim_count == 4u) {
            submit_triangle(ctx, &ctx->v_buf[0], &ctx->v_buf[1], &ctx->v_buf[2], &ctx->v_buf[3]);
            submit_triangle(ctx, &ctx->v_buf[0], &ctx->v_buf[2], &ctx->v_buf[3], &ctx->v_buf[3]);
            ctx->prim_count = 0u;
        }
        break;

    case GL_QUAD_STRIP:
        ctx->v_buf[ctx->prim_count++] = v;
        if (ctx->prim_count == 4u) {
            submit_triangle(ctx, &ctx->v_buf[0], &ctx->v_buf[1], &ctx->v_buf[3], &ctx->v_buf[3]);
            submit_triangle(ctx, &ctx->v_buf[0], &ctx->v_buf[3], &ctx->v_buf[2], &ctx->v_buf[3]);
            ctx->v_buf[0] = ctx->v_buf[2];
            ctx->v_buf[1] = ctx->v_buf[3];
            ctx->prim_count = 2u;
        }
        break;

    default:
        break;
    }
}

#define G9GL_ARRAYS_IMPL
#include "arrays.h"

/* ---- Known unsupported capability classification ---- */

static int is_known_unsupported_cap(GLenum cap) {
    switch (cap) {
    case GL_AUTO_NORMAL:
    case GL_CLIP_PLANE0:
    case GL_CLIP_PLANE1:
    case GL_CLIP_PLANE2:
    case GL_CLIP_PLANE3:
    case GL_CLIP_PLANE4:
    case GL_CLIP_PLANE5:
    case GL_COLOR_LOGIC_OP:
    case GL_COLOR_MATERIAL:
    case GL_DITHER:
    case GL_INDEX_LOGIC_OP:
    case GL_LINE_SMOOTH:
    case GL_MAP1_COLOR_4:
    case GL_MAP1_INDEX:
    case GL_MAP1_NORMAL:
    case GL_MAP1_TEXTURE_COORD_1:
    case GL_MAP1_TEXTURE_COORD_2:
    case GL_MAP1_TEXTURE_COORD_3:
    case GL_MAP1_TEXTURE_COORD_4:
    case GL_MAP1_VERTEX_3:
    case GL_MAP1_VERTEX_4:
    case GL_MAP2_COLOR_4:
    case GL_MAP2_INDEX:
    case GL_MAP2_NORMAL:
    case GL_MAP2_TEXTURE_COORD_1:
    case GL_MAP2_TEXTURE_COORD_2:
    case GL_MAP2_TEXTURE_COORD_3:
    case GL_MAP2_TEXTURE_COORD_4:
    case GL_MAP2_VERTEX_3:
    case GL_MAP2_VERTEX_4:
    case GL_POINT_SMOOTH:
    case GL_POLYGON_OFFSET_FILL:
    case GL_POLYGON_OFFSET_LINE:
    case GL_POLYGON_OFFSET_POINT:
    case GL_POLYGON_SMOOTH:
    case GL_STENCIL_TEST:
    case GL_TEXTURE_1D:
    case GL_TEXTURE_GEN_Q:
    case GL_TEXTURE_GEN_R:
    case GL_TEXTURE_GEN_S:
    case GL_TEXTURE_GEN_T:
        return 1;
    default:
        return 0;
    }
}

/* =========================================================================
 * WGL Context, Pixel Format, Presentation & App-Local Offscreen API
 * ========================================================================= */

static int detect_double_buffer(HDC hdc) {
    PIXELFORMATDESCRIPTOR pfd;
    int gdi_pf;
    int dbl = 0;

    if (g_pf_index > 0 && g_pf_hdc == hdc)
        return g_pf_double_buffer;

    if (!g_in_gdi_pf_query) {
        g_in_gdi_pf_query = 1;
        gdi_pf = GetPixelFormat(hdc);
        if (gdi_pf > 0) {
            zero_bytes(&pfd, (unsigned)sizeof(pfd));
            pfd.nSize = (WORD)sizeof(pfd);
            pfd.nVersion = 1;
            if (DescribePixelFormat(hdc, gdi_pf, (UINT)sizeof(pfd), &pfd) > 0)
                dbl = (pfd.dwFlags & PFD_DOUBLEBUFFER) ? 1 : 0;
        }
        g_in_gdi_pf_query = 0;
    }
    return dbl;
}

int WINAPI wglChoosePixelFormat(HDC hdc, CONST PIXELFORMATDESCRIPTOR *ppfd) {
    if (!hdc || !ppfd || ppfd->nSize < sizeof(PIXELFORMATDESCRIPTOR)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (ppfd->iPixelType != PFD_TYPE_RGBA) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0;
    }
    return 1;
}

int WINAPI wglDescribePixelFormat(HDC hdc, int iPixelFormat, UINT nBytes,
                                  LPPIXELFORMATDESCRIPTOR ppfd) {
    if (!hdc) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
    if (ppfd != NULL) {
        if (nBytes < sizeof(PIXELFORMATDESCRIPTOR) || iPixelFormat <= 0) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return 0;
        }
        if (iPixelFormat != 1) {
            int res = 0;
            if (!g_in_gdi_pf_query) {
                g_in_gdi_pf_query = 1;
                if ((g_pf_index == iPixelFormat && g_pf_hdc == hdc) ||
                    GetPixelFormat(hdc) == iPixelFormat) {
                    res = DescribePixelFormat(hdc, iPixelFormat, nBytes, ppfd);
                }
                g_in_gdi_pf_query = 0;
            }
            if (res > 0)
                return res;
            SetLastError(ERROR_INVALID_PARAMETER);
            return 0;
        }
        zero_bytes(ppfd, (unsigned)sizeof(*ppfd));
        ppfd->nSize = (WORD)sizeof(PIXELFORMATDESCRIPTOR);
        ppfd->nVersion = 1;
        ppfd->dwFlags = PFD_DRAW_TO_WINDOW | PFD_DRAW_TO_BITMAP |
                        PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        ppfd->iPixelType = PFD_TYPE_RGBA;
        ppfd->cColorBits = 24;
        ppfd->cRedBits = 8;
        ppfd->cRedShift = 16;
        ppfd->cGreenBits = 8;
        ppfd->cGreenShift = 8;
        ppfd->cBlueBits = 8;
        ppfd->cBlueShift = 0;
        ppfd->cAlphaBits = 0;
        ppfd->cDepthBits = 16;
        ppfd->cStencilBits = 0;
        ppfd->iLayerType = PFD_MAIN_PLANE;
    }
    return 1;
}

int WINAPI wglGetPixelFormat(HDC hdc) {
    int pf = 0;
    if (!hdc) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
    if (g_pf_index > 0 && g_pf_hdc == hdc)
        return g_pf_index;
    if (!g_in_gdi_pf_query) {
        g_in_gdi_pf_query = 1;
        pf = GetPixelFormat(hdc);
        g_in_gdi_pf_query = 0;
    }
    return pf;
}

BOOL WINAPI wglSetPixelFormat(HDC hdc, int iPixelFormat,
                              CONST PIXELFORMATDESCRIPTOR *ppfd) {
    PIXELFORMATDESCRIPTOR gdi_pfd;
    int dbl;

    if (!hdc || iPixelFormat <= 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (iPixelFormat == 1) {
        dbl = (ppfd && (ppfd->dwFlags & PFD_DOUBLEBUFFER)) ? 1 : 0;
    } else {
        int desc_ok = 0;
        zero_bytes(&gdi_pfd, (unsigned)sizeof(gdi_pfd));
        gdi_pfd.nSize = (WORD)sizeof(gdi_pfd);
        gdi_pfd.nVersion = 1;
        if (!g_in_gdi_pf_query) {
            g_in_gdi_pf_query = 1;
            desc_ok = (DescribePixelFormat(hdc, iPixelFormat, (UINT)sizeof(gdi_pfd), &gdi_pfd) > 0) ? 1 : 0;
            g_in_gdi_pf_query = 0;
        }
        if (!desc_ok) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        dbl = ppfd ? ((ppfd->dwFlags & PFD_DOUBLEBUFFER) ? 1 : 0)
                   : ((gdi_pfd.dwFlags & PFD_DOUBLEBUFFER) ? 1 : 0);
    }
    g_pf_hdc = hdc;
    g_pf_index = iPixelFormat;
    g_pf_double_buffer = dbl;
    return TRUE;
}

HGLRC WINAPI wglCreateContext(HDC hdc) {
    unsigned w = 0u, h = 0u;
    int dbl;

    if (!hdc) {
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    if (g_ctx.allocated) {
        SetLastError(ERROR_BUSY);
        return NULL;
    }
    if (!query_hdc_size(hdc, &w, &h)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (!g9_begin(w, h)) {
        SetLastError(ERROR_GEN_FAILURE);
        return NULL;
    }

    dbl = detect_double_buffer(hdc);
    init_context_state(&g_ctx, w, h, hdc, 0, dbl);
    return (HGLRC)&g_ctx;
}

HGLRC WINAPI g9glCreateOffscreenContext(unsigned width, unsigned height) {
    if (g_ctx.allocated) {
        SetLastError(ERROR_BUSY);
        return NULL;
    }
    if (width == 0u || width > G9GL_MAX_W || height == 0u || height > G9GL_MAX_H) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (!g9_begin(width, height)) {
        SetLastError(ERROR_GEN_FAILURE);
        return NULL;
    }
    init_context_state(&g_ctx, width, height, NULL, 1, 0);
    return (HGLRC)&g_ctx;
}

BOOL WINAPI wglDeleteContext(HGLRC hglrc) {
    if (hglrc != (HGLRC)&g_ctx || !g_ctx.allocated) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (g_ctx.owner_thread != GetCurrentThreadId()) {
        SetLastError(ERROR_BUSY);
        return FALSE;
    }
    if (g_current == &g_ctx)
        g_current = NULL;
    free_all_textures(&g_ctx);
    g9_end();
    zero_bytes(&g_ctx, (unsigned)sizeof(g_ctx));
    return TRUE;
}

BOOL WINAPI wglMakeCurrent(HDC hdc, HGLRC hglrc) {
    if (hdc == NULL && hglrc == NULL) {
        if (g_current && g_current->owner_thread == GetCurrentThreadId())
            g_current = NULL;
        return TRUE;
    }
    if (hglrc != (HGLRC)&g_ctx || !g_ctx.allocated) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (g_ctx.owner_thread != GetCurrentThreadId()) {
        SetLastError(ERROR_BUSY);
        return FALSE;
    }
    if (hdc == NULL && !g_ctx.offscreen) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    g_ctx.hdc = hdc;
    g_current = &g_ctx;
    return TRUE;
}

HGLRC WINAPI wglGetCurrentContext(VOID) {
    G9GlContext *ctx = active_ctx();
    return ctx ? (HGLRC)ctx : NULL;
}

HDC WINAPI wglGetCurrentDC(VOID) {
    G9GlContext *ctx = active_ctx();
    return ctx ? ctx->hdc : NULL;
}

PROC WINAPI wglGetProcAddress(LPCSTR name) {
    (void)name;
    SetLastError(ERROR_PROC_NOT_FOUND);
    return NULL;
}

BOOL WINAPI wglSwapBuffers(HDC hdc) {
    G9GlContext *ctx = active_ctx();
    if (!hdc || !ctx) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return FALSE;
    }
    return g9_present((void *)hdc, 0, 0) ? TRUE : FALSE;
}

BOOL WINAPI g9glPresentOverlay(void) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return FALSE;
    }
    return g9_present(NULL, 0, 0) ? TRUE : FALSE;
}

/* =========================================================================
 * OpenGL 1.1 Fixed-Function Subset Implementation
 * ========================================================================= */

GLenum APIENTRY glGetError(void) {
    G9GlContext *ctx = active_ctx();
    GLenum err;
    if (!ctx)
        return GL_NO_ERROR;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return GL_NO_ERROR;
    }
    err = ctx->error;
    ctx->error = GL_NO_ERROR;
    return err;
}

const GLubyte *APIENTRY glGetString(GLenum name) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return NULL;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return NULL;
    }
    switch (name) {
    case GL_VENDOR:
        return (const GLubyte *)"Glass9x";
    case GL_RENDERER:
        return (const GLubyte *)g9_renderer();
    case GL_VERSION:
        return (const GLubyte *)"1.1 Glass9x-Subset";
    case GL_EXTENSIONS:
        return (const GLubyte *)"GL_EXT_bgra";
    default:
        set_error(ctx, GL_INVALID_ENUM);
        return NULL;
    }
}

void APIENTRY glViewport(GLint x, GLint y, GLsizei width, GLsizei height) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (width < 0 || height < 0) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if ((unsigned)width > G9GL_MAX_W)
        width = (GLsizei)G9GL_MAX_W;
    if ((unsigned)height > G9GL_MAX_H)
        height = (GLsizei)G9GL_MAX_H;
    ctx->vp_x = x;
    ctx->vp_y = y;
    ctx->vp_w = width;
    ctx->vp_h = height;
}

void APIENTRY glDepthRange(GLclampd zNear, GLclampd zFar) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    ctx->depth_near = clamp01f((float)zNear);
    ctx->depth_far = clamp01f((float)zFar);
}

void APIENTRY glScissor(GLint x, GLint y, GLsizei width, GLsizei height) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (width < 0 || height < 0) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    ctx->sc_x = x;
    ctx->sc_y = y;
    ctx->sc_w = width;
    ctx->sc_h = height;
}

void APIENTRY glClearColor(GLclampf red, GLclampf green, GLclampf blue, GLclampf alpha) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    ctx->clear_rgba[0] = clamp01f(red);
    ctx->clear_rgba[1] = clamp01f(green);
    ctx->clear_rgba[2] = clamp01f(blue);
    ctx->clear_rgba[3] = clamp01f(alpha);
    ctx->clear_argb = pack_argb(ctx->clear_rgba[0], ctx->clear_rgba[1], ctx->clear_rgba[2]);
}

void APIENTRY glClear(GLbitfield mask) {
    G9GlContext *ctx = active_ctx();
    const GLbitfield known = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT |
                             GL_STENCIL_BUFFER_BIT | GL_ACCUM_BUFFER_BIT;
    const GLbitfield unsupported = GL_STENCIL_BUFFER_BIT | GL_ACCUM_BUFFER_BIT;
    int want_color, want_depth, full_clear;

    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if ((mask & ~known) != 0u) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if ((mask & unsupported) != 0u) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }

    want_color = ((mask & GL_COLOR_BUFFER_BIT) != 0u) ? 1 : 0;
    /* OpenGL 1.1: depth writes (including glClear) are masked by glDepthMask. */
    want_depth = (((mask & GL_DEPTH_BUFFER_BIT) != 0u) && ctx->depth_mask) ? 1 : 0;
    if (!want_color && !want_depth)
        return;

    full_clear = !ctx->scissor_enabled ||
                 (ctx->sc_x <= 0 && ctx->sc_y <= 0 &&
                  (double)ctx->sc_x + (double)ctx->sc_w >= (double)ctx->fb_width &&
                  (double)ctx->sc_y + (double)ctx->sc_h >= (double)ctx->fb_height);

    if (full_clear) {
        if (want_color && !g9_clear(ctx->clear_argb))
            set_error(ctx, GL_INVALID_OPERATION);
        if (want_depth && !g9_depth_clear(ctx->clear_depth))
            set_error(ctx, GL_INVALID_OPERATION);
    } else {
        float x0, y0, x1, y1;
        if (compute_clip_box_g9(ctx, &x0, &y0, &x1, &y1)) {
            if (want_color && !want_depth) {
                G9Vertex t1[3], t2[3];
                t1[0].x = x0; t1[0].y = y0; t1[0].z = 0.0f; t1[0].argb = ctx->clear_argb;
                t1[1].x = x1; t1[1].y = y0; t1[1].z = 0.0f; t1[1].argb = ctx->clear_argb;
                t1[2].x = x1; t1[2].y = y1; t1[2].z = 0.0f; t1[2].argb = ctx->clear_argb;

                t2[0].x = x0; t2[0].y = y0; t2[0].z = 0.0f; t2[0].argb = ctx->clear_argb;
                t2[1].x = x1; t2[1].y = y1; t2[1].z = 0.0f; t2[1].argb = ctx->clear_argb;
                t2[2].x = x0; t2[2].y = y1; t2[2].z = 0.0f; t2[2].argb = ctx->clear_argb;

                if (!g9_triangle(t1) || !g9_triangle(t2))
                    set_error(ctx, GL_INVALID_OPERATION);
            } else {
                /* Scissored depth clear: when want_color is 0, blend alpha=0
                 * preserves destination RGB bit-for-bit ((0*s + 255*d + 127)/255 == d)
                 * while G9_ZWRITE without G9_ZTEST unconditionally writes clear_depth. */
                G9VertexEx t1[3], t2[3];
                unsigned clear_flags = want_color ? G9_ZWRITE : (G9_ZWRITE | G9_BLEND);
                unsigned clear_col = want_color ? ctx->clear_argb : 0x00000000u;
                float cz = ctx->clear_depth;

                t1[0].x = x0; t1[0].y = y0; t1[0].z = cz; t1[0].argb = clear_col; t1[0].u = 0.0f; t1[0].v = 0.0f;
                t1[1].x = x1; t1[1].y = y0; t1[1].z = cz; t1[1].argb = clear_col; t1[1].u = 0.0f; t1[1].v = 0.0f;
                t1[2].x = x1; t1[2].y = y1; t1[2].z = cz; t1[2].argb = clear_col; t1[2].u = 0.0f; t1[2].v = 0.0f;

                t2[0].x = x0; t2[0].y = y0; t2[0].z = cz; t2[0].argb = clear_col; t2[0].u = 0.0f; t2[0].v = 0.0f;
                t2[1].x = x1; t2[1].y = y1; t2[1].z = cz; t2[1].argb = clear_col; t2[1].u = 0.0f; t2[1].v = 0.0f;
                t2[2].x = x0; t2[2].y = y1; t2[2].z = cz; t2[2].argb = clear_col; t2[2].u = 0.0f; t2[2].v = 0.0f;

                if (!g9_triangle_ex(t1, clear_flags) || !g9_triangle_ex(t2, clear_flags))
                    set_error(ctx, GL_INVALID_OPERATION);
            }
        }
    }
}

void APIENTRY glFlush(void) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!ctx->double_buffer && ctx->hdc != NULL)
        (void)g9_present((void *)ctx->hdc, 0, 0);
}

void APIENTRY glFinish(void) {
    glFlush();
}

void APIENTRY glPixelStorei(GLenum pname, GLint param) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    switch (pname) {
    case GL_PACK_ALIGNMENT:
        if (param != 1 && param != 2 && param != 4 && param != 8) {
            set_error(ctx, GL_INVALID_VALUE);
            return;
        }
        ctx->pack_alignment = param;
        break;
    case GL_UNPACK_ALIGNMENT:
        if (param != 1 && param != 2 && param != 4 && param != 8) {
            set_error(ctx, GL_INVALID_VALUE);
            return;
        }
        ctx->unpack_alignment = param;
        break;
    case GL_PACK_SWAP_BYTES:
    case GL_PACK_LSB_FIRST:
    case GL_PACK_ROW_LENGTH:
    case GL_PACK_SKIP_PIXELS:
    case GL_PACK_SKIP_ROWS:
    case GL_UNPACK_SWAP_BYTES:
    case GL_UNPACK_LSB_FIRST:
    case GL_UNPACK_ROW_LENGTH:
    case GL_UNPACK_SKIP_PIXELS:
    case GL_UNPACK_SKIP_ROWS:
        set_error(ctx, GL_INVALID_OPERATION);
        break;
    default:
        set_error(ctx, GL_INVALID_ENUM);
        break;
    }
}

void APIENTRY glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height,
                           GLenum format, GLenum type, GLvoid *pixels) {
    G9GlContext *ctx = active_ctx();
    unsigned bpp, row_bytes, align, stride;
    GLsizei row, col;
    unsigned char *base;

    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (width < 0 || height < 0) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    switch (format) {
    case GL_RGB:
    case GL_BGR_EXT:
        bpp = 3u;
        break;
    case GL_RGBA:
    case GL_BGRA_EXT:
        bpp = 4u;
        break;
    case GL_COLOR_INDEX:
    case GL_STENCIL_INDEX:
    case GL_DEPTH_COMPONENT:
    case GL_RED:
    case GL_GREEN:
    case GL_BLUE:
    case GL_ALPHA:
    case GL_LUMINANCE:
    case GL_LUMINANCE_ALPHA:
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    default:
        set_error(ctx, GL_INVALID_ENUM);
        return;
    }
    switch (type) {
    case GL_UNSIGNED_BYTE:
        break;
    case GL_BITMAP:
    case GL_BYTE:
    case GL_UNSIGNED_SHORT:
    case GL_SHORT:
    case GL_UNSIGNED_INT:
    case GL_INT:
    case GL_FLOAT:
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    default:
        set_error(ctx, GL_INVALID_ENUM);
        return;
    }

    if (width == 0 || height == 0)
        return;
    if (!pixels) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }

    row_bytes = (unsigned)width * bpp;
    align = (unsigned)ctx->pack_alignment;
    stride = (row_bytes + (align - 1u)) & ~(align - 1u);
    base = (unsigned char *)pixels;

    for (row = 0; row < height; row++) {
        GLint gl_y = y + row;
        unsigned char *dst_row = base + (unsigned)row * stride;
        if (gl_y < 0 || gl_y >= (GLint)ctx->fb_height)
            continue;
        for (col = 0; col < width; col++) {
            GLint gl_x = x + col;
            unsigned argb = 0u;
            unsigned char *p;
            unsigned char r, g, b;
            if (gl_x < 0 || gl_x >= (GLint)ctx->fb_width)
                continue;
            if (!g9_read((unsigned)gl_x, (ctx->fb_height - 1u) - (unsigned)gl_y, &argb)) {
                set_error(ctx, GL_INVALID_OPERATION);
                return;
            }
            r = (unsigned char)((argb >> 16) & 0xFFu);
            g = (unsigned char)((argb >> 8) & 0xFFu);
            b = (unsigned char)(argb & 0xFFu);
            p = dst_row + (unsigned)col * bpp;
            if (format == GL_RGB) {
                p[0] = r; p[1] = g; p[2] = b;
            } else if (format == GL_RGBA) {
                p[0] = r; p[1] = g; p[2] = b; p[3] = 255u;
            } else if (format == GL_BGR_EXT) {
                p[0] = b; p[1] = g; p[2] = r;
            } else {
                p[0] = b; p[1] = g; p[2] = r; p[3] = 255u;
            }
        }
    }
}

/* ---- Immediate-mode begin/end, colors, vertices ---- */

void APIENTRY glBegin(GLenum mode) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    switch (mode) {
    case GL_TRIANGLES:
    case GL_TRIANGLE_STRIP:
    case GL_TRIANGLE_FAN:
    case GL_QUADS:
    case GL_QUAD_STRIP:
    case GL_POLYGON:
    case GL_POINTS:
    case GL_LINES:
    case GL_LINE_LOOP:
    case GL_LINE_STRIP:
        game_line_stipple_reset();
        update_mvp(ctx);
        ctx->in_begin = 1;
        ctx->prim_mode = mode;
        ctx->prim_count = 0u;
        ctx->strip_parity = 0u;
        break;
    default:
        set_error(ctx, GL_INVALID_ENUM);
        break;
    }
}

void APIENTRY glEnd(void) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (!ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (ctx->prim_mode == GL_LINE_LOOP && ctx->prim_count == 2)
        submit_line(ctx, &ctx->v_buf[0], &ctx->v_first);
    ctx->in_begin = 0;
    ctx->prim_count = 0u;
    ctx->strip_parity = 0u;
}

void APIENTRY glColor3f(GLfloat red, GLfloat green, GLfloat blue) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    ctx->cur_color[0] = red;
    ctx->cur_color[1] = green;
    ctx->cur_color[2] = blue;
    ctx->cur_color[3] = 1.0f;
}

void APIENTRY glColor3fv(const GLfloat *v) {
    if (v) glColor3f(v[0], v[1], v[2]);
}

void APIENTRY glColor4f(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    ctx->cur_color[0] = red;
    ctx->cur_color[1] = green;
    ctx->cur_color[2] = blue;
    ctx->cur_color[3] = alpha;
}

void APIENTRY glColor4fv(const GLfloat *v) {
    if (v) glColor4f(v[0], v[1], v[2], v[3]);
}

void APIENTRY glColor3d(GLdouble red, GLdouble green, GLdouble blue) {
    glColor3f((GLfloat)red, (GLfloat)green, (GLfloat)blue);
}

void APIENTRY glColor3dv(const GLdouble *v) {
    if (v) glColor3f((GLfloat)v[0], (GLfloat)v[1], (GLfloat)v[2]);
}

void APIENTRY glColor4d(GLdouble red, GLdouble green, GLdouble blue, GLdouble alpha) {
    glColor4f((GLfloat)red, (GLfloat)green, (GLfloat)blue, (GLfloat)alpha);
}

void APIENTRY glColor4dv(const GLdouble *v) {
    if (v) glColor4f((GLfloat)v[0], (GLfloat)v[1], (GLfloat)v[2], (GLfloat)v[3]);
}

void APIENTRY glColor3ub(GLubyte red, GLubyte green, GLubyte blue) {
    glColor3f((GLfloat)red * (1.0f / 255.0f),
              (GLfloat)green * (1.0f / 255.0f),
              (GLfloat)blue * (1.0f / 255.0f));
}

void APIENTRY glColor3ubv(const GLubyte *v) {
    if (v) glColor3ub(v[0], v[1], v[2]);
}

void APIENTRY glColor4ub(GLubyte red, GLubyte green, GLubyte blue, GLubyte alpha) {
    glColor4f((GLfloat)red * (1.0f / 255.0f),
              (GLfloat)green * (1.0f / 255.0f),
              (GLfloat)blue * (1.0f / 255.0f),
              (GLfloat)alpha * (1.0f / 255.0f));
}

void APIENTRY glColor4ubv(const GLubyte *v) {
    if (v) glColor4ub(v[0], v[1], v[2], v[3]);
}

void APIENTRY glVertex2f(GLfloat x, GLfloat y) {
    emit_vertex(active_ctx(), x, y, 0.0f, 1.0f);
}

void APIENTRY glVertex2fv(const GLfloat *v) {
    if (v) emit_vertex(active_ctx(), v[0], v[1], 0.0f, 1.0f);
}

void APIENTRY glVertex3f(GLfloat x, GLfloat y, GLfloat z) {
    emit_vertex(active_ctx(), x, y, z, 1.0f);
}

void APIENTRY glVertex3fv(const GLfloat *v) {
    if (v) emit_vertex(active_ctx(), v[0], v[1], v[2], 1.0f);
}

void APIENTRY glVertex4f(GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
    emit_vertex(active_ctx(), x, y, z, w);
}

void APIENTRY glVertex4fv(const GLfloat *v) {
    if (v) emit_vertex(active_ctx(), v[0], v[1], v[2], v[3]);
}

void APIENTRY glVertex2d(GLdouble x, GLdouble y) {
    emit_vertex(active_ctx(), (float)x, (float)y, 0.0f, 1.0f);
}

void APIENTRY glVertex2dv(const GLdouble *v) {
    if (v) emit_vertex(active_ctx(), (float)v[0], (float)v[1], 0.0f, 1.0f);
}

void APIENTRY glVertex3d(GLdouble x, GLdouble y, GLdouble z) {
    emit_vertex(active_ctx(), (float)x, (float)y, (float)z, 1.0f);
}

void APIENTRY glVertex3dv(const GLdouble *v) {
    if (v) emit_vertex(active_ctx(), (float)v[0], (float)v[1], (float)v[2], 1.0f);
}

void APIENTRY glVertex4d(GLdouble x, GLdouble y, GLdouble z, GLdouble w) {
    emit_vertex(active_ctx(), (float)x, (float)y, (float)z, (float)w);
}

void APIENTRY glVertex4dv(const GLdouble *v) {
    if (v) emit_vertex(active_ctx(), (float)v[0], (float)v[1], (float)v[2], (float)v[3]);
}

void APIENTRY glVertex2i(GLint x, GLint y) {
    emit_vertex(active_ctx(), (float)x, (float)y, 0.0f, 1.0f);
}

void APIENTRY glVertex2iv(const GLint *v) {
    if (v) emit_vertex(active_ctx(), (float)v[0], (float)v[1], 0.0f, 1.0f);
}

void APIENTRY glVertex3i(GLint x, GLint y, GLint z) {
    emit_vertex(active_ctx(), (float)x, (float)y, (float)z, 1.0f);
}

void APIENTRY glVertex3iv(const GLint *v) {
    if (v) emit_vertex(active_ctx(), (float)v[0], (float)v[1], (float)v[2], 1.0f);
}

void APIENTRY glVertex2s(GLshort x, GLshort y) {
    emit_vertex(active_ctx(), (float)x, (float)y, 0.0f, 1.0f);
}

void APIENTRY glVertex2sv(const GLshort *v) {
    if (v) emit_vertex(active_ctx(), (float)v[0], (float)v[1], 0.0f, 1.0f);
}

void APIENTRY glVertex3s(GLshort x, GLshort y, GLshort z) {
    emit_vertex(active_ctx(), (float)x, (float)y, (float)z, 1.0f);
}

void APIENTRY glVertex3sv(const GLshort *v) {
    if (v) emit_vertex(active_ctx(), (float)v[0], (float)v[1], (float)v[2], 1.0f);
}

/* ---- Matrix stack & fixed-function transforms ---- */

void APIENTRY glMatrixMode(GLenum mode) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (mode == GL_MODELVIEW || mode == GL_PROJECTION) {
        ctx->matrix_mode = mode;
    } else if (mode == GL_TEXTURE) {
        set_error(ctx, GL_INVALID_OPERATION);
    } else {
        set_error(ctx, GL_INVALID_ENUM);
    }
}

void APIENTRY glLoadIdentity(void) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    identity_mat(current_matrix(ctx));
    ctx->mvp_dirty = 1;
}

void APIENTRY glLoadMatrixf(const GLfloat *m) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!m) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    copy_mat(current_matrix(ctx), m);
    ctx->mvp_dirty = 1;
}

void APIENTRY glLoadMatrixd(const GLdouble *m) {
    float mf[16];
    unsigned i;
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!m) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    for (i = 0u; i < 16u; i++)
        mf[i] = (float)m[i];
    copy_mat(current_matrix(ctx), mf);
    ctx->mvp_dirty = 1;
}

void APIENTRY glMultMatrixf(const GLfloat *m) {
    G9GlContext *ctx = active_ctx();
    float *cur;
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!m) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    cur = current_matrix(ctx);
    mul_mat(cur, cur, m);
    ctx->mvp_dirty = 1;
}

void APIENTRY glMultMatrixd(const GLdouble *m) {
    float mf[16];
    unsigned i;
    G9GlContext *ctx = active_ctx();
    float *cur;
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!m) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    for (i = 0u; i < 16u; i++)
        mf[i] = (float)m[i];
    cur = current_matrix(ctx);
    mul_mat(cur, cur, mf);
    ctx->mvp_dirty = 1;
}

void APIENTRY glPushMatrix(void) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (ctx->matrix_mode == GL_PROJECTION) {
        if (ctx->proj_top + 1u >= G9GL_PROJ_STACK_MAX) {
            set_error(ctx, GL_STACK_OVERFLOW);
            return;
        }
        copy_mat(ctx->proj_stack[ctx->proj_top + 1u], ctx->proj_stack[ctx->proj_top]);
        ctx->proj_top++;
    } else {
        if (ctx->mv_top + 1u >= G9GL_MV_STACK_MAX) {
            set_error(ctx, GL_STACK_OVERFLOW);
            return;
        }
        copy_mat(ctx->mv_stack[ctx->mv_top + 1u], ctx->mv_stack[ctx->mv_top]);
        ctx->mv_top++;
    }
}

void APIENTRY glPopMatrix(void) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (ctx->matrix_mode == GL_PROJECTION) {
        if (ctx->proj_top == 0u) {
            set_error(ctx, GL_STACK_UNDERFLOW);
            return;
        }
        ctx->proj_top--;
    } else {
        if (ctx->mv_top == 0u) {
            set_error(ctx, GL_STACK_UNDERFLOW);
            return;
        }
        ctx->mv_top--;
    }
    ctx->mvp_dirty = 1;
}

void APIENTRY glTranslatef(GLfloat x, GLfloat y, GLfloat z) {
    float t[16];
    G9GlContext *ctx = active_ctx();
    float *cur;
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    identity_mat(t);
    t[12] = x;
    t[13] = y;
    t[14] = z;
    cur = current_matrix(ctx);
    mul_mat(cur, cur, t);
    ctx->mvp_dirty = 1;
}

void APIENTRY glTranslated(GLdouble x, GLdouble y, GLdouble z) {
    glTranslatef((GLfloat)x, (GLfloat)y, (GLfloat)z);
}

void APIENTRY glScalef(GLfloat x, GLfloat y, GLfloat z) {
    float s[16];
    G9GlContext *ctx = active_ctx();
    float *cur;
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    identity_mat(s);
    s[0] = x;
    s[5] = y;
    s[10] = z;
    cur = current_matrix(ctx);
    mul_mat(cur, cur, s);
    ctx->mvp_dirty = 1;
}

void APIENTRY glScaled(GLdouble x, GLdouble y, GLdouble z) {
    glScalef((GLfloat)x, (GLfloat)y, (GLfloat)z);
}

void APIENTRY glRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z) {
    float r[16];
    float len, inv_len, nx, ny, nz, s, c, omc;
    G9GlContext *ctx = active_ctx();
    float *cur;

    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    len = g9_sqrtf(x * x + y * y + z * z);
    if (!(len > 1.0e-30f))
        return;
    inv_len = 1.0f / len;
    nx = x * inv_len;
    ny = y * inv_len;
    nz = z * inv_len;

    g9_sincos_deg((double)angle, &s, &c);
    omc = 1.0f - c;

    identity_mat(r);
    r[0]  = nx * nx * omc + c;
    r[1]  = ny * nx * omc + nz * s;
    r[2]  = nx * nz * omc - ny * s;

    r[4]  = nx * ny * omc - nz * s;
    r[5]  = ny * ny * omc + c;
    r[6]  = ny * nz * omc + nx * s;

    r[8]  = nx * nz * omc + ny * s;
    r[9]  = ny * nz * omc - nx * s;
    r[10] = nz * nz * omc + c;

    cur = current_matrix(ctx);
    mul_mat(cur, cur, r);
    ctx->mvp_dirty = 1;
}

void APIENTRY glRotated(GLdouble angle, GLdouble x, GLdouble y, GLdouble z) {
    glRotatef((GLfloat)angle, (GLfloat)x, (GLfloat)y, (GLfloat)z);
}

void APIENTRY glOrtho(GLdouble left, GLdouble right, GLdouble bottom,
                      GLdouble top, GLdouble zNear, GLdouble zFar) {
    float m[16];
    double rl, tb, fn;
    G9GlContext *ctx = active_ctx();
    float *cur;

    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (left == right || bottom == top || zNear == zFar) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    rl = right - left;
    tb = top - bottom;
    fn = zFar - zNear;

    identity_mat(m);
    m[0]  = (float)(2.0 / rl);
    m[5]  = (float)(2.0 / tb);
    m[10] = (float)(-2.0 / fn);
    m[12] = (float)(-(right + left) / rl);
    m[13] = (float)(-(top + bottom) / tb);
    m[14] = (float)(-(zFar + zNear) / fn);

    cur = current_matrix(ctx);
    mul_mat(cur, cur, m);
    ctx->mvp_dirty = 1;
}

void APIENTRY glFrustum(GLdouble left, GLdouble right, GLdouble bottom,
                        GLdouble top, GLdouble zNear, GLdouble zFar) {
    float m[16];
    double rl, tb, fn;
    unsigned i;
    G9GlContext *ctx = active_ctx();
    float *cur;

    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (zNear <= 0.0 || zFar <= 0.0 || left == right || bottom == top || zNear == zFar) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    rl = right - left;
    tb = top - bottom;
    fn = zFar - zNear;

    for (i = 0u; i < 16u; i++)
        m[i] = 0.0f;
    m[0]  = (float)((2.0 * zNear) / rl);
    m[5]  = (float)((2.0 * zNear) / tb);
    m[8]  = (float)((right + left) / rl);
    m[9]  = (float)((top + bottom) / tb);
    m[10] = (float)(-(zFar + zNear) / fn);
    m[11] = -1.0f;
    m[14] = (float)((-2.0 * zFar * zNear) / fn);

    cur = current_matrix(ctx);
    mul_mat(cur, cur, m);
    ctx->mvp_dirty = 1;
}

/* ---- State enable/disable, culling, shading, hints, queries ---- */

void APIENTRY glEnable(GLenum cap) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (cap == GL_CULL_FACE) {
        ctx->cull_enabled = 1;
    } else if (cap == GL_SCISSOR_TEST) {
        ctx->scissor_enabled = 1;
    } else if (cap == GL_DEPTH_TEST) {
        ctx->depth_test_enabled = 1;
    } else if (cap == GL_BLEND) {
        ctx->blend_enabled = 1;
    } else if (cap == GL_TEXTURE_2D) {
        ctx->tex2d_enabled = 1;
    } else if (cap == GL_ALPHA_TEST) {
        ctx->alpha_test = 1;
    } else if (light_enable(cap, 1) ||
               game_enable(cap, 1)) {
        return;
    } else if (is_known_unsupported_cap(cap)) {
        set_error(ctx, GL_INVALID_OPERATION);
    } else {
        set_error(ctx, GL_INVALID_ENUM);
    }
}

void APIENTRY glDisable(GLenum cap) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (cap == GL_CULL_FACE) {
        ctx->cull_enabled = 0;
    } else if (cap == GL_SCISSOR_TEST) {
        ctx->scissor_enabled = 0;
    } else if (cap == GL_DEPTH_TEST) {
        ctx->depth_test_enabled = 0;
    } else if (cap == GL_BLEND) {
        ctx->blend_enabled = 0;
    } else if (cap == GL_TEXTURE_2D) {
        ctx->tex2d_enabled = 0;
    } else if (cap == GL_ALPHA_TEST) {
        ctx->alpha_test = 0;
    } else if (light_enable(cap, 0) ||
               game_enable(cap, 0)) {
        return;
    } else if (is_known_unsupported_cap(cap)) {
        /* Disabling an already-unsupported/disabled feature is a valid no-op. */
    } else {
        set_error(ctx, GL_INVALID_ENUM);
    }
}

GLboolean APIENTRY glIsEnabled(GLenum cap) {
    G9GlContext *ctx = active_ctx();
    GLboolean arr_en = GL_FALSE;
    if (!ctx) return GL_FALSE;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return GL_FALSE;
    }
    if (cap == GL_CULL_FACE)
        return ctx->cull_enabled ? GL_TRUE : GL_FALSE;
    if (cap == GL_SCISSOR_TEST)
        return ctx->scissor_enabled ? GL_TRUE : GL_FALSE;
    if (cap == GL_DEPTH_TEST)
        return ctx->depth_test_enabled ? GL_TRUE : GL_FALSE;
    if (cap == GL_BLEND)
        return ctx->blend_enabled ? GL_TRUE : GL_FALSE;
    if (cap == GL_TEXTURE_2D)
        return ctx->tex2d_enabled ? GL_TRUE : GL_FALSE;
    if (cap == GL_ALPHA_TEST) return ctx->alpha_test ? GL_TRUE : GL_FALSE;
    if (light_is_enabled(cap, &arr_en)) return arr_en;
    int enabled;
    if (game_is_enabled(cap, &enabled)) return enabled ? GL_TRUE : GL_FALSE;
    if (g9gl_arrays_is_enabled(ctx, cap, &arr_en))
        return arr_en;
    if (is_known_unsupported_cap(cap))
        return GL_FALSE;
    set_error(ctx, GL_INVALID_ENUM);
    return GL_FALSE;
}

void APIENTRY glCullFace(GLenum mode) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (mode == GL_FRONT || mode == GL_BACK || mode == GL_FRONT_AND_BACK) {
        ctx->cull_mode = mode;
    } else {
        set_error(ctx, GL_INVALID_ENUM);
    }
}

void APIENTRY glFrontFace(GLenum mode) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (mode == GL_CCW || mode == GL_CW) {
        ctx->front_face = mode;
    } else {
        set_error(ctx, GL_INVALID_ENUM);
    }
}

void APIENTRY glShadeModel(GLenum mode) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (mode == GL_SMOOTH || mode == GL_FLAT) {
        ctx->shade_model = mode;
    } else {
        set_error(ctx, GL_INVALID_ENUM);
    }
}

void APIENTRY glPolygonMode(GLenum face, GLenum mode) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) {
        set_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (mode == GL_FILL) {
        return;
    }
    if (mode == GL_LINE || mode == GL_POINT) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    set_error(ctx, GL_INVALID_ENUM);
}

void APIENTRY glHint(GLenum target, GLenum mode) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (mode != GL_DONT_CARE && mode != GL_FASTEST && mode != GL_NICEST) {
        set_error(ctx, GL_INVALID_ENUM);
        return;
    }
    switch (target) {
    case GL_PERSPECTIVE_CORRECTION_HINT:
    case GL_POINT_SMOOTH_HINT:
    case GL_LINE_SMOOTH_HINT:
    case GL_POLYGON_SMOOTH_HINT:
    case GL_FOG_HINT:
        break;
    default:
        set_error(ctx, GL_INVALID_ENUM);
        break;
    }
}

/* Only include names whose component counts and conversions are known. */
static int game_query(const G9GlContext *ctx, GLenum pname, GLfloat *v) {
    switch (pname) {
    case GL_LINE_WIDTH: v[0] = ctx->line_width; return 1;
    case GL_POINT_SIZE: v[0] = ctx->point_size; return 1;
    case GL_LINE_WIDTH_RANGE:
    case GL_POINT_SIZE_RANGE: v[0] = 1.0f; v[1] = 8.0f; return 2;
    case GL_LINE_WIDTH_GRANULARITY:
    case GL_POINT_SIZE_GRANULARITY: v[0] = 1.0f; return 1;
    case GL_ALPHA_TEST: v[0] = (GLfloat)ctx->alpha_test; return 1;
    case GL_ALPHA_TEST_FUNC: v[0] = (GLfloat)ctx->alpha_func; return 1;
    case GL_ALPHA_TEST_REF: v[0] = ctx->alpha_ref; return 1;
    case GL_DRAW_BUFFER:
    case GL_READ_BUFFER: v[0] = (GLfloat)drawable_buffer(ctx); return 1;
    default: break;
    }
    int count = game_get(pname, v);
    return count ? count : light_get(pname, v);
}

/* Resolve a value and its component count once. Converting at the API
 * boundary keeps all four glGet entry points consistent. */
static unsigned get_state(GLenum pname, GLdouble *params, const void *output) {
    G9GlContext *ctx = active_ctx();
    GLfloat values[4];
    GLint integer;
    if (!ctx) return 0;
    if (ctx->in_begin) { set_error(ctx, GL_INVALID_OPERATION); return 0; }
    if (!output) { set_error(ctx, GL_INVALID_VALUE); return 0; }
    switch (pname) {
    case GL_VIEWPORT:
        params[0] = ctx->vp_x;
        params[1] = ctx->vp_y;
        params[2] = ctx->vp_w;
        params[3] = ctx->vp_h;
        return 4;
    case GL_SCISSOR_BOX:
        params[0] = ctx->sc_x;
        params[1] = ctx->sc_y;
        params[2] = ctx->sc_w;
        params[3] = ctx->sc_h;
        return 4;
    case GL_SCISSOR_TEST:
        params[0] = ctx->scissor_enabled ? 1 : 0;
        break;
    case GL_CULL_FACE:
        params[0] = ctx->cull_enabled ? 1 : 0;
        break;
    case GL_CULL_FACE_MODE:
        params[0] = (GLint)ctx->cull_mode;
        break;
    case GL_FRONT_FACE:
        params[0] = (GLint)ctx->front_face;
        break;
    case GL_SHADE_MODEL:
        params[0] = (GLint)ctx->shade_model;
        break;
    case GL_MATRIX_MODE:
        params[0] = (GLint)ctx->matrix_mode;
        break;
    case GL_MODELVIEW_STACK_DEPTH:
        params[0] = (GLint)(ctx->mv_top + 1u);
        break;
    case GL_PROJECTION_STACK_DEPTH:
        params[0] = (GLint)(ctx->proj_top + 1u);
        break;
    case GL_MAX_MODELVIEW_STACK_DEPTH:
        params[0] = (GLint)G9GL_MV_STACK_MAX;
        break;
    case GL_MAX_PROJECTION_STACK_DEPTH:
        params[0] = (GLint)G9GL_PROJ_STACK_MAX;
        break;
    case GL_MAX_VIEWPORT_DIMS:
        params[0] = (GLint)G9GL_MAX_W;
        params[1] = (GLint)G9GL_MAX_H;
        return 2;
    case GL_MAX_TEXTURE_SIZE:
        params[0] = (GLint)G9GL_MAX_TEX_SIZE;
        break;
    case GL_PACK_ALIGNMENT:
        params[0] = ctx->pack_alignment;
        break;
    case GL_UNPACK_ALIGNMENT:
        params[0] = ctx->unpack_alignment;
        break;
    case GL_RED_BITS:
    case GL_GREEN_BITS:
    case GL_BLUE_BITS:
        params[0] = 8;
        break;
    case GL_ALPHA_BITS:
    case GL_STENCIL_BITS:
        params[0] = 0;
        break;
    case GL_DEPTH_BITS:
        params[0] = 16;
        break;
    case GL_DOUBLEBUFFER:
        params[0] = ctx->double_buffer ? 1 : 0;
        break;
    case GL_RGBA_MODE:
        params[0] = 1;
        break;
    case GL_DEPTH_TEST:
        params[0] = ctx->depth_test_enabled ? 1 : 0;
        break;
    case GL_DEPTH_WRITEMASK:
        params[0] = ctx->depth_mask ? 1 : 0;
        break;
    case GL_DEPTH_FUNC:
        params[0] = (GLint)ctx->depth_func;
        break;
    case GL_BLEND:
        params[0] = ctx->blend_enabled ? 1 : 0;
        break;
    case GL_BLEND_SRC:
        params[0] = (GLint)ctx->blend_src;
        break;
    case GL_BLEND_DST:
        params[0] = (GLint)ctx->blend_dst;
        break;
    case GL_TEXTURE_2D:
        params[0] = ctx->tex2d_enabled ? 1 : 0;
        break;
    case GL_TEXTURE_BINDING_2D:
        params[0] = (GLint)bound_tex(ctx)->name;
        break;
    case GL_MODELVIEW_MATRIX:
    case GL_PROJECTION_MATRIX: {
        const float *m = pname == GL_MODELVIEW_MATRIX ?
            ctx->mv_stack[ctx->mv_top] : ctx->proj_stack[ctx->proj_top];
        for (unsigned i = 0; i < 16; ++i) params[i] = m[i];
        return 16;
    }
    case GL_CURRENT_COLOR:
    case GL_COLOR_CLEAR_VALUE:
    case GL_CURRENT_TEXTURE_COORDS: {
        const float *v = pname == GL_CURRENT_COLOR ? ctx->cur_color :
            (pname == GL_COLOR_CLEAR_VALUE ? ctx->clear_rgba : ctx->cur_texcoord);
        for (unsigned i = 0; i < 4; ++i) params[i] = v[i];
        return 4;
    }
    case GL_DEPTH_CLEAR_VALUE: params[0] = ctx->clear_depth; break;
    case GL_DEPTH_RANGE:
        params[0] = ctx->depth_near;
        params[1] = ctx->depth_far;
        return 2;
    case GL_CURRENT_NORMAL:
        for (unsigned i = 0; i < 3; ++i) params[i] = ctx->cur_normal[i];
        return 3;
    case GL_CURRENT_INDEX: params[0] = ctx->cur_index; break;
    case GL_MAX_CLIENT_ATTRIB_STACK_DEPTH: params[0] = G9GL_CLIENT_DEPTH; break;
    case GL_CLIENT_ATTRIB_STACK_DEPTH: params[0] = ctx->client_depth; break;
    default: {
        if (g9gl_arrays_get_scalar_int(ctx, pname, &integer)) {
            params[0] = integer;
            break;
        }
        int n = game_query(ctx, pname, values);
        if (n <= 0) { set_error(ctx, GL_INVALID_ENUM); return 0; }
        for (int k = 0; k < n; ++k) params[k] = values[k];
        return (unsigned)n;
    }
    }
    return 1;
}

void APIENTRY glGetDoublev(GLenum name, GLdouble *out) {
    (void)get_state(name, out, out);
}

void APIENTRY glGetFloatv(GLenum name, GLfloat *out) {
    GLdouble v[16];
    unsigned count = get_state(name, v, out);
    for (unsigned i = 0; i < count; ++i) out[i] = (GLfloat)v[i];
}

void APIENTRY glGetBooleanv(GLenum name, GLboolean *out) {
    GLdouble v[16];
    unsigned count = get_state(name, v, out);
    for (unsigned i = 0; i < count; ++i) out[i] = v[i] != 0 ? GL_TRUE : GL_FALSE;
}

void APIENTRY glGetIntegerv(GLenum name, GLint *out) {
    GLdouble v[16];
    unsigned count = get_state(name, v, out);
    for (unsigned i = 0; i < count; ++i) {
        switch (name) {
        case GL_CURRENT_COLOR: case GL_CURRENT_NORMAL: case GL_COLOR_CLEAR_VALUE:
        case GL_DEPTH_CLEAR_VALUE: case GL_DEPTH_RANGE: case GL_ALPHA_TEST_REF:
        case GL_CURRENT_RASTER_COLOR: case GL_FOG_COLOR: case GL_LIGHT_MODEL_AMBIENT:
            out[i] = g9gl_arr_normf_to_glint((float)v[i]);
            break;
        default:
            if (v[i] >= 2147483647.0) out[i] = 2147483647;
            else if (v[i] <= -2147483648.0) out[i] = -2147483647 - 1;
            else if (v[i] != v[i]) out[i] = 0;
            else out[i] = (GLint)(v[i] < 0 ? v[i] - 0.5 : v[i] + 0.5);
        }
    }
}

void APIENTRY glPushClientAttrib(GLbitfield mask) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) { set_error(ctx, GL_INVALID_OPERATION); return; }
    if (ctx->client_depth == G9GL_CLIENT_DEPTH) { set_error(ctx, GL_STACK_OVERFLOW); return; }
    G9ClientSlot *slot = &ctx->client_stack[ctx->client_depth++];
    slot->mask = mask;
    if (mask & GL_CLIENT_VERTEX_ARRAY_BIT) slot->arrays = ctx->arrays;
    if (mask & GL_CLIENT_PIXEL_STORE_BIT) {
        slot->pack = ctx->pack_alignment;
        slot->unpack = ctx->unpack_alignment;
    }
}

void APIENTRY glPopClientAttrib(void) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) { set_error(ctx, GL_INVALID_OPERATION); return; }
    if (!ctx->client_depth) { set_error(ctx, GL_STACK_UNDERFLOW); return; }
    G9ClientSlot *slot = &ctx->client_stack[--ctx->client_depth];
    if (slot->mask & GL_CLIENT_VERTEX_ARRAY_BIT) ctx->arrays = slot->arrays;
    if (slot->mask & GL_CLIENT_PIXEL_STORE_BIT) {
        ctx->pack_alignment = slot->pack;
        ctx->unpack_alignment = slot->unpack;
    }
}

/* ---- Fixed-function 2D textures, depth, and alpha blending ---- */

static int parse_tex_internal_format(GLint internalformat, int *out_mode) {
    switch (internalformat) {
    case 4:
    case GL_RGBA:
    case GL_RGBA2:
    case GL_RGBA4:
    case GL_RGB5_A1:
    case GL_RGBA8:
    case GL_RGBA12:
    case GL_RGBA16:
        *out_mode = G9GL_TEX_FMT_RGBA;
        return 1;
    case 3:
    case GL_RGB:
    case GL_RGB4:
    case GL_RGB5:
    case GL_RGB8:
    case GL_RGB10:
    case GL_RGB12:
    case GL_RGB16:
#ifdef GL_R3_G3_B2
    case GL_R3_G3_B2:
#endif
        *out_mode = G9GL_TEX_FMT_RGB;
        return 1;
    case 1:
    case GL_LUMINANCE:
    case GL_LUMINANCE4:
    case GL_LUMINANCE8:
    case GL_LUMINANCE12:
    case GL_LUMINANCE16:
        *out_mode = G9GL_TEX_FMT_LUMINANCE;
        return 1;
    case 2:
    case GL_LUMINANCE_ALPHA:
    case GL_LUMINANCE4_ALPHA4:
    case GL_LUMINANCE6_ALPHA2:
    case GL_LUMINANCE8_ALPHA8:
    case GL_LUMINANCE12_ALPHA4:
    case GL_LUMINANCE12_ALPHA12:
    case GL_LUMINANCE16_ALPHA16:
        *out_mode = G9GL_TEX_FMT_LUMINANCE_ALPHA;
        return 1;
    case GL_ALPHA:
    case GL_ALPHA4:
    case GL_ALPHA8:
    case GL_ALPHA12:
    case GL_ALPHA16:
        *out_mode = G9GL_TEX_FMT_ALPHA;
        return 1;
    default:
        return 0;
    }
}

static int validate_tex_src_format_type(G9GlContext *ctx, GLenum format,
                                        GLenum type, unsigned *out_bpp) {
    switch (format) {
    case GL_RGBA:
    case GL_BGRA_EXT:
        *out_bpp = 4u;
        break;
    case GL_RGB:
    case GL_BGR_EXT:
        *out_bpp = 3u;
        break;
    case GL_LUMINANCE_ALPHA:
        *out_bpp = 2u;
        break;
    case GL_LUMINANCE:
    case GL_ALPHA:
        *out_bpp = 1u;
        break;
    case GL_COLOR_INDEX:
    case GL_RED:
    case GL_GREEN:
    case GL_BLUE:
    case GL_STENCIL_INDEX:
    case GL_DEPTH_COMPONENT:
        set_error(ctx, GL_INVALID_OPERATION);
        return 0;
    default:
        set_error(ctx, GL_INVALID_ENUM);
        return 0;
    }

    switch (type) {
    case GL_UNSIGNED_BYTE:
        return 1;
    case GL_BITMAP:
    case GL_BYTE:
    case GL_UNSIGNED_SHORT:
    case GL_SHORT:
    case GL_UNSIGNED_INT:
    case GL_INT:
    case GL_FLOAT:
        set_error(ctx, GL_INVALID_OPERATION);
        return 0;
    default:
        set_error(ctx, GL_INVALID_ENUM);
        return 0;
    }
}

static void convert_tex_rect(unsigned *dst, unsigned dst_pitch,
                             unsigned xoff, unsigned yoff,
                             unsigned w, unsigned h,
                             int internal_mode, GLenum format,
                             unsigned src_bpp, unsigned unpack_align,
                             const unsigned char *src) {
    unsigned row_bytes = w * src_bpp;
    unsigned stride = (row_bytes + (unpack_align - 1u)) & ~(unpack_align - 1u);
    unsigned row, col;

    for (row = 0u; row < h; row++) {
        const unsigned char *srow = src + row * stride;
        unsigned *drow = dst + (yoff + row) * dst_pitch + xoff;
        for (col = 0u; col < w; col++) {
            const unsigned char *p = srow + col * src_bpp;
            unsigned r = 255u, g = 255u, b = 255u, a = 255u;

            if (format == GL_RGBA) {
                r = p[0]; g = p[1]; b = p[2]; a = p[3];
            } else if (format == GL_RGB) {
                r = p[0]; g = p[1]; b = p[2]; a = 255u;
            } else if (format == GL_BGRA_EXT) {
                b = p[0]; g = p[1]; r = p[2]; a = p[3];
            } else if (format == GL_BGR_EXT) {
                b = p[0]; g = p[1]; r = p[2]; a = 255u;
            } else if (format == GL_LUMINANCE) {
                r = g = b = p[0]; a = 255u;
            } else if (format == GL_LUMINANCE_ALPHA) {
                r = g = b = p[0]; a = p[1];
            } else { /* GL_ALPHA */
                r = g = b = 255u; a = p[0];
            }

            if (internal_mode == G9GL_TEX_FMT_RGB) {
                a = 255u;
            } else if (internal_mode == G9GL_TEX_FMT_LUMINANCE) {
                g = r; b = r; a = 255u;
            } else if (internal_mode == G9GL_TEX_FMT_LUMINANCE_ALPHA) {
                g = r; b = r;
            } else if (internal_mode == G9GL_TEX_FMT_ALPHA) {
                r = 255u; g = 255u; b = 255u;
            }

            drow[col] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
}

void APIENTRY glGenTextures(GLsizei n, GLuint *textures) {
    G9GlContext *ctx = active_ctx();
    unsigned free_slots = 0u;
    unsigned i;
    GLsizei k;

    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (n < 0) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (n == 0)
        return;
    if (!textures) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }

    for (i = 1u; i < G9GL_MAX_TEXTURES; i++) {
        if (!ctx->textures[i].used)
            free_slots++;
    }
    if ((unsigned)n > free_slots) {
        for (k = 0; k < n; k++)
            textures[k] = 0u;
        set_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }

    for (k = 0; k < n; k++) {
        GLuint id = ctx->next_tex_name;
        if (id == 0u)
            id = 1u;
        while (find_tex_slot(ctx, id) >= 0) {
            id++;
            if (id == 0u)
                id = 1u;
        }
        ctx->next_tex_name = id + 1u;
        if (ctx->next_tex_name == 0u)
            ctx->next_tex_name = 1u;
        (void)alloc_tex_slot(ctx, id);
        textures[k] = id;
    }
}

void APIENTRY glBindTexture(GLenum target, GLuint texture) {
    G9GlContext *ctx = active_ctx();
    int slot;

    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (target == GL_TEXTURE_1D) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (target != GL_TEXTURE_2D) {
        set_error(ctx, GL_INVALID_ENUM);
        return;
    }

    slot = find_tex_slot(ctx, texture);
    if (slot < 0) {
        slot = alloc_tex_slot(ctx, texture);
        if (slot < 0) {
            set_error(ctx, GL_OUT_OF_MEMORY);
            return;
        }
    }
    ctx->textures[slot].instantiated = 1;
    ctx->bound_tex_slot = (unsigned)slot;
}

void APIENTRY glDeleteTextures(GLsizei n, const GLuint *textures) {
    G9GlContext *ctx = active_ctx();
    GLsizei k;

    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (n < 0) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (n == 0)
        return;
    if (!textures) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }

    for (k = 0; k < n; k++) {
        GLuint id = textures[k];
        int slot;
        if (id == 0u)
            continue;
        slot = find_tex_slot(ctx, id);
        if (slot <= 0)
            continue;
        if (ctx->gpu_tex_valid && ctx->gpu_tex_name == id)
            ctx->gpu_tex_valid = 0;
        free_tex_pixels(&ctx->textures[slot]);
        zero_bytes(&ctx->textures[slot], (unsigned)sizeof(ctx->textures[slot]));
        if (ctx->bound_tex_slot == (unsigned)slot)
            ctx->bound_tex_slot = 0u;
    }
}

GLboolean APIENTRY glIsTexture(GLuint texture) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return GL_FALSE;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return GL_FALSE;
    }
    if (texture == 0u)
        return GL_FALSE;
    int slot = find_tex_slot(ctx, texture);
    return (slot > 0 && ctx->textures[slot].instantiated) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glTexImage2D(GLenum target, GLint level, GLint internalformat,
                           GLsizei width, GLsizei height, GLint border,
                           GLenum format, GLenum type, const GLvoid *pixels) {
    G9GlContext *ctx = active_ctx();
    G9GlTexObj *tex;
    int internal_mode = G9GL_TEX_FMT_RGBA;
    unsigned src_bpp = 0u;
    unsigned count, i;
    unsigned *buf;

    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (target == GL_PROXY_TEXTURE_2D) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (target != GL_TEXTURE_2D) {
        set_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (level < 0 || level >= G9GL_LEVELS) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (border < 0 || border > 1) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (border != 0) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (width < 0 || height < 0 || width > (1024 >> level) || height > (1024 >> level) ||
        (width && height && !G9_FITS_IMAGE((unsigned)width,(unsigned)height))) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!parse_tex_internal_format(internalformat, &internal_mode)) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!validate_tex_src_format_type(ctx, format, type, &src_bpp))
        return;

    tex = bound_tex(ctx);
    G9GlLevel *image = &tex->image[level];
    if (width == 0 || height == 0) {
        free_level(image);
        image->internal_mode = internal_mode;
        tex->gen++;
        if (ctx->gpu_tex_valid && ctx->gpu_tex_name == tex->name)
            ctx->gpu_tex_valid = 0;
        return;
    }

    count = (unsigned)width * (unsigned)height;
    /* Bound actual image storage separately from the namespace. Replacing a
     * texture leaves its old image intact if allocation fails. */
    unsigned total = count;
    for (i = 0; i < G9GL_MAX_TEXTURES; ++i) {
        const G9GlTexObj *other = &ctx->textures[i];
        if (!other->used) continue;
        for (int j=0; j<G9GL_LEVELS; ++j) {
            const G9GlLevel *im=&other->image[j];
            if (im!=image) total += im->width*im->height;
        }
    }
    if (total > 32u * 1024u * 1024u / sizeof(unsigned)) {
        set_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }
    buf = (unsigned *)GlobalAlloc(GMEM_FIXED, (SIZE_T)(count * sizeof(unsigned)));
    if (!buf) {
        set_error(ctx, GL_OUT_OF_MEMORY);
        return;
    }

    if (pixels) {
        convert_tex_rect(buf, (unsigned)width, 0u, 0u,
                         (unsigned)width, (unsigned)height,
                         internal_mode, format, src_bpp,
                         (unsigned)ctx->unpack_alignment,
                         (const unsigned char *)pixels);
    } else {
        unsigned fill = (internal_mode == G9GL_TEX_FMT_RGB ||
                         internal_mode == G9GL_TEX_FMT_LUMINANCE)
                            ? 0xFF000000u
                            : 0x00000000u;
        for (i = 0u; i < count; i++)
            buf[i] = fill;
    }

    free_level(image);
    image->internal_format = internalformat;
    image->argb = buf;
    image->width = (unsigned)width;
    image->height = (unsigned)height;
    image->internal_mode = internal_mode;
    tex->gen++;
    if (ctx->gpu_tex_valid && ctx->gpu_tex_name == tex->name)
        ctx->gpu_tex_valid = 0;
}

void APIENTRY glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset,
                              GLsizei width, GLsizei height, GLenum format,
                              GLenum type, const GLvoid *pixels) {
    G9GlContext *ctx = active_ctx();
    G9GlTexObj *tex;
    unsigned src_bpp = 0u;

    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (target != GL_TEXTURE_2D) {
        set_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (level < 0 || level >= G9GL_LEVELS) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (!validate_tex_src_format_type(ctx, format, type, &src_bpp))
        return;

    tex = bound_tex(ctx);
    G9GlLevel *image = &tex->image[level];
    if (!image->argb || image->width == 0u || image->height == 0u) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (xoffset < 0 || yoffset < 0 || width < 0 || height < 0 ||
        (unsigned)xoffset > image->width || (unsigned)yoffset > image->height ||
        (unsigned)width > image->width - (unsigned)xoffset ||
        (unsigned)height > image->height - (unsigned)yoffset) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    if (width == 0 || height == 0)
        return;
    if (!pixels) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }

    convert_tex_rect(image->argb, image->width, (unsigned)xoffset, (unsigned)yoffset,
                     (unsigned)width, (unsigned)height,
                     image->internal_mode, format, src_bpp,
                     (unsigned)ctx->unpack_alignment,
                     (const unsigned char *)pixels);
    tex->gen++;
    if (ctx->gpu_tex_valid && ctx->gpu_tex_name == tex->name)
        ctx->gpu_tex_valid = 0;
}

void APIENTRY glTexParameteri(GLenum target, GLenum pname, GLint param) {
    G9GlContext *ctx = active_ctx();
    G9GlTexObj *tex;

    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (target == GL_TEXTURE_1D) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (target != GL_TEXTURE_2D) {
        set_error(ctx, GL_INVALID_ENUM);
        return;
    }

    tex = bound_tex(ctx);
    switch (pname) {
    case GL_TEXTURE_MIN_FILTER:
        if (param == GL_NEAREST || param == GL_LINEAR ||
            param == GL_NEAREST_MIPMAP_NEAREST || param == GL_LINEAR_MIPMAP_NEAREST) {
            tex->min_filter = (GLenum)param;
        } else if (param == GL_NEAREST_MIPMAP_LINEAR ||
                   param == GL_LINEAR_MIPMAP_LINEAR) {
            set_error(ctx, GL_INVALID_OPERATION);
        } else {
            set_error(ctx, GL_INVALID_ENUM);
        }
        break;
    case GL_TEXTURE_MAG_FILTER:
        if (param == GL_NEAREST || param == GL_LINEAR) {
            tex->mag_filter = (GLenum)param;
        } else {
            set_error(ctx, GL_INVALID_ENUM);
        }
        break;
    case GL_TEXTURE_WRAP_S:
        if (param == GL_REPEAT || param == GL_CLAMP || param == GL_CLAMP_TO_EDGE) {
            tex->wrap_s = (GLenum)param;
        } else {
            set_error(ctx, GL_INVALID_ENUM);
        }
        break;
    case GL_TEXTURE_WRAP_T:
        if (param == GL_REPEAT || param == GL_CLAMP || param == GL_CLAMP_TO_EDGE) {
            tex->wrap_t = (GLenum)param;
        } else {
            set_error(ctx, GL_INVALID_ENUM);
        }
        break;
    case GL_TEXTURE_PRIORITY:
    case GL_TEXTURE_BORDER_COLOR:
        set_error(ctx, GL_INVALID_OPERATION);
        break;
    default:
        set_error(ctx, GL_INVALID_ENUM);
        break;
    }
}

void APIENTRY glTexParameterf(GLenum target, GLenum pname, GLfloat param) {
    GLint iparam = (param >= 0.0f && param <= 1.0e9f) ? (GLint)(param + 0.5f) : -1;
    glTexParameteri(target, pname, iparam);
}

void APIENTRY glTexParameteriv(GLenum target, GLenum pname, const GLint *params) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (!params) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    glTexParameteri(target, pname, params[0]);
}

void APIENTRY glTexParameterfv(GLenum target, GLenum pname, const GLfloat *params) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (!params) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    glTexParameterf(target, pname, params[0]);
}

void APIENTRY glGetTexLevelParameteriv(GLenum target, GLint level, GLenum pname, GLint *out) {
    G9GlContext *ctx=active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) { set_error(ctx,GL_INVALID_OPERATION); return; }
    if (target!=GL_TEXTURE_2D) { set_error(ctx,GL_INVALID_ENUM); return; }
    if (!out || level<0 || level>=G9GL_LEVELS) { set_error(ctx,GL_INVALID_VALUE); return; }
    const G9GlLevel *image=&bound_tex(ctx)->image[level];
    switch (pname) {
    case GL_TEXTURE_WIDTH: *out=(GLint)image->width; break;
    case GL_TEXTURE_HEIGHT: *out=(GLint)image->height; break;
    case GL_TEXTURE_BORDER: *out=0; break;
    case GL_TEXTURE_INTERNAL_FORMAT: *out=image->internal_format; break;
    case GL_TEXTURE_RED_SIZE:
    case GL_TEXTURE_GREEN_SIZE:
    case GL_TEXTURE_BLUE_SIZE:
        *out=image->argb && (image->internal_mode==G9GL_TEX_FMT_RGB ||
                             image->internal_mode==G9GL_TEX_FMT_RGBA) ? 8 : 0;
        break;
    case GL_TEXTURE_ALPHA_SIZE:
        *out=image->argb && (image->internal_mode==G9GL_TEX_FMT_RGBA ||
                             image->internal_mode==G9GL_TEX_FMT_ALPHA ||
                             image->internal_mode==G9GL_TEX_FMT_LUMINANCE_ALPHA) ? 8 : 0;
        break;
    case GL_TEXTURE_LUMINANCE_SIZE:
        *out=image->argb && (image->internal_mode==G9GL_TEX_FMT_LUMINANCE ||
                             image->internal_mode==G9GL_TEX_FMT_LUMINANCE_ALPHA) ? 8 : 0;
        break;
    case GL_TEXTURE_INTENSITY_SIZE: *out=0; break;
    default: set_error(ctx,GL_INVALID_ENUM);
    }
}

void APIENTRY glGetTexParameteriv(GLenum target, GLenum pname, GLint *params) {
    G9GlContext *ctx = active_ctx();
    const G9GlTexObj *tex;

    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (target != GL_TEXTURE_2D) {
        set_error(ctx, (target == GL_TEXTURE_1D) ? GL_INVALID_OPERATION : GL_INVALID_ENUM);
        return;
    }
    if (!params) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    tex = bound_tex(ctx);
    switch (pname) {
    case GL_TEXTURE_MIN_FILTER:
        params[0] = (GLint)tex->min_filter;
        break;
    case GL_TEXTURE_MAG_FILTER:
        params[0] = (GLint)tex->mag_filter;
        break;
    case GL_TEXTURE_WRAP_S:
        params[0] = (GLint)tex->wrap_s;
        break;
    case GL_TEXTURE_WRAP_T:
        params[0] = (GLint)tex->wrap_t;
        break;
    default:
        set_error(ctx, GL_INVALID_ENUM);
        break;
    }
}

void APIENTRY glGetTexParameterfv(GLenum target, GLenum pname, GLfloat *params) {
    GLint val = 0;
    G9GlContext *ctx = active_ctx();
    GLenum prev_err;

    if (!ctx) return;
    if (!params) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    prev_err = ctx->error;
    glGetTexParameteriv(target, pname, &val);
    if (ctx->error == prev_err)
        params[0] = (GLfloat)val;
}

void APIENTRY glTexEnvi(GLenum target, GLenum pname, GLint param) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (target != GL_TEXTURE_ENV) {
        set_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if (pname == GL_TEXTURE_ENV_MODE) {
        if (param == GL_MODULATE || param == GL_REPLACE) {
            ctx->tex_env_mode = (GLenum)param;
        } else if (param == GL_DECAL || param == GL_BLEND) {
            set_error(ctx, GL_INVALID_OPERATION);
        } else {
            set_error(ctx, GL_INVALID_ENUM);
        }
    } else if (pname == GL_TEXTURE_ENV_COLOR) {
        set_error(ctx, GL_INVALID_OPERATION);
    } else {
        set_error(ctx, GL_INVALID_ENUM);
    }
}

void APIENTRY glTexEnvf(GLenum target, GLenum pname, GLfloat param) {
    GLint iparam = (param >= 0.0f && param <= 1.0e9f) ? (GLint)(param + 0.5f) : -1;
    glTexEnvi(target, pname, iparam);
}

void APIENTRY glTexEnviv(GLenum target, GLenum pname, const GLint *params) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (!params) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    glTexEnvi(target, pname, params[0]);
}

void APIENTRY glTexEnvfv(GLenum target, GLenum pname, const GLfloat *params) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (!params) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    glTexEnvf(target, pname, params[0]);
}

void APIENTRY glGetTexEnviv(GLenum target, GLenum pname, GLint *params) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (target != GL_TEXTURE_ENV || pname != GL_TEXTURE_ENV_MODE) {
        set_error(ctx, (target == GL_TEXTURE_ENV && pname == GL_TEXTURE_ENV_COLOR)
                           ? GL_INVALID_OPERATION
                           : GL_INVALID_ENUM);
        return;
    }
    if (!params) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    params[0] = (GLint)ctx->tex_env_mode;
}

void APIENTRY glGetTexEnvfv(GLenum target, GLenum pname, GLfloat *params) {
    GLint val = 0;
    G9GlContext *ctx = active_ctx();
    GLenum prev_err;

    if (!ctx) return;
    if (!params) {
        set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    prev_err = ctx->error;
    glGetTexEnviv(target, pname, &val);
    if (ctx->error == prev_err)
        params[0] = (GLfloat)val;
}

void APIENTRY glTexCoord2f(GLfloat s, GLfloat t) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    ctx->cur_texcoord[0] = s;
    ctx->cur_texcoord[1] = t;
    ctx->cur_texcoord[2] = 0.0f;
    ctx->cur_texcoord[3] = 1.0f;
}

void APIENTRY glTexCoord2fv(const GLfloat *v) {
    if (v) glTexCoord2f(v[0], v[1]);
}

void APIENTRY glTexCoord2d(GLdouble s, GLdouble t) {
    glTexCoord2f((GLfloat)s, (GLfloat)t);
}

void APIENTRY glTexCoord2dv(const GLdouble *v) {
    if (v) glTexCoord2f((GLfloat)v[0], (GLfloat)v[1]);
}

void APIENTRY glTexCoord2i(GLint s, GLint t) {
    glTexCoord2f((GLfloat)s, (GLfloat)t);
}

void APIENTRY glTexCoord2iv(const GLint *v) {
    if (v) glTexCoord2f((GLfloat)v[0], (GLfloat)v[1]);
}

void APIENTRY glTexCoord2s(GLshort s, GLshort t) {
    glTexCoord2f((GLfloat)s, (GLfloat)t);
}

void APIENTRY glTexCoord2sv(const GLshort *v) {
    if (v) glTexCoord2f((GLfloat)v[0], (GLfloat)v[1]);
}

void APIENTRY glDepthFunc(GLenum func) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (func >= GL_NEVER && func <= GL_ALWAYS)
        ctx->depth_func = func;
    else
        set_error(ctx, GL_INVALID_ENUM);
}

void APIENTRY glDepthMask(GLboolean flag) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    ctx->depth_mask = (flag != GL_FALSE) ? 1 : 0;
}

void APIENTRY glClearDepth(GLclampd depth) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    ctx->clear_depth = clamp01f((float)depth);
}

static int is_valid_blend_sfactor(GLenum f) {
    switch (f) {
    case GL_ZERO:
    case GL_ONE:
    case GL_DST_COLOR:
    case GL_ONE_MINUS_DST_COLOR:
    case GL_SRC_ALPHA:
    case GL_ONE_MINUS_SRC_ALPHA:
    case GL_DST_ALPHA:
    case GL_ONE_MINUS_DST_ALPHA:
    case GL_SRC_ALPHA_SATURATE:
        return 1;
    default:
        return 0;
    }
}

static int is_valid_blend_dfactor(GLenum f) {
    switch (f) {
    case GL_ZERO:
    case GL_ONE:
    case GL_SRC_COLOR:
    case GL_ONE_MINUS_SRC_COLOR:
    case GL_SRC_ALPHA:
    case GL_ONE_MINUS_SRC_ALPHA:
    case GL_DST_ALPHA:
    case GL_ONE_MINUS_DST_ALPHA:
        return 1;
    default:
        return 0;
    }
}

void APIENTRY glBlendFunc(GLenum sfactor, GLenum dfactor) {
    G9GlContext *ctx = active_ctx();
    if (!ctx)
        return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    if (!is_valid_blend_sfactor(sfactor) || !is_valid_blend_dfactor(dfactor)) {
        set_error(ctx, GL_INVALID_ENUM);
        return;
    }
    if ((sfactor == GL_SRC_ALPHA && dfactor == GL_ONE_MINUS_SRC_ALPHA) ||
        (sfactor == GL_ONE && (dfactor == GL_ZERO || dfactor == GL_ONE)) ||
        (sfactor == GL_ZERO && (dfactor == GL_ONE_MINUS_SRC_COLOR || dfactor == GL_SRC_COLOR))) {
        ctx->blend_src = sfactor;
        ctx->blend_dst = dfactor;
    } else {
        set_error(ctx, GL_INVALID_OPERATION);
    }
}

/* ---- Explicit unsupported feature stubs (GL_INVALID_OPERATION) ---- */

static void unsupported_op(void) {
    G9GlContext *ctx = active_ctx();
    if (ctx)
        set_error(ctx, GL_INVALID_OPERATION);
}

void APIENTRY glAlphaFunc(GLenum func, GLclampf ref) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) { set_error(ctx, GL_INVALID_OPERATION); return; }
    if (func < GL_NEVER || func > GL_ALWAYS) { set_error(ctx, GL_INVALID_ENUM); return; }
    ctx->alpha_func = func;
    ctx->alpha_ref = ref == ref ? clamp01f(ref) : 0.0f;
}

void APIENTRY glNormal3f(GLfloat nx, GLfloat ny, GLfloat nz) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    ctx->cur_normal[0] = nx;
    ctx->cur_normal[1] = ny;
    ctx->cur_normal[2] = nz;
}

void APIENTRY glNormal3fv(const GLfloat *v) {
    if (v) glNormal3f(v[0], v[1], v[2]);
}

GLuint APIENTRY glGenLists(GLsizei range) {
    (void)range; unsupported_op(); return 0u;
}

void APIENTRY glNewList(GLuint list, GLenum mode) {
    (void)list; (void)mode; unsupported_op();
}

void APIENTRY glEndList(void) {
    unsupported_op();
}

void APIENTRY glCallList(GLuint list) {
    (void)list; unsupported_op();
}

void APIENTRY glDeleteLists(GLuint list, GLsizei range) {
    (void)list; (void)range; unsupported_op();
}

static void set_primitive_size(GLfloat size, int line) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) { set_error(ctx, GL_INVALID_OPERATION); return; }
    if (!(size > 0.0f) || !is_finite_f(size)) { set_error(ctx, GL_INVALID_VALUE); return; }
    if (line) ctx->line_width = size;
    else ctx->point_size = size;
}

void APIENTRY glLineWidth(GLfloat width) { set_primitive_size(width, 1); }
void APIENTRY glPointSize(GLfloat size) { set_primitive_size(size, 0); }

#include "lighting.h"
#include "server_state.h"
#include "game_extras.h"
#include "primitives.h"
#include "raster_pixels.h"

/* ---- DLL entry point (no CRT) ---- */

BOOL WINAPI DllMainCRTStartup(HINSTANCE module, DWORD reason, LPVOID reserved) {
    (void)module;
    if (reason == DLL_PROCESS_ATTACH) {
        g_data_anchor ^= 1u;
        DisableThreadLibraryCalls(module);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved == NULL && g_ctx.allocated &&
            g_ctx.owner_thread == GetCurrentThreadId()) {
            g_current = NULL;
            free_all_textures(&g_ctx);
            g9_end();
            zero_bytes(&g_ctx, (unsigned)sizeof(g_ctx));
        }
    }
    return TRUE;
}
