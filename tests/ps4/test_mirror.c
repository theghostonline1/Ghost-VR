/* The TV mirror (ps4/agent/mirror.c, the real file) on the host: a game that hands frames over, the GPU queue it shares
 * with the compositor, and a TV port that takes so many flips a second and has room for so many more.
 *
 * Blood & Truth (reports 644 on 1.3.0, 652 on 1.4.0, the showcase clip): the port takes 30 a second, the mirror sent more;
 * the queue was full (0x80290012) and the mirror drew into buffers still queued or on the TV. In the clip 130 of 1825
 * frames are nearer to an older one than to the one before, and others are cut across. -DOLD: mirror.c as 1.4.0 has it.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "agent.h"
#include "vr2.h"

static int failures, g_verbose;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static char g_log[4096];
void agent_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_log);
  if (n < sizeof g_log - 300)
    vsnprintf(g_log + n, 300, fmt, ap), strcat(g_log, "\n");
  va_end(ap);
}

/* ---------------------------------------------------------------- the clock and everything that goes on with it */
struct vr_state g_vr;
struct agent_shared g_shared;
static u64 g_clock;
static u64 g_end;
static struct { u64 period, next, jitter; int n, textures; u64 gpu; int labels; } g_game;
static int g_tex[4];              /* the frame in each of the game's textures; -1 while its GPU draws into it */
static u64 g_label[4];
static u64 g_drawn_at[4];
static struct { u64 period, next; int queue[16], n, depth, on; } g_tv; /* buffers */
static int g_buf[3] = {-1, -1, -1}; /* the game's frame each of the mirror's buffers has */
static int g_drawing = -1;          /* the buffer the GPU draws into */
static u64 g_busy;                  /* how long the compositor keeps the GPU queue */
static u8 *g_mem[8];
static int g_mems;
static int g_seen[20000], g_nseen, g_cut, g_refused, g_overwrote, g_half_drawn;

static void scanout(void) { /* the TV's next refresh */
  if (g_tv.n) {
    g_tv.on = g_tv.queue[0];
    memmove(g_tv.queue, g_tv.queue + 1, sizeof(int) * (size_t)--g_tv.n);
  }
  if (g_tv.on >= 0 && g_nseen < 20000)
    g_seen[g_nseen++] = g_buf[g_tv.on];
}
static void hand_over(void) {
  const int n = ++g_game.n, t = n % g_game.textures, next = (n + 1) % g_game.textures;
  struct vr_frame f;
  memset(&f, 0, sizeof f);
  f.nlayers = 1, f.layer[0].kind = LAYER_EYES;
  f.layer[0].uv[0].scale_x = f.layer[0].uv[0].scale_y = 0.4f;
  f.layer[0].tsharp[0][0] = (u32)t + 1;
  f.layer[0].tsharp[0][2] = 1439 | 1631u << 14;
  f.flip_arg = n;
  g_drawn_at[t] = g_game.labels ? g_clock + g_game.gpu : g_clock;
  g_tex[t] = g_game.labels ? -1 : n;
  if (g_game.labels)
    g_label[t] = 0, f.label = &g_label[t], f.label_at_start = 0;
  g_vr.frame[(g_vr.frame_w + 1) & 3] = f;
  g_vr.frame_w++;
  if (!g_game.labels)
    g_tex[next] = g_game.textures > 1 ? -1 : g_tex[next]; /* from now on the next one is drawn into its texture */
  g_game.next += g_game.period + (u64)(g_game.jitter ? (u64)rand() % g_game.jitter : 0) - g_game.jitter / 2;
}
static void until(u64 t) {
  for (;;) {
    u64 at = g_tv.next < g_game.next ? g_tv.next : g_game.next;
    int lab = -1;
    for (int i = 0; i < 4; i++)
      if (g_game.labels && g_tex[i] == -1 && g_drawn_at[i] && g_drawn_at[i] < at)
        at = g_drawn_at[i], lab = i;
    if (at > t)
      break;
    g_clock = at;
    if (lab >= 0)
      g_tex[lab] = g_game.n, g_label[lab] = 1, g_drawn_at[lab] = 0;
    else if (at == g_tv.next)
      scanout(), g_tv.next += g_tv.period;
    else
      hand_over();
  }
  g_clock = t;
  if (g_clock > g_end)
    g_shared.cmd = CMD_QUIT;
}
static u64 clock_stub(void) { return g_clock; }
static int usleep_stub(u32 us) { until(g_clock + (us < 1000 ? 1000 : us)); return 0; } /* a short sleep lasts 1 ms there */
u64 (*sceKernelGetProcessTime)(void) = clock_stub;
int (*sceKernelUsleep)(u32) = usleep_stub;

