/* Made pictures for PS4 games (ps4/agent/made.c, made_out.h, made_plan.h, ps4/gpu/made.c) on the host.
 *
 *   test_made scenes   the driver's own command buffers on a simulated GPU queue that runs each dispatch with the shader's
 *                      C code, on pictures whose answer is known (made_scenes.h), warped as the compositor's are; the same
 *                      marks as PS5XR's passes get in tests/pc/test_made.c; a cut is seen
 *   test_made plays    a game and a headset round the way out of the frames: every refresh shows the next picture, none is
 *                      drawn into while the headset shows it
 *   test_made paced    the same for a game as fast as the headset with no made pictures (Blood & Truth, report 644), on
 *                      1.3.0's two pairs, 1.4.0's and today's
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../ps4/gpu/made.c"
#undef HALF
#undef CELL
#undef GRID
#undef K
#undef FN
#define HALF A_HALF
#define TURN A_TURN
#define SHRINK A_SHRINK
#define MATCH A_MATCH
#define CALM A_CALM
#define PICK A_PICK
#define DRAW A_DRAW
#define PASSES A_PASSES
#include "agent.h"
#include "vr2.h"
#include "../made_scenes.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int g_verbose;
void agent_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  if (g_verbose)
    printf("  log: "), vprintf(fmt, ap), printf("\n");
  va_end(ap);
}

/* ---------------------------------------------------------------- the headset's clock: what sleeps lets time pass */
static u64 g_clock = 1000;
static u32 g_nap = 200;
static void passes_until(u64 t);
static u64 clock_stub(void) { return g_clock; }
static int usleep_stub(u32 us) { passes_until(g_clock + us); return 0; }
u64 (*sceKernelGetProcessTime)(void) = clock_stub;
int (*sceKernelUsleep)(u32) = usleep_stub;

/* ---------------------------------------------------------------- textures: the T# the driver wrote, read back */
typedef _Float16 f16;
struct tex { u8 *at; int w, h, pitch, dfmt, nfmt, tile; };
static int g_bad;
static struct tex tex_of(int8 t) {
  const u32 a = (u32)t[0], b = (u32)t[1], c = (u32)t[2], d = (u32)t[3], e = (u32)t[4];
  struct tex x = {(u8 *)(((u64)a | (u64)(b & 0xff) << 32) << 8), (int)(c & 0x3fff) + 1, (int)(c >> 14 & 0x3fff) + 1, (int)(e >> 13 & 0x3fff) + 1,
                  (int)(b >> 20 & 0x3f), (int)(b >> 26 & 0xf), (int)(d >> 20 & 0x1f)};
  if (d >> 28 != 9 || x.pitch < x.w || (x.tile == 8 ? x.pitch % 64 : x.tile == 13 ? x.pitch % 8 : 1))
    g_bad++; /* linear pictures: 64 pixels, 8x8 tiles: 8 */
  return x;
}
static float4 texel(const struct tex *x, int i, int j) {
  i = i < 0 ? 0 : i >= x->w ? x->w - 1 : i, j = j < 0 ? 0 : j >= x->h ? x->h - 1 : j;
  const size_t n = (size_t)j * (size_t)x->pitch + (size_t)i;
  if (x->dfmt == 9) {
    const u32 v = ((const u32 *)x->at)[n];
    return (float4){(float)(v & 1023), (float)(v >> 10 & 1023), (float)(v >> 20 & 1023), (float)(v >> 30) * 341.0f} / 1023.0f;
  }
  if (x->dfmt == 10) {
    const u8 *p = x->at + n * 4;
    return (float4){p[0], p[1], p[2], p[3]} / 255.0f;
  }
  if (x->dfmt == 12) {
    const f16 *p = (const f16 *)x->at + n * 4;
    return (float4){p[0], p[1], p[2], p[3]};
  }
  const float *p = (const float *)x->at + n * 2;
  if (x->dfmt != 11)
    g_bad++;
  return (float4){p[0], p[1], 0, 1};
}
float4 LOAD_host(int8 t, int i, int j) {
  const struct tex x = tex_of(t);
  if (i < 0 || j < 0 || i >= x.w || j >= x.h)
    g_bad++;
  return texel(&x, i, j);
}
float4 SAMPLE_host(int8 t, int4 s, float u, float v) { /* 8 bits of a texel between two, as the GPU's filter has */
  const struct tex x = tex_of(t);
  if (s.x != 0x92)
    g_bad++; /* clamped to the edge */
  const float fx = u * (float)x.w - 0.5f, fy = v * (float)x.h - 0.5f;
  const float gx = fx < -1 ? -1 : fx > (float)x.w ? (float)x.w : fx, gy = fy < -1 ? -1 : fy > (float)x.h ? (float)x.h : fy;
  const int i = (int)floorf(gx), j = (int)floorf(gy);
  const float a = roundf((gx - (float)i) * 256) / 256, b = roundf((gy - (float)j) * 256) / 256;
  return (texel(&x, i, j) * (1 - a) + texel(&x, i + 1, j) * a) * (1 - b) + (texel(&x, i, j + 1) * (1 - a) + texel(&x, i + 1, j + 1) * a) * b;
}
static u32 un(float v, float top) { return (u32)(int)(0.5f + top * (v < 0 ? 0 : v > 1 ? 1 : v)); }
void STORE_host(float4 c, int8 t, int i, int j) {
  const struct tex x = tex_of(t);
  if (i >= x.w || j >= x.h)
    return; /* as the GPU: outside, dropped */
  const size_t n = (size_t)j * (size_t)x.pitch + (size_t)i;
  if (x.dfmt == 9)
    ((u32 *)x.at)[n] = un(c.x, 1023) | un(c.y, 1023) << 10 | un(c.z, 1023) << 20 | un(c.w, 3) << 30;
  else if (x.dfmt == 10)
    for (int k = 0; k < 4; k++)
      x.at[n * 4 + (size_t)k] = (u8)un(c[k], 255);
  else if (x.dfmt == 12)
    for (int k = 0; k < 4; k++)
      ((f16 *)x.at)[n * 4 + (size_t)k] = (f16)c[k];
  else
    g_bad++;
}
void ADD_host(int8 t, int i) {
  const struct tex x = tex_of(t);
  if (x.dfmt != 4 || x.nfmt != 4 || i >= x.w)
    g_bad++;
  __atomic_fetch_add(&((u32 *)x.at)[i], 1, __ATOMIC_RELAXED);
}

