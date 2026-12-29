/* SPDX-License-Identifier: GPL-3.0-or-later
 * Twilight Loft. Right-handed coordinates, metres, looking down -Z.
 * An immutable baked room is shared by the two eyes. All text, focus,
 * artwork and hit targets belong to the current launcher commit. */
#pragma once
#include "view.h"
#include "loft.h"

#include <zlib.h>

enum { LOFT_SIDE=2560, LOFT_DEPTH=256 };

typedef struct {
    uint16_t depth[6][LOFT_DEPTH][LOFT_DEPTH];
    // Keep an unmodified visibility atlas after the parallax atlas.
    uint16_t visibility[6][LOFT_DEPTH][LOFT_DEPTH];
    uint32_t colour[6*LOFT_SIDE*LOFT_SIDE];
} loft_map;

/* The bake has no pixels hidden behind the PS5. Keep the console,
 * its stand and the first few cm around its silhouette on a common plane
 * instead of pulling the wall through the outline as the head moves. Work
 * in seat coordinates so the plane is continuous across cube boundaries. */
static inline void loft_console_depth(loft_map *map)
{
    for(int face=0;face<2;face++){
        for(int y=LOFT_DEPTH/2;y<LOFT_DEPTH;y++)for(int x=0;x<LOFT_DEPTH;x++){
            float u=(2*x+1.f)/LOFT_DEPTH-1,v=(2*y+1.f)/LOFT_DEPTH-1;
            float dx=face==0?u:1,dz=face==0?-1:u;
            const float cx=3.28f,cz=-1.64f;
            float dot=dx*cx+dz*cz;
            if(dot<1)continue;
            float z=(cx*cx+cz*cz)/dot;
            float side=hypotf(dx*z-cx,dz*z-cz);
            // The console is narrower than its round stand. Taper before
            // reaching the hardware display above and behind the PS5.
            float halfWidth=.15f+.26f*gp_clip((v*z-.67f)/.14f,0,1);
            float fade=fmaxf((side-halfWidth)/.24f,(fabsf(v*z-.8f)-.43f)/.14f);
            if(fade>=1)continue;
            fade=fmaxf(0,fade);
            fade=fade*fade*(3-2*fade);
            uint16_t *d=&map->depth[face][y][x];
            *d=(uint16_t)lroundf(1000/((1-fade)/z+fade/fmaxf(.65f,.001f * (*d))));
        }
    }
}

/* The package stores RGB without dropping any bits. Decode directly into
 * direct memory and expand backwards for aligned one-word texture reads. */
static inline bool loft_read(FILE *f,loft_map *map)
{
    char magic[8];
    if(!f || fread(magic,1,8,f)!=8 || memcmp(magic,"GVRLOFT2",8) ||
       fread(map->depth,1,sizeof map->depth,f)!=sizeof map->depth)return false;
    uint8_t input[65536],*raw=(uint8_t*)map->colour;
    const unsigned count=6*LOFT_SIDE*LOFT_SIDE;
    z_stream stream={0};
    if(inflateInit(&stream)!=Z_OK)return false;
    stream.next_out=raw;
    stream.avail_out=sizeof map->colour;
    int rc=Z_OK;
    while(rc==Z_OK){
        if(!stream.avail_in){
            stream.avail_in=(unsigned)fread(input,1,sizeof input,f);
            if(!stream.avail_in)break;
            stream.next_in=input;
        }
        rc=inflate(&stream,Z_NO_FLUSH);
        if(stream.total_out>3u*count)break;
    }
    const bool ok=rc==Z_STREAM_END && !stream.avail_in && stream.total_out==3u*count
                  && fgetc(f)==EOF && !ferror(f);
    inflateEnd(&stream);
    if(!ok)return false;
    memcpy(map->visibility,map->depth,sizeof map->depth);
    loft_console_depth(map);
    for(unsigned i=count;i-->0;){
        const uint8_t *p=raw+3*i;
        map->colour[i]=0xff000000u|p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16);
    }
    return true;
}