/* ---------------------------------------------------------------- the port and the queue */
static int submit_flip(int port, int index, int mode, s64 arg) {
  (void)port, (void)mode, (void)arg;
  if (g_tv.n >= g_tv.depth)
    return g_refused++, (int)0x80290012;
  g_tv.queue[g_tv.n++] = index - 4;
  return 0;
}
int (*sceVideoOutSubmitFlip)(int, int, int, s64) = submit_flip;
static int g_no_status;
static int flip_status(int port, u64 *st) {
  (void)port;
  if (g_no_status)
    return (int)0x80290001;
  memset(st, 0, 64);
  st[6] = (u64)(u32)g_tv.n << 32;
  st[7] = (u32)(g_tv.on + 4);
  return 0;
}
int (*sceVideoOutGetFlipStatus)(int, u64 *) = flip_status;
s32 hooks_register_buffers(s32 port, s32 start, void *const *addrs, s32 n, const void *attr) {
  (void)port, (void)start, (void)addrs, (void)n, (void)attr;
  return 0;
}
int social_frame(void **addr, const u32 **attr) { (void)addr, (void)attr; return 0; }
int gen1_queue_ready(void) { return 1; }
void gen1_log_last(const char *why) { (void)why; }
void *vr2_dalloc(size_t size, size_t align) {
  void *p = 0;
  if (posix_memalign(&p, align, size))
    return 0;
  if (g_mems < 8)
    g_mem[g_mems++] = p;
  return memset(p, 0, size < 0x10000 ? size : 0x10000);
}
u32 tsharp_width(const u32 *t) { return (t[2] & 0x3fff) + 1; } /* vr2.c's */
#ifndef OLD
/* a console run's picture of both eyes (core/standin.h): standin.c's globals and vr2.c's eye window, as stand-ins */
#include "standin.h"
standin_in g_standin;
standin_out g_standin_out;
int standin_shot_wanted(void) { return g_standin.on && g_standin.shot_ask != g_standin_out.shot_done; }
static struct eye_window g_ew[2];
void vr_eye_window(const struct vr_layer *l, int eye, struct eye_window *o) { (void)l, *o = g_ew[eye & 1]; }
u32 tsharp_height(const u32 *t) { return ((t[2] >> 14) & 0x3fff) + 1; }
static struct { u64 out; float u0, du, v0, dv; u32 gx, gy, pitch, tex; } g_sd[4];
static int g_sdn;
#endif
/* mirror_start's thread: play() runs mirror_thread itself */
int (*scePthreadAttrInit)(void *), (*scePthreadAttrDestroy)(void *), (*scePthreadAttrSetstacksize)(void *, size_t);
int (*scePthreadCreate)(void *, const void *, void *(*)(void *), void *, const char *);
int gen1_submit_acb(const u32 *cb, u32 ndw);
#ifdef OLD
#include "mirror_old.inc"
#else
#include "../../ps4/agent/mirror.c"
#endif
int gen1_submit_acb(const u32 *cb, u32 ndw) {
  (void)cb;
  const struct consts *k = (const struct consts *)(g_m.mem + 0x1000);
  const u64 out = (u64)k->vsharp[0] | (u64)(k->vsharp[1] & 0xffff) << 32;
  int b = -1;
  for (int i = 0; i < NBUF; i++)
    if ((u64)g_m.buf[i] == out)
      b = i;
#ifndef OLD
  if (b < 0 && g_shot && out >= (u64)g_shot && out < (u64)g_shot + SHOT_W * SHOT_EYE_H * 4 && g_sdn < 4) {
    for (u32 i = 0; i + 3 < ndw; i++)
      if (cb[i] == 0xc0031500u) /* DISPATCH_DIRECT: groups x, y */
        g_sd[g_sdn].gx = cb[i + 1], g_sd[g_sdn].gy = cb[i + 2];
    g_sd[g_sdn].out = out, g_sd[g_sdn].u0 = k->u0, g_sd[g_sdn].du = k->du, g_sd[g_sdn].v0 = k->v0;
    g_sd[g_sdn].dv = k->dv, g_sd[g_sdn].pitch = k->pitch, g_sd[g_sdn].tex = k->tsharp[0];
    g_sdn++;
    *(volatile u32 *)(g_m.mem + 0x3000) = cb[ndw - 2];
    return 0;
  }
#endif
  if (b < 0)
    return -1;
  for (int i = 0; i < g_tv.n; i++)
    g_overwrote += g_tv.queue[i] == b;
  until(g_clock + g_busy);              /* the compositor's passes first */
  g_cut += g_tv.on == b;                /* the TV is showing it */
  const int t = (int)k->tsharp[0] - 1, had = g_tex[t];
  until(g_clock + 400);
  g_half_drawn += had < 0;
  g_buf[b] = had < 0 ? g_buf[b] : had;
  *(volatile u32 *)(g_m.mem + 0x3000) = cb[ndw - 2]; /* RELEASE_MEM's value */
  return 0;
}