/* ---------------------------------------------------------------- the GPU's queue */
#include "warp.h"
static struct warp_axis g_axis[4];
const struct warp_axis *compose_axes(void) { return g_axis; }
int gen1_queue_ready(void) { return 1; }
static u32 g_ours;
void perf_ours(u32 us) { g_ours += us; }
void perf_made(u32 n) { (void)n; }
static size_t g_taken;
void *vr2_dalloc(size_t size, size_t align) {
  void *p = 0;
  g_taken += size;
  if (posix_memalign(&p, align, size) != 0)
    return 0;
  return memset(p, 0x5a, size); /* what was there before */
}
static int g_hang, g_submits, g_dispatches;
static int gpu_run(const u32 *cb, u32 ndw);
int gen1_submit_acb(const u32 *cb, u32 ndw) { return g_submits++, g_hang ? 0 : gpu_run(cb, ndw); }
#include "../../ps4/agent/made.c"
struct rows { const struct mk *k; int what, w, h, from; };
static void *rows_run(void *arg) {
  const struct rows *r = arg;
  for (int y = r->from; y < r->h; y += 4)
    for (int x = 0; x < r->w; x++)
      made_host(r->k, r->what, x, y);
  return 0;
}
static int gpu_run(const u32 *cb, u32 ndw) {
  u64 pgm = 0, user = 0;
  u32 threads = 0, rsrc2 = 0;
  for (u32 i = 0; i < ndw;) {
    const u32 h = cb[i], op = (h >> 8) & 0xff, len = ((h >> 16) & 0x3fff) + 2, *d = cb + i + 1;
    if (h >> 30 != 3) {
      g_bad++;
      return -1;
    }
    if (op == 0x76 && d[0] == 0x20c)
      pgm = ((u64)d[1] | (u64)d[2] << 32) << 8;
    else if (op == 0x76 && d[0] == 0x240)
      user = (u64)d[1] | (u64)d[2] << 32;
    else if (op == 0x76 && d[0] == 0x207)
      threads = d[1] * 100 + d[2] * 10 + d[3];
    else if (op == 0x76 && d[0] == 0x212)
      rsrc2 = d[2];
    else if (op == 0x49 && d[1] >> 29 == 1)
      *(volatile u32 *)((u64)d[2] | (u64)d[3] << 32) = d[4];
    else if (op == 0x49 && d[1] >> 29 == 3)
      *(volatile u64 *)((u64)d[2] | (u64)d[3] << 32) = g_clock * 100;
    else if (op == 0x15) {
      int what = -1;
      for (int p = 0; p < A_PASSES; p++)
        if (pgm == (u64)g_m.mem + g_m.code[p])
          what = p;
      if (what < 0 || threads != 881 || rsrc2 != ((2u << 1) | (1u << 7) | (1u << 8) | (1u << 11)) || (pgm & 255)) {
        g_bad++;
        return -1;
      }
      g_dispatches++;
      struct rows r[4];
      pthread_t th[4];
      for (int q = 0; q < 4; q++) {
        r[q] = (struct rows){(const struct mk *)user, what, (int)d[0] * 8, (int)d[1] * 8, q};
        pthread_create(&th[q], 0, rows_run, &r[q]);
      }
      for (int q = 0; q < 4; q++)
        pthread_join(th[q], 0);
    }
    i += len;
  }
  return 0;
}