typedef struct { int face; float u,v,axis; } loft_uv;
static inline loft_uv loft_project(gw_pos p)
{
    float x=fabsf(p.x),y=fabsf(p.y),z=fabsf(p.z);
    if(z>=x && z>=y)return (loft_uv){p.z<0?0:2,(p.z<0?p.x:-p.x)/z,-p.y/z,z};
    if(x>=y)return (loft_uv){p.x>0?1:3,(p.x>0?p.z:-p.z)/x,-p.y/x,x};
    return (loft_uv){p.y>0?4:5,p.x/y,(p.y>0?-p.z:p.z)/y,y};
}

static inline int loft_index(float a,int n)
{
    return (int)gp_clip((a+1)*(.5f*n),0,n-1);
}

/* Axial depth was measured in Blender from the seat. Interpolate the depth
 * samples to avoid snapping between cells as the viewer turns. Only the room
 * parallax is bounded. UI and rays always use the full tracked translation. */
static inline loft_uv loft_sample(const loft_map *map,gw_pos eye,gw_pos dir)
{
    loft_uv q=loft_project(dir);
    float x=gp_clip((q.u+1)*(LOFT_DEPTH*.5f)-.5f,0,LOFT_DEPTH-1.001f),y=gp_clip((q.v+1)*(LOFT_DEPTH*.5f)-.5f,0,LOFT_DEPTH-1.001f);
    int ix=(int)x,iy=(int)y;
    const uint16_t (*d)[LOFT_DEPTH]=map->depth[q.face];
    const float a=d[iy][ix]+(x-ix)*(d[iy][ix+1]-d[iy][ix]);
    const float b=d[iy+1][ix]+(x-ix)*(d[iy+1][ix+1]-d[iy+1][ix]);
    float depth=fmaxf(.65f,.001f*(a+(y-iy)*(b-a)));
    return loft_project(gw_plus(dir,gw_scale(eye,q.axis/depth)));
}

static inline uint32_t loft_mix(uint32_t a,uint32_t b,unsigned k)
{
    const uint32_t mask=0x00ff00ff;
    return (((((a&mask)*(256-k)+(b&mask)*k)>>8)&mask) |
            (((((a>>8)&mask)*(256-k)+((b>>8)&mask)*k))&0xff00ff00));
}
/* Subpixel bilinear filtering. Fixed-point steps keep texture fetches
 * cheap. At an edge stay within the last texel of this particular face. */
static inline uint32_t loft_filter(const uint32_t *face,int u,int v)
{
    const int limit=(LOFT_SIDE-1)*256-1;
    u=u<0?0:u>limit?limit:u;
    v=v<0?0:v>limit?limit:v;
    const uint32_t *a=face+(v>>8)*LOFT_SIDE+(u>>8);
    return loft_mix(loft_mix(a[0],a[1],u&255),
                    loft_mix(a[LOFT_SIDE],a[LOFT_SIDE+1],u&255),v&255);
}
static inline int loft_fixed(float u)
{
    return gr_round((u+1)*(LOFT_SIDE*128.f)-128);
}
static inline int loft_edge(const gw_view *v,int axis,int i,int end)
{
    if(v->density){
        const vr_density_axis b=v->density->band[axis];
        if(i<b.lo && end>b.lo)return b.lo;
        if(i<b.hi && end>b.hi)return b.hi;
    }
    return end;
}

/* Subdivide at the density boundaries, never interpolate coordinates
 * across a cube seam. One depth projection grid per small strip replaces
 * millions of identical ray setup operations in the full-size stereo pair. */
