/* Aliased point and line assembly. Use the same clip volume, viewport,
 * texture binding and fragment state as filled triangles. */
static void submit_line(G9GlContext *ctx, const ClipVert *a, const ClipVert *b) {
    ClipVert p = *a, q = *b;
    ScreenVert first, last;
    unsigned flags;
    if (!fragment_flags(ctx, &flags))
        return;
    for (unsigned plane = 0; plane < 6; ++plane) {
        float dp = clip_plane_dist(&p, plane), dq = clip_plane_dist(&q, plane);
        if (!is_finite_f(dp) || !is_finite_f(dq) || (dp < 0 && dq < 0))
            return;
        if (dp < 0) p = lerp_clip_vert(&p, &q, dp / (dp - dq));
        else if (dq < 0) q = lerp_clip_vert(&q, &p, dq / (dq - dp));
    }
    if (!project_vertex(ctx, &p, &first) || !project_vertex(ctx, &q, &last))
        return;
    /* Bound conversion to integer pixel coordinates even for huge viewports. */
    if (first.x < -8192 || first.x > 8192 || first.y < -8192 || first.y > 8192 ||
        last.x < -8192 || last.x > 8192 || last.y < -8192 || last.y > 8192)
        return;
    game_draw_stippled_line(ctx, &first, &last,
                            ctx->line_width > 8 ? 8 : ctx->line_width, flags,
                            pack_argba(b->r, b->g, b->b, b->a));
}

static void submit_point(G9GlContext *ctx, const ClipVert *v) {
    float left, top, right, bottom;
    ScreenVert pt;
    unsigned flags;
    if (clip_outcode(v) || !project_vertex(ctx, v, &pt) ||
        !compute_clip_box_g9(ctx, &left, &top, &right, &bottom) ||
        pt.x < left - 8 || pt.x > right + 8 || pt.y < top - 8 || pt.y > bottom + 8 ||
        !fragment_flags(ctx, &flags))
        return;
    if (flags & G9_TEX) {
        if (!is_finite_f(pt.u) || !is_finite_f(pt.v)) return;
        if (!sync_gpu_texture(ctx, bound_tex(ctx))) {
            set_error(ctx, GL_INVALID_OPERATION);
            return;
        }
    }
    /* Round odd widths to pixel centers, even widths to pixel boundaries.
     * Do this in GL coordinates before flipping Y, including exact ties. */
    int size = ctx->point_size >= 8 ? 8 : (int)(ctx->point_size + 0.5f);
    if (size < 1) size = 1;
    float bias = (size & 1) ? 0.0f : 0.5f;
    int x0 = game_floor_i(pt.x + bias) - size / 2;
    int y0 = (int)ctx->fb_height - game_floor_i((float)ctx->fb_height - pt.y + bias)
             + size / 2 - size;
    int x1 = x0 + size, y1 = y0 + size;
    if (x0 < left) x0 = (int)left;
    if (y0 < top) y0 = (int)top;
    if (x1 > right) x1 = (int)right;
    if (y1 > bottom) y1 = (int)bottom;
    if (x0 >= x1 || y0 >= y1) return;
    unsigned color = pack_argba(pt.r, pt.g, pt.b, pt.a);
    if (x1 - x0 == 1 && y1 - y0 == 1)
        game_emit_single_pixel(ctx, x0, y0, pt.z, color, pt.u, pt.v, flags);
    else
        game_emit_solid_rect(ctx, (float)x0, (float)y0, (float)x1, (float)y1,
                             pt.z, color, pt.u, pt.v, flags);
}