static void play(const char *name, u32 fps, u32 tv, u64 busy, int labels, double least) {
  for (int i = 0; i < g_mems; i++)
    free(g_mem[i]);
  g_mems = 0;
  memset(&g_vr, 0, sizeof g_vr), memset(&g_m, 0, sizeof g_m), memset(&g_shared, 0, sizeof g_shared), memset(&g_tv, 0, sizeof g_tv);
  g_vr.vr_active = 1, g_vr.main_last_index = 3;
  g_clock = 1000000, g_end = g_clock + 30000000;
  memset(g_drawn_at, 0, sizeof g_drawn_at);
  for (int i = 0; i < 3; i++)
    g_buf[i] = -1;
  g_game.period = 1001000 / fps, g_game.next = g_clock + 5000, g_game.jitter = 900, g_game.n = 0, g_game.textures = 2;
  g_game.labels = labels, g_game.gpu = 5000;
  g_tv.period = 1001000 / tv, g_tv.next = g_clock + 7000, g_tv.depth = 8, g_tv.on = -1;
  g_busy = busy, g_nseen = g_cut = g_refused = g_overwrote = g_half_drawn = 0;
  g_log[0] = 0;
  srand(5);
  static const u32 attr[10] = {0x80000000u, 1, 0, 1920, 1080, 1920, 0, 0, 0, 0};
  g_m.port = -1;
  mirror_note_port(0x100, attr);
  mirror_thread(0);
  int back = 0, again = 0, pictures = 0;
  for (int i = 1; i < g_nseen; i++)
    back += g_seen[i] < g_seen[i - 1], again += g_seen[i] == g_seen[i - 1], pictures += g_seen[i] != g_seen[i - 1];
  const double a_second = pictures / 30.0;
  printf("  %-44s %d refreshes, %.1f new pictures a second, %d older than the one before, %d drawn into on the TV, %d while queued, "
         "%d half drawn, %d flips refused\n", name, g_nseen, a_second, back, g_cut, g_overwrote, g_half_drawn, g_refused);
  if (g_verbose)
    printf("%s", g_log);
#ifdef OLD
  (void)least;
  if (tv == 30 && !labels && !g_no_status)
    CHECK(back > 10 && g_cut > 100 && g_overwrote > 100 && g_refused, "1.4.0's mirror doesn't show the clip's older and cut pictures: %d, %d", back, g_cut);
#else
  CHECK(!back, "%s: %d pictures older than the one before", name, back);
  CHECK(!g_cut && !g_overwrote, "%s: %d drawn into on the TV, %d while queued", name, g_cut, g_overwrote);
  CHECK(!g_half_drawn, "%s: %d half drawn", name, g_half_drawn);
  CHECK(a_second >= least, "%s: %.1f new pictures a second", name, a_second);
#endif
}

#ifndef OLD
static int near(float a, float b) { return a - b < 1e-6f && b - a < 1e-6f; }

