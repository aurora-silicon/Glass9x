/* Pixel rectangles bypass the vertex pipeline. The protocol has one drawable
 * color buffer. Never pretend that writing to an unavailable front buffer,
 * or skipping a fragment operation, is equivalent to drawing the rectangle. */

static GLenum drawable_buffer(const G9GlContext *ctx) {
    return ctx->double_buffer ? GL_BACK : GL_FRONT;
}

static void select_buffer(GLenum mode, int reading) {
    G9GlContext *ctx = active_ctx();
    if (!ctx) return;
    if (ctx->in_begin) {
        set_error(ctx, GL_INVALID_OPERATION);
        return;
    }
    GLenum buffer = drawable_buffer(ctx);
    if (mode == buffer || mode == (buffer == GL_BACK ? GL_BACK_LEFT : GL_FRONT_LEFT))
        return;
    if ((!reading && (mode == GL_NONE || mode == GL_FRONT_AND_BACK)) ||
        (mode >= GL_FRONT_LEFT && mode <= GL_RIGHT) ||
        (mode >= GL_AUX0 && mode <= GL_AUX3))
        set_error(ctx, GL_INVALID_OPERATION);
    else
        set_error(ctx, GL_INVALID_ENUM);
}

void APIENTRY glDrawBuffer(GLenum mode) { select_buffer(mode, 0); }
void APIENTRY glReadBuffer(GLenum mode) { select_buffer(mode, 1); }

/* Limit offsets before integer conversion and source arithmetic. The source
 * row stride still uses the full, unclipped width and UNPACK_ALIGNMENT. */
typedef struct {
    int x, y, left, bottom, right, top;
    unsigned stride;
} PixelRect;

static int clip_pixels(G9GlContext *ctx, PixelRect *rect, GLsizei w, GLsizei h,
                       float x, float y, unsigned bpp) {
    float left, top, right, bottom;
    unsigned row, mask = (unsigned)ctx->unpack_alignment - 1u;
    if (!w || !h || !is_finite_f(x) || !is_finite_f(y) ||
        x >= (float)ctx->fb_width || y >= (float)ctx->fb_height ||
        x < -(float)w || y < -(float)h ||
        !compute_clip_box_g9(ctx, &left, &top, &right, &bottom))
        return 0;
    if ((unsigned)w > 0x3fffffffu || (unsigned)h > 0x3fffffffu) {
        set_error(ctx, GL_INVALID_VALUE);
        return 0;
    }
    row = bpp ? (unsigned)w * bpp : ((unsigned)w + 7u) >> 3;
    if (row > 0x7fffffffu - mask) {
        set_error(ctx, GL_INVALID_VALUE);
        return 0;
    }
    rect->stride = (row + mask) & ~mask;
    if ((unsigned)h > 0x7fffffffu / rect->stride) {
        set_error(ctx, GL_INVALID_VALUE);
        return 0;
    }
    rect->x = (int)x;
    rect->y = (int)y;
    if (x < (float)rect->x) --rect->x;
    if (y < (float)rect->y) --rect->y;
    rect->left = (int)left - rect->x;
    rect->bottom = (int)ctx->fb_height - (int)bottom - rect->y;
    rect->right = (int)right - rect->x;
    rect->top = (int)ctx->fb_height - (int)top - rect->y;
    if (rect->left < 0) rect->left = 0;
    if (rect->bottom < 0) rect->bottom = 0;
    if (rect->right > w) rect->right = w;
    if (rect->top > h) rect->top = h;
    return rect->left < rect->right && rect->bottom < rect->top;
}

static int simple_raster(G9GlContext *ctx) {
    if (ctx->depth_test_enabled || ctx->tex2d_enabled || ctx->alpha_test || glIsEnabled(GL_FOG) ||
        (ctx->blend_enabled && (ctx->blend_src != GL_ONE || ctx->blend_dst != GL_ZERO))) {
        set_error(ctx, GL_INVALID_OPERATION);
        return 0;
    }
    return 1;
}

void APIENTRY glBitmap(GLsizei width, GLsizei height, GLfloat xorig, GLfloat yorig,
                       GLfloat xmove, GLfloat ymove, const GLubyte *bitmap) {
    G9GlContext *ctx = active_ctx();
    PixelRect rect;
    if (!ctx) return;
    if (ctx->in_begin) { set_error(ctx, GL_INVALID_OPERATION); return; }
    if (width < 0 || height < 0) { set_error(ctx, GL_INVALID_VALUE); return; }
    float x0, y0, z0, w0, rgb[4];
    if (!game_get_raster_pos(&x0, &y0, &z0, &w0)) return;
    game_get_raster_color(rgb);
    if (clip_pixels(ctx, &rect, width, height, x0 - xorig, y0 - yorig, 0)) {
        unsigned color = pack_argb(rgb[0], rgb[1], rgb[2]);
        if (!bitmap) { set_error(ctx, GL_INVALID_VALUE); return; }
        if (!simple_raster(ctx)) return;
        for (int y = rect.bottom; y < rect.top; ++y) {
            const GLubyte *bits = bitmap + (unsigned)y * rect.stride;
            int first = -1;
            for (int x = rect.left; x <= rect.right; ++x) {
                if (x < rect.right && (bits[x >> 3] & (0x80u >> (x & 7)))) {
                    if (first < 0) first = x;
                } else if (first >= 0) {
                    if (!g9_blit((unsigned)(rect.x + first),
                                 ctx->fb_height - 1u - (unsigned)(rect.y + y),
                                 (unsigned)(x - first), 1u, color, NULL, 0u)) {
                        set_error(ctx, GL_INVALID_OPERATION);
                        return;
                    }
                    first = -1;
                }
            }
        }
    }
    game_advance_raster_pos(xmove, ymove);
}

void APIENTRY glDrawPixels(GLsizei width, GLsizei height, GLenum format,
                           GLenum type, const GLvoid *pixels) {
    G9GlContext *ctx = active_ctx();
    PixelRect rect;
    unsigned bpp;
    if (!ctx) return;
    if (ctx->in_begin) { set_error(ctx, GL_INVALID_OPERATION); return; }
    if (width < 0 || height < 0) { set_error(ctx, GL_INVALID_VALUE); return; }
    if (!validate_tex_src_format_type(ctx, format, type, &bpp)) return;
    if (format == GL_ALPHA) { set_error(ctx, GL_INVALID_OPERATION); return; }
    float x0, y0, z0, w0;
    if (!game_get_raster_pos(&x0, &y0, &z0, &w0) ||
        !clip_pixels(ctx, &rect, width, height, x0, y0, bpp))
        return;
    if (!pixels) { set_error(ctx, GL_INVALID_VALUE); return; }
    if (!simple_raster(ctx)) return;
    /* COPY_RECT shares its upload slot with texture draws. */
    ctx->gpu_tex_valid = 0;
    for (int y = rect.bottom; y < rect.top; ++y) {
        const GLubyte *row = (const GLubyte *)pixels + (unsigned)y * rect.stride;
        for (int x = rect.left; x < rect.right; ) {
            unsigned tile[256];
            unsigned n = (unsigned)(rect.right - x);
            if (n > 256u) n = 256u;
            convert_tex_rect(tile, n, 0, 0, n, 1, G9GL_TEX_FMT_RGB, format,
                             bpp, 1, row + (unsigned)x * bpp);
            if (!g9_blit((unsigned)(rect.x + x),
                         ctx->fb_height - 1u - (unsigned)(rect.y + y),
                         n, 1u, 0u, tile, n)) {
                set_error(ctx, GL_INVALID_OPERATION);
                return;
            }
            x += (int)n;
        }
    }
}
