/* TGOVR's compositor, run on the GPU for each frame the game hands over (agent/compose.c): the
 * frame's layers into an eye picture of our own that Hmd2 then puts on the panel.
 *
 * The eye picture covers PS VR2's own field of view (a little more: reprojection must not run off
 * its edge) and spends its pixels the way PS VR2's lens does: evenly over angle and a little more
 * in the middle (core/warp.h, the same warp PS5XR uses). Hmd2 undoes it with the per-eye 1D tables
 * registered with the buffers (its "Fsr1dLut"). Per output pixel the column's and row's position
 * across the view come from two small tables (colu, rowv) made on the CPU from the same formula,
 * so the picture and Hmd2's tables agree exactly.
 *
 * Each layer is read where the pixel's view tangent falls in it (u = tan * scale + offset, the PS
 * VR reprojection's mapping). A PS4 game draws 9-13 pixels a degree in the middle of the view and
 * the panel shows 22, so the game's picture is upscaled here, once; Hmd2's own bilinear step then
 * has nearly nothing left to stretch. filter 2 (the default): Lanczos-3 over 6x6 texels, kept
 * inside the four nearest texels' range (no ringing). filter 1: AMD FidelityFX Super Resolution
 * 1's edge-adaptive upscaler (EASU). filter 0: one bilinear sample (the old compositor's way).
 * Chosen by measurement (tests/ps4/test_compose.c, research/06 section 5a): against the ideal panel
 * picture of four 4K game pictures, Lanczos-3 deringed gave 30.57 dB / SSIM 0.918 for a Beat Saber
 * size eye at 1.3x, EASU 30.31 / 0.915, Catmull-Rom 30.19, one bilinear sample 29.21, and Hmd2
 * reading the game's texture itself (the old way) 29.42 / 0.901. filter 3: Catmull-Rom, for a player who picks it.
 *
 * Built for the PS4's GPU (gfx701) by tools/gcn_cc.py into agent/compose_gcn.h; on the host,
 * tests/ps4/test_compose.c runs the same code.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * EASU is a port of FsrEasuF from AMD FidelityFX Super Resolution 1.0 (ffx_fsr1.h):
 * Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved. Permission is hereby
 * granted, free of charge, to any person obtaining a copy of this software and associated
 * documentation files (the "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do
 * so, subject to the following conditions: The above copyright notice and this permission notice
 * shall be included in all copies or substantial portions of the Software. THE SOFTWARE IS
 * PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
 * THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO
 * EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
 * WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH
 * THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int4 __attribute__((ext_vector_type(4)));
typedef int int8 __attribute__((ext_vector_type(8)));

/* One layer (agent/compose.c struct cc_layer: the same 128 bytes) */
struct ck_layer {
  int8 t;               /* 0: T#, sRGB read as UNORM (the encoded values) */
  int4 s;               /* 32: S#: bilinear, clamped */
  float sx, ox, sy, oy; /* 48: u = tan x * sx + ox, v = tan y * sy + oy */
  float amul, aadd;     /* 64: alpha = a * amul + aadd */
  float cellx, celly;   /* 72: shown only where |tan x|, |tan y| are inside (a near picture's cell) */
  float rmul, radd;     /* 80: a round edge: alpha times clamp(|tan| * rmul + radd) */
  float tw, th;         /* 88: the texture's size, texels */
  float x0, y0, x1, y1; /* 96: the texels this eye may read (its half of a shared texture) */
  int filter;           /* 112: 3 Catmull-Rom, 2 Lanczos-3, 1 EASU, 0 one bilinear sample */
  int filter0;          /* 116: the same, left of ck.split (the compare view) */
  int pad[2];
};

