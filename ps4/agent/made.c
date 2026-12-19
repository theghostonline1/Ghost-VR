/* Made pictures (frame generation) for every PS VR game: one between two of the game's, so a game that draws 60 frames
 * a second gives a 120 Hz headset a new picture every refresh (35 of 44 games in the players' logs ran at 60 or 30 of
 * 120). The player's setting `double`; which picture goes out when is vr2.c's (made_plan.h), this is how one is made.
 *
 * From the compositor's finished eye pictures, with compute passes on Hmd2's GPU queue (gpu/made.c, the same as PS5XR's
 * made.comp): both pictures small, the head's turn taken out of the older one, the motion from coarse to fine, then
 * the picture. An eye at a time and the queue let go in between: Hmd2's own pass for a refresh waits behind ours.
 *
 * Memory, for pictures of w x h an eye: 43 MB at 1984x2096 (made_bytes), and the compositor needs a third pair.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#include "vr2.h"
#include "made_gcn.h"
#include "turn.h"
#include "warp.h"

enum { HALF, TURN, SHRINK, MATCH, CALM, PICK, DRAW, PASSES }; /* gpu/made.c */
#define LEVELS 5 /* quarter size and down */

/* struct mk in gpu/made.c */
struct mc {
  u32 a[8], b[8], c[8], d[8], turn[8], out[8], found[8], s[4];
  float ra[2], rd[2];
  s32 w, h, cw, ch, dw, dh, ew, eh, level, top, turned;
  float t, m, smoothly;
  s32 pad[2];
};
_Static_assert(sizeof(struct mc) == 320 && __builtin_offsetof(struct mc, w) == 256, "made constants");

#define MOST 32         /* dispatches for an eye: 2 x (1 + LEVELS) + 1 + LEVELS + LEVELS + 3 at most */
#define CODE_AT 0       /* g_m.mem: the passes' code, each on 256 bytes */
#define CONSTS_AT 0x8000
#define CB_AT 0xb000
#define FOUND_AT 0xd800
#define LABEL_AT 0xdc00 /* the label, then two GPU timestamps */
#define TURN_AT 0xe000
#define TURN_PITCH 64
#define MEM_SIZE 0x13000
_Static_assert(MOST * sizeof(struct mc) <= CB_AT - CONSTS_AT, "made constants");
_Static_assert(TURN_AT + TURN_PITCH * TURN_GRID * 8 <= MEM_SIZE, "the turn's grid");

enum { F_8888, F_F16, F_F32X2, F_U32 }; /* a working picture's texels: 4, 8, 8, 4 bytes */
struct pict {
  u64 at;
  u32 w, h, fmt;
};
struct small { /* a picture, made small */
  struct pict half, level[LEVELS];
};

static struct {
  u8 *mem, *work;
  u32 w, h;
  struct small eye[2][2], turned; /* eye, the last two pictures by turns; the older as the newer view sees it */
  struct pict field[LEVELS], calm, dense;
  u32 id[2][2];                   /* which picture is in eye[][]: 0 none */
  u32 code[PASSES], vgprs[PASSES], sgprs[PASSES];
  float at[2][2][TURN_GRID];      /* eye, across/down: the tangents of the grid's points */
  float w_of_u[2][2][TURN_LUT + 1];
  int warp;
  u32 seq, off;
  u32 ndisp; /* in the buffer being built */
  /* the 10 s report */
  u32 n, cuts;
  u64 s_us, us_max, report_at;
  u64 cal_cpu, cal_gpu; /* both clocks at the first pass done */
} g_m;

static const u32 k_bilinear[4] = {0x92, 0x00fff000, 0x05500000, 0}; /* clamped to the edge */

static u32 bpp(u32 fmt) { return fmt == F_F16 || fmt == F_F32X2 ? 8 : 4; }
static u32 pitch_of(const struct pict *p) { return (p->w + 7) & ~7u; }

/* A working picture: 8x8 tiles (tiling index 13, 1D thin), so the passes' neighbouring texels share cache lines.
 * Nothing but the passes looks at them. */
static size_t place(struct pict *p, u64 base, size_t at, u32 w, u32 h, u32 fmt) {
  p->w = w ? w : 1, p->h = h ? h : 1, p->fmt = fmt;
  at = (at + 255) & ~(size_t)255;
  p->at = base + at;
  return at + (size_t)pitch_of(p) * ((p->h + 7) & ~7u) * bpp(fmt);
}