static inline void loft_background(const gw_view *v,const loft_map *map)
{
    const gw_pos xaxis=gw_scale(gw_qturn(v->eye.quat,gw_at(1,0,0)),1/v->fx);
    gw_pos eye=gw_read(v->eye.pos);
    const float shift=gw_length(eye);
    if(shift>.18f)eye=gw_scale(eye,.18f/shift);
    const int first=v->density?v->density->first[0]:0;
    const int end=v->density?v->density->end[0]:v->width;
    for(int y=v->from;y<v->to;){
        int next=loft_edge(v,1,y,y+8<v->to?y+8:v->to);
        const gw_pos top=gw_qturn(v->eye.quat,gw_at(0,(v->cy-gw_rect(v,1,y))/v->fy,-1));
        const gw_pos bottom=gw_qturn(v->eye.quat,gw_at(0,(v->cy-gw_rect(v,1,next-1))/v->fy,-1));
        for(int x=first;x<end;){
            const int last=loft_edge(v,0,x,x+12<end?x+12:end);
            const gw_pos left=gw_scale(xaxis,gw_rect(v,0,x)-v->cx);
            const gw_pos right=gw_scale(xaxis,gw_rect(v,0,last-1)-v->cx);
            const loft_uv a=loft_sample(map,eye,gw_plus(top,left));
            const loft_uv b=loft_sample(map,eye,gw_plus(top,right));
            const loft_uv c=loft_sample(map,eye,gw_plus(bottom,left));
            const loft_uv d=loft_sample(map,eye,gw_plus(bottom,right));
            const bool seam=a.face!=b.face || a.face!=c.face || a.face!=d.face;
            float ix=last-x>1?1.f/(last-x-1):0,iy=next-y>1?1.f/(next-y-1):0;
            for(int j=y;j<next;j++){
                uint32_t *row=gw_row(v,j);
                if(seam){
                    gw_pos base=gw_qturn(v->eye.quat,gw_at(0,(v->cy-gw_rect(v,1,j))/v->fy,-1));
                    for(int i=x;i<last;i++){
                        loft_uv p=loft_sample(map,eye,gw_plus(base,gw_scale(xaxis,gw_rect(v,0,i)-v->cx)));
                        row[i]=loft_filter(map->colour+p.face*LOFT_SIDE*LOFT_SIDE,loft_fixed(p.u),loft_fixed(p.v));
                    }
                    continue;
                }
                const float f=(j-y)*iy;
                float u=a.u+(c.u-a.u)*f,t=a.v+(c.v-a.v)*f;
                int du=gr_round((b.u+(d.u-b.u)*f-u)*ix*(128*LOFT_SIDE));
                int dv=gr_round((b.v+(d.v-b.v)*f-t)*ix*(128*LOFT_SIDE));
                int pu=loft_fixed(u),pv=loft_fixed(t);
                const uint32_t *face=map->colour+a.face*LOFT_SIDE*LOFT_SIDE;
                for(int i=x;i<last;i++,pu+=du,pv+=dv)row[i]=loft_filter(face,pu,pv);
            }
            x=last;
        }
        y=next;
    }
}

#include "practicals.h"

/* Source rectangles are half-open. The same geometry drives eye rendering
 * and trigger queries. Separate planes preserve the original type scale
 * from the seated origin while creating binocular and movement parallax. */
