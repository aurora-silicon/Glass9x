#ifndef GLASS9X_GPU_H
#define GLASS9X_GPU_H
#ifdef __cplusplus
extern "C" {
#endif

/* One context per client process. Coordinates refer to pixel boundaries in
 * top-left origin, non-premultiplied opaque ARGB. Functions return 1 on
 * success, 0 on failure. The caller owns the HDC and the vertex array. */
typedef struct { float x, y, z; unsigned argb; } G9Vertex;
/* Additional fixed function states, implemented on the same surface. */
typedef struct { float x,y,z; unsigned argb; float u,v; } G9VertexEx;
#define G9_TEX 1u
#define G9_ZTEST 2u
#define G9_ZWRITE 4u
#define G9_BLEND 8u
#define G9_LEQUAL 16u
#define G9_REPLACE 32u
#define G9_REPEAT_U 64u
#define G9_REPEAT_V 128u
/* mask = (GL comparison - GL_NEVER) or (D3D comparison - D3DCMP_NEVER). */
#define G9_ALPHA(mask,ref) (0x800u | ((unsigned)(mask) << 12) | ((unsigned)(ref) << 16))
/* Comparison bits are shared by GL and D3D7. A legacy Z test already
 * accepts LESS, so encode that bit inverted and preserve the equality bit. */
#define G9_ZCOMPARE(mask) (G9_ZTEST | (((mask) & 2u) ? G9_LEQUAL : 0u) | \
    (((mask) & 4u) ? 0x01000000u : 0u) | (((mask) & 1u) ? 0u : 0x02000000u))
#define G9_ADD (G9_BLEND | 0x04000000u)
#define G9_MULTIPLY (G9_BLEND | 0x0c000000u)
#define G9_INV_SRC_COLOR (G9_BLEND | 0x08000000u)
const char *g9_renderer(void);
unsigned g9_timing(void);
int g9_triangle_fx(const G9VertexEx *v, unsigned flags, const unsigned *fx);
int g9_triangle_ex(const G9VertexEx *v, unsigned flags);
int g9_texture(unsigned w, unsigned h, const unsigned *argb);
int g9_depth_clear(float z);
/* Pitch is in pixels. NULL source selects a solid color. */
int g9_blit(unsigned x, unsigned y, unsigned w, unsigned h, unsigned argb,
            const unsigned *src, unsigned pitch);
int g9_begin(unsigned width, unsigned height);
int g9_clear(unsigned argb);
int g9_triangle(const G9Vertex *v);
int g9_read(unsigned x, unsigned y, unsigned *argb);
int g9_present(void *hdc, int x, int y);
void g9_end(void);
#ifdef __cplusplus
}
#endif
#endif