/* One eye's dispatch (agent/compose.c struct cc: 224 bytes, then the layers) */
struct ck {
  int8 out;                 /* 0: the eye picture written (2_10_10_10 or 16_16_16_16 float) */
  int8 colu;                /* 32: 1D 32-bit float: column -> position across the view, 0..1 */
  int8 rowv;                /* 64: 1D 32-bit float: row -> position down the view, 0..1 */
  int w, h, nlayers;        /* 96 */
  float grid;               /* 108: a grid every this many degrees (checks; 0 = none) */
  float tx0, tdx, ty0, tdy; /* 112: tan x = tx0 + u * tdx, tan y = ty0 + v * tdy (y down) */
  float minc[3];            /* 128: the game's minimum colour (SetOutputMinColor) */
  float split;              /* 140: the compare view: pixels left of this column as without the player's settings */
  float contrast, inv_gamma, lift, black; /* 144: the colour controls (core/look.h, on display values) */
  float gain[3], saturation; /* 160 */
  int look;                 /* 176: 1 when one of them is set */
  int menu;                 /* 180: 1 while the menu is open */
  int pad1[2];
  float area[4];            /* 192: the cone the upscaler is kept to (look.h look_area, agent/gaze.c); n = 0: everywhere */
  float blind[2];           /* 208: the blinders (core/comfort.h): dark past this view tangent, times this; 0: none */
  float pad2[2];
  struct ck_layer layer[4]; /* 224 (a layer begins on 32 bytes, as its T# does) */
  int8 panel;               /* 736: the settings menu in the headset (agent/menu.c), RGBA8, alpha not multiplied in */
  int4 panels;              /* 768: its S# */
  float prow[3][4];         /* 784: view tangent -> its u, v (core/vrmenu.h vrm_rows) */
};
/* the agent writes these by its own struct: the two must agree */
_Static_assert(sizeof(struct ck_layer) == 128, "a layer");
_Static_assert(__builtin_offsetof(struct ck, area) == 192 && __builtin_offsetof(struct ck, layer) == 224 &&
               __builtin_offsetof(struct ck, panel) == 736 && __builtin_offsetof(struct ck, prow) == 784, "agent/compose.c struct cc");

#ifdef __AMDGPU__
#define K __attribute__((address_space(4))) const struct ck
#define KL __attribute__((address_space(4))) const struct ck_layer
float4 img_load(int dmask, int x, int y, int8 t, int te, int cp) __asm("llvm.amdgcn.image.load.2d.v4f32.i32");
float img_load1(int dmask, int x, int8 t, int te, int cp) __asm("llvm.amdgcn.image.load.1d.f32.i32");
float4 img_sample(int dmask, float u, float v, int8 t, int4 s, _Bool unorm, int te, int cp)
    __asm("llvm.amdgcn.image.sample.lz.2d.v4f32.f32");
void img_store(float4 c, int dmask, int x, int y, int8 t, int te, int cp) __asm("llvm.amdgcn.image.store.2d.v4f32.i32");
#define LOAD(t, x, y) img_load(15, (x), (y), (t), 0, 0)
#define LOAD1(t, x) img_load1(1, (x), (t), 0, 0)
#define SAMPLE(t, s, u, v) img_sample(15, (u), (v), (t), (s), 0, 0, 0)
#define STORE(c, t, x, y) img_store((c), 15, (x), (y), (t), 0, 0)
#define SQRT(x) __builtin_sqrtf(x)
#define FLOOR(x) __builtin_floorf(x)
#define SIN(x) __builtin_sinf(x)
#define COS(x) __builtin_cosf(x)
#else
#define K const struct ck
#define KL const struct ck_layer
float4 LOAD_host(int8 t, int x, int y);
float LOAD1_host(int8 t, int x);
float4 SAMPLE_host(int8 t, int4 s, float u, float v);
void STORE_host(float4 c, int8 t, int x, int y);
#define LOAD(t, x, y) LOAD_host((t), (x), (y))
#define LOAD1(t, x) LOAD1_host((t), (x))
#define SAMPLE(t, s, u, v) SAMPLE_host((t), (s), (u), (v))
#define STORE(c, t, x, y) STORE_host((c), (t), (x), (y))
float sqrtf(float);
float floorf(float);
float sinf(float);
float cosf(float);
#define SQRT(x) sqrtf(x)
#define FLOOR(x) floorf(x)
#define SIN(x) sinf(x)
#define COS(x) cosf(x)
#endif

