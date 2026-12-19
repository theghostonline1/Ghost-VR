// SPDX-License-Identifier: GPL-3.0-or-later
// The settings menu in the headset for PS4 PS VR games: the agent's own menu.c and compose.c, with the GPU code they set
// up (ps4/gpu/compose.c, built for the host) run on the textures their descriptors point at, and the payload's side
// that writes what the player kept (main.c vr_settings_kept, vr_settings_tick: menu_payload.inc, cut out by run.sh).
//  - closed: the picture as without a menu; open: the panel in both eyes at the same place in the room, checked ray by
//    ray, the rest of the picture untouched; it stays there when the head turns, and follows a player who turned away
//  - the game's controllers: nothing but the poses while it is open, also the press that closes it
//  - a change is in force at once, and off the panel itself; kept = in the game's vr.ini by way of the payload; undone
//    and not answered = as before
//  - the performance view (perf.c, core/perf.h) in the same place of the compositor: ray by ray in front of the head,
//    beside the menu, with a controller turned over, from the app's switch and the console's sensors (main.c perf_tick)
//  - a flat 2D VR title, a game that stops sending pictures, no memory, and switched off on the game's page
// With a second argument: the composed left eye as a .ppm there.
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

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
static u64 g_clock = 5000000;
static u64 time_stub(void) { return g_clock += 3; }
static int usleep_stub(u32 us) { g_clock += us; return 0; }
int (*sceKernelUsleep)(u32) = (int (*)(u32))usleep_stub;
u64 (*sceKernelGetProcessTime)(void) = time_stub;
struct vr_state g_vr;
struct agent_header tgovr_hdr;
int agent_snprintf(char *out, size_t n, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(out, n, fmt, ap);
  va_end(ap);
  return r;
}
u32 vr_profile(void) { return PROFILE_PSVR2_FOV; }
size_t vr2_room(void) { return (size_t)320 << 20; }
int vr2_has_reserve(void) { return 1; }
static int g_no_memory;
void *vr2_dalloc(size_t size, size_t align) {
  if (g_no_memory)
    return 0;
  void *p = aligned_alloc(align, (size + align - 1) / align * align);
  return memset(p, 0, size);
}
void gen1_note_game_tsharp(const u32 *t) { (void)t; }
int gen1_queue_ready(void) { return 1; }
static float g_cone[2]; /* the blinders (comfort.c, tested by itself) */
void comfort_cone(int flat, float out[2]) { out[0] = flat ? 0 : g_cone[0], out[1] = flat ? 0 : g_cone[1]; }
void gaze_area(float out[4]) { out[0] = out[1] = out[2] = 0, out[3] = -1; }
void gen1_log_last(const char *why) { (void)why; }
volatile u32 g_frames_again_pct;
int psvr1_visible(int eye, int ch, float tx, float ty) { (void)eye, (void)ch, (void)tx, (void)ty; return 1; }
u64 tsharp_base(const u32 *t) { return ((u64)t[0] | ((u64)(t[1] & 0xff) << 32)) << 8; }
u32 tsharp_width(const u32 *t) { return (t[2] & 0x3fff) + 1; }
u32 tsharp_height(const u32 *t) { return ((t[2] >> 14) & 0x3fff) + 1; }
void vr_eye_window(const struct vr_layer *l, int eye, struct eye_window *w) {
  memset(w, 0, sizeof *w);
  w->w = tsharp_width(l->tsharp[eye]), w->h = tsharp_height(l->tsharp[eye]);
}
vrset_live g_vrset; /* filter.c's */
/* the seat: game space is VrTracker2's, turned and moved */
static const float SEAT[3] = {0.3f, 1.1f, -0.4f};
void vr_game_to_tracker(const struct pose *g, float p[3], float q[4]) {
  const float s = sinf(0.2f), c = cosf(0.2f), S = sinf(0.4f), C = cosf(0.4f), *a = g->rot, *v = g->pos;
  p[0] = SEAT[0] + C * v[0] + S * v[2], p[1] = SEAT[1] + v[1], p[2] = SEAT[2] - S * v[0] + C * v[2];
  q[0] = c * a[0] + s * a[2], q[1] = c * a[1] + s * a[3], q[2] = c * a[2] - s * a[0], q[3] = c * a[3] - s * a[1];
}
static int g_recentres;
void vr_request_recenter(const char *why) { (void)why; g_recentres++; }
static int g_tests;
void feel_test(void) { g_tests++; } /* feel.c, tested by itself */
static int g_engine_of; /* what graphics.c found in this game (tested by itself) */
int graphics_engine(void) { return g_engine_of; }
/* the Sense pair, as sense.c's read hands it on */
static struct sense_state g_sense[2];
int sense_read(int side, u64 time, struct sense_state *out) {
  (void)time;
  *out = g_sense[side];
  if (out->connected)
    perf_sense(side, out), menu_sense(side, out);
  buttons_sense(side, out);
  return out->connected;
}
int gen1_submit_acb(const u32 *cb, u32 ndw);
static u32 g_flips; /* pictures the headset showed */
void gen1_flip_counts(u32 *refreshes, u32 *shown, u32 *again) { *refreshes = *shown = g_flips, *again = 0; }
#include "perf.c"
void vr2_nap(u32 us) { sceKernelUsleep(us); } /* vr2.c's: test_made.c */
size_t made_bytes(u32 w, u32 h) { (void)w, (void)h; return 0; }
void *vr2_spare_take(size_t size) { return 0; } /* vr2.c's: test_dmem_slot.c */
#include "compose.c"
#include "menu.c"
#include "buttons.c"

/* -- the GPU -------------------------------------------------------------------------------------------------- */
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int4 __attribute__((ext_vector_type(4)));
typedef int int8 __attribute__((ext_vector_type(8)));
void compose_host(const void *k, int x, int y);

enum { g_step = 9 }; /* every g_step-th pixel across and down is run */
static int g_draw;   /* ... in the frames whose picture is looked at */
static struct cc g_ran[2];
static int g_bad_read;

