// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's eye-picture filter (ps4/agent/filter.c: sharpen and FXAA for every PS VR game, from AstroBotVR2 pull
// request 19) on TGOVR's frames: a simulated GPU queue runs each command buffer's label writes and counts its
// dispatches. Off by default (no memory taken, nothing submitted); two eye pictures get a copy and a filter
// each (4 dispatches); one texture both eyes share is filtered once (2); a flat 2D frame and a frame whose
// eye pictures don't match the copy are left alone; the drawn part is clamped to the picture.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "agent.h"
#include "vr2.h"

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

void agent_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  printf("  log: ");
  vprintf(fmt, ap);
  printf("\n");
  va_end(ap);
}
static u64 g_clock = 1000;
static u64 clock_stub(void) { return g_clock += 10; }
static int usleep_stub(u32 us) { g_clock += us; return 0; }
u64 (*sceKernelGetProcessTime)(void) = clock_stub;
int (*sceKernelUsleep)(u32) = usleep_stub;
static int g_allocs;
void *vr2_dalloc(size_t size, size_t align) {
  void *p = 0;
  g_allocs++;
  return posix_memalign(&p, align, size) == 0 ? memset(p, 0, size) : 0;
}
int gen1_queue_ready(void) { return 1; }
void aniso_report(u64 now) { (void)now; }
/* the GPU: RELEASE_MEM (0x49) writes its value (or the clock), DISPATCH_DIRECT (0x15) counted */
static int g_submits, g_dispatches, g_last_dispatches;
static u32 g_last_w[4];
static u32 g_pass_us; /* between a buffer's first and last stamp, on a GPU clock of 3 ticks a microsecond */
static u32 g_ours_us, g_ours_n;
void perf_ours(u32 us) { g_ours_us = us, g_ours_n++; } /* perf.c: test_menu.c */
int gen1_submit_acb(const u32 *cb, u32 ndw) {
  g_submits++;
  g_last_dispatches = 0;
  u64 passed = 0;
  for (u32 i = 0; i < ndw;) {
    u32 h = cb[i], op = (h >> 8) & 0xff, len = ((h >> 16) & 0x3fff) + 2;
    if (op == 0x49) {
      u64 addr = cb[i + 3] | (u64)cb[i + 4] << 32;
      u32 sel = cb[i + 2] >> 29;
      if (sel == 1) *(volatile u32 *)addr = cb[i + 5];
      if (sel == 3) *(volatile u64 *)addr = (g_clock + passed) * 3, passed = g_pass_us;
    }
    if (op == 0x15) {
      if (g_last_dispatches < 4) g_last_w[g_last_dispatches] = cb[i + 1];
      g_dispatches++, g_last_dispatches++;
    }
    i += len;
  }
  return 0;
}
/* vr2.c's, for the compare view: the window an eye's mapping covers */
void vr_eye_window(const struct vr_layer *l, int eye, struct eye_window *w) {
  memset(w, 0, sizeof *w);
  w->x = eye * 1000u, w->w = 1000;
}
void vr2_nap(u32 us) { sceKernelUsleep(us); } /* vr2.c's: test_made.c */
#include "filter.c"
/* Hmd2's eye tracker: nothing valid before its start; a new sample each 8 ms */
struct vr_state g_vr;
static u32 g_refreshes;
static int g_gaze_on, g_gaze_starts;
static float g_look[2];
u32 gen1_refreshes(void) { return g_refreshes; }
int vr2_hmd_handle(void) { return 7; }
static int gaze_start_stub(void) { g_gaze_starts++; return 0; }
static int gaze_get_stub(const void *param, void *result) {
  u8 *r = result;
  if (*(const u32 *)param != 0x10 || *(const s32 *)((const u8 *)param + 4) != 7 || *(u32 *)r != 0x38)
    return -1;
  const float l = 1 / sqrtf(g_look[0] * g_look[0] + g_look[1] * g_look[1] + 1);
  const float d[3] = {g_look[0] * l, g_look[1] * l, -l};
  *(u64 *)(r + 8) = g_clock / 8000;
  *(u32 *)(r + 0x10) = g_gaze_starts && g_gaze_on;
  memcpy(r + 0x14, d, 12);
  return 0;
}
int (*sceHmd2GazeGetResult)(const void *, void *) = gaze_get_stub;
int (*sceHmd2InternalGazeStart)(void) = gaze_start_stub;
int g_told;
void vr2_notify(const char *msg) { g_told += strstr(msg, "eye tracking is off") != 0; }
static int attr_stub(void *a) { (void)a; return 0; }
static int stack_stub(void *a, size_t n) { (void)a, (void)n; return 0; }
static int thread_stub(void *t, const void *a, void *(*fn)(void *), void *arg, const char *name) {
  (void)t, (void)a, (void)name;
  fn(arg);
  return 0;
}
int (*scePthreadAttrInit)(void *) = attr_stub, (*scePthreadAttrDestroy)(void *) = attr_stub;
int (*scePthreadAttrSetstacksize)(void *, size_t) = stack_stub;
int (*scePthreadCreate)(void *, const void *, void *(*)(void *), void *, const char *) = thread_stub;
#include "gaze.c"