/* ---------------------------------------------------------------- pictures with a known answer */
static struct compose_target pair(u32 w, u32 h) {
  struct compose_target t = {.w = w, .h = h, .pitch = (w + 63) & ~63u};
  t.mem = vr2_dalloc((size_t)t.pitch * h * 8, 0x10000);
  for (int e = 0; e < 2; e++)
    tsharp(t.tsharp[e], (u64)t.mem + (u64)t.pitch * h * 4 * (u64)e, w, h, t.pitch, 9, 0, 8);
  return t;
}
static void paint(const struct compose_target *p, int what, float t, float q) {
  const scene s = scene_at(what, t, q);
  for (int e = 0; e < 2; e++) {
    const struct warp_axis *a = &g_axis[e * 2], *b = a + 1;
    float *tx = malloc(sizeof(float) * p->w);
    for (u32 x = 0; x < p->w; x++)
      tx[x] = (float)(warp_u(a, (x + 0.5) / p->w) * (a->lo + a->hi) - a->lo);
    for (u32 y = 0; y < p->h; y++) {
      const float up = (float)(b->lo - warp_u(b, (y + 0.5) / p->h) * (b->lo + b->hi));
      u32 *o = (u32 *)p->mem + ((size_t)e * p->h + y) * p->pitch;
      for (u32 x = 0; x < p->w; x++) {
        const float d[3] = {tx[x], up, -1};
        float c[3];
        scene_colour(&s, d, c);
        o[x] = un(c[0], 1023) | un(c[1], 1023) << 10 | un(c[2], 1023) << 20 | 3u << 30;
      }
    }
    free(tx);
  }
}
static double alike(const struct compose_target *a, const struct compose_target *b, int box) { /* as tests/pc/test_made.c */
  double sum = 0, n = 0;
  const u32 w = a->w, h = a->h;
  for (u32 e = 0; e < 2; e++)
    for (u32 y = h / 10; y < h * 9 / 10; y++)
      for (u32 x = w / 10; x < w * 9 / 10; x++) {
        if (box && !(y > h * 37 / 100 && y < h * 48 / 100 && x > w * 40 / 100 && x < w * 70 / 100))
          continue;
        const size_t at = ((size_t)e * h + y) * a->pitch + x;
        const u32 p = ((const u32 *)a->mem)[at], q = ((const u32 *)b->mem)[at];
        for (int c = 0; c < 30; c += 10) {
          const double d = ((double)(p >> c & 1023) - (double)(q >> c & 1023)) / 1023;
          sum += d * d, n++;
        }
      }
  return -10 * log10(sum / n + 1e-12);
}
static u32 g_id;
static struct made_shot shot(const struct compose_target *t, int what, float q) {
  struct made_shot s = {.t = t, .id = ++g_id};
  head_quat(what, q, s.rot);
  for (int e = 0; e < 2; e++)
    s.win[e] = (struct eye_window){.w = t->w, .h = t->h, .left = (float)g_axis[e * 2].lo, .right = (float)g_axis[e * 2].hi,
                                   .up = (float)g_axis[e * 2 + 1].lo, .down = (float)g_axis[e * 2 + 1].hi};
  return s;
}
static void window(double k) { /* compose.c window_init, PS VR2's view and 5 degrees */
  static const double f[4] = {1.8418, 0.9472, 1.3290, 1.3290};
  for (int e = 0; e < 2; e++) {
    warp_axis_set(&g_axis[e * 2], warp_widen(e ? f[1] : f[0], 5), warp_widen(e ? f[0] : f[1], 5), k);
    warp_axis_set(&g_axis[e * 2 + 1], warp_widen(f[2], 5), warp_widen(f[3], 5), k);
  }
}
static void scenes(void) {
  static const struct { const char *name; int what; float m, t, atleast; int box; } c[] = {
      {"nothing moves", STILL, 0.5f, 0.5f, 45, 0},          {"the head turns", TURNS, 0.5f, 0.5f, 34, 0},
      {"a ball flies", MOVES, 0.5f, 0.5f, 34, 0},           {"all of it", BOTH_, 0.5f, 0.5f, 30, 0},
      {"a score at the head", SCORE, 0.5f, 0.5f, 20, 1},    {"ahead: the head turns", TURNS, 1, 1.5f, 34, 0},
      {"ahead: a ball flies", MOVES, 1, 1.5f, 31, 0},       {"ahead: all of it", BOTH_, 1, 1.5f, 28, 0},
  };
  window(1.3);
  const u32 W = 992, H = 1048;
  struct compose_target a = pair(W, H), b = pair(W, H), out = pair(W, H), truth = pair(W, H);
  const size_t before = g_taken, want = made_bytes(W, H);
  CHECK(made_init(W, H) == 0 && g_taken - before <= want, "its memory: %zu of %zu", g_taken - before, want);
  for (size_t i = 0; i < sizeof c / sizeof *c; i++) {
    paint(&a, c[i].what, 0, 0), paint(&b, c[i].what, 1, 1), paint(&truth, c[i].what, c[i].t, 1);
    const struct made_shot s0 = shot(&a, c[i].what, 0), s1 = shot(&b, c[i].what, 1);
    const int d = g_dispatches, rc = made_make(&s0, &s1, &out, c[i].t, c[i].m);
    const double got = alike(&out, &truth, c[i].box), newer = alike(&b, &truth, c[i].box);
    const volatile turn_found *f = (const volatile turn_found *)(g_m.mem + FOUND_AT);
    printf("  %-24s %.1f dB (the newer again: %.1f), wrong %.1f%%, %d passes\n", c[i].name, got, newer, 100.0 * f->wrong / (f->seen ? f->seen : 1), g_dispatches - d);
    CHECK(rc == 1, "%s: made_make %d", c[i].name, rc);
    CHECK(got >= (double)c[i].atleast, "%s: %.1f dB", c[i].name, got);
  }
  /* the next frame: the last newer one is the older now, and is there already */
  {
    const int what = BOTH_;
    paint(&a, what, 0, 0), paint(&b, what, 1, 1), paint(&truth, what, 1.5f, 2);
    const struct made_shot s0 = shot(&a, what, 0), s1 = shot(&b, what, 1);
    made_make(&s0, &s1, &out, 0.5f, 0.5f);
    paint(&a, what, 2, 2);
    const struct made_shot s2 = shot(&a, what, 2);
    const int d = g_dispatches, rc = made_make(&s1, &s2, &out, 0.5f, 0.5f);
    const double got = alike(&out, &truth, 0);
    printf("  %-24s %.1f dB, %d passes\n", "the next frame", got, g_dispatches - d);
    CHECK(rc == 1 && got >= 29 && g_dispatches - d == 2 * 20, "the next frame: %d, %.1f dB, %d passes", rc, got, g_dispatches - d);
  }
  paint(&a, STILL, 0, 0), paint(&b, OTHER, 1, 1);
  const struct made_shot s0 = shot(&a, STILL, 0), s1 = shot(&b, STILL, 1);
  CHECK(made_make(&s0, &s1, &out, 0.5f, 0.5f) == 0, "a cut wasn't seen");
  CHECK(!g_bad, "%d reads, writes or packets the GPU wouldn't take", g_bad);
  g_hang = 1;
  CHECK(made_make(&s0, &s1, &out, 0.5f, 0.5f) == -1 && made_off(), "a GPU that hangs switches it off");
}

