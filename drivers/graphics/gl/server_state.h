/* Shared attribute stack slots. Lighting owns a normal matrix cache, not the
 * modelview matrix. Invalidate it on restoration instead of restoring a cache
 * that could describe another modelview transform. */
typedef struct {
    G9LightState lights;
    int alpha_test;
    GLenum alpha_func;
    GLfloat alpha_ref;
    GLfloat point_size, line_width;
    GLfloat normal[3];
    GLfloat texcoord[4];
} G9ServerSlot;

static G9ServerSlot g_server_slots[16];

static void save_extra_state(unsigned depth, GLbitfield mask) {
    G9ServerSlot *dst = &g_server_slots[depth];
    G9GlContext *ctx = active_ctx();
    if (mask & GL_POINT_BIT) dst->point_size = ctx->point_size;
    if (mask & GL_LINE_BIT) dst->line_width = ctx->line_width;
    if (mask & (GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT)) {
        dst->alpha_test = ctx->alpha_test;
        dst->alpha_func = ctx->alpha_func;
        dst->alpha_ref = ctx->alpha_ref;
    }
    if (mask & GL_CURRENT_BIT) {
        for (unsigned i = 0; i < 3; i++) dst->normal[i] = ctx->cur_normal[i];
        for (unsigned i = 0; i < 4; i++) dst->texcoord[i] = ctx->cur_texcoord[i];
    }
    if (mask & (GL_ENABLE_BIT | GL_LIGHTING_BIT | GL_FOG_BIT | GL_TRANSFORM_BIT))
        dst->lights = g_light;
}

static void restore_extra_state(unsigned depth, GLbitfield mask) {
    const G9ServerSlot *src = &g_server_slots[depth];
    const G9LightState *ls = &src->lights;
    G9GlContext *ctx = active_ctx();
    if (mask & GL_POINT_BIT) ctx->point_size = src->point_size;
    if (mask & GL_LINE_BIT) ctx->line_width = src->line_width;
    if (mask & GL_CURRENT_BIT) {
        for (unsigned i = 0; i < 3; i++) ctx->cur_normal[i] = src->normal[i];
        for (unsigned i = 0; i < 4; i++) ctx->cur_texcoord[i] = src->texcoord[i];
    }
    if (mask & (GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT)) ctx->alpha_test = src->alpha_test;
    if (mask & GL_COLOR_BUFFER_BIT) {
        ctx->alpha_func = src->alpha_func;
        ctx->alpha_ref = src->alpha_ref;
    }
    if (mask & (GL_ENABLE_BIT | GL_TRANSFORM_BIT))
        g_light.normalize_enabled = ls->normalize_enabled;
    if (mask & (GL_ENABLE_BIT | GL_LIGHTING_BIT)) {
        g_light.lighting_enabled = ls->lighting_enabled;
        for (unsigned i = 0; i < G9L_MAX_LIGHTS; i++)
            g_light.lights[i].enabled = ls->lights[i].enabled;
    }
    if (mask & GL_LIGHTING_BIT) {
        g_light.local_viewer = ls->local_viewer;
        g_light.two_side = ls->two_side;
        for (unsigned i = 0; i < 4; i++) g_light.model_ambient[i] = ls->model_ambient[i];
        for (unsigned i = 0; i < G9L_MAX_LIGHTS; i++) g_light.lights[i] = ls->lights[i];
        g_light.front_mat = ls->front_mat;
        g_light.back_mat = ls->back_mat;
        g_light.norm_mat_valid = 0;
    }
    if (mask & (GL_ENABLE_BIT | GL_FOG_BIT)) g_light.fog_enabled = ls->fog_enabled;
    if (mask & GL_FOG_BIT) {
        g_light.fog_mode = ls->fog_mode;
        g_light.fog_density = ls->fog_density;
        g_light.fog_start = ls->fog_start;
        g_light.fog_end = ls->fog_end;
        for (unsigned i = 0; i < 4; i++) g_light.fog_color[i] = ls->fog_color[i];
    }
}

#define G9GL_EXTRA_PUSH_ATTRIB(depth, mask) save_extra_state((depth), (mask))
#define G9GL_EXTRA_POP_ATTRIB(depth, mask) restore_extra_state((depth), (mask))
