/* A made picture on the PS4's GPU: one between two finished eye pictures of a PS VR game (or a little ahead of the newer
 * one), from the pictures alone (agent/made.c). The same passes, numbers and names as PS5XR's shaders/made.comp, which
 * says how it works; here an eye, a level and a pass at a time on linear or tiled 2D textures of our own.
 *
 * Built for gfx701 once for each PASS by tools/gcn_cc.py into agent/made_gcn.h; on the host, tests/ps4/test_made.c runs
 * the same code.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
typedef float float2 __attribute__((ext_vector_type(2)));
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int4 __attribute__((ext_vector_type(4)));
typedef int int8 __attribute__((ext_vector_type(8)));

enum { HALF, TURN, SHRINK, MATCH, CALM, PICK, DRAW, PASSES };
#define GRID 33
#define CELL 4

/* One dispatch (agent/made.c struct mc: the same 320 bytes) */
struct mk {
  int8 a, b;        /* 0: the pictures read, the older's and the newer's */
  int8 c, d;        /* 64: the motions (and the calm ones, the coarser level's) */
  int8 turn;        /* 128: GRID x GRID points, 32_32 float: pixels to add */
  int8 out;         /* 160: the picture written */
  int8 found;       /* 192: 4 x 1, 32-bit integers: cells, lost, seen, wrong */
  int4 s;           /* 224: bilinear, clamped to the edge */
  float ra[2];      /* 240: 1 / the size of a (b is as large) */
  float rd[2];      /* 248: 1 / the size of d or c where it is sampled */
  int w, h;         /* 256: the picture written */
  int cw, ch;       /* 264: c's size, cells */
  int dw, dh;       /* 272: d's size, cells */
  int ew, eh;       /* 280: an eye picture's size */
  int level, top;   /* 288: 1 = the finest; top: the coarsest one */
  int turned;       /* 296: the head turned: turn counts */
  float t, m;       /* 300: the made picture's time, the time the motion is looked for at (0 = the older, 1 = the newer) */
  float smoothly;   /* 308: weight of a motion like the ones around */
  int pad[2];
};
_Static_assert(sizeof(struct mk) == 320, "agent/made.c struct mc");

#ifdef __AMDGPU__
#define K __attribute__((address_space(4))) const struct mk
float4 img_load(int dmask, int x, int y, int8 t, int te, int cp) __asm("llvm.amdgcn.image.load.2d.v4f32.i32");
float4 img_sample(int dmask, float u, float v, int8 t, int4 s, _Bool unorm, int te, int cp)
    __asm("llvm.amdgcn.image.sample.lz.2d.v4f32.f32");
void img_store(float4 c, int dmask, int x, int y, int8 t, int te, int cp) __asm("llvm.amdgcn.image.store.2d.v4f32.i32");
int img_add(int v, int x, int y, int8 t, int te, int cp) __asm("llvm.amdgcn.image.atomic.add.2d.i32.i32");
#define LOAD(t, x, y) img_load(15, (x), (y), (t), 0, 0)
#define SAMPLE(t, s, u, v) img_sample(15, (u), (v), (t), (s), 0, 0, 0)
#define STORE(c, t, x, y) img_store((c), 15, (x), (y), (t), 0, 0)
#define ADD(t, x) img_add(1, (x), 0, (t), 0, 0)
#define SQRT(x) __builtin_sqrtf(x)
#define FLOOR(x) __builtin_floorf(x)
#define EXP(x) __builtin_expf(x)
#else
#define K const struct mk
float4 LOAD_host(int8 t, int x, int y);
float4 SAMPLE_host(int8 t, int4 s, float u, float v);
void STORE_host(float4 c, int8 t, int x, int y);
void ADD_host(int8 t, int x);
#define LOAD(t, x, y) LOAD_host((t), (x), (y))
#define SAMPLE(t, s, u, v) SAMPLE_host((t), (s), (u), (v))
#define STORE(c, t, x, y) STORE_host((c), (t), (x), (y))
#define ADD(t, x) ADD_host((t), (x))
float sqrtf(float);
float floorf(float);
float expf(float);
#define SQRT(x) sqrtf(x)
#define FLOOR(x) floorf(x)
#define EXP(x) expf(x)
#endif

