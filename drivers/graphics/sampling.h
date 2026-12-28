/* Shared GL / D3D7 sampler. Coordinates remain normalized until the
 * rasterizer. Mixed filters use a triangle footprint, not per-pixel LOD. */
#include "protocol.h"

static double g9_footprint2(const G9VertexEx *v, unsigned w, unsigned h)
{
    double x1=v[1].x-v[0].x, x2=v[2].x-v[0].x;
    double y1=v[1].y-v[0].y, y2=v[2].y-v[0].y;
    double u1=(v[1].u-v[0].u)*(double)w, u2=(v[2].u-v[0].u)*(double)w;
    double t1=(v[1].v-v[0].v)*(double)h, t2=(v[2].v-v[0].v)*(double)h;
    double det=x1*y2-x2*y1;
    double ux=u1*y2-u2*y1, tx=t1*y2-t2*y1;
    double uy=u2*x1-u1*x2, ty=t2*x1-t1*x2;
    double dx=ux*ux+tx*tx, dy=uy*uy+ty*ty;
    return det ? (dx>dy ? dx : dy)/(det*det) : 0;
}

static int g9_sampled(const G9VertexEx *v, unsigned flags, const float *rhw,
                      unsigned w, unsigned h, int mag_linear, int min_linear,
                      const float *fog, unsigned color)
{
    unsigned fx[3] = {0,0,0};
    if (flags & G9_TEX) {
        if (mag_linear == min_linear ? mag_linear :
            (g9_footprint2(v,w,h)>1.0 ? min_linear : mag_linear)) flags |= G9_LINEAR;
        if (rhw && (rhw[0]!=rhw[1] || rhw[0]!=rhw[2])) {
            float max_w = rhw[0] > rhw[1] ? rhw[0] : rhw[1];
            if (rhw[2] > max_w) max_w = rhw[2];
            flags |= G9_PERSP;
            for (unsigned i=0; i<3; ++i) {
                if (!(rhw[i]>0 && rhw[i]<=3.402823466e38f)) return 0;
                unsigned q=(unsigned)((rhw[i]/max_w)*1023.0f+0.5f);
                fx[i]=q ? q : 1u;
            }
        }
    }
    if (fog) {
        flags |= G9_FOG;
        for (unsigned i=0; i<3; ++i) {
            if (!(fog[i]>=0 && fog[i]<=1)) return 0;
            fx[i] |= ((unsigned)(fog[i]*255.0f+0.5f)<<10) |
                     (((color>>(i*8))&255u)<<18);
        }
    }
    return flags & G9_EFFECTS ? g9_triangle_fx(v, flags, fx) : g9_triangle_ex(v,flags);
}