/* a GCN T#: 2D, 8_8_8_8 (10), the base address, width x height, pitch, tiling 13 */
static void tsharp(u32 t[8], u64 base, u32 w, u32 h) {
  memset(t, 0, 32);
  t[0] = (u32)(base >> 8);
  t[1] = (u32)((base >> 40) & 0xff) | (10u << 20);
  t[2] = (w - 1) | ((h - 1) << 14);
  t[3] = (9u << 28) | (13u << 20);
  t[4] = (w - 1) << 13;
}
static void frame(struct vr_frame *f, u64 left, u64 right, u32 w, u32 h, u32 kind) {
  memset(f, 0, sizeof *f);
  f->nlayers = 1;
  f->layer[0].kind = kind;
  tsharp(f->layer[0].tsharp[0], left, w, h);
  tsharp(f->layer[0].tsharp[1], right, w, h);
}
static void reset(float sharp, float fxaa) {
  memset(&g_f, 0, sizeof g_f);
  vrset_defaults(g_vrset.v);
  g_vrset.n = VRSET_N, g_vrset.v[VRSET_SHARPEN] = sharp, g_vrset.v[VRSET_SMOOTH] = fxaa;
  g_submits = g_dispatches = g_allocs = 0;
}

int main(void) {
  struct vr_frame f;
  reset(0, 0);
  frame(&f, 0x10000000, 0x20000000, 1440, 1536, LAYER_EYES);
  for (int i = 0; i < 10; i++)
    filter_frame(&f, 1440, 1536);
  EXPECT("off by default: no memory, nothing submitted", g_allocs == 0 && g_submits == 0);

  reset(0.5f, 0);
  for (int i = 0; i < 6; i++)
    filter_frame(&f, 1440, 1536);
  printf("  %d submits, %d dispatches\n", g_submits, g_dispatches);
  EXPECT("two eye pictures: every frame a copy and a filter for each (4 dispatches)", g_submits == 6 && g_dispatches == 24);
  EXPECT("the dispatch covers the drawn part (1440 / 8 groups)", g_last_w[1] == 180);

  g_pass_us = 420, g_ours_n = 0;
  filter_frame(&f, 1440, 1536), g_clock += 2000000; /* the GPU's clock is measured against the console's for a second */
  for (int i = 0; i < 20; i++)
    filter_frame(&f, 1440, 1536), g_clock += 11111;
  printf("  %u passes of %u us for the performance view\n", g_ours_n, g_ours_us);
  EXPECT("a pass's GPU time goes to the performance view in microseconds", g_ours_n >= 15 && g_ours_n <= 20 && g_ours_us >= 415 && g_ours_us <= 425);
  g_pass_us = 0;

  reset(0.5f, 0.5f);
  frame(&f, 0x10000000, 0x10000000, 2048, 1024, LAYER_EYES); /* both eyes side by side in one texture */
  for (int i = 0; i < 4; i++)
    filter_frame(&f, 1000, 1000);
  EXPECT("one texture for both eyes: filtered once a frame (2 dispatches), all of it", g_submits == 4 &&
         g_dispatches == 8 && g_last_w[0] == 2048 / 8);

  reset(0.5f, 0);
  frame(&f, 0x10000000, 0x20000000, 1440, 1536, LAYER_SCREEN);
  filter_frame(&f, 1440, 1536);
  EXPECT("a flat 2D frame: left alone", g_submits == 0);

  reset(0.5f, 0);
  frame(&f, 0x10000000, 0x20000000, 1440, 1536, LAYER_EYES);
  filter_frame(&f, 1440, 1536);
  int before = g_submits;
  tsharp(f.layer[0].tsharp[1], 0x20000000, 1280, 1536); /* the right eye a different size */
  filter_frame(&f, 1440, 1536);
  EXPECT("an eye picture unlike the copy's: left alone", g_submits == before);

  reset(0.5f, 0);
  frame(&f, 0x10000000, 0x20000000, 1440, 1536, LAYER_EYES);
  filter_frame(&f, 5000, 9000);
  EXPECT("a drawn part past the picture is clamped to it", g_submits == 1 && g_last_w[1] == 180);

  /* live: off, on, off again, another strength; the settings the payload never wrote are the defaults */
  reset(0, 0);
  frame(&f, 0x10000000, 0x20000000, 1440, 1536, LAYER_EYES);
  filter_frame(&f, 1440, 1536);
  g_vrset.v[VRSET_SMOOTH] = 2;
  filter_frame(&f, 1440, 1536);
  const struct consts *c = &slot(1)->k[0][1];
  EXPECT("switched on in a running game: this frame on, high quality", g_submits == 1 && c->fxaa == 1 && c->quality == 1 && c->sharp == 0);
  g_vrset.v[VRSET_SMOOTH] = 0;
  filter_frame(&f, 1440, 1536);
  EXPECT("and off again: nothing submitted", g_submits == 1);
  g_vrset.v[VRSET_SHARPEN] = 0.75f, g_vrset.v[VRSET_SMOOTH] = 0.5f;
  filter_frame(&f, 1440, 1536);
  c = &slot(0)->k[1][1];
  EXPECT("another strength, the right eye", g_submits == 2 && c->sharp == 0.75f && c->fxaa == 0.5f && !c->quality && c->split[0] == 0 && c->split[1] == 0);
  g_vrset.n = 0;
  filter_frame(&f, 1440, 1536);
  EXPECT("no settings from the payload: off", g_submits == 2);

  /* the compare view: each eye's straight ahead; one shared texture has both, from the right eye's window on */
  reset(1, 0);
  g_vrset.v[VRSET_COMPARE] = 1;
  f.layer[0].uv[0].offset_x = 0.45f, f.layer[0].uv[1].offset_x = 0.55f;
  filter_frame(&f, 1440, 1536);
  const struct consts *l = &slot(1)->k[0][1], *r = &slot(1)->k[1][1], *k;
  EXPECT("compare, two pictures: each at its own middle", l->split[0] == 0.45f * 1440 && l->split[1] == l->split[0] &&
         r->split[0] == 0.55f * 1440 && r->split[1] == r->split[0] && !l->mid && !r->mid);
  reset(1, 0);
  g_vrset.v[VRSET_COMPARE] = 1;
  frame(&f, 0x10000000, 0x10000000, 2000, 1000, LAYER_EYES);
  f.layer[0].uv[0].offset_x = 0.24f, f.layer[0].uv[1].offset_x = 0.77f;
  filter_frame(&f, 2000, 1000);
  l = &slot(1)->k[0][1];
  EXPECT("compare, one shared picture: both middles", l->split[0] == 0.24f * 2000 && l->split[1] == 0.77f * 2000 && l->mid == 1000);

  /* the sharp area: off, the middle, where the player looks */
  reset(1, 0);
  frame(&f, 0x10000000, 0x20000000, 1440, 1536, LAYER_EYES);
  for (int e = 0; e < 2; e++)
    f.layer[0].uv[e] = (struct hmd_eye_uv){.scale_x = 0.42f, .scale_y = 0.4f, .offset_x = e ? 0.49f : 0.51f, .offset_y = 0.5f};
  filter_frame(&f, 1440, 1536);
  k = &slot(1)->k[1][1];
  EXPECT("no area asked for: everywhere", k->area[2] == 0 && k->area[3] == -1 && !g_gaze_starts);
  g_vrset.v[VRSET_AREA] = 2, g_vrset.v[VRSET_AREASIZE] = 15;
  filter_frame(&f, 1440, 1536);
  k = &slot(0)->k[1][1];
  float want[4];
  gaze_cone_at(want, 0, 0, 15);
  EXPECT("the middle: its cone, the eye tracker left alone", !memcmp(k->area, want, sizeof want) && !g_gaze_starts);
  /* a pixel's tangents go back to its place in the picture, in each eye */
  int back = 0;
  for (int e = 0; e < 2; e++)
    for (int i = 0; i < 2; i++) {
      const struct consts *q = &slot(0)->k[e][1];
      const float tx = q->view[i][0] + 700.5f * q->view[i][2], ty = q->view[i][1] + 300.5f * q->view[i][3];
      back += fabsf((tx * 0.42f + f.layer[0].uv[e].offset_x) * 1440 - 700.5f) < 0.01f && fabsf((ty * 0.4f + 0.5f) * 1536 - 300.5f) < 0.01f;
    }
  EXPECT("a pixel's way out of the eye is the game's own mapping", back == 4);
  g_vrset.v[VRSET_AREA] = 1, g_gaze_on = 1, g_look[0] = 0.3f, g_look[1] = 0.2f;
  for (int i = 0; i < 1000; i++, g_clock += 11000)
    filter_frame(&f, 1440, 1536);
  EXPECT("not started before the headset has shown pictures for 2 s", !g_gaze_starts);
  g_refreshes = 240;
  for (int i = 0; i < 400; i++, g_clock += 11000)
    filter_frame(&f, 1440, 1536);
  EXPECT("nor before it has been worn for 5 s", !g_gaze_starts);
  EXPECT("hand tracking takes the cameras", cameras_take() && !cameras_take());
  for (int i = 0; i < 300; i++, g_clock += 11000)
    filter_frame(&f, 1440, 1536);
  EXPECT("no eye tracking beside hand tracking's start", !g_gaze_starts);
  cameras_give(1);
  for (int i = 0; i < 400; i++, g_clock += 11000)
    filter_frame(&f, 1440, 1536);
  EXPECT("nor within 5 s of it", !g_gaze_starts && !cameras_calm(g_clock));
  for (int i = 0; i < 600; i++, g_clock += 11000)
    filter_frame(&f, 1440, 1536);
  EXPECT("then started, once", g_gaze_starts == 1);
  k = &slot(g_f.seq % NSLOT)->k[0][1];
  gaze_cone_at(want, 0.3f, -0.2f, 15);
  EXPECT("the cone where the player looks (y down)", fabsf(k->area[0] - want[0]) < 0.01f && fabsf(k->area[1] - want[1]) < 0.01f && fabsf(k->area[3] - want[3]) < 0.01f);
  float a1[4], a2[4];
  g_look[0] = -0.5f;
  gaze_area(a1), gaze_area(a2);
  EXPECT("asked twice in a frame: the same area", !memcmp(a1, a2, sizeof a1) && a1[0] < 0);
  g_gaze_on = 0;
  for (int i = 0; i < 120; i++, g_clock += 11000)
    filter_frame(&f, 1440, 1536);
  k = &slot(g_f.seq % NSLOT)->k[0][1];
  gaze_cone_at(want, 0, 0, 15 + GAZE_WIDER);
  EXPECT("the eyes lost: the middle, wider", fabsf(k->area[0]) < 1e-6f && fabsf(k->area[3] - want[3]) < 0.01f);
  EXPECT("eyes that were seen once: nothing said about the setting", !g_told);
  memset(&g_gz, 0, sizeof g_gz);
  for (int i = 0; i < 4000; i++, g_clock += 11000)
    filter_frame(&f, 1440, 1536);
  EXPECT("never a sample: the player is told, once", g_told == 1);
  /* both eyes in one texture, the right eye's picture on the left */
  g_vrset.v[VRSET_AREA] = 2;
  frame(&f, 0x10000000, 0x10000000, 1440, 1536, LAYER_EYES);
  f.layer[0].uv[0] = (struct hmd_eye_uv){.scale_x = 0.2f, .scale_y = -0.4f, .offset_x = 0.24f, .offset_y = 0.5f};
  f.layer[0].uv[1] = (struct hmd_eye_uv){.scale_x = 0.2f, .scale_y = -0.4f, .offset_x = 0.77f, .offset_y = 0.5f};
  filter_frame(&f, 1440, 1536);
  k = &slot(g_f.seq % NSLOT)->k[0][1];
  EXPECT("one shared picture: each half by its own eye, upside down too", k->mid == 1000 && fabsf(k->view[0][0] + 0.24f / 0.2f) < 1e-5f &&
         fabsf(k->view[1][0] + 0.77f / 0.2f) < 1e-5f && k->view[0][3] < 0 && fabsf(k->view[0][1] - 1.25f) < 1e-5f);
  f.layer[0].uv[0].scale_x = 0;
  filter_frame(&f, 1440, 1536);
  k = &slot(g_f.seq % NSLOT)->k[0][1];
  EXPECT("a game without a mapping: everywhere", k->area[2] == 0 && k->area[3] == -1);

  printf("%s: test_filter_frame\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