static void tdec(int8 t, u8 **p, u32 *w, u32 *h, u32 *pitch, u32 *fmt) {
  u32 v[8];
  memcpy(v, &t, 32);
  *p = (u8 *)tsharp_base(v), *w = tsharp_width(v), *h = tsharp_height(v);
  *pitch = ((v[4] >> 13) & 0x3fff) + 1, *fmt = (v[1] >> 20) & 0x3f;
}
float4 LOAD_host(int8 t, int x, int y) {
  u8 *p;
  u32 w, h, pitch, fmt;
  tdec(t, &p, &w, &h, &pitch, &fmt);
  if (fmt != 10 || x < 0 || y < 0 || x >= (int)w || y >= (int)h) {
    g_bad_read++;
    return (float4)0;
  }
  p += ((size_t)y * pitch + (size_t)x) * 4;
  return (float4){p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f};
}
float4 SAMPLE_host(int8 t, int4 s, float u, float v) {
  u8 *p;
  u32 w, h, pitch, fmt;
  tdec(t, &p, &w, &h, &pitch, &fmt);
  g_bad_read += s[0] != 0x92 || s[2] != 0x05500000; /* clamped, bilinear */
  const float x = u * (float)w - 0.5f, y = v * (float)h - 0.5f;
  const int x0 = (int)floorf(x), y0 = (int)floorf(y);
  const float fx = x - (float)x0, fy = y - (float)y0;
#define CL(a, n) ((a) < 0 ? 0 : (a) >= (int)(n) ? (int)(n) - 1 : (a))
  return (LOAD_host(t, CL(x0, w), CL(y0, h)) * (1 - fx) + LOAD_host(t, CL(x0 + 1, w), CL(y0, h)) * fx) * (1 - fy) +
         (LOAD_host(t, CL(x0, w), CL(y0 + 1, h)) * (1 - fx) + LOAD_host(t, CL(x0 + 1, w), CL(y0 + 1, h)) * fx) * fy;
}
void STORE_host(float4 c, int8 t, int x, int y) {
  u8 *p;
  u32 w, h, pitch, fmt, o = 3u << 30;
  tdec(t, &p, &w, &h, &pitch, &fmt);
  for (int i = 0; i < 3; i++)
    o |= (u32)((c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i]) * 1023.0f + 0.5f) << (10 * i);
  ((u32 *)p)[(size_t)y * pitch + (size_t)x] = o;
}
float LOAD1_host(int8 t, int x) {
  u8 *p;
  u32 w, h, pitch, fmt;
  tdec(t, &p, &w, &h, &pitch, &fmt);
  g_bad_read += x < 0 || x >= (int)w;
  return ((float *)p)[CL(x, w)];
}
int gen1_submit_acb(const u32 *cb, u32 ndw) {
  int e = 0;
  u64 consts = 0;
  for (u32 i = 0; i < ndw;) {
    const u32 op = (cb[i] >> 8) & 0xff, len = ((cb[i] >> 16) & 0x3fff) + 2;
    if (op == 0x76 && cb[i + 1] == 0x240)
      consts = cb[i + 2] | (u64)cb[i + 3] << 32;
    if (op == 0x15 && e < 2) {
      const struct cc *c = (const struct cc *)consts;
      g_ran[e++] = *c;
      for (u32 y = 2; g_draw && y < c->h; y += (u32)g_step)
        for (u32 x = 2; x < c->w; x += (u32)g_step)
          compose_host(c, (int)x, (int)y);
    }
    if (op == 0x49)
      *(volatile u32 *)(cb[i + 3] | (u64)cb[i + 4] << 32) = cb[i + 5];
    i += len;
  }
  return 0;
}

/* -- the payload ---------------------------------------------------------------------------------------------- */
#define VRF_SAY(...) (printf("  payload: "), printf(__VA_ARGS__), printf("\n"))
#define say VRF_SAY
#include "../../core/vrset_file.h"
static vrset_file g_set;
static uint64_t g_set_ask_at, g_set_at, g_btn_at;
static vrf_btn g_btn;
static btn_live g_btn_out;
static uint64_t g_vr_start_ms = 1;
static uint64_t mono_ms(void) { return g_clock / 1000; }
static int kernel_proc_copyout(pid_t pid, uint64_t from, void *to, size_t n) { (void)pid; memcpy(to, (void *)from, n); return 0; }
static int kernel_proc_copyin(pid_t pid, const void *from, uint64_t to, size_t n) { (void)pid; memcpy((void *)to, from, n); return 0; }
static prf_live g_perf; /* main.c's, and where the two are in the game */
static uint64_t g_perf_at, g_perf_want_at;
static int g_sensed;
static void sensors_read(prf_sensors *out, int power) { g_sensed++; *out = (prf_sensors){61, 68, 3200, power ? 142 : out->watts, 34}; }
static char g_dir[300];
static FILE *perf_open(const char *path, const char *mode) { /* the app's file, in the test's folder */
  char at[340];
  snprintf(at, sizeof at, "%s/osd", g_dir);
  return fopen(strcmp(path, "/data/ghostvr/osd") ? path : at, mode);
}
#define fopen perf_open
#include "menu_payload.inc"
#undef fopen

/* -- a game --------------------------------------------------------------------------------------------------- */
enum { GW = 344, GH = 384 };
static struct compose_target g_t;
static struct vr_frame g_f;
static struct eye_window g_win[2];
static u8 *g_tex[2];
static float g_yaw, g_pitch, g_roll; /* the head, in the game's space */

