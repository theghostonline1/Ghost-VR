/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "home.h"

typedef struct { float x,y; } gw_xy;
/* Ghostlight's full-rate band. Keep the logical projection intact
 * and rasterize the periphery at half rate. Use the same edges for the
 * HMD2 lookup tables, panel samples, lines and loft. */
#include "ghostlight/eng_vr_density.h"
enum { GW_EYE_SIZE=4096 };
typedef struct {
    vr_density_axis band[2];
    float rect[2][GW_EYE_SIZE];
    int first[2],end[2];
} gw_density;
static inline void gw_density_apply(gw_density *m,vr_density_eye plan,bool software)
{
    for(int k=0;k<2;k++){
        const vr_density_axis a=k?plan.y:plan.x;
        m->band[k]=a;
        m->first[k]=(a.lo/2)&~15;
        m->end[k]=((a.size+a.hi)/2+15)&~15;
        if(!software)continue;
        for(int i=0;i<a.size;i++){
            const float p=i+.5f;
            m->rect[k][i]=p<a.lo?2*p-a.lo:p>a.hi?2*p-a.hi:p;
        }
    }
}
static inline void gw_density_init(gw_density *m)
{
    vr_density_axis a=vr_density_band(GW_EYE_SIZE,.5f);
    gw_density_apply(m,(vr_density_eye){a,a},true);
}
typedef struct {
    uint32_t *pixels;
    int width,height,pitch;
    float fx,fy,cx,cy;
    psvr2_pose eye;
    const gw_density *density;
    int from,to,first_row;
} gw_view;

static inline gw_view gw_view_of(uint32_t *out,int width,int height,int pitch,const float tan[4],psvr2_pose eye)
{
    const float fx=width/(tan[0]+tan[1]),fy=height/(tan[2]+tan[3]);
    return (gw_view){out,width,height,pitch,fx,fy,fx*tan[0],fy*tan[2],eye,NULL,0,height,0};
}
static inline uint32_t *gw_row(const gw_view *v,int y)
{
    return v->pixels+(size_t)(y-v->first_row)*v->pitch;
}
static inline gw_pos gw_eye(const gw_view *v,gw_pos at)
{
    return gw_inverse(v->eye.quat,gw_minus(at,gw_read(v->eye.pos)));
}
static inline float gw_stored(const gw_view *v,int axis,float x)
{
    if(!v->density)return x;
    const vr_density_axis a=v->density->band[axis];
    return x<a.lo?(x+a.lo)*.5f:x>a.hi?(x+a.hi)*.5f:x;
}
static inline float gw_rect(const gw_view *v,int axis,int x)
{
    return v->density?v->density->rect[axis][x]:x+.5f;
}
static inline gw_xy gw_linear_pixel(const gw_view *v,gw_pos p)
{
    const float k=-1.f/p.z;
    return (gw_xy){v->cx+p.x*k*v->fx,v->cy-p.y*k*v->fy};
}
static inline gw_xy gw_pixel(const gw_view *v,gw_pos p)
{
    const gw_xy q=gw_linear_pixel(v,p);
    return (gw_xy){gw_stored(v,0,q.x),gw_stored(v,1,q.y)};
}
