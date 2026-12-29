/* SPDX-License-Identifier: GPL-3.0-or-later
 * Small world-space light sources in the loft. Positions correspond to the
 * workbench and the rug in build_loft.py, expressed relative to the seated eye.
 * They never read the launcher artwork. Render before any UI surface. */
#pragma once

typedef struct {
    gw_pos centre,right,up,normal;
    float rx,ry;
} loft_light;

// A travelling RGB wave lights the diffusion ring, swept translucent blades
// and bezel. Blade phase is independent of the LED controller. Leave the
// brass hub and bearing in the bake. Match environment() in loft.pipe.
static inline uint32_t loft_intake(uint32_t base,float u,float v,float phase,float rotor)
{
    float radius=hypotf(u,v);
    if(radius<.168f || radius>=1)return base;
    float angle=atan2f(v,u);
    float wave=angle-phase;
    float spot=powf(.5f+.5f*cosf(wave),8);
    float edge=fabsf(radius-.735f);
    float ring=gp_clip((.082f-edge)*32,0,1);
    float bleed=gp_clip(1-edge*3.9f,0,1);
    float blade=gp_clip(.66f+1.6f*cosf(9*(angle-rotor+.68f*radius)),0,1);
    float mask=gp_clip((radius-.168f)*32,0,1)*gp_clip((.69f-radius)*24,0,1);
    float intensity=.16f+.84f*blade;
    float alpha=mask + (1-mask)*gp_clip(ring+.58f*bleed*bleed,0,1);
    float power=(.78f+.22f*spot)*(1-mask+mask*intensity*(.38f+.57f*radius));
    uint32_t rgb=0xff000000u;
    for(int k=0;k<3;k++){
        float led=.54f+.46f*cosf(wave+2.0943951f*k);
        float c=power*led+(.13f+.42f*spot)*ring;
        rgb|=(unsigned)(gp_clip(c,0,1)*255+.5f)<<(k*8);
    }
    return loft_mix(base,rgb,(unsigned)(alpha*256));
}

static inline void loft_light_patch(const gw_view *v,const loft_map *map,loft_light l,
                                    bool fan,float phase,float rotor)
{
    // Project the patch bounds first. A light crossing the near plane
    // can still be visible at a frustum edge, so fall back to clipping rays.
    int first=v->density?v->density->first[0]:0,end=v->density?v->density->end[0]:v->width;
    float x0=v->width,y0=v->height,x1=0,y1=0;
    int behind=0;
    for(int i=0;i<4;i++){
        gw_pos corner=gw_plus(l.centre,gw_plus(gw_scale(l.right,i&1?l.rx:-l.rx),gw_scale(l.up,i&2?l.ry:-l.ry)));
        gw_pos p=gw_eye(v,corner);
        if(p.z>=-.05f){behind++;continue;}
        gw_xy xy=gw_pixel(v,p);
        x0=fminf(x0,xy.x);x1=fmaxf(x1,xy.x);
        y0=fminf(y0,xy.y);y1=fmaxf(y1,xy.y);
    }
    if(behind==4)return;
    const gw_pos origin=gw_read(v->eye.pos),offset=gw_minus(origin,l.centre);
    const float distance=gw_dot(offset,l.normal);
    if(distance<=.05f)return;
    const float ca=cosf(phase),sa=sinf(phase);
    int top=v->from,bottom=v->to;
    if(!behind){
        if(y0>=bottom || y1<top || x0>=end || x1<first)return;
        if(x0>first)first=(int)x0;
        if(y0>top)top=(int)y0;
        if(x1<end)end=(int)x1+1;
        if(y1<bottom)bottom=(int)y1+1;
    }
    const gw_pos dx=gw_scale(gw_qturn(v->eye.quat,gw_at(1,0,0)),1/v->fx);
    const float u0=gw_dot(offset,l.right)/l.rx,v0=gw_dot(offset,l.up)/l.ry;
    const float dw=-gw_dot(dx,l.normal);
    const float du=gw_dot(dx,l.right)*distance/l.rx+u0*dw;
    const float dv=gw_dot(dx,l.up)*distance/l.ry+v0*dw;
    for(int y=top;y<bottom;y++){
        gw_pos base=gw_qturn(v->eye.quat,gw_at(0,(v->cy-gw_rect(v,1,y))/v->fy,-1));
        const float w=-gw_dot(base,l.normal);
        const float a=gw_dot(base,l.right)*distance/l.rx+u0*w;
        const float b=gw_dot(base,l.up)*distance/l.ry+v0*w;
        uint32_t *row=gw_row(v,y);
        for(int x=first;x<end;x++){
            float r=gw_rect(v,0,x)-v->cx,z=w+dw*r;
            if(z<.001f)continue;
            float u=(a+du*r)/z,t=(b+dv*r)/z;
            float radius=u*u+t*t;
            if(radius>=1)continue;
            if(!fan){
                // Soft moonlight through the round window, crossing the far
                // edge of the rug. Preserve its pile, colour and stitched rings.
                float falloff=(1-radius)*(1-radius);
                float stripe=u-.46f*sa+.27f*t;
                float light=falloff*(.32f+.26f*ca+.82f*gp_clip(1-2.7f*stripe*stripe,0,1));
                uint32_t c=row[x];
                unsigned red=(c&255),green=(c>>8)&255,blue=(c>>16)&255;
                red+=(unsigned)((255-red)*.23f*light);
                green+=(unsigned)((255-green)*.44f*light);
                blue+=(unsigned)((255-blue)*.68f*light);
                row[x]=0xff000000u|(blue<<16)|(green<<8)|red;
                continue;
            }
            // Each LED halo shares the orientation of its fan. Reject light
            // hidden behind the nearby visor, using baked axial depth.
            gw_pos hit=gw_plus(origin,gw_scale(gw_plus(base,gw_scale(dx,r)),distance/z));
            loft_uv q=loft_project(hit);
            if(map->visibility[q.face][loft_index(q.v,LOFT_DEPTH)][loft_index(q.u,LOFT_DEPTH)]+74<q.axis*1000)continue;
            row[x]=loft_intake(row[x],u,t,phase,rotor);
        }
    }
}

static inline void loft_practicals(const gw_view *v,const loft_map *map,float seconds)
{
    const gw_pos x=gw_at(1,0,0),y=gw_at(0,1,0),z=gw_at(0,0,1);
    // Moving pool of window light. Keep the whole footprint away from the shelves.
    loft_light spill={gw_at(.04f,-1.205f,-3.25f),x,z,y,1.42f,.74f};
    loft_light_patch(v,map,spill,false,seconds*.72f,0);
    const float a=gr_rad(22);
    loft_light fan={gw_at(-3.30597f,-.249438f,-3.38297f),
                    gw_at(cosf(a),0,-sinf(a)),y,gw_at(sinf(a),0,cosf(a)),.125f,.125f};
    loft_light_patch(v,map,fan,true,seconds*2.35f,seconds*3.17f);
    fan.centre.y=-.019317f;
    loft_light_patch(v,map,fan,true,seconds*2.35f+1.35f,seconds*3.48f+.31f);
}