static void tsharp(u32 t[8], u64 at, u32 w, u32 h, u32 pitch, u32 dfmt, u32 nfmt, u32 tile) {
  t[0] = (u32)(at >> 8);
  t[1] = (u32)((at >> 40) & 0xff) | (dfmt << 20) | (nfmt << 26);
  t[2] = (w - 1) | ((h - 1) << 14) | (4u << 28);
  t[3] = (dfmt == 4 ? 0x924u /* x for all four */ : 0xfacu) | (tile << 20) | (9u << 28);
  t[4] = (pitch - 1) << 13;
  t[5] = t[6] = t[7] = 0;
}
static void view(u32 t[8], const struct pict *p) {
  tsharp(t, p->at, p->w, p->h, pitch_of(p), p->fmt == F_F16 ? 12 : 10, p->fmt == F_F16 ? 7 : 0, 13);
}

static u32 level_of(u32 n, u32 l) { return n >> (l - 1) ? n >> (l - 1) : 1; }

static size_t layout(u64 base, u32 w, u32 h) {
  size_t at = 0;
  u32 hw = (w + 1) / 2, hh = (h + 1) / 2, qw = (hw + 1) / 2, qh = (hh + 1) / 2, cw = (qw + 3) / 4, ch = (qh + 3) / 4;
  for (int i = 0; i < 5; i++) {
    struct small *s = i < 4 ? &g_m.eye[i >> 1][i & 1] : &g_m.turned;
    at = place(&s->half, base, at, hw, hh, F_8888);
    for (u32 l = 1; l <= LEVELS; l++)
      at = place(&s->level[l - 1], base, at, level_of(qw, l), level_of(qh, l), F_F16);
  }
  for (u32 l = 1; l <= LEVELS; l++)
    at = place(&g_m.field[l - 1], base, at, level_of(cw, l), level_of(ch, l), F_F16);
  at = place(&g_m.calm, base, at, cw, ch, F_F16);
  at = place(&g_m.dense, base, at, hw, hh, F_F16);
  return (at + 0xffff) & ~(size_t)0xffff;
}

size_t made_bytes(u32 w, u32 h) { return layout(0, w, h) + ((MEM_SIZE + 0xffff) & ~(size_t)0xffff); }

/* The memory and what doesn't change: once, when the compositor has its pictures. -1: none, made pictures stay off. */
int made_init(u32 w, u32 h) {
  static const struct {
    const u32 *code;
    u32 bytes, vgprs, sgprs;
  } k[PASSES] = {{k_made_0, sizeof k_made_0, K_MADE_0_VGPRS, K_MADE_0_SGPRS}, {k_made_1, sizeof k_made_1, K_MADE_1_VGPRS, K_MADE_1_SGPRS},
                 {k_made_2, sizeof k_made_2, K_MADE_2_VGPRS, K_MADE_2_SGPRS}, {k_made_3, sizeof k_made_3, K_MADE_3_VGPRS, K_MADE_3_SGPRS},
                 {k_made_4, sizeof k_made_4, K_MADE_4_VGPRS, K_MADE_4_SGPRS}, {k_made_5, sizeof k_made_5, K_MADE_5_VGPRS, K_MADE_5_SGPRS},
                 {k_made_6, sizeof k_made_6, K_MADE_6_VGPRS, K_MADE_6_SGPRS}};
  _Static_assert(sizeof k_made_0 + sizeof k_made_1 + sizeof k_made_2 + sizeof k_made_3 + sizeof k_made_4 + sizeof k_made_5 +
                     sizeof k_made_6 + PASSES * 256 <= CONSTS_AT, "the passes outgrew their space");
  const struct warp_axis *ax = compose_axes();
  size_t size = layout(0, w, h);
  g_m.mem = vr2_dalloc(MEM_SIZE, 0x10000);
  g_m.work = g_m.mem ? vr2_dalloc(size, 0x10000) : 0;
  if (!g_m.work) {
    g_m.off = 1;
    LOG("made pictures: no memory for them (%lu MB): off", size >> 20);
    return -1;
  }
  layout((u64)g_m.work, w, h);
  g_m.w = w, g_m.h = h;
  u32 at = CODE_AT;
  for (int i = 0; i < PASSES; i++) {
    memcpy(g_m.mem + at, k[i].code, k[i].bytes);
    g_m.code[i] = at, g_m.vgprs[i] = k[i].vgprs, g_m.sgprs[i] = k[i].sgprs;
    at = (at + k[i].bytes + 255) & ~255u;
  }
  g_m.warp = ax[0].k != 0;
  for (int e = 0; e < 2; e++)
    for (int a = 0; a < 2; a++) {
      const struct warp_axis *x = &ax[e * 2 + a];
      for (int i = 0; i < TURN_GRID; i++)
        g_m.at[e][a][i] = (float)(warp_u(x, (double)i / (TURN_GRID - 1)) * (x->lo + x->hi) - x->lo);
      for (int i = 0; i <= TURN_LUT; i++)
        g_m.w_of_u[e][a][i] = (float)warp_w(x, (double)i / TURN_LUT);
    }
  LOG("made pictures: one between two of the game's, at %ux%u an eye, %lu MB for the passes", w, h, size >> 20);
  return 0;
}