/* ---------------------------------------------------------------- a game, a headset and the way between them */
struct vr_state g_vr;
#define COPY_FIRST 8
#define NCOPY 3
static struct {
  struct compose_target t[NCOPY];
  u32 ready, failed, n;
  u64 sent[NCOPY];
} g_copy;
static int submit_frame(u64 frame, int b, const struct vr_frame *f, const struct eye_window w[2], u32 tw[2], u32 th[2], int world_locked);
static struct gen1_take g_take;
struct gen1_take gen1_taken(void) { return g_take; }
static float g_set[VRSET_N];
#undef setting
float test_setting(int i) { return g_set[i]; }
#define made_make fake_make
#define setting test_setting
static int fake_make(const struct made_shot *o, const struct made_shot *n, const struct compose_target *out, float t, float m);
#include "../../ps4/agent/made_out.h"
#undef made_make

#define PASS_US 2500 /* Hmd2's own pass, reading the pictures */
static u64 g_next_pass, g_period, g_made_us;
static int g_phase = 7, g_quiet, g_hand; /* tenths of a refresh between the game's frame and the headset's pass; refreshes
                                          * a picture waits inside Hmd2 */
static double g_worst, g_worst_uneven;
static struct { u64 frame; int b; } g_queue[4], g_show;
static double g_in[NCOPY]; /* what each pair holds: the game's time, in its frames */
static int g_drawn = -1;   /* the pair being drawn into */
static double g_seen[4096], g_came[2048], g_lag_sum;
static int g_lag_n, g_missed, g_hitch;
static int g_nseen, g_torn, g_cut_at;
static void passes_until(u64 t) {
  while (g_next_pass && g_next_pass <= t) {
    g_clock = g_next_pass;
    if (g_queue[g_hand].frame)
      g_show.frame = g_queue[g_hand].frame, g_show.b = g_queue[g_hand].b; /* the newest there is */
    for (int i = g_hand; i > 0; i--)
      g_queue[i] = g_queue[i - 1];
    g_take.count++, g_take.us = g_clock;
    if (g_show.frame != g_take.frame)
      g_take.frame = g_show.frame, g_take.at = g_take.count;
    if (g_show.frame) {
      g_torn += g_show.b == g_drawn;
      if (g_nseen < 4096)
        g_seen[g_nseen++] = g_in[g_show.b];
      const double v = g_in[g_show.b]; /* the game's own frame, the first time it is shown: how long after it came */
      if (v >= 30 && v == floor(v) && g_nseen > 1 && g_seen[g_nseen - 2] != v)
        g_lag_sum += (double)g_clock - g_came[(int)v & 2047], g_lag_n++;
    }
    g_next_pass += g_period;
  }
  g_clock = t;
}
static void draw_into(int b, double at, u64 us) {
  if (g_show.frame && g_show.b == b && g_clock < g_take.us + PASS_US)
    g_torn++;
  g_drawn = b;
  for (const u64 end = g_clock + us; g_clock < end;) /* the driver's waits */
    vr2_nap(g_nap);
  g_drawn = -1;
  g_in[b] = at;
}
static int submit_frame(u64 frame, int b, const struct vr_frame *f, const struct eye_window w[2], u32 tw[2], u32 th[2], int world_locked) {
  (void)f, (void)w, (void)tw, (void)th, (void)world_locked;
  g_queue[0].frame = frame, g_queue[0].b = b - COPY_FIRST;
  return 0;
}
static int fake_make(const struct made_shot *o, const struct made_shot *n, const struct compose_target *out, float t, float m) {
  (void)m;
  const double a = g_in[o->t - g_copy.t], b = g_in[n->t - g_copy.t];
  const int cut = g_cut_at && n->id % (u32)g_cut_at == 0;
  draw_into((int)(out - g_copy.t), cut ? -1 : a + (b - a) * (double)t, g_made_us);
  return !cut;
}
/* hz: the headset's, fps: the game's; wobble: how unevenly its frames come, us; back: the part of refreshes that showed
 * nothing new */
