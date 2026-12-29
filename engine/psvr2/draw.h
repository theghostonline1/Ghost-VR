/* SPDX-License-Identifier: GPL-3.0-or-later
 * Twilight Loft. Right-handed coordinates, metres, looking down -Z.
 * An immutable baked room is shared by the two eyes. All text, focus,
 * artwork and hit targets belong to the current launcher commit. */
#pragma once
#include "view.h"

enum { LOFT_SIDE=1280, LOFT_DEPTH=128 };
// See LoftWindow. A non-interactive texture slot inside the Home spotlight.
enum { WINDOW_SIZE=224, WINDOW_LEFT=GH_WIDTH-80-WINDOW_SIZE };
typedef struct {
    char magic[8];
    uint16_t depth[6][LOFT_DEPTH][LOFT_DEPTH];
    uint8_t rgb[6][LOFT_SIDE][LOFT_SIDE][3];
} loft_map;

static inline bool loft_read(FILE *f,loft_map *map)
{
    return f && fread(map,1,sizeof *map,f)==sizeof *map && !memcmp(map->magic,"GVRLOFT1",8)
        && fgetc(f)==EOF && !ferror(f);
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
    float x=gp_clip((q.u+1)*64-.5f,0,126.999f),y=gp_clip((q.v+1)*64-.5f,0,126.999f);
    int ix=(int)x,iy=(int)y;
    const uint16_t (*d)[128]=map->depth[q.face];
    const float a=d[iy][ix]+(x-ix)*(d[iy][ix+1]-d[iy][ix]);
    const float b=d[iy+1][ix]+(x-ix)*(d[iy+1][ix+1]-d[iy+1][ix]);
    float depth=fmaxf(.65f,.001f*(a+(y-iy)*(b-a)));
    return loft_project(gw_plus(dir,gw_scale(eye,q.axis/depth)));
}

static inline uint32_t loft_colour(const loft_map *m,loft_uv uv)
{
    const uint8_t *p=m->rgb[uv.face][loft_index(uv.v,LOFT_SIDE)][loft_index(uv.u,LOFT_SIDE)];
    return 0xff000000u|p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16);
}

static inline void loft_background(const gw_view *v,const loft_map *map)
{
    const gw_pos xaxis=gw_scale(gw_qturn(v->eye.quat,gw_at(1,0,0)),1/v->fx);
    gw_pos eye=gw_read(v->eye.pos);
    const float shift=gw_length(eye);
    if(shift>.18f)eye=gw_scale(eye,.18f/shift);
    const int first=v->density?v->density->first[0]:0;
    const int end=v->density?v->density->end[0]:v->width;
    for(int y=v->from;y<v->to;y++){
        uint32_t *row=v->pixels+(size_t)y*v->pitch;
        gw_pos base=gw_qturn(v->eye.quat,gw_at(0,(v->cy-gw_rect(v,1,y))/v->fy,-1));
        for(int x=first;x<end;){
            int n=end-x<12?end-x:12;
            const float x0=gw_rect(v,0,x),x1=gw_rect(v,0,x+n-1);
            const loft_uv a=loft_sample(map,eye,gw_plus(base,gw_scale(xaxis,x0-v->cx)));
            const loft_uv b=loft_sample(map,eye,gw_plus(base,gw_scale(xaxis,x1-v->cx)));
            if(a.face!=b.face){
                row[x++]=loft_colour(map,a);
                continue;
            }
            const float inv=n>1?1.f/(x1-x0):0;
            const float du=(b.u-a.u)*inv,dv=(b.v-a.v)*inv;
            for(int i=0;i<n;i++){
                float s=gw_rect(v,0,x+i)-x0;
                row[x+i]=loft_colour(map,(loft_uv){a.face,a.u+s*du,a.v+s*dv,0});
            }
            x+=n;
        }
    }
}

/* Source rectangles are half-open. The same geometry drives eye rendering
 * and trigger queries. Separate planes preserve the original type scale
 * from the seated origin while creating binocular and movement parallax. */
typedef struct {
    int top,bottom;
    float distance,offset;
} loft_plane;
typedef struct { loft_plane plane[4]; int count; } loft_layout;
static inline loft_layout loft_panels(int section,int header,int shortcuts,int shelves)
{
    if(section==1 && header>0 && header<GH_HEIGHT && header+4+WINDOW_SIZE<=shortcuts && shortcuts<shelves && shelves<GH_HEIGHT)
        return (loft_layout){{
            {header,shortcuts,1.66f,0},{0,header,1.51f,.025f},
            {shortcuts,shelves,1.39f,0},{shelves,GH_HEIGHT,1.26f,-.018f}},4};
    if(section==2 && header>0 && header<GH_HEIGHT)
        return (loft_layout){{{0,header,1.51f,.025f},{header,GH_HEIGHT,1.36f,0}},2};
    return (loft_layout){{{0,GH_HEIGHT,GH_AWAY,0}},1};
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
        if(layout->count==4 && i==0 && *u*GH_WIDTH>=WINDOW_LEFT)continue;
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
        ptr->press=ptr->hit && fresh && old.hit && old.armed && ptr->down && !old.down;
    }
    if(!h->hand[h->primary].hit)h->primary^=1;
    if(h->hand[0].press!=h->hand[1].press)h->primary=h->hand[1].press?1:0;
    else if(h->hand[0].press)h->hand[0].press=h->hand[1].press=false;
}