/* -- the command buffer (filter.c's packets) */
static u32 pm4(u32 op, u32 body) { return 0xc0000000u | ((body - 1) << 16) | (op << 8); }
static u32 release(u32 *cb, u32 n, u64 addr, u32 data_sel, u32 v) {
  cb[n++] = pm4(0x49, 6);
  cb[n++] = (1u << 16) | (1u << 17) | (1u << 15) | (5u << 8) | 0x14;
  cb[n++] = data_sel << 29;
  cb[n++] = (u32)addr, cb[n++] = (u32)(addr >> 32), cb[n++] = v, cb[n++] = 0;
  return n;
}
static u32 acquire(u32 *cb, u32 n, int l2) {
  cb[n++] = pm4(0x58, 6);
  cb[n++] = (1u << 22) | (1u << 27) | (l2 ? (1u << 23) | (1u << 29) : 0);
  cb[n++] = 0xffffffffu, cb[n++] = 0xff, cb[n++] = 0, cb[n++] = 0, cb[n++] = 0x0a;
  return n;
}
/* what comes next reads what was written so far */
static u32 barrier(u32 *cb, u32 n, u32 v) {
  u64 label = (u64)(g_m.mem + LABEL_AT);
  n = release(cb, n, label, 1, v);
  cb[n++] = pm4(0x3c, 6);
  cb[n++] = 3 | (1u << 4);
  cb[n++] = (u32)label, cb[n++] = (u32)(label >> 32), cb[n++] = v, cb[n++] = 0xffffffffu;
  cb[n++] = 4;
  return acquire(cb, n, 0);
}

static u32 pass(u32 *cb, u32 n, int what, const struct mc *from, const struct pict *out) {
  struct mc *k = (struct mc *)(g_m.mem + CONSTS_AT) + g_m.ndisp++ % MOST;
  *k = *from;
  if (out)
    view(k->out, out), k->w = (s32)out->w, k->h = (s32)out->h;
  u64 code = (u64)g_m.mem + g_m.code[what], at = (u64)k;
  cb[n++] = pm4(0x76, 3), cb[n++] = 0x20c, cb[n++] = (u32)(code >> 8), cb[n++] = (u32)(code >> 40);
  cb[n++] = pm4(0x76, 3), cb[n++] = 0x212;
  cb[n++] = ((g_m.vgprs[what] - 1) / 4) | (((g_m.sgprs[what] - 1) / 8) << 6) | (0xc0u << 12) | (1u << 21);
  cb[n++] = (2u << 1) | (1u << 7) | (1u << 8) | (1u << 11);
  cb[n++] = pm4(0x76, 3), cb[n++] = 0x240, cb[n++] = (u32)at, cb[n++] = (u32)(at >> 32);
  cb[n++] = pm4(0x15, 4);
  cb[n++] = ((u32)k->w + 7) / 8, cb[n++] = ((u32)k->h + 7) / 8, cb[n++] = 1, cb[n++] = 0x41;
  return n;
}

static void sizes(float r[2], u32 w, u32 h) { r[0] = 1.0f / (float)w, r[1] = 1.0f / (float)h; }
static void eye_view(u32 t[8], const struct compose_target *p, int e) { memcpy(t, p->tsharp[e], 32); }

/* s's level l (1..LEVELS) from the one above */
static u32 shrink_pass(u32 *cb, u32 n, struct mc k, const struct small *s, u32 l) {
  const struct pict *from = l == 1 ? &s->half : &s->level[l - 2];
  view(k.a, from), sizes(k.ra, from->w, from->h);
  k.level = (s32)l;
  return pass(cb, n, SHRINK, &k, &s->level[l - 1]);
}
static u32 half_pass(u32 *cb, u32 n, struct mc k, const struct compose_target *p, int e, const struct small *s) {
  eye_view(k.a, p, e), sizes(k.ra, p->w, p->h);
  return pass(cb, n, HALF, &k, &s->half);
}

