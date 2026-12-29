#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

/* Eye space, before lens correction. Each axis is continuous at the
 * boundaries. A full-size central interval and two half-rate intervals
 * share an eye texture. Use the same edges for rasterization and lookup.
 * The logical eye size, visible field, and reprojection pose never change. */
enum { VR_DENSITY_OFF, VR_DENSITY_GAZE, VR_DENSITY_FIXED };
typedef struct {
    int size, lo, hi;
} vr_density_axis;
typedef struct {
    vr_density_axis x, y;
} vr_density_eye;
typedef struct {
    int x, y, w, h;                 /* viewport can extend outside the tile */
    int left, top, right, bottom;   /* exclusive scissor */
} vr_density_tile;

/* The eye sample and process clocks need not share an epoch. Accept a
 * repeated sample briefly but never continue staring at a stale region. */
typedef struct { uint64_t stamp, changed; } vr_density_clock;
static inline int vr_density_fresh(vr_density_clock *clock, uint64_t stamp, uint64_t now)
{
    if (!stamp) return 0;
    if (stamp != clock->stamp) {
        clock->stamp=stamp;
        clock->changed=now;
    }
    return now>=clock->changed && now-clock->changed<50000;
}

/* Project the combined eye-space ray independently through each actual
 * asymmetric eye frustum. Quaternion order is xyzw. Screen zoom changes
 * the movie mesh only. Neither zoom nor recenter belongs in this mapping. */
static inline int vr_density_project(const float ray[3], const float eye_to_head[4],
                                     const float t[4], float uv[2])
{
    const float x=eye_to_head[0], y=eye_to_head[1], z=eye_to_head[2], w=eye_to_head[3];
    const float n=x*x+y*y+z*z+w*w;
    if (!(n>.99f && n<1.01f)) return 0;
    for (int i=0;i<4;i++) if (!(t[i]>0.f && isfinite(t[i]))) return 0;
    const float a=ray[0], b=ray[1], c=ray[2];
    const float dx=(1-2*(y*y+z*z))*a+2*(x*y+z*w)*b+2*(x*z-y*w)*c;
    const float dy=2*(x*y-z*w)*a+(1-2*(x*x+z*z))*b+2*(y*z+x*w)*c;
    const float dz=2*(x*z+y*w)*a+2*(y*z-x*w)*b+(1-2*(x*x+y*y))*c;
    if (!(dz<-.05f)) return 0;
    uv[0]=(t[0]-dx/dz)/(t[0]+t[1]);
    uv[1]=(t[2]+dy/dz)/(t[2]+t[3]);
    return uv[0]>=0.f && uv[0]<=1.f && uv[1]>=0.f && uv[1]<=1.f;
}

static inline vr_density_axis vr_density_band(int size, float centre)
{
    /* Quantize to even pixel edges so both neighbouring viewports
     * meet on an integer sample boundary. Allow room for gaze error. */
    const int span=2*((size+2)/5);
    // Centre is the midpoint of the dense interval. Subtracting a full
    // span here put the low-resolution boundary at the viewer's gaze.
    int start=2*(int)floorf((centre*size-span*.5f)*.5f+.5f);
    if (start<0) start=0;
    if (start>size-span) start=size-span;
    vr_density_axis band={size,start,start+span};
    return band;
}

static inline int vr_density_plan(int w, int h, const float uv[2], vr_density_eye *out)
{
    if (w<1024 || w>4096 || h<1024 || h>4096 || ((w|h)&1) ||
        !(uv[0]>=0 && uv[0]<=1 && uv[1]>=0 && uv[1]<=1)) return 0;
    out->x=vr_density_band(w,uv[0]);
    out->y=vr_density_band(h,uv[1]);
    return 1;
}

static inline int vr_density_used(vr_density_axis a)
{
    return (a.size+a.hi-a.lo)/2;
}

/* Maps a logical eye pixel centre to a normalized coordinate of the
 * stored texture. Clamp to valid texels at the eye seam and outer edge. */
static inline void vr_density_table(float *lut, vr_density_axis a)
{
    const float scale=1.f/a.size;
    /* Anchor the full-detail viewport at its original pixel coordinates.
     * Pull the two outer bands inward. This avoids translating the focus
     * raster and keeps its pixel centres identical to ordinary rendering. */
    for (int i=0;i<a.lo;i++) lut[i]=(.5f*(i+a.lo)+.25f)*scale;
    for (int i=a.lo;i<a.hi;i++) lut[i]=(i+.5f)*scale;
    for (int i=a.hi;i<a.size;i++) lut[i]=(.5f*(i+a.hi)+.25f)*scale;
    lut[0]=(.5f*a.lo+.5f)*scale;
    lut[a.size-1]=(.5f*(a.size+a.hi)-.5f)*scale;
}

static inline void vr_density_interval(vr_density_axis a, int part, int offset,
                                        int *origin, int *length, int *lo, int *hi)
{
    *origin=offset+(part==0 ? a.lo/2 : part==1 ? 0 : a.hi/2);
    *length=part==1 ? a.size : a.size/2;
    *lo=offset+(part==0 ? a.lo/2 : part==1 ? a.lo : a.hi);
    *hi=offset+(part==0 ? a.lo : part==1 ? a.hi : (a.size+a.hi)/2);
}

static inline int vr_density_tiles(const vr_density_eye *eye, int offset, vr_density_tile out[9])
{
    int n=0;
    for (int j=0;j<3;j++) for (int i=0;i<3;i++) {
        vr_density_tile *r=out+n;
        vr_density_interval(eye->x,i,offset,&r->x,&r->w,&r->left,&r->right);
        vr_density_interval(eye->y,j,0,&r->y,&r->h,&r->top,&r->bottom);
        n+=r->right>r->left && r->bottom>r->top;
    }
    return n;
}