#define FN static inline __attribute__((always_inline))
FN float mn(float a, float b) { return a < b ? a : b; }
FN float mx(float a, float b) { return a > b ? a : b; }
FN float ab(float a) { return a < 0 ? -a : a; }
FN int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
FN float clampf(float v, float lo, float hi) { return mn(mx(v, lo), hi); }
FN float2 f2(float x, float y) { return (float2){x, y}; }
FN float len(float2 v) { return SQRT(v.x * v.x + v.y * v.y); }
FN float smooth(float lo, float hi, float v) { v = clampf((v - lo) / (hi - lo), 0, 1); return v * v * (3 - 2 * v); }
FN float2 lerp2(float2 a, float2 b, float f) { return a + (b - a) * f; }

FN float4 reada(K *k, float2 p) { return SAMPLE(k->a, k->s, p.x * k->ra[0], p.y * k->ra[1]); } /* p in its pixels, centres at .5 */
FN float4 readb(K *k, float2 p) { return SAMPLE(k->b, k->s, p.x * k->ra[0], p.y * k->ra[1]); }
FN float2 turned(K *k, float2 p) { /* a pixel of the newer view -> where the older one shows it */
  if (!k->turned)
    return p;
  float qx = clampf(p.x / (float)k->ew, 0, 1) * (GRID - 1), qy = clampf(p.y / (float)k->eh, 0, 1) * (GRID - 1);
  int ix = clampi((int)qx, 0, GRID - 2), iy = clampi((int)qy, 0, GRID - 2);
  float fx = qx - (float)ix, fy = qy - (float)iy;
  float2 a = lerp2(LOAD(k->turn, ix, iy).xy, LOAD(k->turn, ix + 1, iy).xy, fx);
  float2 b = lerp2(LOAD(k->turn, ix, iy + 1).xy, LOAD(k->turn, ix + 1, iy + 1).xy, fx);
  return p + lerp2(a, b, fy);
}
FN float2 locked(K *k, float2 p) { return turned(k, p) - p; } /* the motion of what hangs at the head: it goes with the turn */
FN int inside(K *k, float2 p) { return p.x >= 0 && p.y >= 0 && p.x <= (float)k->ew && p.y <= (float)k->eh; }

/* -- half size, and the levels below it */
FN void half_size(K *k, int x, int y) {
  float4 c = reada(k, f2((float)(x * 2 + 1), (float)(y * 2 + 1))); /* the middle of four pixels: their mean */
  float l = 0.299f * c.x + 0.587f * c.y + 0.114f * c.z;
  STORE(((float4){l, (c.z - l) * 0.5f + 0.5f, (c.x - l) * 0.5f + 0.5f, 1}), k->out, x, y);
}
FN void turn_half(K *k, int x, int y) {
  float2 q = turned(k, f2((float)(x * 2 + 1), (float)(y * 2 + 1)));
  float4 c = reada(k, q * 0.5f);
  c.w = inside(k, q) ? 1 : 0;
  STORE(c, k->out, x, y);
}
FN float4 small(K *k, float2 p) { /* a level's texel from the one above: luma and colour */
  float4 c = reada(k, p);
  if (k->level == 1)
    c.w = c.y - c.z;
  return c;
}
FN void shrink(K *k, int x, int y) {
  float2 p = f2((float)x * 2 + 1, (float)y * 2 + 1);
  float4 c = small(k, p);
  float l = small(k, p + f2(-2, 0)).x, r = small(k, p + f2(2, 0)).x, u = small(k, p + f2(0, -2)).x, d = small(k, p + f2(0, 2)).x;
  STORE(((float4){c.x, (r - l) * 0.5f, (d - u) * 0.5f, c.w}), k->out, x, y);
}