static void game(void) {
  for (int e = 0; e < 2; e++) {
    g_tex[e] = vr2_dalloc(GW * GH * 4, 0x10000);
    for (int y = 0; y < GH; y++)
      for (int x = 0; x < GW; x++) {
        u8 *p = g_tex[e] + (y * GW + x) * 4;
        p[0] = (u8)(x * 255 / GW), p[1] = (u8)(y * 255 / GH), p[2] = (u8)((x / 12 + y / 12 + e) & 1 ? 200 : 90), p[3] = 0;
      }
  }
  memset(&g_f, 0, sizeof g_f);
  g_f.nlayers = 1;
  for (int e = 0; e < 2; e++) {
    make_tsharp_fmt(g_f.layer[0].tsharp[e], (u64)g_tex[e], GW, GH, GW, 10, 0);
    const float l = e ? 1.1813f : 1.2074f, r = e ? 1.2074f : 1.1813f;
    g_f.layer[0].uv[e] = (struct hmd_eye_uv){1 / (l + r), 1 / 2.5258f, l / (l + r), 0.5f};
  }
  g_f.layer[0].sampler[0] = 0x92, g_f.layer[0].sampler[1] = 0x00fff000, g_f.layer[0].sampler[2] = 0x05500000;
  g_vr.ipd = 0.063f, g_vr.refresh_hz = 120;
}
static void look_at(float yaw, float pitch, float roll, float x, float y, float z) {
  g_yaw = yaw, g_pitch = pitch, g_roll = roll;
  const float a = sinf(yaw / 2), A = cosf(yaw / 2), b = sinf(pitch / 2), B = cosf(pitch / 2), c = sinf(roll / 2), C = cosf(roll / 2);
  struct pose *p = &g_f.render_pose;
  p->pos[0] = x, p->pos[1] = y, p->pos[2] = z;
  p->rot[0] = A * b * C + a * B * c, p->rot[1] = a * B * C - A * b * c, p->rot[2] = A * B * c - a * b * C, p->rot[3] = A * B * C + a * b * c;
}
/* a refresh: the VR thread's part of vr2.c's game_loop */
static int frame(void) {
  static u32 w;
  g_clock += 11111, g_flips++;
  perf_frame(++w, g_clock);
  menu_frame(&g_f);
  return compose_frame(&g_f, &g_t, g_win);
}
static void show(void) { g_draw = 1, frame(), g_draw = 0; }
static u8 g_pad[0x78];
static u32 pad(u32 b) { /* the game reads its DualShock 4 */
  memset(g_pad, 0, sizeof g_pad);
  *(u32 *)g_pad = b;
  g_pad[4] = 60, g_pad[5] = g_pad[6] = 128, g_pad[7] = 240, g_pad[8] = 99, g_pad[0x0c] = 7, g_pad[0x34] = 1, g_pad[0x4c] = 1;
  if (!b)
    g_pad[4] = 128;
  menu_pad(g_pad), buttons_pad(g_pad);
  return *(u32 *)g_pad;
}
static void press(u32 b) { pad(b), frame(), pad(0), frame(); }
static void to_page(int page) { /* it opens where it was closed */
  for (int i = 0; i < VRM_PAGES && g_menu.m.page != page; i++)
    press(VRM_PAD_R1);
}
#define CHORD (VRM_PAD_L1 | VRM_PAD_R1 | VRM_PAD_TOUCH)

static u32 *g_before[2]; /* the composed eyes without the menu */
static void keep_picture(void) {
  const size_t n = (size_t)g_t.pitch * g_t.h * 4;
  for (int e = 0; e < 2; e++) {
    g_before[e] = realloc(g_before[e], n);
    memcpy(g_before[e], g_t.mem + n * (size_t)e, n);
  }
}
static u32 at(int e, u32 x, u32 y) { return ((u32 *)(g_t.mem + (size_t)g_t.pitch * g_t.h * 4 * (size_t)e))[(size_t)y * g_t.pitch + x]; }

/* Every pixel's ray walked to the panel, which was put in front of a head at `pos` (the room's space) turned by `yaw`:
 * its own picture there over the game's, and the game's alone elsewhere. Back: how many pixels it covers. */
static long panel_right(const char *what, const float pos[3], double yaw) {
  long wrong = 0, inside = 0, outside = 0;
  const double mid[3] = {pos[0] - VRM_AWAY_M * sin(yaw), pos[1] - VRM_BELOW_M, pos[2] - VRM_AWAY_M * cos(yaw)};
  float head[3], q[4];
  vr_game_to_tracker(&g_f.render_pose, head, q);
  const double X = q[0], Y = q[1], Z = q[2], W = q[3];
  const double R[3][3] = {{1 - 2 * (Y * Y + Z * Z), 2 * (X * Y - W * Z), 2 * (X * Z + W * Y)},
                          {2 * (X * Y + W * Z), 1 - 2 * (X * X + Z * Z), 2 * (Y * Z - W * X)},
                          {2 * (X * Z - W * Y), 2 * (Y * Z + W * X), 1 - 2 * (X * X + Y * Y)}};
  for (int e = 0; e < 2; e++) {
    const float *col = (float *)g_c.tables + (size_t)e * 4 * TABLE_MAX + 2 * TABLE_MAX, *row = col + TABLE_MAX;
    const double side = e ? 0.0315 : -0.0315;
    for (u32 y = 2; y < g_t.h; y += (u32)g_step)
      for (u32 x = 2; x < g_t.w; x += (u32)g_step) {
        const double tx = -g_win[e].left + col[x] * (g_win[e].left + g_win[e].right), ty = -g_win[e].up + row[y] * (g_win[e].up + g_win[e].down);
        const double eye[3] = {head[0] + R[0][0] * side, head[1] + R[1][0] * side, head[2] + R[2][0] * side};
        const double d[3] = {R[0][0] * tx - R[0][1] * ty - R[0][2], R[1][0] * tx - R[1][1] * ty - R[1][2], R[2][0] * tx - R[2][1] * ty - R[2][2]};
        const double n[3] = {sin(yaw), 0, cos(yaw)}; /* towards the player */
        const double along = d[0] * n[0] + d[2] * n[2], far = ((mid[0] - eye[0]) * n[0] + (mid[2] - eye[2]) * n[2]) / along;
        const double hit[3] = {eye[0] + d[0] * far - mid[0], eye[1] + d[1] * far - mid[1], eye[2] + d[2] * far - mid[2]};
        const double u = (hit[0] * cos(yaw) - hit[2] * sin(yaw)) / VRM_SIZE_M + 0.5, v = 0.5 - hit[1] / VRM_SIZE_M;
        const u32 got = at(e, x, y), was = g_before[e][(size_t)y * g_t.pitch + x];
        if (along >= 0 || far <= 0 || u < -1e-4 || u > 1.0001 || v < -1e-4 || v > 1.0001) {
          outside++, wrong += got != was;
          continue;
        }
        if (u < 1e-4 || u > 0.9999 || v < 1e-4 || v > 0.9999)
          continue; /* its rim */
        inside++;
        const double px = u * VRM_W - 0.5, py = v * VRM_H - 0.5;
        const int x0 = (int)floor(px), y0 = (int)floor(py);
        double s[4] = {0};
        for (int j = 0; j < 2; j++)
          for (int i = 0; i < 2; i++)
            for (int k = 0; k < 4; k++)
              s[k] += g_menu.px[(CL(y0 + j, VRM_H) * VRM_W + CL(x0 + i, VRM_W)) * 4 + k] / 255.0 * (i ? px - x0 : 1 - px + x0) * (j ? py - y0 : 1 - py + y0);
        for (int k = 0; k < 3; k++) {
          const double b = (was >> (10 * k) & 1023) / 1023.0, want = b + (s[k] - b) * s[3];
          if (fabs((got >> (10 * k) & 1023) / 1023.0 - want) > 0.006) {
            wrong++;
            break;
          }
        }
      }
  }
  if (wrong)
    printf("  %ld pixels wrong of %ld on the panel and %ld beside it\n", wrong, inside, outside);
  EXPECT(what, wrong == 0 && inside > 5000 && outside > 50000);
  return inside;
}