typedef struct {
    int top,bottom;
    float distance,offset;
} loft_plane;
typedef struct { loft_plane plane[4]; int count,split; bool categories; } loft_layout;
static inline loft_layout loft_panels(int section,int header,int shortcuts,int shelves)
{
    if(section==1 && header>0 && header<GH_HEIGHT && header<shortcuts && shortcuts<shelves && shelves<GH_HEIGHT)
        return (loft_layout){{
            {header,shortcuts,1.66f,0},{0,header,1.51f,.025f},
            {shortcuts,shelves,1.39f,0},{shelves,GH_HEIGHT,1.26f,-.018f}},4,0,false};
    if(section==3 && header>0 && header<shortcuts && shortcuts<GH_HEIGHT)
        return (loft_layout){{{0,header,1.56f,.018f},{header,shortcuts,1.42f,0},
                               {shortcuts,GH_HEIGHT,1.29f,-.016f}},3,0,false};
    // Search splits horizontally in source pixels. The keyboard is closer
    // than the results. Both keep their original angular extent.
    if(section==4 && header>0 && header<GH_WIDTH)
        return (loft_layout){{{0,GH_HEIGHT,1.46f,0},{0,GH_HEIGHT,1.20f,0}},2,header,false};
    if((section==2 || section==5) && header>0 && header<GH_HEIGHT)
        return (loft_layout){{{0,header,1.51f,.025f},{header,GH_HEIGHT,1.36f,0}},2,0,section==5};
    return (loft_layout){{{0,GH_HEIGHT,GH_AWAY,0}},1,0,false};
}
static inline void loft_coords(loft_plane p,gw_pos at,float *u,float *v)
{
    const float k=GH_AWAY/p.distance;
    *u=.5f+at.x*k/GH_W;
    *v=.5f-((at.y-p.offset)*k+.10f)/GH_H;
}
static inline gw_pos loft_at(loft_plane p,float u,float v)
{
    float k=p.distance/GH_AWAY;
    return gw_at((u-.5f)*GH_W*k,((.5f-v)*GH_H-.10f)*k+p.offset,-p.distance);
}
static inline int loft_hit(const loft_layout *layout,gw_ray ray,float *u,float *v)
{
    if(ray.d.z>=-.0001f)return -1;
    for(int i=layout->count-1;i>=0;i--){
        loft_plane p=layout->plane[i];
        float t=(-p.distance-ray.o.z)/ray.d.z;
        if(t<=0 || t>8)continue;
        loft_coords(p,gw_plus(ray.o,gw_scale(ray.d,t)),u,v);
        if(layout->split && ((*u*GH_WIDTH<layout->split)!=(i==1)))continue;
        if(*u>=0 && *u<1 && *v*GH_HEIGHT>=p.top && *v*GH_HEIGHT<p.bottom)return i;
    }
    return -1;
}

static inline void loft_point(gh_home *h,const loft_layout *layout,const psvr2_controller c[2],uint64_t time)
{
    bool fresh=h->last_sample && time>=h->last_sample && time-h->last_sample<120000;
    h->last_sample=time;
    float motion=.00002f;
    for(int i=0;i<2;i++){
        gh_pointer *ptr=&h->hand[i],old=*ptr;
        *ptr=(gh_pointer){0};
        gw_ray raw;
        if(c[i].source!=1 || !gw_aim(c+i,&raw))continue;
        ptr->tracked=true;
        ptr->ray=(gw_ray){gh_local_point(&h->center,raw.o),gw_qturn(h->center.base,raw.d)};
        int plane=loft_hit(layout,ptr->ray,&ptr->u,&ptr->v);
        ptr->hit=plane>=0;
        ptr->end=gw_plus(ptr->ray.o,gw_scale(ptr->ray.d,.35f));
        if(ptr->hit){
            if(fresh && old.hit && old.plane==plane){
                float dx=ptr->u-old.u,dy=ptr->v-old.v;
                float delta=dx*dx+dy*dy,k=delta<.00015f?.34f:.8f;
                ptr->u=old.u+dx*k;ptr->v=old.v+dy*k;
                if(delta>motion){motion=delta;h->primary=i;}
            }
            ptr->plane=plane;
            ptr->end=loft_at(layout->plane[plane],ptr->u,ptr->v);
        }
        ptr->down=c[i].trigger>=.60f || (fresh && old.down && c[i].trigger>.35f);
        ptr->armed=c[i].trigger<.35f || (fresh && old.tracked && old.armed && !ptr->down);
        // A trigger started off the panels can change sections. Latch its
        // role through release so crossing a panel cannot also click it.
        ptr->cycle=layout->categories && fresh && ptr->down &&
                   (old.cycle || (!old.down && old.armed && !old.hit && !ptr->hit));
        ptr->press=ptr->hit && fresh && old.hit && old.armed && ptr->down && !old.down;
    }
    if(!h->hand[h->primary].hit)h->primary^=1;
    if(h->hand[0].press!=h->hand[1].press)h->primary=h->hand[1].press?1:0;
    else if(h->hand[0].press)h->hand[0].press=h->hand[1].press=false;
}