/* -- the motion of a level's cells */
#define UNFIT_LO 0.03f
#define UNFIT_HI 0.09f
FN float misfit(K *k, float2 c, float2 v) { /* c, v in the level's texels; 16 of the 64 texels */
  float e = 0, m = k->m;
  for (int i = 0; i < 16; i++) {
    float2 d = c + f2((float)((i & 3) * 2 - 3), (float)((i >> 2) * 2 - 3));
    float4 a = reada(k, d - v * m), b = readb(k, d + v * (1 - m));
    e += ab(a.x - b.x) + 0.5f * ab(a.w - b.w);
  }
  return e / 16;
}
FN void match(K *k, int x, int y) {
  if (x >= k->w || y >= k->h)
    return;
  const float scale = (float)(2 << k->level), m = k->m; /* eye picture pixels a texel */
  const float2 c = f2(((float)x + 0.5f) * CELL, ((float)y + 0.5f) * CELL);
  const float still = misfit(k, c, f2(0, 0));
  float2 best = f2(0, 0), about = f2(0, 0);
  float low = still;
  if (k->top) {
    for (int i = 0; i < 81; i++) {
      float2 v = f2((float)(i % 9 - 4), (float)(i / 9 - 4));
      float e = misfit(k, c, v) + k->smoothly * len(v);
      if (e < low)
        low = e, best = v;
    }
  } else {
    /* the nine coarser cells around it, and the head's own */
    const int nx = (int)FLOOR(c.x * 0.5f / CELL), ny = (int)FLOOR(c.y * 0.5f / CELL);
    about = LOAD(k->c, clampi(nx, 0, k->cw - 1), clampi(ny, 0, k->ch - 1)).xy / scale;
    low = still + k->smoothly * len(about);
    for (int i = 0; i < 10; i++) {
      float2 v;
      if (i == 9) {
        if (!k->turned)
          break;
        v = locked(k, c * scale) / scale;
      } else {
        v = LOAD(k->c, clampi(nx + i % 3 - 1, 0, k->cw - 1), clampi(ny + i / 3 - 1, 0, k->ch - 1)).xy / scale;
      }
      float e = misfit(k, c, v) + k->smoothly * len(v - about);
      if (e < low)
        low = e, best = v;
    }
  }
  /* least squares on the whole 8 x 8, its mean difference left out (a light switched on is no motion) */
  float2 v = best;
  for (int it = 0; it < 4; it++) {
    float xx = 0, xy = 0, yy = 0, sr = 0;
    float2 sg = f2(0, 0), gr = f2(0, 0);
    for (int i = 0; i < 64; i++) {
      float2 d = c + f2((float)(i & 7) - 3.5f, (float)(i >> 3) - 3.5f);
      float4 a = reada(k, d - v * m), b = readb(k, d + v * (1 - m));
      float2 s = a.yz * m + b.yz * (1 - m);
      float e = b.x - a.x;
      xx += s.x * s.x, xy += s.x * s.y, yy += s.y * s.y, sg += s, sr += e, gr += s * e;
    }
    gr -= sg * (sr / 64);
    xx -= sg.x * sg.x / 64, xy -= sg.x * sg.y / 64, yy -= sg.y * sg.y / 64;
    const float hold = 0.0008f; /* pulls to the start where the picture says nothing */
    gr += (v - best) * hold;
    xx += hold, yy += hold;
    float2 s = f2(yy * gr.x - xy * gr.y, xx * gr.y - xy * gr.x) / mx(xx * yy - xy * xy, 1e-9f);
    v -= f2(clampf(s.x, -1.5f, 1.5f), clampf(s.y, -1.5f, 1.5f));
    if (s.x * s.x + s.y * s.y < 4e-4f)
      break; /* 0.02 texels */
  }
  if (!(len(v - best) <= 4))
    v = best;
  float e = misfit(k, c, v) + k->smoothly * len(v - about);
  if (e < low)
    low = e, best = v;
  const float fits = misfit(k, c, best);
  STORE(((float4){best.x * scale, best.y * scale, fits, still}), k->out, x, y);
  if (k->level == 1) { /* how the two pictures go together, for the one who decides (a cut: nothing fits) */
    float mean = 0, all = 0;
    for (int i = 0; i < 16; i++) {
      float4 b = readb(k, c + f2((float)((i & 3) * 2 - 3), (float)((i >> 2) * 2 - 3)) + best * (1 - m));
      mean += b.x + 0.5f * b.w;
    }
    mean /= 16;
    for (int i = 0; i < 16; i++) {
      float4 b = readb(k, c + f2((float)((i & 3) * 2 - 3), (float)((i >> 2) * 2 - 3)) + best * (1 - m));
      all += ab(b.x + 0.5f * b.w - mean);
    }
    all /= 16;
    ADD(k->found, 0);
    if (fits > 0.5f * (UNFIT_LO + UNFIT_HI))
      ADD(k->found, 1);
    if (mx(all, fits) > 0.008f) { /* something to see there, in one or the other */
      ADD(k->found, 2);
      if (fits > 0.5f * all)
        ADD(k->found, 3);
    }
  }
}

