/* D3D7 fixed-function vertex lighting. The software vertex stage works in
 * world space, before projection and clipping. No hardware T&L is claimed. */
#ifndef G9D3D_LIGHTING_H
#define G9D3D_LIGHTING_H

#include "../lighting_math.h"

typedef struct {
    const G9D3DDevice7 *dev;
    double normal[3][3];
} G9D3DLighting;

static int valid_rgba(const D3DCOLORVALUE *c) {
    return g9d3d_float_is_finite(c->r) && g9d3d_float_is_finite(c->g) &&
           g9d3d_float_is_finite(c->b) && g9d3d_float_is_finite(c->a);
}

static HRESULT STDMETHODCALLTYPE dev_SetMaterial(IDirect3DDevice7 *This, D3DMATERIAL7 *m) {
    G9D3DDevice7 *dev = device_from_iface(This);
    if (!dev || !m || !valid_rgba(&m->diffuse) || !valid_rgba(&m->ambient) ||
        !valid_rgba(&m->specular) || !valid_rgba(&m->emissive) ||
        !g9d3d_float_is_finite(m->power) || m->power < 0.0f)
        return DDERR_INVALIDPARAMS;
    dev->material = *m;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_GetMaterial(IDirect3DDevice7 *This, D3DMATERIAL7 *out) {
    G9D3DDevice7 *dev = device_from_iface(This);
    if (!dev || !out) return DDERR_INVALIDPARAMS;
    *out = dev->material;
    return D3D_OK;
}

static double light_sqrt(double x) {
    /* The target is i486 with x87, without a C runtime. */
    double result;
    __asm__("fsqrt" : "=t"(result) : "0"(x));
    return result;
}

static double cone_cosine(float angle) {
    /* Only finite angles in [0, pi] reach the x87 cosine. */
    double result;
    __asm__("fcos" : "=t"(result) : "0"((double)angle * 0.5));
    return result;
}

static HRESULT STDMETHODCALLTYPE dev_SetLight(IDirect3DDevice7 *This, DWORD index,
                                               D3DLIGHT7 *light) {
    G9D3DDevice7 *dev = device_from_iface(This);
    if (!dev || !light || index >= G9D3D_LIGHTS) return DDERR_INVALIDPARAMS;
    if (light->dltType != D3DLIGHT_DIRECTIONAL && light->dltType != D3DLIGHT_POINT &&
        light->dltType != D3DLIGHT_SPOT)
        return DDERR_UNSUPPORTED;
    const D3DVECTOR *v = light->dltType != D3DLIGHT_DIRECTIONAL
                       ? &light->dvPosition : &light->dvDirection;
    if (!valid_rgba(&light->dcvDiffuse) || !valid_rgba(&light->dcvAmbient) ||
        !valid_rgba(&light->dcvSpecular) || !g9d3d_float_is_finite(v->x) ||
        !g9d3d_float_is_finite(v->y) || !g9d3d_float_is_finite(v->z))
        return DDERR_INVALIDPARAMS;
    if (light->dltType != D3DLIGHT_DIRECTIONAL) {
        if (!g9d3d_float_is_finite(light->dvRange) || light->dvRange < 0.0f ||
            !g9d3d_float_is_finite(light->dvAttenuation0) || light->dvAttenuation0 < 0.0f ||
            !g9d3d_float_is_finite(light->dvAttenuation1) || light->dvAttenuation1 < 0.0f ||
            !g9d3d_float_is_finite(light->dvAttenuation2) || light->dvAttenuation2 < 0.0f ||
            (light->dvAttenuation0 == 0.0f && light->dvAttenuation1 == 0.0f &&
             light->dvAttenuation2 == 0.0f))
            return DDERR_INVALIDPARAMS;
        if (light->dltType == D3DLIGHT_POINT) {
            dev->lights[index] = *light;
            dev->defined |= 1u << index;
            return D3D_OK;
        }
        v = &light->dvDirection;
        if (!g9d3d_float_is_finite(v->x) || !g9d3d_float_is_finite(v->y) ||
            !g9d3d_float_is_finite(v->z) ||
            !g9d3d_float_is_finite(light->dvTheta) || light->dvTheta < 0.0f ||
            !g9d3d_float_is_finite(light->dvPhi) || light->dvPhi < light->dvTheta ||
            light->dvPhi > 3.14159265f ||
            !g9d3d_float_is_finite(light->dvFalloff) || light->dvFalloff < 0.0f)
            return DDERR_INVALIDPARAMS;
    }
    double x = v->x, y = v->y, z = v->z;
    double length = light_sqrt(x*x + y*y + z*z);
    if (length == 0.0) return DDERR_INVALIDPARAMS;
    dev->lights[index] = *light;
    dev->defined |= 1u << index;
    if (light->dltType == D3DLIGHT_SPOT) {
        dev->spot_inner[index] = cone_cosine(light->dvTheta);
        dev->spot_outer[index] = cone_cosine(light->dvPhi);
    }
    /* Direction points along the ray. Diffuse uses the vector to the light. */
    dev->to_light[index][0] = -x / length;
    dev->to_light[index][1] = -y / length;
    dev->to_light[index][2] = -z / length;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_GetLight(IDirect3DDevice7 *This, DWORD index,
                                               D3DLIGHT7 *out) {
    G9D3DDevice7 *dev = device_from_iface(This);
    if (!dev || !out || index >= G9D3D_LIGHTS || !(dev->defined & (1u << index)))
        return DDERR_INVALIDPARAMS;
    *out = dev->lights[index];
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_LightEnable(IDirect3DDevice7 *This, DWORD index,
                                                  WINBOOL enable) {
    G9D3DDevice7 *dev = device_from_iface(This);
    if (!dev || index >= G9D3D_LIGHTS) return DDERR_INVALIDPARAMS;
    DWORD bit = 1u << index;
    if (!(dev->defined & bit)) {
        D3DLIGHT7 light;
        zero_bytes(&light, sizeof(light));
        light.dltType = D3DLIGHT_DIRECTIONAL;
        light.dcvDiffuse.r = light.dcvDiffuse.g = light.dcvDiffuse.b = 1.0f;
        light.dvDirection.z = 1.0f;
        HRESULT hr = dev_SetLight(This, index, &light);
        if (FAILED(hr)) return hr;
    }
    if (enable) dev->enabled |= bit;
    else dev->enabled &= ~bit;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE dev_GetLightEnable(IDirect3DDevice7 *This, DWORD index,
                                                     WINBOOL *out) {
    G9D3DDevice7 *dev = device_from_iface(This);
    if (!dev || !out || index >= G9D3D_LIGHTS || !(dev->defined & (1u << index)))
        return DDERR_INVALIDPARAMS;
    *out = (dev->enabled & (1u << index)) ? TRUE : FALSE;
    return D3D_OK;
}

static int prepare_lighting(G9D3DLighting *lit, const G9D3DDevice7 *dev) {
    const D3DMATRIX *w = &dev->mat_world;
    double a = w->_11, b = w->_12, c = w->_13;
    double d = w->_21, e = w->_22, f = w->_23;
    double g = w->_31, h = w->_32, i = w->_33;
    /* Cofactors / det give the inverse transpose for a row-vector normal. */
    double co[3][3] = {
        {e*i-f*h, f*g-d*i, d*h-e*g},
        {c*h-b*i, a*i-c*g, b*g-a*h},
        {b*f-c*e, c*d-a*f, a*e-b*d}
    };
    double det = a*co[0][0] + b*co[0][1] + c*co[0][2];
    if (!det) return 0;
    for (unsigned r = 0; r < 3; ++r)
        for (unsigned k = 0; k < 3; ++k)
            lit->normal[r][k] = co[r][k] / det;
    lit->dev = dev;
    return 1;
}

static D3DCOLORVALUE material_color(DWORD source, D3DCOLORVALUE fallback,
                                    int has_color, DWORD color) {
    if (!has_color || source != D3DMCS_COLOR1) return fallback;
    D3DCOLORVALUE c;
    c.r = (float)((color >> 16) & 255u) / 255.0f;
    c.g = (float)((color >> 8) & 255u) / 255.0f;
    c.b = (float)(color & 255u) / 255.0f;
    c.a = (float)(color >> 24) / 255.0f;
    return c;
}

static int shade_xyz(const G9D3DLighting *lit, const BYTE *src,
                     int has_color, G9D3DXyzVert *vertex_data) {
    const G9D3DDevice7 *dev = lit->dev;
    DWORD *color = &vertex_data->color;
    float normal[3];
    double n[3];
    copy_bytes(normal, src, sizeof(normal));
    for (unsigned k = 0; k < 3; ++k)
        if (!g9d3d_float_is_finite(normal[k])) return 0;
    for (unsigned k = 0; k < 3; ++k)
        n[k] = normal[0]*lit->normal[0][k] + normal[1]*lit->normal[1][k] +
               normal[2]*lit->normal[2][k];
    if (dev->normalize) {
        double length = light_sqrt(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
        if (length > 0.0)
            for (unsigned k = 0; k < 3; ++k) n[k] /= length;
    }

    const D3DMATERIAL7 *m = &dev->material;
    int vertex = dev->color_vertex && has_color;
    D3DCOLORVALUE md = material_color(dev->diffuse_source, m->diffuse, vertex, *color);
    D3DCOLORVALUE ma = material_color(dev->ambient_source, m->ambient, vertex, *color);
    D3DCOLORVALUE me = material_color(dev->emissive_source, m->emissive, vertex, *color);
    D3DCOLORVALUE ambient = material_color(D3DMCS_COLOR1, ma, 1, dev->ambient);
    double r = me.r + ma.r * ambient.r;
    double g = me.g + ma.g * ambient.g;
    double b = me.b + ma.b * ambient.b;
    for (unsigned k = 0; k < G9D3D_LIGHTS; ++k) {
        if (!(dev->enabled & (1u << k))) continue;
        const D3DLIGHT7 *l = &dev->lights[k];
        double f, attenuation = 1.0;
        if (l->dltType == D3DLIGHT_DIRECTIONAL) {
            const double *v = dev->to_light[k];
            f = n[0]*v[0] + n[1]*v[1] + n[2]*v[2];
        } else {
            const D3DMATRIX *w = &dev->mat_world;
            double x = vertex_data->x, y = vertex_data->y, z = vertex_data->z;
            double dx = l->dvPosition.x - (x*w->_11 + y*w->_21 + z*w->_31 + w->_41);
            double dy = l->dvPosition.y - (x*w->_12 + y*w->_22 + z*w->_32 + w->_42);
            double dz = l->dvPosition.z - (x*w->_13 + y*w->_23 + z*w->_33 + w->_43);
            double d2 = dx*dx + dy*dy + dz*dz;
            double d = light_sqrt(d2);
            if (d > l->dvRange) continue;
            double scale = l->dvAttenuation0 + d*l->dvAttenuation1 + d2*l->dvAttenuation2;
            if (scale <= 0.0) continue;
            attenuation = 1.0 / scale;
            if (l->dltType == D3DLIGHT_SPOT) {
                const double *v = dev->to_light[k];
                if (!d) continue;
                double rho = (v[0]*dx + v[1]*dy + v[2]*dz) / d;
                double inner = dev->spot_inner[k], outer = dev->spot_outer[k];
                if (rho < inner) {
                    if (rho <= outer || inner <= outer) continue;
                    float ramp = (float)((rho - outer) / (inner - outer));
                    attenuation *= g9l_powf(ramp, l->dvFalloff);
                }
            }
            f = d > 0.0 ? (n[0]*dx + n[1]*dy + n[2]*dz) / d : 0.0;
        }
        if (f < 0.0) f = 0.0;
        r += attenuation * (ma.r*l->dcvAmbient.r + md.r*l->dcvDiffuse.r*f);
        g += attenuation * (ma.g*l->dcvAmbient.g + md.g*l->dcvDiffuse.g*f);
        b += attenuation * (ma.b*l->dcvAmbient.b + md.b*l->dcvDiffuse.b*f);
    }
    *color = g9d3d_pack_argb_f((float)(255.0*g9d3d_clamp01d(md.a)),
                               (float)(255.0*g9d3d_clamp01d(r)),
                               (float)(255.0*g9d3d_clamp01d(g)),
                               (float)(255.0*g9d3d_clamp01d(b)));
    return 1;
}
#endif