static inline float mn(float a, float b) { return a < b ? a : b; }
static inline float mx(float a, float b) { return a > b ? a : b; }
static inline float ab(float a) { return a < 0 ? -a : a; }
static inline float sat(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

#define LOOK_FN static inline __attribute__((always_inline)) float
#ifndef __AMDGPU__
float powf(float, float);
#define LOOK_POW powf
#define LOOK_FLOOR FLOOR
#define LOOK_SQRT SQRT
#endif
#include "../../core/look.h"

/* EASU's per-quadrant direction and edge length (FsrEasuSetF): a, b c d, e around c, w its
 * bilinear weight */
static inline void easu_set(float *dx, float *dy, float *len, float w, float la, float lb, float lc,
                            float ld, float le) {
  float dc = ld - lc, cb = lc - lb;
  float lenx = mx(ab(dc), ab(cb));
  lenx = 1.0f / mx(lenx, 1.0e-8f);
  float dirx = ld - lb;
  *dx += dirx * w;
  lenx = sat(ab(dirx) * lenx);
  lenx *= lenx;
  *len += lenx * w;
  float ec = le - lc, ca = lc - la;
  float leny = mx(ab(ec), ab(ca));
  leny = 1.0f / mx(leny, 1.0e-8f);
  float diry = le - la;
  *dy += diry * w;
  leny = sat(ab(diry) * leny);
  leny *= leny;
  *len += leny * w;
}

/* one tap (FsrEasuTapF): offset (ox, oy) from the sample position, in texels */
static inline void easu_tap(float4 *ac, float *aw, float ox, float oy, float dx, float dy, float lx,
                            float ly, float lob, float clp, float4 c) {
  float vx = ox * dx + oy * dy, vy = ox * -dy + oy * dx;
  vx *= lx, vy *= ly;
  float d2 = mn(vx * vx + vy * vy, clp);
  /* Lanczos-2 approximated: (25/16 (2/5 x^2 - 1)^2 - (25/16 - 1)) (lob x^2 - 1)^2 */
  float wb = 0.4f * d2 - 1.0f, wa = lob * d2 - 1.0f;
  wb *= wb, wa *= wa;
  wb = 1.5625f * wb - 0.5625f;
  float w = wb * wa;
  *ac += c * w;
  *aw += w;
}

static inline float easu_luma(float4 c) { return c.y + 0.5f * (c.x + c.z); }

/* EASU at (pu, pv), 0..1 across the texture (texel x's centre at (x + 0.5) / tw): the colour from
 * the 12 texels around it, weighted by a Lanczos-2-like kernel turned along the local edge and
 * stretched across it, kept inside the four nearest texels' range */
static inline __attribute__((always_inline)) float4 easu(KL *l, float pu, float pv) {
  float ppx = pu * l->tw - 0.5f, ppy = pv * l->th - 0.5f;
  float fpx = FLOOR(ppx), fpy = FLOOR(ppy);
  ppx -= fpx, ppy -= fpy;
  int ix = (int)fpx, iy = (int)fpy;
  int xa = (int)l->x0, ya = (int)l->y0, xb = (int)l->x1 - 1, yb = (int)l->y1 - 1;
  int xm = clampi(ix - 1, xa, xb), x0 = clampi(ix, xa, xb), x1 = clampi(ix + 1, xa, xb),
      x2 = clampi(ix + 2, xa, xb);
  int ym = clampi(iy - 1, ya, yb), y0 = clampi(iy, ya, yb), y1 = clampi(iy + 1, ya, yb),
      y2 = clampi(iy + 2, ya, yb);
  /*    b c
   *  e f g h
   *  i j k l
   *    n o   */
  float4 b = LOAD(l->t, x0, ym), c = LOAD(l->t, x1, ym);
  float4 e = LOAD(l->t, xm, y0), f = LOAD(l->t, x0, y0), g = LOAD(l->t, x1, y0), h = LOAD(l->t, x2, y0);
  float4 i = LOAD(l->t, xm, y1), j = LOAD(l->t, x0, y1), k = LOAD(l->t, x1, y1), m = LOAD(l->t, x2, y1);
  float4 n = LOAD(l->t, x0, y2), o = LOAD(l->t, x1, y2);
  float bl = easu_luma(b), cl = easu_luma(c), el = easu_luma(e), fl = easu_luma(f), gl = easu_luma(g),
        hl = easu_luma(h), il = easu_luma(i), jl = easu_luma(j), kl = easu_luma(k), ml = easu_luma(m),
        nl = easu_luma(n), ol = easu_luma(o);
  float dx = 0, dy = 0, len = 0;
  easu_set(&dx, &dy, &len, (1 - ppx) * (1 - ppy), bl, el, fl, gl, jl);
  easu_set(&dx, &dy, &len, ppx * (1 - ppy), cl, fl, gl, hl, kl);
  easu_set(&dx, &dy, &len, (1 - ppx) * ppy, fl, il, jl, kl, nl);
  easu_set(&dx, &dy, &len, ppx * ppy, gl, jl, kl, ml, ol);
  float dr = dx * dx + dy * dy;
  int zro = dr < 1.0f / 32768.0f;
  dr = zro ? 1.0f : 1.0f / SQRT(dr);
  dx = zro ? 1.0f : dx;
  dx *= dr, dy *= dr;
  len *= 0.5f;
  len *= len;
  float stretch = (dx * dx + dy * dy) / mx(ab(dx), ab(dy));
  float lx = 1.0f + (stretch - 1.0f) * len, ly = 1.0f - 0.5f * len;
  float lob = 0.5f + (0.25f - 0.04f - 0.5f) * len;
  float clp = 1.0f / lob;
  float4 ac = 0;
  float aw = 0;
  easu_tap(&ac, &aw, 0 - ppx, -1 - ppy, dx, dy, lx, ly, lob, clp, b);
  easu_tap(&ac, &aw, 1 - ppx, -1 - ppy, dx, dy, lx, ly, lob, clp, c);
  easu_tap(&ac, &aw, -1 - ppx, 1 - ppy, dx, dy, lx, ly, lob, clp, i);
  easu_tap(&ac, &aw, 0 - ppx, 1 - ppy, dx, dy, lx, ly, lob, clp, j);
  easu_tap(&ac, &aw, 0 - ppx, 0 - ppy, dx, dy, lx, ly, lob, clp, f);
  easu_tap(&ac, &aw, -1 - ppx, 0 - ppy, dx, dy, lx, ly, lob, clp, e);
  easu_tap(&ac, &aw, 1 - ppx, 1 - ppy, dx, dy, lx, ly, lob, clp, k);
  easu_tap(&ac, &aw, 2 - ppx, 1 - ppy, dx, dy, lx, ly, lob, clp, m);
  easu_tap(&ac, &aw, 2 - ppx, 0 - ppy, dx, dy, lx, ly, lob, clp, h);
  easu_tap(&ac, &aw, 1 - ppx, 0 - ppy, dx, dy, lx, ly, lob, clp, g);
  easu_tap(&ac, &aw, 1 - ppx, 2 - ppy, dx, dy, lx, ly, lob, clp, o);
  easu_tap(&ac, &aw, 0 - ppx, 2 - ppy, dx, dy, lx, ly, lob, clp, n);
  float4 r = ac * (1.0f / aw);
  /* dering: inside the four nearest texels' range */
  float4 lo = f, hi = f;
  lo.x = mn(mn(lo.x, g.x), mn(j.x, k.x)), hi.x = mx(mx(hi.x, g.x), mx(j.x, k.x));
  lo.y = mn(mn(lo.y, g.y), mn(j.y, k.y)), hi.y = mx(mx(hi.y, g.y), mx(j.y, k.y));
  lo.z = mn(mn(lo.z, g.z), mn(j.z, k.z)), hi.z = mx(mx(hi.z, g.z), mx(j.z, k.z));
  r.x = mn(hi.x, mx(lo.x, r.x)), r.y = mn(hi.y, mx(lo.y, r.y)), r.z = mn(hi.z, mx(lo.z, r.z));
  return r;
}

/* Lanczos-3's weights for the 6 texels at distance f + 2, f + 1, f, f - 1, f - 2, f - 3 from the
 * sample (f its fraction past texel 0): 3 sin(pi d) sin(pi d / 3) / (pi d)^2. sin(pi d) alternates
 * in sign from texel to texel; sin(pi d / 3) comes from one sine and cosine by the angle sum. */
static inline void lanczos3(float f, float w[6]) {
  const float pi = 3.14159265f, s60 = 0.86602540f;
  float sp = SIN(pi * f), a = pi * f / 3.0f, sa = SIN(a), ca = COS(a);
  /* sin(pi (f + k) / 3) for k = 2, 1, 0, -1, -2, -3 */
  float s3[6] = {sa * -0.5f + ca * s60, sa * 0.5f + ca * s60, sa, sa * 0.5f - ca * s60, sa * -0.5f - ca * s60, -sa};
  for (int i = 0; i < 6; i++) {
    float d = f + (float)(2 - i);
    float sgn = (i & 1) ? -1.0f : 1.0f; /* sin(pi (f + k)) = (-1)^k sin(pi f) */
    float d2 = d * d;
    w[i] = d2 < 1.0e-8f ? 1.0f : 3.0f * sgn * sp * s3[i] / (pi * pi * d2);
  }
}

/* Lanczos-3 at (pu, pv), 0..1 across the texture, over the 6x6 texels around it (kept inside the
 * texels this eye may read), then kept inside the four nearest texels' range */
static inline __attribute__((always_inline)) float4 lanczos(KL *l, float pu, float pv) {
  float ppx = pu * l->tw - 0.5f, ppy = pv * l->th - 0.5f;
  float fpx = FLOOR(ppx), fpy = FLOOR(ppy);
  float wx[6], wy[6];
  lanczos3(ppx - fpx, wx);
  lanczos3(ppy - fpy, wy);
  int ix = (int)fpx, iy = (int)fpy;
  int xa = (int)l->x0, ya = (int)l->y0, xb = (int)l->x1 - 1, yb = (int)l->y1 - 1;
  int xs[6], ys[6];
  for (int i = 0; i < 6; i++)
    xs[i] = clampi(ix - 2 + i, xa, xb), ys[i] = clampi(iy - 2 + i, ya, yb);
  float4 acc = 0, lo = 0, hi = 0;
  float ws = 0;
  for (int j = 0; j < 6; j++) {
    float4 row = 0;
    float rs = 0;
    for (int i = 0; i < 6; i++) {
      float4 c = LOAD(l->t, xs[i], ys[j]);
      row += c * wx[i], rs += wx[i];
      if ((i == 2 || i == 3) && (j == 2 || j == 3)) {
        if (i == 2 && j == 2)
          lo = c, hi = c;
        lo.x = mn(lo.x, c.x), lo.y = mn(lo.y, c.y), lo.z = mn(lo.z, c.z);
        hi.x = mx(hi.x, c.x), hi.y = mx(hi.y, c.y), hi.z = mx(hi.z, c.z);
      }
    }
    acc += row * wy[j], ws += rs * wy[j];
  }
  float4 r = acc * (1.0f / ws);
  r.x = mn(hi.x, mx(lo.x, r.x)), r.y = mn(hi.y, mx(lo.y, r.y)), r.z = mn(hi.z, mx(lo.z, r.z));
  return r;
}

/* Catmull-Rom over 4x4 texels in five bilinear samples (the corners' small weights left out), inside the texels
 * this eye may read; the same as PS5XR's (layer.comp up_catmull) */
static inline __attribute__((always_inline)) float4 catmull(KL *l, float pu, float pv) {
  float at[2] = {pu * l->tw, pv * l->th}, size[2] = {l->tw, l->th};
  float lo[2] = {l->x0 + 0.5f, l->y0 + 0.5f}, hi[2] = {l->x1 - 0.5f, l->y1 - 0.5f};
  float w0[2], w3[2], w12[2], t0[2], t12[2], t3[2];
  for (int a = 0; a < 2; a++) {
    float base = FLOOR(at[a] - 0.5f) + 0.5f, f = at[a] - base;
    float w1 = 1.0f + f * f * (-2.5f + 1.5f * f), w2 = f * (0.5f + f * (2.0f - 1.5f * f));
    w0[a] = f * (-0.5f + f * (1.0f - 0.5f * f)), w3[a] = f * f * (-0.5f + 0.5f * f), w12[a] = w1 + w2;
    t0[a] = mn(mx(base - 1.0f, lo[a]), hi[a]) / size[a];
    t12[a] = mn(mx(base + w2 / w12[a], lo[a]), hi[a]) / size[a];
    t3[a] = mn(mx(base + 2.0f, lo[a]), hi[a]) / size[a];
  }
  float4 c = SAMPLE(l->t, l->s, t12[0], t0[1]) * (w12[0] * w0[1]) + SAMPLE(l->t, l->s, t0[0], t12[1]) * (w0[0] * w12[1]) +
             SAMPLE(l->t, l->s, t12[0], t12[1]) * (w12[0] * w12[1]) + SAMPLE(l->t, l->s, t3[0], t12[1]) * (w3[0] * w12[1]) +
             SAMPLE(l->t, l->s, t12[0], t3[1]) * (w12[0] * w3[1]);
  c = c * (1.0f / (w12[0] * (w0[1] + w3[1]) + w12[1] * (w0[0] + w3[0] + w12[0])));
  c.x = mx(c.x, 0), c.y = mx(c.y, 0), c.z = mx(c.z, 0);
  return c;
}

/* the layer's colour where it covers the view tangent (tx, ty), read as `filter` says; with alpha (one bilinear
 * sample) only when asked. share: how much of the filter's reading (the sharp area: 0 past its rim, where one
 * bilinear sample is all that is read). */
static inline __attribute__((always_inline)) float4 layer_colour(KL *l, int filter, float share, float tx, float ty, int alpha) {
  float u = tx * l->sx + l->ox, v = ty * l->sy + l->oy;
  if (!filter || share <= 0)
    return SAMPLE(l->t, l->s, u, v);
  float4 c = filter == 2 ? lanczos(l, u, v) : filter == 1 ? easu(l, u, v) : catmull(l, u, v);
  c.w = 1.0f;
  if (alpha || share < 1) {
    float4 one = SAMPLE(l->t, l->s, u, v);
    c.x = one.x + (c.x - one.x) * share, c.y = one.y + (c.y - one.y) * share, c.z = one.z + (c.z - one.z) * share;
    c.w = one.w;
  }
  return c;
}

static inline void compose_pixel(K *k, int x, int y) {
  if (x >= k->w || y >= k->h)
    return;
  float tx = k->tx0 + LOAD1(k->colu, x) * k->tdx, ty = k->ty0 + LOAD1(k->rowv, y) * k->tdy;
  int plain = (float)x < k->split; /* the compare view's left side */
  /* (both read, then one taken: a choice of address would need a kind of load this shader has no buffer for) */
#define FILTER(l) ((l)->filter0 + !plain * ((l)->filter - (l)->filter0))
  /* the sharp area: where the upscaler is whole (the compare view's left side is without it) */
  float share = k->area[2] != 0 && !plain ? look_area(tx, ty, k->area[0], k->area[1], k->area[2], k->area[3]) : 1.0f;
  float4 c = layer_colour(&k->layer[0], FILTER(&k->layer[0]), share, tx, ty, 0);
  float r = SQRT(tx * tx + ty * ty);
  for (int i = 1; i < 4; i++) {
    if (i >= k->nlayers)
      break;
    KL *l = &k->layer[i];
    float u = tx * l->sx + l->ox, v = ty * l->sy + l->oy;
    if (!(u >= 0 && u <= 1 && v >= 0 && v <= 1 && ab(tx) <= l->cellx && ab(ty) <= l->celly))
      continue; /* outside the layer (or its cell): nothing */
    float4 s = layer_colour(l, FILTER(l), share, tx, ty, 1);
    float a = s.w * l->amul + l->aadd;
    a *= sat(r * l->rmul + l->radd); /* a round layer's edge (a WideNear near picture) */
    c.x += (s.x - c.x) * a, c.y += (s.y - c.y) * a, c.z += (s.z - c.z) * a;
  }
  /* the player's colour controls (the game's page or the menu) */
  if (k->look && !plain) {
    float g[3] = {c.x, c.y, c.z};
    for (int i = 0; i < 3; i++)
      g[i] = look_tone(g[i], k->gain[i], k->contrast, k->inv_gamma, k->lift, k->black);
    float l = look_luma(g[0], g[1], g[2]);
    c.x = look_sat(g[0], l, k->saturation), c.y = look_sat(g[1], l, k->saturation), c.z = look_sat(g[2], l, k->saturation);
  }
  /* the blinders: the view's edges dark while the player is moved or turned */
  if (k->blind[1] > 0) {
    float keep = sat(1.0f - (r - k->blind[0]) * k->blind[1]);
    keep = keep * keep * (3.0f - 2.0f * keep);
    c.x *= keep, c.y *= keep, c.z *= keep;
  }
  /* the settings menu: over everything, in its own colours */
  if (k->menu) {
    float w = k->prow[2][0] * tx + k->prow[2][1] * ty + k->prow[2][2];
    float u = k->prow[0][0] * tx + k->prow[0][1] * ty + k->prow[0][2], v = k->prow[1][0] * tx + k->prow[1][1] * ty + k->prow[1][2];
    if (w > 0 && u >= 0 && u <= w && v >= 0 && v <= w) {
      float4 s = SAMPLE(k->panel, k->panels, u / w, v / w);
      c.x += (s.x - c.x) * s.w, c.y += (s.y - c.y) * s.w, c.z += (s.z - c.z) * s.w;
    }
  }
  /* a check grid: lines every k->grid degrees of the view, one stored pixel wide (atan to 1e-5) */
  if (k->grid > 0) {
    /* one stored pixel's width in tangent here, from the column and row tables */
    int xn = x + 1 < k->w ? x + 1 : x - 1, yn = y + 1 < k->h ? y + 1 : y - 1;
    float da = ab(LOAD1(k->colu, xn) - LOAD1(k->colu, x)) * ab(k->tdx);
    float db = ab(LOAD1(k->rowv, yn) - LOAD1(k->rowv, y)) * ab(k->tdy);
    float g[2] = {tx, ty}, wid[2] = {da, db};
    for (int a = 0; a < 2; a++) {
      float x = ab(g[a]), t = x > 1 ? 1 / x : x, t2 = t * t;
      float at = t * (0.9998660f + t2 * (-0.3302995f + t2 * (0.1801410f + t2 * (-0.0851330f + t2 * 0.0208351f))));
      at = x > 1 ? 1.5707963f - at : at;
      float deg = at * 57.2957795f, rem = deg - FLOOR(deg / k->grid + 0.5f) * k->grid;
      /* half a pixel in degrees here: d(atan)/d(tan) = 1 / (1 + tan^2) */
      if (ab(rem) < 0.5f * wid[a] / (1 + x * x) * 57.2957795f)
        c.x = 1, c.y = 1, c.z = 0;
    }
  }
  /* PS VR's pass ended with a max against the game's minimum colour (OLED near-black smear) */
  c.x = mx(c.x, k->minc[0]), c.y = mx(c.y, k->minc[1]), c.z = mx(c.z, k->minc[2]);
  c.w = 1.0f;
  STORE(c, k->out, x, y);
}

#ifdef __AMDGPU__
/* the entry point (tools/gcn_cc.py makes it an amdgpu_cs function; 8x8 groups) */
__attribute__((always_inline)) void compose_main(K *k, int gx, int gy, int tx, int ty) {
  compose_pixel(k, gx * 8 + tx, gy * 8 + ty);
}
#else
void compose_host(K *k, int x, int y) { compose_pixel(k, x, y); }
#endif