static inline uint32_t loft_mix(uint32_t a,uint32_t b,unsigned k)
{
    const uint32_t mask=0x00ff00ff;
    return (((((a&mask)*(256-k)+(b&mask)*k)>>8)&mask) |
            (((((a>>8)&mask)*(256-k)+((b>>8)&mask)*k))&0xff00ff00));
}
static inline uint32_t loft_ui(const uint32_t *pixels,loft_plane plane,float x,float y,uint32_t bg)
{
    x=gp_clip(x-.5f,0,GH_WIDTH-1);y=gp_clip(y-.5f,plane.top,plane.bottom-1);
    int i=(int)x,j=(int)y;
    const uint32_t *a=pixels+j*GH_WIDTH+i;
    const uint32_t *b=j+1<plane.bottom?a+GH_WIDTH:a;
    int right=i+1<GH_WIDTH;
    unsigned dx=(unsigned)((x-i)*256),dy=(unsigned)((y-j)*256);
    uint32_t c=loft_mix(loft_mix(a[0],a[right],dx),loft_mix(b[0],b[right],dx),dy);
    // Embedded React's software framebuffer is premultiplied ARGB. Scanout is ABGR.
    unsigned alpha=c>>24;
    if(!alpha)return bg;
    uint32_t rgb=((c&255)<<16)|(c&0xff00)|((c>>16)&255);
    return 0xff000000u|(rgb+loft_mix(bg&0xffffff,0,alpha+(alpha>>7)));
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
        k=d*WINDOW_SIZE/(2.02f*GH_WIDTH);
        u0=(WINDOW_LEFT+WINDOW_SIZE*.5f+eye.x*WINDOW_SIZE/2.02f)/GH_WIDTH;
        v0=(p.top+WINDOW_SIZE*.5f-(eye.y-.71f)*WINDOW_SIZE/2.02f)/GH_HEIGHT;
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
        uint32_t *row=v->pixels+y*v->pitch;
        int stop=(int)ceilf(gw_stored(v,0,hi));
        for(int x=(int)gw_stored(v,0,lo);x<stop;x++){
            float r=gw_rect(v,0,x),denom=w+dw*r;
            if(denom<=.0001f)continue;
            float a=(u+du*r)*GH_WIDTH/denom,t=(b+dv*r)*GH_HEIGHT/denom;
            if(a>=left && a<right && t>=p.top && t<p.bottom)row[x]=loft_ui(pixels,p,a,t,row[x]);
        }
    }
}

static inline void loft_dot(const gw_view *v,int x,int y,int r,uint32_t colour)
{
    for(int j=-r;j<=r;j++)if(y+j>=v->from && y+j<v->to)
        for(int i=-r;i<=r;i++)if(i*i+j*j<=r*r && x+i>=0 && x+i<v->width)
            v->pixels[(y+j)*v->pitch+x+i]=colour;
}
static inline void loft_draw(const gw_view *v,const loft_map *map,const loft_layout *layout,
                             const gh_home *h,const uint32_t *pixels)
{
    loft_background(v,map);
    const bool home=layout->count==4;
    if(home){
        int top=layout->plane[0].top+4;
        loft_plane portal={top,top+WINDOW_SIZE,4.495f,0};
        loft_draw_panel(v,portal,pixels,WINDOW_LEFT,WINDOW_LEFT+WINDOW_SIZE,true);
    }
    for(int i=0;i<layout->count;i++)
        loft_draw_panel(v,layout->plane[i],pixels,0,home && i==0?WINDOW_LEFT:GH_WIDTH,false);
    for(int i=0;i<2;i++){
        const gh_pointer *ptr=h->hand+i;
        if(!ptr->tracked)continue;
        uint32_t ink=i?0xffffe580:0xffffa3b6;
        gw_pos tip=gw_eye(v,ptr->end),start=gw_eye(v,ptr->ray.o);
        if(tip.z>=-.05f)continue;
        gw_xy end=gw_pixel(v,tip);
        if(start.z>-.05f)start=gw_plus(start,gw_scale(gw_minus(tip,start),(-.05f-start.z)/(tip.z-start.z)));
        gw_xy a=gw_linear_pixel(v,start),b=gw_linear_pixel(v,tip);
        float len=fmaxf(fabsf(b.x-a.x),fabsf(b.y-a.y));
        int steps=(int)fminf(len,2*v->width);
        for(int j=0;j<steps;j++){
            float t=(float)j/steps;
            int x=gr_round(gw_stored(v,0,a.x+t*(b.x-a.x)));
            int y=gr_round(gw_stored(v,1,a.y+t*(b.y-a.y)));
            if(y>=v->from && y<v->to && x>=0 && x<v->width){
                uint32_t *dst=v->pixels+y*v->pitch+x;
                *dst=loft_mix(*dst,ink,ptr->hit?162:65);
            }
        }
        if(!ptr->hit)continue;
        int x=gr_round(end.x),y=gr_round(end.y);
        loft_dot(v,x,y,i==h->primary?9:7,0xff211206);
        loft_dot(v,x,y,i==h->primary?7:5,ptr->down?0xff67c5ff:ink);
        loft_dot(v,x,y,3,0xff22172c);
    }
}