static void plays(const char *name, u32 hz, double fps, int wobble, int ahead, int cut_at, u64 made_us, double most_again) {
  memset(&g_turn, 0, sizeof g_turn), memset(&g_made, 0, sizeof g_made), memset(&g_copy, 0, sizeof g_copy), memset(g_queue, 0, sizeof g_queue), memset(&g_show, 0, sizeof g_show);
  g_frame = 0, g_nseen = g_torn = 0, g_lag_sum = 0, g_lag_n = 0, memset(&g_take, 0, sizeof g_take);
  g_copy.n = NCOPY, g_cut_at = cut_at, g_made_us = made_us;
  g_vr.refresh_hz = hz;
  g_set[VRSET_MADEWAY] = (float)ahead;
  g_made.on = 1, g_made.n = made_refreshes(hz, (u32)(fps + 0.5));
  for (int i = 0; i < NCOPY; i++)
    g_copy.t[i] = (struct compose_target){.w = 64, .h = 64};
  g_period = 1000000 / hz;
  g_clock = 10000, g_next_pass = g_clock + g_period * (u64)g_phase / 10;
  const u64 start = g_clock;
  srand(7);
  u64 wobbles[64];
  for (int i = 0; i < 64; i++)
    wobbles[i] = (u64)(wobble ? rand() % wobble : 0);
  int frames = 0, got = 0, missed = 0;
  struct eye_window win[2] = {{0}};
  while (g_clock - start < 4000000) {
    made_send(0);
    const int newest = (int)((double)(g_clock - start) * fps / 1e6);
    if (newest <= frames || g_clock < start + (u64)(newest * 1e6 / fps) + wobbles[newest & 63]) {
      usleep_stub(1000);
      continue;
    }
    missed += newest - frames - 1, frames = newest; /* it takes the newest: one that came meanwhile is lost */
    g_came[frames & 2047] = (double)(start + (u64)(newest * 1e6 / fps) + wobbles[newest & 63]);
    if (g_hitch && frames % g_hitch == 0)
      usleep_stub(60000), frames += (int)(0.06 * fps);
    struct vr_frame f;
    memset(&f, 0, sizeof f);
    f.render_pose.rot[3] = 1, f.layer[0].kind = LAYER_EYES;
    const int p = next_pair();
    draw_into(p, frames, 3000);
    made_frame(COPY_FIRST + p, &f, win);
    got = frames;
  }
  int again = 0, back = 0, uneven = 0;
  const int n = g_made.n ? (int)g_made.n : 1, from = 30;
  for (int i = from; i < g_nseen; i++) {
    again += g_seen[i] == g_seen[i - 1];
    back += g_seen[i] < g_seen[i - 1] - 0.01 && !ahead;
    uneven += fabs(g_seen[i] - g_seen[i - n] - 1) > 0.3 && !cut_at;
  }
  const double part = (double)again / (g_nseen - from), by_design = n > 2 ? 1 - 2.0 / n : 0;
  g_worst = part - by_design > g_worst ? part - by_design : g_worst;
  g_worst_uneven = (double)uneven / g_nseen > g_worst_uneven ? (double)uneven / g_nseen : g_worst_uneven;
  if (!g_quiet)
    printf("  %-34s n %d, %d frames (%d missed), %u made (%u late), %.1f%% of the refreshes again, %d back, %d uneven, %d torn, shown %.1f ms after it came\n", name, g_made.n, got, missed, g_made.made,
         g_made.late, part * 100, back, uneven, g_torn, g_lag_n ? g_lag_sum / g_lag_n / 1000 : 0);
  g_missed = missed > g_missed ? missed : g_missed;
  CHECK(!g_torn, "%s: %d drawn into while on show", name, g_torn);
  CHECK(!back, "%s: %d times back in time", name, back);
  CHECK(part <= by_design + most_again, "%s: %.1f%% again", name, part * 100);
  for (int i = 0; i < g_nseen; i++)
    CHECK(g_seen[i] >= 0, "%s: a picture across a cut was shown", name);
  if (!g_made.n && !g_made.off)
    CHECK(!g_made.made, "%s: made none", name);
  CHECK((double)uneven / g_nseen <= most_again, "%s: %d uneven of %d", name, uneven, g_nseen);
}
/* every phase between the game and the headset, the passes quick or slow, the frames a little uneven */
static void sweep(void) {
  static const struct { u32 hz, fps; } c[] = {{120, 60}, {120, 40}, {120, 30}, {90, 45}};
  g_quiet = 1;
  for (u32 i = 0; i < sizeof c / sizeof *c; i++)
    for (int ahead = 0; ahead < 2; ahead++)
      for (u64 us = 1500; us <= 6000; us += 1500) {
        g_worst = g_worst_uneven = 0, g_missed = 0;
        double lag = 0;
        int lags = 0;
        int at = 0;
        for (int wobble = 0; wobble <= 1000; wobble += 500)
          for (g_phase = 0; g_phase < 10; g_phase++) {
            const double was = g_worst;
            char name[80];
            snprintf(name, sizeof name, "%u of %u%s, %.1f ms, uneven by %d us, phase .%d", c[i].fps, c[i].hz, ahead ? ", ahead" : "", (double)us / 1000, wobble, g_phase);
            plays(name, c[i].hz, c[i].fps, wobble, ahead, 0, us, 0.02);
            lag += g_lag_sum / g_lag_n / 1000, lags++;
            if (g_worst > was)
              at = wobble * 10 + g_phase;
          }
        printf("  %u of %u%s, %.1f ms a picture: at worst %.1f%% again, %.1f%% uneven (wobble %d, phase .%d), %d missed, shown %.1f ms after it came\n", c[i].fps, c[i].hz, ahead ? ", ahead" : "",
               (double)us / 1000, g_worst * 100, g_worst_uneven * 100, at / 10, at % 10, g_missed, lag / lags);
      }
  g_quiet = 0, g_phase = 7;
}

