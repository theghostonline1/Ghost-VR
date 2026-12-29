/* SPDX-License-Identifier: GPL-3.0-or-later
 * Ghostlight's optical midpoint and freshness check. Never expose gaze
 * directions to JavaScript, the pointer system, or the performance log. */
#pragma once
#include "draw.h"

static inline bool loft_gaze_focus(const uint8_t sample[56],vr_density_clock *clock,
                                   uint64_t now,const psvr2_pose *head,const psvr2_pose eyes[2],
                                   const float fov[2][4],float uv[2][2])
{
    uint32_t status,valid;
    uint64_t timestamp;
    float local[3];
    memcpy(&status,sample+4,4);
    memcpy(&timestamp,sample+8,8);
    memcpy(&valid,sample+16,4);
    memcpy(local,sample+20,12);
    const float norm=gw_dot(gw_read(local),gw_read(local));
    if(status || valid!=1 || !(norm>.8f && norm<1.2f) ||
       !vr_density_fresh(clock,timestamp,now))return false;
    const float *a=eyes[0].quat,*b=eyes[1].quat;
    float sign=a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3]<0?-1:1;
    float avg[4],n=0;
    for(int i=0;i<4;i++){avg[i]=a[i]+sign*b[i];n+=avg[i]*avg[i];}
    if(!(n>1e-6f))return false;
    n=1/sqrtf(n);
    for(int i=0;i<4;i++)avg[i]*=n;
    float inv[4]={-head->quat[0],-head->quat[1],-head->quat[2],head->quat[3]},relative[4];
    gh_mul(inv,avg,relative);
    gw_pos ray=gw_qturn(relative,gw_read(local));
    float direction[3]={ray.x,ray.y,ray.z};
    for(int e=0;e<2;e++){
        gh_mul(inv,eyes[e].quat,relative);
        if(!vr_density_project(direction,relative,fov[e],uv[e]))return false;
    }
    return true;
}

/* Expand the gaze band to include the visible bounds of the text planes.
 * Do not change their pose or angular size. In particular navigation text
 * must not step across a half-rate boundary when the user reads sideways. */
static inline void loft_cover_text(vr_density_eye *plan,const gw_view *v,const loft_layout *layout)
{
    for(int i=0;i<layout->count;i++){
        const loft_plane p=layout->plane[i];
        float x0=v->width,y0=v->height,x1=0,y1=0;
        int behind=0;
        for(int k=0;k<4;k++){
            const float row=(float)((k&2)?p.bottom:p.top)/GH_HEIGHT;
            gw_pos q=gw_eye(v,loft_at(p,(k&1)?1:0,row));
            if(q.z>=-.05f){behind++;continue;}
            gw_xy pt=gw_linear_pixel(v,q);
            x0=fminf(x0,pt.x);x1=fmaxf(x1,pt.x);
            y0=fminf(y0,pt.y);y1=fmaxf(y1,pt.y);
        }
        if(behind==4 || x0>=v->width || x1<=0 || y0>=v->height || y1<=0)continue;
        int left=(int)fmaxf(0,x0-4)&~1,top=(int)fmaxf(0,y0-4)&~1;
        int right=(int)fminf(v->width,x1+6)&~1,bottom=(int)fminf(v->height,y1+6)&~1;
        if(left<plan->x.lo)plan->x.lo=left;
        if(top<plan->y.lo)plan->y.lo=top;
        if(right>plan->x.hi)plan->x.hi=right;
        if(bottom>plan->y.hi)plan->y.hi=bottom;
    }
}
bool gv_loft_gaze(uint64_t now,const psvr2_pose *head,const psvr2_pose eyes[2],
                  const float fov[2][4],float uv[2][2]);
int gv_loft_gaze_status(void);
void gv_loft_end_gaze(void);
void gv_loft_write_density(int slot,int eye,const vr_density_eye *plan);
int gv_loft_output_start(uint32_t w,uint32_t h,void *const *images,int count,int mode,bool tiled);
bool gv_loft_mirror(bool visible);
int gv_loft_mirror_status(void);
