/* SPDX-License-Identifier: GPL-3.0-or-later
 * Small world-space light sources in the loft. Positions correspond to the
 * workbench and the rug in build_loft.py, expressed relative to the seated eye.
 * They never read the launcher artwork. Render before any UI surface. */
#pragma once

typedef struct {
    gw_pos centre,right,up,normal;
    float rx,ry;
} loft_light;

static inline void loft_light_patch(const gw_view *v,const loft_map *map,loft_light l,
                                    bool fan,float phase)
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
                float light=falloff*(.68f+.22f*ca+.1f*(u*sa-t*ca));
                uint32_t c=row[x];
                unsigned red=(c&255),green=(c>>8)&255,blue=(c>>16)&255;
                red+=(unsigned)((255-red)*.092f*light);
                green+=(unsigned)((255-green)*.185f*light);
                blue+=(unsigned)((255-blue)*.38f*light);
                row[x]=0xff000000u|(blue<<16)|(green<<8)|red;
                continue;
            }
            // Each LED halo shares the orientation of its fan. Reject light
            // hidden behind the nearby visor, using baked axial depth.
            gw_pos hit=gw_plus(origin,gw_scale(gw_plus(base,gw_scale(dx,r)),distance/z));
            loft_uv q=loft_project(hit);
            if(map->depth[q.face][loft_index(q.v,LOFT_DEPTH)][loft_index(q.u,LOFT_DEPTH)]+74<q.axis*1000)continue;
            float radial=sqrtf(radius),edge=fabsf(radial-.735f);
            float blend=.5f+.5f*(u*ca+t*sa);
            unsigned red=27+(unsigned)(159*blend),green=233-(unsigned)(126*blend);
            unsigned alpha=(unsigned)(245*gp_clip((.055f-edge)*54,0,1)+
                45*gp_clip(1-edge*3.6f,0,1));
            if(alpha)row[x]=loft_mix(row[x],0xffff0000u|(green<<8)|red,alpha>256?256:alpha);
        }
    }
}

static inline void loft_practicals(const gw_view *v,const loft_map *map,float seconds)
{
    const gw_pos x=gw_at(1,0,0),y=gw_at(0,1,0),z=gw_at(0,0,1);
    // Faint 36-second cycle. Keep the whole footprint away from the shelves.
    loft_light spill={gw_at(.04f,-1.205f,-3.25f),x,z,y,1.10f,.56f};
    loft_light_patch(v,map,spill,false,seconds*.17453293f);
    const float a=gr_rad(22);
    loft_light fan={gw_at(-3.30597f,-.249438f,-3.38297f),
                    gw_at(cosf(a),0,-sinf(a)),y,gw_at(sinf(a),0,cosf(a)),.125f,.125f};
    loft_light_patch(v,map,fan,true,seconds*.51f);
    fan.centre.y=-.019317f;
    loft_light_patch(v,map,fan,true,seconds*.51f+1.57f);
}