static void ppm(const char *path) {
  FILE *f = fopen(path, "wb");
  const u32 w = (g_t.w - 2 + (u32)g_step - 1) / (u32)g_step, h = (g_t.h - 2 + (u32)g_step - 1) / (u32)g_step;
  fprintf(f, "P6\n%u %u\n255\n", w, h);
  for (u32 y = 2; y < g_t.h; y += (u32)g_step)
    for (u32 x = 2; x < g_t.w; x += (u32)g_step) {
      const u32 v = at(0, x, y);
      const u8 c[3] = {(u8)((v & 1023) >> 2), (u8)((v >> 10 & 1023) >> 2), (u8)((v >> 20 & 1023) >> 2)};
      fwrite(c, 1, 3, f);
    }
  fclose(f);
}

/* The performance view, wherever the head is: 1.5 m in front of it, its top edge 15 degrees down, every pixel's ray
 * walked to it as above; over the game's picture, and nothing else touched. */
static void view_right(const char *what, int rows) {
  long wrong = 0, inside = 0, outside = 0;
  for (int e = 0; e < 2; e++) {
    const float *col = (float *)g_c.tables + (size_t)e * 4 * TABLE_MAX + 2 * TABLE_MAX, *row = col + TABLE_MAX;
    for (u32 y = 2; y < g_t.h; y += (u32)g_step)
      for (u32 x = 2; x < g_t.w; x += (u32)g_step) {
        const double tx = -g_win[e].left + col[x] * (g_win[e].left + g_win[e].right), ty = -g_win[e].up + row[y] * (g_win[e].up + g_win[e].down);
        const double u = ((e ? 0.0315 : -0.0315) + tx * 1.5) / 0.00133, v = (ty * 1.5 - 0.40) / 0.00133; /* its pixels */
        const u32 got = at(e, x, y), was = g_before[e][(size_t)y * g_t.pitch + x];
        if (u < -240.05 || u > 240.05 || v < -0.05 || v > rows + 0.05) {
          outside++, wrong += got != was;
          continue;
        }
        if (u < -239.95 || u > 239.95 || v < 0.05 || v > rows - 0.05)
          continue;
        inside++;
        const double px = u + 239.5, py = v - 0.5;
        const int x0 = (int)floor(px), y0 = (int)floor(py);
        double s[4] = {0};
        for (int j = 0; j < 2; j++)
          for (int i = 0; i < 2; i++)
            for (int k = 0; k < 4; k++)
              s[k] += g_menu.px[(CL(y0 + j, rows) * VRM_W + CL(x0 + i, 480)) * 4 + k] / 255.0 * (i ? px - x0 : 1 - px + x0) * (j ? py - y0 : 1 - py + y0);
        for (int k = 0; k < 3; k++) {
          const double b = (was >> (10 * k) & 1023) / 1023.0, want = b + (s[k] - b) * s[3];
          if (fabs((got >> (10 * k) & 1023) / 1023.0 - want) > 0.01) {
            wrong++;
            break;
          }
        }
      }
  }
  if (wrong || inside <= rows * 3)
    printf("  %ld pixels wrong of %ld on the view and %ld beside it\n", wrong, inside, outside);
  EXPECT(what, wrong == 0 && inside > rows * 3 && outside > 50000);
}
static void frames(int n) {
  while (n--)
    frame();
}
static void app_file(const char *text) {
  char path[340];
  snprintf(path, sizeof path, "%s/osd", g_dir);
  remove(path);
  if (!text)
    return;
  FILE *f = fopen(path, "wb");
  fputs(text, f), fclose(f);
}
static void ticks(void) { /* perf_tick looks every fourth time */
  for (int i = 0; i < 4; i++)
    perf_tick(1);
}

/* as the player sees it: g_before is the same frame without it */
static void show_view(void) {
  const int view = g_menu.view;
  g_menu.view = 0;
  g_draw = 1, compose_frame(&g_f, &g_t, g_win), keep_picture();
  g_menu.view = view;
  compose_frame(&g_f, &g_t, g_win), g_draw = 0;
}