static inline uint32_t loft_sample_ui(const uint32_t *pixels,loft_plane plane,float x,float y,uint32_t bg,int stride)
{
    x=gp_clip(x-.5f,0,stride-1);y=gp_clip(y-.5f,plane.top,plane.bottom-1);
    int i=(int)x,j=(int)y;
    const uint32_t *a=pixels+j*stride+i;
    const uint32_t *b=j+1<plane.bottom?a+stride:a;
    int right=i+1<stride;
    unsigned dx=(unsigned)((x-i)*256),dy=(unsigned)((y-j)*256);
    uint32_t c=loft_mix(loft_mix(a[0],a[right],dx),loft_mix(b[0],b[right],dx),dy);
    // Embedded React's software framebuffer is premultiplied ARGB. Scanout is ABGR.
    unsigned alpha=c>>24;
    if(!alpha)return bg;
    uint32_t rgb=((c&255)<<16)|(c&0xff00)|((c>>16)&255);
    return 0xff000000u|(rgb+loft_mix(bg&0xffffff,0,alpha+(alpha>>7)));
}
static inline uint32_t loft_ui(const uint32_t *pixels,loft_plane plane,float x,float y,uint32_t bg)
{
    return loft_sample_ui(pixels,plane,x,y,bg,GH_WIDTH);
}

// Centre crop the decoded hero once per exchange slot, never on a draw.
// Both renderers use this premultiplied, antialiased circular mask.
static inline void loft_crop(uint32_t *out,const uint32_t *pixels,int width,int height)
{
    const int size=width<height?width:height;
    const float radius=GV_ART_SIZE*.5f;
    const loft_plane rows={0,height,0,0};
    for(int y=0;y<GV_ART_SIZE;y++)for(int x=0;x<GV_ART_SIZE;x++){
        float dx=x+.5f-radius,dy=y+.5f-radius;
        float coverage=gp_clip(radius-sqrtf(dx*dx+dy*dy),0,1);
        uint32_t c=0;
        if(coverage>0){
            float u=width*.5f+dx*size/GV_ART_SIZE,v=height*.5f+dy*size/GV_ART_SIZE;
            // loft_sample_ui returns ABGR. Store ARGB like the UI texture.
            c=loft_sample_ui(pixels,rows,u,v,0xff000000,width);
            c=(c&0xff00ff00)|((c&255)<<16)|((c>>16)&255);
            c=loft_mix(0,c,(unsigned)(coverage*256));
        }
        out[y*GV_ART_SIZE+x]=c;
    }
}

static inline void loft_clip(float a,float b,float *lo,float *hi)
{
    if(b>0)*lo=fmaxf(*lo,-a/b);
    else if(b<0)*hi=fminf(*hi,-a/b);
    else if(a<0)*hi=*lo;
}
// x bounds are in source pixels. The porthole has its own fixed metric
// transform at the window, while all controls remain at the seated distance.
static inline void loft_draw_panel(const gw_view *v,loft_plane p,const uint32_t *pixels,
                                   int left,int right,bool window)
{
    gw_pos eye=gw_read(v->eye.pos);
    float d=eye.z+p.distance;
    if(d<.05f)return;
    const gw_pos dx=gw_scale(gw_qturn(v->eye.quat,gw_at(1,0,0)),1/v->fx);
    float u0,v0;
    loft_coords(p,eye,&u0,&v0);
    float k=d*GH_AWAY/(p.distance*GH_W);
    if(window){
        k=d*GV_ART_SIZE/(2.02f*GH_WIDTH);
        u0=(GV_ART_SIZE*.5f+eye.x*GV_ART_SIZE/2.02f)/GH_WIDTH;
        v0=(p.top+GV_ART_SIZE*.5f-(eye.y-.71f)*GV_ART_SIZE/2.02f)/GH_HEIGHT;
    }
    float dw=-dx.z,du=u0*dw+k*dx.x,dv=v0*dw-k*dx.y*GH_WIDTH/GH_HEIGHT;
    for(int y=v->from;y<v->to;y++){
        gw_pos dir=gw_qturn(v->eye.quat,gw_at(-v->cx/v->fx,(v->cy-gw_rect(v,1,y))/v->fy,-1));
        float w=-dir.z,u=u0*w+k*dir.x,b=v0*w-k*dir.y*GH_WIDTH/GH_HEIGHT;
        float lo=0,hi=v->width;
        loft_clip(w-.0001f,dw,&lo,&hi);
        loft_clip(u*GH_WIDTH-left*w,du*GH_WIDTH-left*dw,&lo,&hi);
        loft_clip(right*w-u*GH_WIDTH,right*dw-du*GH_WIDTH,&lo,&hi);
        loft_clip(b*GH_HEIGHT-p.top*w,dv*GH_HEIGHT-p.top*dw,&lo,&hi);
        loft_clip(p.bottom*w-b*GH_HEIGHT,p.bottom*dw-dv*GH_HEIGHT,&lo,&hi);
        if(!(lo<hi))continue;
        uint32_t *row=gw_row(v,y);
        int stop=(int)ceilf(gw_stored(v,0,hi));
        for(int x=(int)gw_stored(v,0,lo);x<stop;x++){
            float r=gw_rect(v,0,x),denom=w+dw*r;
            if(denom<=.0001f)continue;
            float inv=1.f/denom;
            float a=(u+du*r)*GH_WIDTH*inv,t=(b+dv*r)*GH_HEIGHT*inv;
            if(a>=left && a<right && t>=p.top && t<p.bottom)row[x]=loft_sample_ui(pixels,p,a,t,row[x],window?GV_ART_SIZE:GH_WIDTH);
        }
    }
}