/* ---------------------------------------------------------------- a game as fast as the headset, no made pictures
 * Blood & Truth (report 644, 1.3.0): 90 frames a second at 90 Hz, each composed in 8-9 ms (the worst of 10 s: 10-13) of
 * the 11.1 ms a refresh lasts. 900 frames handed over in 900 refreshes, and up to 165 of those showed a frame again and
 * as many frames were never shown: two came in one refresh, none in the next. Which, depends on when in a refresh the
 * game's frames come, so every such moment is played here. */
enum { WAY_130, WAY_140, WAY_NOW }; /* two pairs in turn, whatever the headset shows; two, the shown one left alone; as it is */
static double unit(void) { return (rand() % 10000 + 0.5) / 10000; }
struct paced { double again, never, lag; int torn, back; };
static struct paced paces(int way, u32 hz, double every, u64 phase, int wobble, u64 cost, int tail, int seconds) {
  memset(&g_turn, 0, sizeof g_turn), memset(&g_made, 0, sizeof g_made), memset(&g_copy, 0, sizeof g_copy), memset(g_queue, 0, sizeof g_queue), memset(&g_show, 0, sizeof g_show);
  g_frame = 0, g_nseen = g_torn = 0, g_lag_sum = 0, g_lag_n = 0, memset(&g_take, 0, sizeof g_take);
  g_vr.refresh_hz = hz;
  g_copy.n = way == WAY_NOW ? NCOPY : 2;
  for (int i = 0; i < NCOPY; i++)
    g_copy.t[i] = (struct compose_target){.w = 64, .h = 64};
  g_period = 1001000 / hz;
  g_clock = 10000, g_next_pass = g_clock + g_period;
  const u64 start = g_clock;
  srand(11);
  int frames = 0, turn = 0, handed = 0;
  u64 came = start + g_period + phase;
  struct eye_window win[2] = {{0}};
  while (g_clock - start < (u64)seconds * 1000000) {
    made_send(0);
    int newest = frames; /* the game's frames come a fixed time after a refresh, give or take */
    u64 at = 0;
    while (g_clock >= came) {
      newest++, at = came;
      came = start + g_period + phase + (u64)((double)newest * every * (double)g_period) + (u64)(wobble ? rand() % wobble : 0);
    }
    if (newest == frames) {
      usleep_stub(1000);
      continue;
    }
    frames = newest;
    g_came[frames & 2047] = (double)at;
    struct vr_frame f;
    memset(&f, 0, sizeof f);
    f.render_pose.rot[3] = 1, f.layer[0].kind = LAYER_EYES;
    const double more = -log(unit()) * tail;
    const u64 us = cost + (u64)(more > 4500 ? 4500 : more);
    if (way == WAY_130) {
      draw_into(turn, frames, us);
      g_queue[0].frame = ++g_frame, g_queue[0].b = turn;
      turn ^= 1;
    } else {
      const int p = next_pair();
      draw_into(p, frames, us);
      made_frame(COPY_FIRST + p, &f, win);
    }
    handed++;
  }
  struct paced r = {.torn = g_torn};
  int again = 0, shown = 0;
  for (int i = 90; i < g_nseen; i++) {
    again += g_seen[i] == g_seen[i - 1], shown += g_seen[i] != g_seen[i - 1];
    r.back += g_seen[i] < g_seen[i - 1];
  }
  r.again = 100.0 * again / (g_nseen - 90), r.never = 100.0 * (handed - 90 - shown) / (g_nseen - 90);
  r.lag = g_lag_n ? g_lag_sum / g_lag_n / 1000 : 0;
  return r;
}
static void paced(void) {
  static const struct { const char *name; u32 hz; double every; u64 cost; int tail, wobble; double most; } c[] = {
      {"Blood & Truth: 90 of 90, 8.6 ms", 90, 1, 8000, 600, 900, 1.0},
      {"90 of 90, 7.2 ms", 90, 1, 6800, 400, 900, 1.0},
      {"90 of 90, 4 ms", 90, 1, 3700, 300, 900, 1.0},
      {"120 of 120, 6.2 ms", 120, 1, 5800, 400, 700, 1.0},
      {"120 of 120, 4 ms", 120, 1, 3700, 300, 700, 1.0},
  };
  g_nap = 1000;
  for (u32 i = 0; i < sizeof c / sizeof *c; i++) {
    double worst[3] = {0}, lag[3] = {0}, never[3] = {0};
    int torn[3] = {0};
    for (int way = 0; way < 3; way++) {
      for (int k = 0; k < 20; k++) {
        const struct paced r = paces(way, c[i].hz, c[i].every, (u64)k * (1001000 / c[i].hz) / 20, c[i].wobble, c[i].cost, c[i].tail, 20);
        worst[way] = r.again > worst[way] ? r.again : worst[way], never[way] = r.never > never[way] ? r.never : never[way];
        lag[way] += r.lag / 20, torn[way] += r.torn;
        if (g_verbose)
          printf("    %s way %d, frames %d us after a refresh: %.1f%% again, %.1f%% never, %d torn, %d back, %.1f ms\n", c[i].name, way, k * (1001000 / (int)c[i].hz) / 20, r.again, r.never, r.torn, r.back, r.lag);
        if (way == WAY_NOW) {
          CHECK(!r.torn, "%s: %d drawn into while on show", c[i].name, r.torn);
          CHECK(!r.back, "%s: %d times back in time", c[i].name, r.back);
          CHECK(r.again <= c[i].most, "%s, %d of 20 of a refresh on: %.1f%% again", c[i].name, k, r.again);
        }
      }
      printf("  %-32s %s: at worst %.1f%% of the refreshes again, %.1f%% of the frames never shown, %d drawn into while on show, shown %.1f ms after they came\n",
             c[i].name, way == WAY_130 ? "1.3.0" : way == WAY_140 ? "1.4.0" : "now  ", worst[way], never[way], torn[way], lag[way]);
    }
    if (i == 0)
      CHECK(worst[WAY_130] > 10 && torn[WAY_130] > 0, "1.3.0's code doesn't show report 644's repeats (%.1f%%)", worst[WAY_130]);
  }
}