/* Where nothing fits, the newer picture is carried along by what moves around it: for each cell that motion, from the
 * cells that fit, and how lost it is itself. c: the finest motions, d: the next level's. */
FN void calm_cells(K *k, int x, int y) {
  if (x >= k->w || y >= k->h)
    return;
  float2 v = f2(0, 0);
  float w = 0, lost = 0;
  for (int j = -3; j <= 3; j++)
    for (int i = -3; i <= 3; i++) {
      float4 f = LOAD(k->d, clampi(x / 2 + i, 0, k->dw - 1), clampi(y / 2 + j, 0, k->dh - 1));
      float s = EXP(-0.15f * (float)(i * i + j * j)) / (f.z * f.z + 2e-4f);
      v += f.xy * s, w += s;
    }
  for (int j = -1; j <= 1; j++)
    for (int i = -1; i <= 1; i++)
      lost += smooth(UNFIT_LO, UNFIT_HI, LOAD(k->c, clampi(x + i, 0, k->cw - 1), clampi(y + j, 0, k->ch - 1)).z) *
              (float)((2 - (i < 0 ? -i : i)) * (2 - (j < 0 ? -j : j)));
  STORE(((float4){v.x / w, v.y / w, mn(lost / 8, 1), 0}), k->out, x, y);
}