/* One eye: 0 done, -1 the GPU didn't finish. */
static int eye_pass(int e, const struct made_shot *older, const struct made_shot *newer, const struct compose_target *out, float t, float m) {
  u32 *cb = (u32 *)(g_m.mem + CB_AT), n = 0, step = 0;
  volatile u32 *label = (volatile u32 *)(g_m.mem + LABEL_AT);
  volatile u64 *ts = (volatile u64 *)(g_m.mem + LABEL_AT + 8);
  const u32 seq = ++g_m.seq * 32;
  struct mc k;
  memset(&k, 0, sizeof k);
  g_m.ndisp = 0;
  memcpy(k.s, k_bilinear, 16);
  k.ew = (s32)g_m.w, k.eh = (s32)g_m.h, k.t = t, k.m = m, k.smoothly = 0.002f;
  float q[4];
  turn_between(older->rot, newer->rot, q);
  const float was[4] = {older->win[e].left, older->win[e].right, older->win[e].up, older->win[e].down};
  const float *const lut[2] = {g_m.warp ? g_m.w_of_u[e][0] : 0, g_m.warp ? g_m.w_of_u[e][1] : 0};
  k.turned = turn_grid((float *)(g_m.mem + TURN_AT), TURN_PITCH, g_m.at[e], q, was, lut, (float)g_m.w, (float)g_m.h) > 0.5f;
  tsharp(k.turn, (u64)g_m.mem + TURN_AT, TURN_GRID, TURN_GRID, TURN_PITCH, 11, 7, 8);
  tsharp(k.found, (u64)g_m.mem + FOUND_AT, 4, 1, 64, 4, 4, 8);
  /* the two pictures, made small; the older is usually there from the last time */
  u32 *id = g_m.id[e];
  int b = id[0] == newer->id ? 0 : id[1] == newer->id ? 1 : id[0] == older->id ? 1 : 0, a = !b;
  const struct small *A = &g_m.eye[e][a], *B = &g_m.eye[e][b], *T = &g_m.turned;
  const int with_a = id[a] != older->id, with_b = id[b] != newer->id;

  n = acquire(cb, n, 1); /* the constants, the grid and the commands were written by the CPU */
  cb[n++] = pm4(0x76, 4), cb[n++] = 0x204, cb[n++] = 0, cb[n++] = 0, cb[n++] = 0; /* START */
  cb[n++] = pm4(0x76, 4), cb[n++] = 0x207, cb[n++] = 8, cb[n++] = 8, cb[n++] = 1; /* NUM_THREAD */
  n = release(cb, n, (u64)&ts[0], 3, 0);
  if (with_a) {
    n = half_pass(cb, n, k, older->t, e, A);
    n = barrier(cb, n, seq + ++step);
  }
  /* side by side: the newer, the older turned (and, the first time, the older) */
  for (u32 l = 0; l <= LEVELS; l++) {
    if (with_b)
      n = l ? shrink_pass(cb, n, k, B, l) : half_pass(cb, n, k, newer->t, e, B);
    if (k.turned && !l) {
      struct mc c = k;
      view(c.a, &A->half), sizes(c.ra, A->half.w, A->half.h);
      n = pass(cb, n, TURN, &c, &T->half);
    } else if (k.turned) {
      n = shrink_pass(cb, n, k, T, l);
    }
    if (with_a && l && !k.turned)
      n = shrink_pass(cb, n, k, A, l);
    n = barrier(cb, n, seq + ++step);
  }
  if (k.turned)
    for (u32 l = 1; with_a && l <= LEVELS; l++) { /* for nothing now, but its id says it is there */
      n = shrink_pass(cb, n, k, A, l);
      n = barrier(cb, n, seq + ++step);
    }
  id[a] = older->id, id[b] = newer->id;
  const struct small *O = k.turned ? T : A;
  for (u32 l = LEVELS; l >= 1; l--) {
    struct mc c = k;
    view(c.a, &O->level[l - 1]), view(c.b, &B->level[l - 1]), sizes(c.ra, B->level[l - 1].w, B->level[l - 1].h);
    const struct pict *above = &g_m.field[l < LEVELS ? l : LEVELS - 1];
    view(c.c, above), c.cw = (s32)above->w, c.ch = (s32)above->h;
    c.level = (s32)l, c.top = l == LEVELS;
    n = pass(cb, n, MATCH, &c, &g_m.field[l - 1]);
    n = barrier(cb, n, seq + ++step);
  }
  struct mc c = k;
  view(c.c, &g_m.field[0]), c.cw = (s32)g_m.field[0].w, c.ch = (s32)g_m.field[0].h;
  view(c.d, &g_m.field[1]), c.dw = (s32)g_m.field[1].w, c.dh = (s32)g_m.field[1].h;
  n = pass(cb, n, CALM, &c, &g_m.calm);
  n = barrier(cb, n, seq + ++step);
  view(c.a, &O->half), view(c.b, &B->half), sizes(c.ra, B->half.w, B->half.h);
  view(c.d, &g_m.calm), sizes(c.rd, g_m.calm.w, g_m.calm.h);
  n = pass(cb, n, PICK, &c, &g_m.dense);
  n = barrier(cb, n, seq + ++step);
  eye_view(c.a, older->t, e), eye_view(c.b, newer->t, e), sizes(c.ra, g_m.w, g_m.h);
  view(c.c, &g_m.dense), sizes(c.rd, g_m.dense.w, g_m.dense.h);
  eye_view(c.out, out, e), c.w = (s32)g_m.w, c.h = (s32)g_m.h;
  n = pass(cb, n, DRAW, &c, 0);
  n = release(cb, n, (u64)&ts[1], 3, 0);
  n = barrier(cb, n, seq + 31);
  _Static_assert((MOST * (17 + 22) + 64) * 4 <= FOUND_AT - CB_AT, "the command buffer");
#ifdef __x86_64__ /* not the host's tests */
  __asm__ volatile("mfence" ::: "memory");
#endif
  const u64 t0 = now_us();
  int rc = gen1_submit_acb(cb, n), done = 0;
  for (int i = 0; rc == 0 && i < 400 && !(done = *label == seq + 31); i++)
    vr2_nap(50);
  for (int i = 0; rc == 0 && !done && i < 20000; i++) /* up to 1 s more: the next buffer writes over this one */
    vr2_nap(50), done = *label == seq + 31;
  if (rc != 0 || !done) {
    LOG("made pictures: submit 0x%x, %s: off", rc, done ? "done" : "the GPU never finished");
    g_m.off = 1;
    return -1;
  }
  /* by the GPU's clock, once its ticks are known against ours: a sleep here lasts 1 ms */
  const u64 t1 = now_us(), ticks = ts[1] - ts[0];
  u64 us = t1 - t0;
  if (!g_m.cal_cpu)
    g_m.cal_cpu = t1, g_m.cal_gpu = ts[1];
  else if (t1 - g_m.cal_cpu > 1000000 && ts[1] > g_m.cal_gpu)
    us = ticks * (t1 - g_m.cal_cpu) / (ts[1] - g_m.cal_gpu);
  perf_ours((u32)us);
  g_m.s_us += us, g_m.us_max = us > g_m.us_max ? us : g_m.us_max;
  return 0;
}

