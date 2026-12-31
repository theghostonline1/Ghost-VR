/* SPDX-License-Identifier: GPL-3.0-or-later
 * The launcher uses the same metres, quaternion convention and Sense calibration as PS5XR. */
#pragma once
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "psvr2.h"
#include "vrmenu.h"
#include "loft.h"

typedef struct {
    const char *stage;
    int rc;
    bool headset_open, tracker_ready, output_ready;
    bool wear_valid, worn, system_screen, play_area_screen;
    bool ui_overlay, vr_screen, outside, status_valid, linear_output;
    unsigned device_status;
    int (*flip_status)(uint64_t *completed,uint64_t *marker);
    int disable_rc, unbind_rc, port_rc;
    int register_rc[2],controller_rc[2];
} gw_video;
enum { GW_READY, GW_NO_DEVICE, GW_BUSY, GW_NO_LENS, GW_TRACKING, GW_RENDER_FAILED };
int gv_loft_watch(gw_video *video);
int gv_loft_visible(gw_video *video);
int gv_loft_open_device(gw_video *video);
static inline int gw_status(gw_video *s,const char *stage,int rc)
{
    s->stage=stage;
    s->rc=rc;
    return rc;
}
static inline int gr_round(float v){return (int)(v<0?v-.5f:v+.5f);}
static inline float gp_clip(float v,float a,float z){return v<a?a:v>z?z:v;}
static inline float gr_rad(float deg){return deg*.01745329252f;}
typedef struct { float x,y,z; } gw_pos;
typedef struct { gw_pos o,d; } gw_ray;
static inline gw_pos gw_at(float x,float y,float z) { return (gw_pos){x,y,z}; }
static inline gw_pos gw_plus(gw_pos a,gw_pos b) { return gw_at(a.x+b.x,a.y+b.y,a.z+b.z); }
static inline gw_pos gw_minus(gw_pos a,gw_pos b) { return gw_at(a.x-b.x,a.y-b.y,a.z-b.z); }
static inline gw_pos gw_scale(gw_pos a,float k) { return gw_at(a.x*k,a.y*k,a.z*k); }
static inline float gw_dot(gw_pos a,gw_pos b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static inline float gw_length(gw_pos a) { return sqrtf(gw_dot(a,a)); }
static inline gw_pos gw_unit(gw_pos a)
{
    const float l = gw_length(a);
    return l > .00001f ? gw_scale(a,1/l) : gw_at(0,0,0);
}
static inline gw_pos gw_read(const float v[3]) { return gw_at(v[0],v[1],v[2]); }
static inline gw_pos gw_qturn(const float q[4],gw_pos p)
{
    float r[3],v[3]={p.x,p.y,p.z};
    vrm_turn(q,v,r);
    return gw_read(r);
}
static inline gw_pos gw_inverse(const float q[4],gw_pos p)
{
    const float inv[4]={-q[0],-q[1],-q[2],q[3]};
    return gw_qturn(inv,p);
}
static inline bool gw_pose_ok(const psvr2_pose *p)
{
    const float *q=p->quat;
    float n=q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3];
    return n>.98f && n<1.02f && fabsf(p->pos[0])<1000 && fabsf(p->pos[1])<1000 && fabsf(p->pos[2])<1000;
}
static inline bool gw_aim(const psvr2_controller *c,gw_ray *ray)
{
    const psvr2_pose *p=c->source==4?&c->aim:&c->pose;
    if(!c->connected || !c->tracked || !gw_pose_ok(p) || (c->source!=1 && c->source!=4))return false;
    const float a=gr_rad(32),b=gr_rad(-28);
    const gw_pos tip=gw_at(0,-.0672724f*cosf(a)+.0734808f*sinf(a),-.0672724f*sinf(a)-.0734808f*cosf(a));
    const gw_pos ahead=gw_at(0,sinf(b),-cosf(b));
    ray->o=gw_read(p->pos);
    if(c->source==1)ray->o=gw_plus(ray->o,gw_qturn(p->quat,tip));
    ray->d=gw_unit(gw_qturn(p->quat,c->source==1?ahead:gw_at(0,0,-1)));
    return true;
}
static inline uint32_t loft_buttons(int hand, uint32_t b)
{
    return (b & PSVR2_BTN_A ? VRM_PAD_CROSS : 0) | (b & PSVR2_BTN_B ? VRM_PAD_CIRCLE : 0) |
           (b & PSVR2_BTN_X ? VRM_PAD_SQUARE : 0) | (b & PSVR2_BTN_Y ? VRM_PAD_TRIANGLE : 0) |
           (b & PSVR2_BTN_GRIP ? (hand ? VRM_PAD_R1 : VRM_PAD_L1) : 0) |
           (b & PSVR2_BTN_STICK ? (hand ? VRM_PAD_R3 : VRM_PAD_L3) : 0);
}