/* -- every half-size pixel's own. c: the finest motions, d: the calm ones */
FN float unlike1(K *k, float2 p, float2 v) {
  float4 a = reada(k, p - v * k->t), b = readb(k, p + v * (1 - k->t));
  return ab(a.x - b.x) + ab(a.y - b.y) + ab(a.z - b.z);
}
FN float unlike(K *k, float2 p, float2 v) { /* v in eye picture pixels */
  v *= 0.5f;
  return (unlike1(k, p, v) * 2 + unlike1(k, p + f2(-2, 0), v) + unlike1(k, p + f2(2, 0), v) + unlike1(k, p + f2(0, -2), v) +
          unlike1(k, p + f2(0, 2), v)) / 6;
}
FN void pick(K *k, int x, int y) {
  const float2 p = f2((float)x + 0.5f, (float)y + 0.5f);
  const float qx = p.x / (2 * CELL) - 0.5f, qy = p.y / (2 * CELL) - 0.5f;
  const int nx = (int)FLOOR(qx), ny = (int)FLOOR(qy);
  const float fx = qx - (float)nx, fy = qy - (float)ny;
  const int xa = clampi(nx, 0, k->cw - 1), xb = clampi(nx + 1, 0, k->cw - 1), ya = clampi(ny, 0, k->ch - 1), yb = clampi(ny + 1, 0, k->ch - 1);
  const float2 c0 = LOAD(k->c, xa, ya).xy, c1 = LOAD(k->c, xb, ya).xy, c2 = LOAD(k->c, xa, yb).xy, c3 = LOAD(k->c, xb, yb).xy;
  float2 v = lerp2(lerp2(c0, c1, fx), lerp2(c2, c3, fx), fy);
  const float spread = mx(mx(mx(c0.x, c1.x), mx(c2.x, c3.x)) - mn(mn(c0.x, c1.x), mn(c2.x, c3.x)),
                          mx(mx(c0.y, c1.y), mx(c2.y, c3.y)) - mn(mn(c0.y, c1.y), mn(c2.y, c3.y)));
  if (spread > 1.5f) { /* the cells around it don't agree: whose motion is this pixel's? */
    float e0 = unlike(k, p, c0), e1 = unlike(k, p, c1), e2 = unlike(k, p, c2), e3 = unlike(k, p, c3);
    float s0 = ((1 - fx) * (1 - fy) + 0.02f) / (e0 * e0 + 1e-5f), s1 = (fx * (1 - fy) + 0.02f) / (e1 * e1 + 1e-5f);
    float s2 = ((1 - fx) * fy + 0.02f) / (e2 * e2 + 1e-5f), s3 = (fx * fy + 0.02f) / (e3 * e3 + 1e-5f);
    v = (c0 * s0 + c1 * s1 + c2 * s2 + c3 * s3) / (s0 + s1 + s2 + s3);
  }
  /* thin things in front of it all (a score, a menu, a cockpit's frame) are smaller than a cell: they stand still, or
   * hang at the head. Where the cells' motion doesn't fit a pixel and one of these does, it's theirs */
  const float e = unlike(k, p, v);
  float own = 0;
  if (e > 0.012f) {
    float2 h = f2(0, 0);
    float eh = unlike(k, p, h);
    if (k->turned) {
      float2 h1 = locked(k, p * 2);
      float e1 = unlike(k, p, h1);
      if (e1 < eh)
        eh = e1, h = h1;
    }
    own = 1 - smooth(0.25f, 0.5f, eh / e);
    v = lerp2(v, h, own);
  }
  const float4 around = SAMPLE(k->d, k->s, p.x / (2 * CELL) * k->rd[0], p.y / (2 * CELL) * k->rd[1]);
  const float lost = around.z * (1 - own), b = clampf(k->t, 0, 1);
  v = lerp2(v, around.xy, lost);
  STORE(((float4){v.x, v.y, b + (1 - b) * lost, lost}), k->out, x, y);
}

/* -- the picture. c: the dense motions */
FN void draw(K *k, int x, int y) {
  if (x >= k->w || y >= k->h)
    return;
  const float2 p = f2((float)x + 0.5f, (float)y + 0.5f);
  const float4 d = SAMPLE(k->c, k->s, p.x * 0.5f * k->rd[0], p.y * 0.5f * k->rd[1]);
  const float2 pa = turned(k, p - d.xy * k->t), pb = p + d.xy * (1 - k->t);
  const float w = !inside(k, pa) ? 1 : !inside(k, pb) ? 0 : d.z;
  const float4 a = reada(k, pa), b = readb(k, pb);
  float4 c = a + (b - a) * w;
  c.w = 1;
  STORE(c, k->out, x, y);
}

#ifdef __AMDGPU__
__attribute__((always_inline)) void made_main(K *k, int gx, int gy, int tx, int ty) {
  const int x = gx * 8 + tx, y = gy * 8 + ty;
#if PASS == 0
  half_size(k, x, y);
#elif PASS == 1
  turn_half(k, x, y);
#elif PASS == 2
  shrink(k, x, y);
#elif PASS == 3
  match(k, x, y);
#elif PASS == 4
  calm_cells(k, x, y);
#elif PASS == 5
  pick(k, x, y);
#else
  draw(k, x, y);
#endif
}
#else
void made_host(K *k, int pass, int x, int y) {
  switch (pass) {
  case HALF: half_size(k, x, y); break;
  case TURN: turn_half(k, x, y); break;
  case SHRINK: shrink(k, x, y); break;
  case MATCH: match(k, x, y); break;
  case CALM: calm_cells(k, x, y); break;
  case PICK: pick(k, x, y); break;
  default: draw(k, x, y);
  }
}
#endif