int made_off(void) { return !g_m.work || g_m.off; }

/* The picture at t between older (0) and newer (1), or ahead (more than 1), into out, in the newer one's view. m: where
 * the motion is looked for, 0.5 between, 1 ahead. 1 = there, 0 = the two are of different scenes, -1 = it can't. */
int made_make(const struct made_shot *older, const struct made_shot *newer, const struct compose_target *out, float t, float m) {
  if (made_off() || !gen1_queue_ready())
    return -1;
  volatile turn_found *found = (volatile turn_found *)(g_m.mem + FOUND_AT);
  found->cells = found->lost = found->seen = found->wrong = 0;
  for (int e = 0; e < 2; e++)
    if (eye_pass(e, older, newer, out, t, m) != 0)
      return -1;
  const turn_found f = {found->cells, found->lost, found->seen, found->wrong};
  const int cut = turn_is_cut(&f);
  g_m.n++, g_m.cuts += (u32)cut;
  const u64 now = now_us();
  if (!g_m.report_at)
    g_m.report_at = now + 10000000;
  if (now >= g_m.report_at) {
    LOG("made pictures: %u in 10 s, %lu us an eye (longest %lu), %u of them across a cut; the last: %u cells, %u lost, %u to see, %u wrong",
        g_m.n, (unsigned long)(g_m.s_us / (g_m.n * 2)), (unsigned long)g_m.us_max, g_m.cuts, f.cells, f.lost, f.seen, f.wrong);
    g_m.n = g_m.cuts = 0, g_m.s_us = g_m.us_max = 0, g_m.report_at = now + 10000000;
  }
  return !cut;
}