static void performance_view(const char *pic) {
  g_perf_at = (uint64_t)&g_perf_in, g_perf_want_at = (uint64_t)&g_perf_want;
  g_p.started = 0; /* the test so far stood still for seconds: counted from here */
  const float bright = g_vrset.v[VRSET_BRIGHTNESS];
  g_vrset.v[VRSET_BRIGHTNESS] = 0;
  app_file(0), ticks(), frame();
  EXPECT("no performance view unless asked for", !menu_showing() && !g_perf_want && !g_sensed);
  g_vrset.v[VRSET_PERF] = PRF_FPS;
  frames(100);
  EXPECT("frames a second: there, without the sensors", menu_showing() && compose_wanted() && g_menu.rows == 56 && !g_perf_want);
  EXPECT("90 frames a second, each of them shown", fabsf(g_p.m.out.real - 90) < 0.5f && fabsf(g_p.m.out.low - 90) < 0.5f && fabsf(g_p.m.out.shown - 90) < 2);
  look_at(0.6f, -0.2f, 0.1f, 0.1f, 0.2f, 1.4f);
  frame(), show_view();
  view_right("in front of the head, low in the view, both eyes, the rest untouched", 56);
  EXPECT("the controllers stay the game's", pad(CHORD & ~VRM_PAD_TOUCH) == (CHORD & ~VRM_PAD_TOUCH) && g_pad[4] == 60);
  pad(0);

  g_vrset.v[VRSET_PERF] = PRF_ALL;
  frame();
  EXPECT("everything: the payload is asked for the sensors", g_perf_want == 1);
  ticks(), frames(50);
  const prf_numbers *o = &g_p.m.out;
  EXPECT("which come", g_sensed == 1 && o->sense.cpu_c == 61 && o->sense.gpu_c == 68 && o->sense.mhz == 3200 && o->sense.watts == 142 && o->sense.fan == 34);
  EXPECT("our GPU time, the game's picture and ours", o->gpu_ours >= 0 && o->gpu_game < 0 && o->cpu_game < 0 && o->game_w == GW && o->game_h == GH && o->out_w == (int)g_t.w && o->out_h == (int)g_t.h);
  look_at(-1.2f, 0.4f, -0.3f, 0.5f, 0, 1);
  frame(), show_view();
  EXPECT("a longer panel", g_menu.rows > 200 && g_menu.rows <= PRF_H);
  view_right("every number, with the head somewhere else: in front of it", g_menu.rows);
  if (pic)
    ppm(pic);
  const u32 *was = (const u32 *)g_menu.px;
  const u32 kept = was[0];
  ((u32 *)g_menu.px)[0] = 0x01020304;
  frames(5);
  EXPECT("drawn again only with new numbers", was[0] == 0x01020304);
  frames(50);
  EXPECT("and then it is", was[0] == kept);

  /* half the frames, and one long one */
  for (int i = 0; i < 200; i++)
    g_clock += 11111, g_flips++, frame();
  EXPECT("45 frames a second: 90 shown", fabsf(o->real - 45) < 1 && fabsf(o->shown - 90) < 3);
  g_clock += 100000, frames(160);
  EXPECT("a stutter shows in the 1% low", o->low < 45 && fabsf(o->real - 90) < 1);

  /* the menu takes its place, with the numbers on one line */
  press(CHORD), show();
  EXPECT("the menu instead of it", g_menu.m.open && !g_menu.view && g_menu.drawn == 1 && strstr(g_menu.m.strip, "90"));
  press(VRM_PAD_CIRCLE), frame();
  EXPECT("back when it closes", !g_menu.m.open && g_menu.view && g_menu.drawn == 2);

  /* a controller turned over */
  g_vrset.v[VRSET_PERF] = PRF_TURNED;
  frame();
  EXPECT("only with a controller turned over: gone", !menu_showing() && !g_perf_want);
  g_sense[0] = g_sense[1] = (struct sense_state){.connected = 1, .tracked = 1, .rot = {0, 0, 0, 1}};
  struct sense_state s;
  for (int i = 0; i < 90; i++)
    sense_read(0, 0, &s), sense_read(1, 0, &s), frame();
  EXPECT("held as ever: still gone", !menu_showing());
  g_sense[0].rot[2] = 1, g_sense[0].rot[3] = 0;
  for (int i = 0; i < 40; i++)
    sense_read(0, 0, &s), sense_read(1, 0, &s), frame();
  EXPECT("half a second upside down: not yet", !menu_showing());
  for (int i = 0; i < 20; i++)
    sense_read(0, 0, &s), sense_read(1, 0, &s), frame();
  EXPECT("then it is there", menu_showing() && g_p.level == PRF_ALL);
  g_sense[0].rot[2] = 0, g_sense[0].rot[3] = 1;
  for (int i = 0; i < 3; i++)
    sense_read(0, 0, &s), sense_read(1, 0, &s), frame();
  EXPECT("and gone with it the right way up", !menu_showing());
  memset(g_sense, 0, sizeof g_sense);
  g_clock += 200000, frames(2);

  /* the app's switch for every game, in the running game */
  g_vrset.v[VRSET_PERF] = PRF_OFF;
  app_file("fps"), ticks(), frame();
  EXPECT("the app's switch: frames a second in every game", menu_showing() && g_p.level == PRF_FPS);
  app_file("1"), ticks(), frame();
  EXPECT("everything", g_p.level == PRF_ALL);
  g_vrset.v[VRSET_PERF] = PRF_FPS, frame();
  EXPECT("a game's own lesser choice doesn't take it away", g_p.level == PRF_ALL);
  g_vrset.v[VRSET_PERF] = PRF_OFF;
  app_file(0), ticks(), frame();
  EXPECT("off again", !menu_showing() && !g_perf_want);
  const int sensed = g_sensed;
  ticks();
  EXPECT("and the sensors left alone", g_sensed == sensed);

  /* a flat 2D VR title: three eighths of its screen, at the lower edge */
  const u32 kind = g_f.layer[0].kind;
  g_f.layer[0].kind = LAYER_SCREEN, g_vrset.v[VRSET_PERF] = PRF_FPS;
  frames(60), show_view();
  long in = 0, beside = 0;
  const float *col = (float *)g_c.tables + 2 * TABLE_MAX, *row = col + TABLE_MAX, high = 0.375f * 56 / 480 * GW / GH;
  for (u32 y = 2; y < g_t.h; y += (u32)g_step)
    for (u32 x = 2; x < g_t.w; x += (u32)g_step) {
      const int on = fabsf(col[x] - 0.5f) < 0.1870f && row[y] > 0.9605f - high && row[y] < 0.9595f;
      const int off = fabsf(col[x] - 0.5f) > 0.1880f || row[y] < 0.9595f - high || row[y] > 0.9605f;
      const int same = at(0, x, y) == g_before[0][(size_t)y * g_t.pitch + x];
      in += on && !same, beside += off && !same;
    }
  EXPECT("a flat title: at the lower edge of its screen", in > 150 && beside == 0);
  g_f.layer[0].kind = kind, g_vrset.v[VRSET_PERF] = PRF_OFF;
  frame();
  EXPECT("none again", !menu_showing() && !compose_wanted());
  g_vrset.v[VRSET_BRIGHTNESS] = bright;
}

