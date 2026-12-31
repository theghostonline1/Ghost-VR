/* SPDX-License-Identifier: GPL-3.0-or-later
 * Ghost VR's home surface. Only the ordinary React UI travels from the TV
 * renderer into the headset. Sensor images never travel the other way. */
#pragma once
#include "geometry.h"
#include "ghostlight/vr_wear_center.h"
#include "ghostlight/vr_pose_gap.h"

enum { GH_WIDTH=2880, GH_HEIGHT=1620 };
#define GH_W 2.04f
#define GH_H (GH_W*9.f/16.f)
#define GH_AWAY 1.38f

typedef struct {
    gw_ray ray;
    gw_pos end;
    int plane;
    bool tracked,hit,armed,down,press,cycle;
    float u,v;
} gh_pointer;

typedef struct {
    VrWearCenter wear;
    uint64_t last_pose;
    psvr2_pose previous;
    gw_pos origin;
    float base[4];
    bool manual_down;
} gh_center;

/* Ghostlight VrHandPointer::hold_buttons. On a new input surface treat
 * the first sample as already down, independently for each hand. A held
 * stick cannot drive the page behind the one it just left. */
typedef struct {
    uint32_t buttons;
    bool sampled,stick;
} gh_held;

static inline void gh_resume_buttons(gh_held *held,psvr2_controller *c)
{
    if(!c->connected){*held=(gh_held){0};return;}
    const bool stick=fabsf(c->stick[0])>.2f || fabsf(c->stick[1])>.2f;
    if(!held->sampled)*held=(gh_held){.buttons=c->buttons,.sampled=true,.stick=stick};
    held->buttons&=c->buttons;
    c->buttons&=~held->buttons;
    if(!stick)held->stick=false;
    if(held->stick)c->stick[0]=c->stick[1]=0;
    /* Pass raw trigger travel to gh_point, which independently requires
     * a tracked, released sample before arming a pointer click. */
}

typedef struct {
    gh_center center;
    gh_pointer hand[2];
    gh_held held[2];
    bool placed;
    int primary;
    uint64_t last_sample;
    const uint32_t *window;
    uint64_t artwork_id;
    float seconds;  /* One shared lighting instant for both eyes. */
} gh_home;

/* Ghostlight centre_on and view_pose. The front is established once from
 * the device. Raw eye rotations are expressed in that fixed basis on
 * each frame. Recentring updates both the scene and the same input basis. */
static inline void gh_mul(const float a[4],const float b[4],float out[4])
{
    const float r[4]={
        a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
        a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
        a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
        a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]
    };
    memcpy(out,r,sizeof r);
}
static inline void gh_front(gh_center *s,const psvr2_pose *head)
{
    const gw_pos f=gw_unit(gw_qturn(head->quat,gw_at(0,0,-1)));
    const float yaw=atan2f(f.x,-f.z);
    const float unyaw[4]={0,sinf(yaw*.5f),0,cosf(yaw*.5f)};
    memcpy(s->base,unyaw,sizeof unyaw);
    s->origin=gw_read(head->pos);
}
static inline gw_pos gh_local_point(const gh_center *s,gw_pos at)
{
    return gw_qturn(s->base,gw_minus(at,s->origin));
}
static inline psvr2_pose gh_local_eye(const gh_center *s,psvr2_pose eye)
{
    gw_pos p=gh_local_point(s,gw_read(eye.pos));
    eye.pos[0]=p.x;eye.pos[1]=p.y;eye.pos[2]=p.z;
    gh_mul(s->base,eye.quat,eye.quat);
    return eye;
}

static inline void gh_position(gh_home *home,const psvr2_pose *head,bool recenter)
{
    if(home->placed && !recenter)return;
    // Yaw only. Looking down on entry cannot tilt the floor.
    gh_front(&home->center,head);
    vr_wear_applied(&home->center.wear);
    home->placed=true;

    home->primary=1;
    memset(home->hand,0,sizeof home->hand);
}

static inline void gh_suspend_input(gh_home *h)
{
    h->last_sample=0;
    memset(h->hand,0,sizeof h->hand);
    memset(h->held,0,sizeof h->held);
    h->center.manual_down=false;
}

static inline void gh_lost(gh_home *h,bool reset)
{
    vr_wear_interrupt(&h->center.wear);
    h->center.last_pose=0;
    gh_suspend_input(h);
    if(reset){h->center.wear.centred=0;h->placed=false;}
}

static inline void gh_observe_mode(gh_home *h,uint64_t now,const gw_video *v,bool internal)
{
    VrWearCenter *wear=&h->center.wear;
    vr_wear_observe(wear,now,v->wear_valid && (!v->worn || v->status_valid),
                    v->worn,v->ui_overlay || v->system_screen,v->play_area_screen,internal);
    if(!wear->visible)gh_lost(h,!wear->centred);
}

static inline void gh_observe(gh_home *h,uint64_t now,const gw_video *v)
{
    gh_observe_mode(h,now,v,false);
}

static inline void gh_output(gh_home *h,uint64_t now,uint64_t predicted,bool accepted)
{
    vr_wear_output(&h->center.wear,now,predicted,accepted);
}

static inline bool gh_center_frame(gh_home *h,uint64_t now,uint64_t display,
                                   const psvr2_pose *head,const psvr2_pose eyes[2],bool manual)
{
    gh_center *s=&h->center;
    if(!head || !eyes || !gw_pose_ok(head) || !gw_pose_ok(eyes) || !gw_pose_ok(eyes+1)){
        vr_wear_ready(&s->wear,now,display,NULL);
        s->last_pose=0;
        return false;
    }
    if(!s->wear.visible || now-s->wear.polled>250000)return false;
    if(s->last_pose && now>s->last_pose && h->placed &&
       vr_tracker_moved(now-s->last_pose,vr_pose_turned(s->previous.quat,head->quat),
                        vr_pose_shifted(s->previous.pos,head->pos))){
        vr_wear_moved(&s->wear);
        gh_lost(h,true);
        return false;
    }
    s->previous=*head;
    s->last_pose=now;
    if(!manual && !vr_wear_ready(&s->wear,now,display,head->quat))return false;
    gh_position(h,head,true);
    return true;
}