static inline void loft_dot(const gw_view *v,int x,int y,int r,uint32_t colour)
{
    for(int j=-r;j<=r;j++)if(y+j>=v->from && y+j<v->to)
        for(int i=-r;i<=r;i++)if(i*i+j*j<=r*r && x+i>=0 && x+i<v->width)
            gw_row(v,y+j)[x+i]=colour;
}
static inline void loft_draw(const gw_view *v,const loft_map *map,const loft_layout *layout,
                             const gh_home *h,const uint32_t *pixels)
{
    loft_background(v,map);
    loft_practicals(v,map,h->seconds);
    if(h->window){
        loft_plane portal={0,GV_ART_SIZE,4.495f,0};
        loft_draw_panel(v,portal,h->window,0,GV_ART_SIZE,true);
    }
    for(int i=0;i<layout->count;i++)
        loft_draw_panel(v,layout->plane[i],pixels,i==0?layout->split:0,
                        i==1 && layout->split?layout->split:GH_WIDTH,false);
    for(int i=0;i<2;i++){
        const gh_pointer *ptr=h->hand+i;
        if(!ptr->tracked)continue;
        uint32_t ink=i?0xffffe580:0xffffa3b6;
        gw_pos tip=gw_eye(v,ptr->end),start=gw_eye(v,ptr->ray.o);
        if(tip.z>=-.05f)continue;
        gw_xy end=gw_pixel(v,tip);
        if(start.z>-.05f)start=gw_plus(start,gw_scale(gw_minus(tip,start),(-.05f-start.z)/(tip.z-start.z)));
        gw_xy a=gw_linear_pixel(v,start),b=gw_linear_pixel(v,tip);
        float y0=gw_stored(v,1,a.y);
        if(fminf(y0,end.y)>v->to+16 || fmaxf(y0,end.y)<v->from-16)continue;
        float len=fmaxf(fabsf(b.x-a.x),fabsf(b.y-a.y));
        int steps=(int)fminf(len,2*v->width);
        for(int j=0;j<steps;j++){
            float t=(float)j/steps;
            int x=gr_round(gw_stored(v,0,a.x+t*(b.x-a.x)));
            int y=gr_round(gw_stored(v,1,a.y+t*(b.y-a.y)));
            if(y>=v->from && y<v->to && x>=0 && x<v->width){
                uint32_t *dst=gw_row(v,y)+x;
                *dst=loft_mix(*dst,ink,ptr->hit?162:65);
            }
        }
        if(!ptr->hit)continue;
        int x=gr_round(end.x),y=gr_round(end.y);
        loft_dot(v,x,y,i==h->primary?16:12,0xff211206);
        loft_dot(v,x,y,i==h->primary?13:9,ptr->down?0xff67c5ff:ink);
        loft_dot(v,x,y,5,0xff22172c);
    }
}