/* A run asks for a picture (core/standin.h): each eye's whole window goes into its half of one 1920 x 1080 buffer. */
static void shot(void) {
  u8 *mem = vr2_dalloc(0x10000, 0x10000);
  g_m.mem = mem;
  struct consts *k = (struct consts *)(mem + 0x1000);
  u32 *cb = (u32 *)(mem + 0x2000), seq = 0;
  volatile u32 *label = (volatile u32 *)(mem + 0x3000);
  struct vr_frame f;
  memset(&f, 0, sizeof f);
  for (int e = 0; e < 2; e++) /* one 1920 x 1080 texture, side by side */
    f.layer[0].tsharp[e][0] = 7, f.layer[0].tsharp[e][2] = (1920 - 1) | ((1080 - 1) << 14);
  g_ew[0] = (struct eye_window){0, 0, 960, 1080, 1, 1, 1, 1};
  g_ew[1] = (struct eye_window){960, 0, 960, 1080, 1, 1, 1, 1};
  CHECK(!standin_shot_wanted(), "no run: no picture wanted");
  g_standin.on = 1, g_standin.shot_ask = 1;
  CHECK(standin_shot_wanted(), "asked");
  g_sdn = 0;
  shot_take(mem, k, cb, label, &seq, &f);
  CHECK(g_standin_out.shot_done == 1 && g_standin_out.shot_err == STANDIN_SHOT_OK, "taken: done %u err %d",
        g_standin_out.shot_done, g_standin_out.shot_err);
  CHECK(!standin_shot_wanted(), "given");
  CHECK(g_standin_out.shot_w == 1920 && g_standin_out.shot_h == 1080 && g_standin_out.shot_pitch == 1920 &&
        g_standin_out.shot_at == (u64)g_shot, "the picture's size and place");
  CHECK(g_sdn == 2, "%d dispatches, not one an eye", g_sdn);
  CHECK(g_sd[0].out == (u64)g_shot && g_sd[1].out == (u64)g_shot + 960 * 4, "each eye in its half");
  for (int e = 0; e < 2; e++) {
    CHECK(g_sd[e].gx == 120 && g_sd[e].gy == 135, "eye %d: %u x %u groups", e, g_sd[e].gx, g_sd[e].gy);
    CHECK(g_sd[e].pitch == 1920 * 4, "eye %d: pitch %u", e, g_sd[e].pitch);
    CHECK(near(g_sd[e].du, 1.0f / 1920) && near(g_sd[e].dv, 1.0f / 1080), "eye %d: one texel a pixel", e);
    CHECK(near(g_sd[e].u0, (e ? 0.5f : 0.0f) + 0.5f / 1920) && near(g_sd[e].v0, 0.5f / 1080),
          "eye %d: from its window's corner (u0 %f v0 %f)", e, g_sd[e].u0, g_sd[e].v0);
  }
  /* a 2D picture in VR: all of it, in both halves, said so */
  f.layer[0].kind = LAYER_SCREEN;
  g_standin.shot_ask = 2, g_sdn = 0;
  shot_take(mem, k, cb, label, &seq, &f);
  CHECK(g_standin_out.shot_done == 2 && g_standin_out.shot_err == STANDIN_SHOT_FLAT && g_sdn == 2 &&
        near(g_sd[1].u0, 1.0f / 1920) && near(g_sd[1].du, 2.0f / 1920), "flat: the whole screen in each half");
  /* an eye with nothing in it */
  f.layer[0].kind = LAYER_EYES;
  g_ew[1].w = 0;
  g_standin.shot_ask = 3, g_sdn = 0;
  shot_take(mem, k, cb, label, &seq, &f);
  CHECK(g_standin_out.shot_done == 3 && g_standin_out.shot_err == STANDIN_SHOT_NO_FRAME, "an empty eye: no picture");
  g_standin.on = 0;
  g_m.mem = NULL;
}
#endif

int main(int argc, char **argv) {
  (void)argv;
  g_verbose = argc > 1;
  play("90 fps, the port takes 30 (644)", 90, 30, 2000, 0, 29);
  play("60 fps, the port takes 30 (652)", 60, 30, 2000, 0, 29);
  play("90 fps, the port takes 60", 90, 60, 2000, 0, 40);
  play("60 fps, the port takes 60", 60, 60, 2000, 0, 30);
  play("120 fps, the port takes 60", 120, 60, 1000, 0, 40);
  play("90 fps, the port takes 60, a busy GPU", 90, 60, 6000, 0, 20);
  play("60 fps, 60, handed over before it is drawn", 60, 60, 1000, 1, 28);
#ifndef OLD
  shot();
  g_no_status = 1;
  play("a port that doesn't say what is pending", 60, 60, 2000, 0, 25);
#endif
#ifdef OLD
  printf("test_mirror on 1.4.0's: %s\n", failures ? "FAILED" : "the clip's older pictures are there");
#else
  printf("test_mirror: %s\n", failures ? "FAILED" : "all ok");
#endif
  return failures != 0;
}