int main(int argc, char **argv) {
  g_verbose = argc > 2;
  const char *what = argc > 1 ? argv[1] : "plays";
  if (!strcmp(what, "scenes")) {
    scenes();
  } else if (!strcmp(what, "paced")) {
    paced();
  } else {
    CHECK(made_refreshes(120, 60) == 2 && made_refreshes(120, 59) == 2 && made_refreshes(120, 62) == 2 && made_refreshes(120, 30) == 4 &&
              made_refreshes(120, 40) == 3 && made_refreshes(90, 45) == 2 && made_refreshes(120, 90) == 0 && made_refreshes(90, 90) == 0 &&
              made_refreshes(120, 118) == 0 && made_refreshes(120, 10) == 0 && made_refreshes(120, 0) == 0, "refreshes a frame");
    plays("60 of 120", 120, 60, 0, 0, 0, 4000, 0.02);
    plays("60 of 120, uneven", 120, 60, 2500, 0, 0, 4000, 0.15);
    plays("60 of 120, ahead", 120, 60, 0, 1, 0, 4000, 0.02);
    plays("30 of 120", 120, 30, 0, 0, 0, 4000, 0.02);
    plays("40 of 120", 120, 40, 0, 0, 0, 4000, 0.04);
    plays("45 of 90", 90, 45, 0, 0, 0, 4000, 0.02);
    plays("120 of 120", 120, 120, 0, 0, 0, 4000, 0.05);
    plays("90 of 90", 90, 90, 0, 0, 0, 4000, 0.05);
    plays("60 of 120, a cut every 10 frames", 120, 60, 0, 0, 10, 4000, 0.07);
    sweep();
    g_nap = 1000;
    printf("sleeps of 1 ms, as the console's are\n");
    sweep();
    plays("60 of 120, uneven by 4 ms", 120, 60, 4000, 0, 0, 4000, 0.05);
    plays("60 of 120, ahead, uneven by 4 ms", 120, 60, 4000, 1, 0, 4000, 0.05);
    for (int ahead = 0; ahead < 2; ahead++) {
      plays(ahead ? "62 of 120, ahead" : "62 of 120", 120, 62, 1000, ahead, 0, 3000, 0.06);
      plays(ahead ? "57 of 120, ahead" : "57 of 120", 120, 57, 1000, ahead, 0, 3000, 0.10);
      plays(ahead ? "52 of 120, ahead" : "52 of 120", 120, 52, 1000, ahead, 0, 3000, 0.30); /* 16 refreshes a second get nothing new */
      plays(ahead ? "59.94 of 120, ahead" : "59.94 of 120", 120, 59.94, 500, ahead, 0, 3000, 0.02);
      g_hitch = 50;
      plays(ahead ? "a hitch, ahead" : "a hitch", 120, 60, 0, ahead, 0, 3000, 0.15);
      g_hitch = 0, g_hand = 1;
      plays(ahead ? "a refresh in Hmd2, ahead" : "a refresh in Hmd2", 120, 60, 0, ahead, 0, 3000, 0.6);
      CHECK(g_made.off && !g_made.n, "an Hmd2 that takes its pictures later: not seen");
      g_hand = 0;
    }
  }
  printf("test_made (PS4) %s: %s\n", what, failures ? "FAILED" : "all ok");
  return failures != 0;
}