/* the same frame as it is without the menu */
static void without(void) {
  __atomic_store_n(&g_menu.m.open, 0, __ATOMIC_RELEASE);
  g_draw = 1, compose_frame(&g_f, &g_t, g_win), g_draw = 0;
  keep_picture();
  __atomic_store_n(&g_menu.m.open, 1, __ATOMIC_RELEASE);
}

static int vr_ini(char *text, size_t n) {
  char path[340];
  snprintf(path, sizeof path, "%s/vr.ini", g_dir);
  FILE *f = fopen(path, "rb");
  const size_t got = f ? fread(text, 1, n - 1, f) : 0;
  if (f)
    fclose(f);
  text[got] = 0;
  return f != 0;
}

int main(int argc, char **argv) {
  snprintf(g_dir, sizeof g_dir, "%s", argc > 1 ? argv[1] : ".");
  char text[400], path[340];
  for (int i = 0; i < 2; i++)
    snprintf(path, sizeof path, "%s/%s", g_dir, i ? "vr.ini" : "vr-trial.txt"), remove(path);
  vrf_open(&g_set, g_dir, VRSET_PS4, 0);
  vrset_defaults(g_vrset.v);
  g_vrset.n = VRSET_N, g_vrset.serial = g_set_serial = 1;
  g_set_at = (uint64_t)&g_vrset, g_set_ask_at = (uint64_t)&g_vrset_ask;

  static const float fov[4] = {1.8418f, 0.9472f, 1.3290f, 1.3290f};
  game();
  EXPECT("compose buffers", compose_init(fov, &g_t, 1) == 0);
  look_at(0.3f, -0.1f, 0, 0.1f, 0.2f, 1.4f);
  EXPECT("before the first picture the buttons are the game's", pad(CHORD) == CHORD && g_pad[4] == 60);
  pad(0);
  frame(), frame();
  EXPECT("closed: no panel, the compositor not asked for", !g_ran[0].menu && !g_ran[1].menu && !compose_wanted() && !menu_showing());
  show(), keep_picture();

  /* open, as the player sees it */
  EXPECT("the shortcut's click isn't the game's", pad(CHORD) == (VRM_PAD_L1 | VRM_PAD_R1));
  frame();
  EXPECT("L1 + R1 + touchpad opens it", g_menu.m.open && compose_wanted() && g_ran[0].menu && g_ran[1].menu);
  pad(0), show();
  float put[3], q[4];
  vr_game_to_tracker(&g_f.render_pose, put, q);
  const double yaw = 0.3 + 0.4; /* the head's turn and the seat's */
  panel_right("the panel stands in front of the player, both eyes, the rest untouched", put, yaw);
  if (argc > 2)
    ppm(argv[2]);

  /* the head turns and moves: the panel stays where it is */
  look_at(0.75f, 0.2f, -0.2f, 0.35f, 0.1f, 1.2f);
  g_menu.px[0] = 1;
  without(), show();
  EXPECT("not drawn again while nothing on it changes", g_menu.px[0] == 1);
  g_menu.px[0] = 0;
  panel_right("head turned 26 degrees, tilted and moved: still there in the room", put, yaw);
  /* turned right round: it comes along */
  look_at(2.6f, 0, 0, 0.1f, 0.2f, 1.4f);
  without(), show();
  vr_game_to_tracker(&g_f.render_pose, put, q);
  panel_right("the player turned away: in front of them again", put, 2.6 + 0.4);

  /* the blinders over the game, under the panel: its pixels darkened past the cone, and nothing else touched */
  look_at(0.3f, -0.1f, 0, 0.1f, 0.2f, 1.4f);
  __atomic_store_n(&g_menu.m.open, 0, __ATOMIC_RELEASE);
  g_draw = 1, compose_frame(&g_f, &g_t, g_win), keep_picture();
  g_vrset.v[VRSET_BLINDERS] = 0.6f;
  EXPECT("blinders chosen: the compositor is asked for", compose_wanted());
  g_vrset.v[VRSET_BLINDERS] = 0;
  g_cone[0] = 0.6745f, g_cone[1] = 1 / (1.0f - 0.6745f); /* 34 to 45 degrees */
  compose_frame(&g_f, &g_t, g_win), g_draw = 0, g_cone[0] = g_cone[1] = 0;
  long bad = 0, clear = 0, black = 0;
  for (int e = 0; e < 2; e++) {
    const float *col = (float *)g_c.tables + (size_t)e * 4 * TABLE_MAX + 2 * TABLE_MAX, *row = col + TABLE_MAX;
    for (u32 y = 2; y < g_t.h; y += (u32)g_step)
      for (u32 x = 2; x < g_t.w; x += (u32)g_step) {
        const double tx = -g_win[e].left + col[x] * (g_win[e].left + g_win[e].right), ty = -g_win[e].up + row[y] * (g_win[e].up + g_win[e].down);
        double k = 1 - (sqrt(tx * tx + ty * ty) - 0.6745) / (1 - 0.6745);
        k = k < 0 ? 0 : k > 1 ? 1 : k, clear += k == 1, black += k == 0, k = k * k * (3 - 2 * k);
        const u32 got = at(e, x, y), was = g_before[e][(size_t)y * g_t.pitch + x];
        for (int c = 0; c < 3; c++)
          bad += fabs((double)(got >> (10 * c) & 1023) - (was >> (10 * c) & 1023) * k) > 1.6;
      }
  }
  EXPECT("blinders: clear to 34 degrees, black past 45, the game's picture between", bad == 0 && clear > 5000 && black > 5000);
  __atomic_store_n(&g_menu.m.open, 1, __ATOMIC_RELEASE);
  frame();

  /* what the game gets while it is open */
  EXPECT("DualShock 4: no buttons, sticks, triggers or touch; the motion stays",
         pad(VRM_PAD_CROSS | VRM_PAD_L1) == 0 && g_pad[4] == 128 && g_pad[7] == 128 && g_pad[8] == 0 && g_pad[0x34] == 0 && g_pad[0x0c] == 7 && g_pad[0x4c] == 1);
  pad(0), frame(), frame();
  g_sense[1] = (struct sense_state){.connected = 1, .tracked = 1, .buttons = VRM_PAD_SQUARE, .trigger = 255, .touch = 3, .stick = {0.2f, 0.1f}, .pos = {1, 2, 3}, .rot = {0, 0, 0, 1}};
  struct sense_state s;
  sense_read(1, 0, &s);
  EXPECT("Sense: no input, tracked as ever", s.connected && s.tracked && !s.buttons && !s.trigger && !s.touch && s.stick[0] == 0 && s.pos[2] == 3);
  memset(g_sense, 0, sizeof g_sense);
  g_clock += 200000, frame(), frame();
  while (g_menu.m.open && !g_menu.m.asking)
    press(VRM_PAD_CIRCLE);
  if (g_menu.m.asking)
    press(VRM_PAD_CIRCLE);

  /* live, then kept: by the payload into vr.ini */
  look_at(0.3f, -0.1f, 0.05f, 0.1f, 0.2f, 1.4f);
  press(CHORD);
  to_page(VRP_COLOUR);
  press(VRM_PAD_RIGHT), press(VRM_PAD_RIGHT), show();
  EXPECT("brightness +20% at once, in the game's picture", setting(VRSET_BRIGHTNESS) == 20 && g_ran[0].look && g_ran[0].gain[0] > 1.05f);
  u32 mint = 0;
  for (u32 y = 2; y < g_t.h; y += (u32)g_step)
    for (u32 x = 2; x < g_t.w; x += (u32)g_step) {
      const u32 v = at(0, x, y), r = (v & 1023) >> 2, g = (v >> 10 & 1023) >> 2, b = (v >> 20 & 1023) >> 2;
      mint += r > 0x58 && r < 0x66 && g > 0xd8 && g < 0xe8 && b > 0x86 && b < 0x94;
    }
  EXPECT("the panel keeps its own colours", mint > 30);
  vr_settings_tick(1);
  EXPECT("nothing written yet", !vr_ini(text, sizeof text));
  press(VRM_PAD_CIRCLE);
  EXPECT("closing asks", g_menu.m.open && g_menu.m.asking);
  pad(VRM_PAD_CROSS), frame();
  EXPECT("Keep closes it", !g_menu.m.open);
  EXPECT("the press that did isn't the game's", pad(VRM_PAD_CROSS) == 0 && pad(0) == 0 && pad(VRM_PAD_CROSS) == VRM_PAD_CROSS);
  pad(0);
  vr_settings_tick(1);
  EXPECT("the payload wrote the game's vr.ini", vr_ini(text, sizeof text) && !strcmp(text, "brightness = 20\n"));
  vr_settings_tick(1);
  EXPECT("and has them on trial like any other change", g_set.trial && g_set.v[VRSET_BRIGHTNESS] == 20 && setting(VRSET_BRIGHTNESS) == 20);
  g_clock += 11000000;
  vr_settings_tick(1);
  snprintf(path, sizeof path, "%s/vr-trial.txt", g_dir);
  FILE *f = fopen(path, "rb");
  EXPECT("proven after 10 s", f && fread(text, 1, 10, f) == 10 && text[9] == 'o' && !g_set.trial);
  if (f)
    fclose(f);

  /* undone, and not answered */
  frame(), press(CHORD), press(VRM_PAD_RIGHT);
  EXPECT("+30%", setting(VRSET_BRIGHTNESS) == 30);
  press(VRM_PAD_CIRCLE), press(VRM_PAD_CIRCLE);
  EXPECT("Undo: +20% again", !g_menu.m.open && setting(VRSET_BRIGHTNESS) == 20);
  press(CHORD), press(VRM_PAD_LEFT), press(VRM_PAD_CIRCLE);
  EXPECT("+10%, asked", g_menu.m.asking && setting(VRSET_BRIGHTNESS) == 10);
  g_clock += 15100000;
  frame();
  EXPECT("no answer for 15 s: +20%", !g_menu.m.open && setting(VRSET_BRIGHTNESS) == 20);
  const u32 serial = g_vrset_ask.serial;
  vr_settings_tick(1);
  EXPECT("and nothing more written", vr_ini(text, sizeof text) && !strcmp(text, "brightness = 20\n") && serial == 1);

  /* More: centre the view */
  press(CHORD);
  for (int i = 0, seen = 0; i <= VRM_PAGES; i++) {
    seen |= g_menu.m.page == VRP_GRAPHICS;
    press(VRM_PAD_R1);
    if (i == VRM_PAGES)
      EXPECT("a game whose engine isn't known: no page Graphics", !seen);
  }
  press(CHORD);
  g_engine_of = GX_UNREAL;
  press(CHORD), to_page(VRP_GRAPHICS);
  EXPECT("one made with Unreal has it", g_menu.m.page == VRP_GRAPHICS);
  press(CHORD);
  press(CHORD), to_page(VRP_MORE);
  const int centred = g_recentres;
  press(VRM_PAD_CROSS);
  EXPECT("Centre the view", g_recentres == centred + 1);
  to_page(VRP_FEEL), press(VRM_PAD_UP), press(VRM_PAD_CROSS);
  EXPECT("the rumble test, the last line of Feel", g_tests == 1);

  /* Buttons: the player's map arrives from the payload while the game runs, the guide shows it, the menu's own keys stay */
  g_btn_at = (uint64_t)&g_buttons;
  snprintf(path, sizeof path, "%s/buttons.txt", g_dir), remove(path);
  vr_settings_tick(1);
  EXPECT("no map: as they come", g_buttons.serial == 1 && !g_buttons.map.any);
  to_page(VRP_BUTTONS), press(VRM_PAD_UP);
  u8 *const was = malloc(VRM_W * VRM_H * 4);
  memcpy(was, g_menu.px, VRM_W * VRM_H * 4);
  f = fopen(path, "wb");
  fputs("cross = circle\nl1 = l1 stays\n", f), fclose(f);
  vr_settings_tick(1), frame();
  EXPECT("a map written while it runs: in the game, and the page counts it", g_buttons.serial == 2 && g_buttons.map.to[0][BTN_CROSS] == BTN_CIRCLE &&
         memcmp(was, g_menu.px, VRM_W * VRM_H * 4) != 0);
  memcpy(was, g_menu.px, VRM_W * VRM_H * 4);
  press(VRM_PAD_CROSS);
  EXPECT("what each button does: on Cross, also with Cross as Circle in the game", g_menu.m.guide && g_menu.m.kind == BTN_PAD && memcmp(was, g_menu.px, VRM_W * VRM_H * 4) != 0);
  press(VRM_PAD_CIRCLE);
  EXPECT("Circle goes back to the page", !g_menu.m.guide && g_menu.m.open);
  free(was);
  press(VRM_PAD_CIRCLE);
  EXPECT("closed", !g_menu.m.open);
  EXPECT("the game's Cross is Circle now", pad(VRM_PAD_CROSS) == VRM_PAD_CIRCLE && pad(0) == 0);
  remove(path), vr_settings_tick(1);
  EXPECT("the map gone, Cross is Cross", !g_buttons.map.any && pad(VRM_PAD_CROSS) == VRM_PAD_CROSS && pad(0) == 0);

  /* the Sense pair alone: both grips, both sticks */
  g_sense[0] = g_sense[1] = (struct sense_state){.connected = 1, .tracked = 1, .rot = {0, 0, 0, 1}};
  g_clock += 200000, frame();
  g_sense[0].buttons = VRM_PAD_L1 | VRM_PAD_L3, g_sense[1].buttons = VRM_PAD_R1 | VRM_PAD_R3;
  g_clock += 200000, frame(), frame();
  EXPECT("Sense: both grips and both sticks open it", g_menu.m.open);
  g_sense[0].buttons = g_sense[1].buttons = 0;
  g_clock += 200000, frame(), frame();
  g_sense[1].buttons = VRM_PAD_CIRCLE;
  g_clock += 200000, frame(), frame();
  EXPECT("circle closes it", !g_menu.m.open);
  sense_read(1, 0, &s);
  EXPECT("the game doesn't get that circle", !s.buttons);
  memset(g_sense, 0, sizeof g_sense);
  g_clock += 200000, frame(), frame();

  /* the game stops sending pictures with the menu open */
  press(CHORD);
  g_clock += 2000000, pad(0);
  EXPECT("no pictures for 2 s: the buttons are the game's", g_menu.m.open && pad(VRM_PAD_CROSS) == VRM_PAD_CROSS && g_pad[8] == 99);
  pad(0), frame(), press(VRM_PAD_CIRCLE);

  /* a flat 2D VR title: in the middle of its screen */
  const u32 kind = g_f.layer[0].kind;
  g_f.layer[0].kind = LAYER_SCREEN;
  show(), keep_picture(), press(CHORD), show();
  long in = 0, beside = 0;
  for (u32 y = 2; y < g_t.h; y += (u32)g_step)
    for (u32 x = 2; x < g_t.w; x += (u32)g_step) {
      const float *col = (float *)g_c.tables + 2 * TABLE_MAX, *row = col + TABLE_MAX;
      const float dx = (col[x] - 0.5f) * GW, dy = (row[y] - 0.5f) * GH, half = 0.46f * GH;
      const int on = fabsf(dx) < half - 1 && fabsf(dy) < half - 1, off = fabsf(dx) > half + 1 || fabsf(dy) > half + 1;
      const int same = at(0, x, y) == g_before[0][(size_t)y * g_t.pitch + x];
      in += on && !same, beside += off && !same;
    }
  EXPECT("a flat title: a square in the middle of its screen", in > 2000 && beside == 0);
  press(VRM_PAD_CIRCLE);
  g_f.layer[0].kind = kind;

  performance_view(argc > 3 ? argv[3] : 0);

  /* switched off on the game's page */
  g_vrset.v[VRSET_MENU] = 0;
  frame();
  EXPECT("off for this game: the shortcut is the game's", pad(CHORD) == CHORD);
  frame();
  EXPECT("and nothing opens", !g_menu.m.open);
  pad(0), frame();
  g_vrset.v[VRSET_MENU] = 1;

  /* no compositor to show it */
  press(CHORD), to_page(VRP_COLOUR), press(VRM_PAD_RIGHT);
  const float tried = setting(VRSET_BRIGHTNESS);
  g_vrset.v[VRSET_PERF] = PRF_ALL;
  menu_give_up("a test"), pad(0);
  EXPECT("can't be shown: settings and buttons back, and it stays away", tried == 30 && setting(VRSET_BRIGHTNESS) == 20 && !menu_showing() && pad(CHORD) == CHORD);
  frame();
  EXPECT("also at the next press", !g_menu.m.open);
  EXPECT("nor the performance view", !g_p.level && !g_perf_want && !menu_showing());
  g_vrset.v[VRSET_PERF] = PRF_OFF;
  EXPECT("no descriptor or sampler read wrongly", g_bad_read == 0);
  memset(&g_menu, 0, sizeof g_menu);
  pad(0), frame();
  g_no_memory = 1;
  press(CHORD);
  EXPECT("no memory for the panel: the same", g_menu.broken && !g_menu.m.open && pad(CHORD) == CHORD);
  printf(fails ? "menu: %d FAILED\n" : "menu: all passed\n", fails);
  return fails != 0;
}
