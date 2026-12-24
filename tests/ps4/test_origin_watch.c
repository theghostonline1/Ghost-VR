// SPDX-License-Identifier: GPL-3.0-or-later
// Where the game had the head when it set its origin (SUPERHOT VR 710 711: "first lvl ok but then the view in the hub
// is too far. i cant reach the hemlet", Options didn't help). run.sh extracts TGOVR's own code: vr.c's head watch,
// system.c's sceSystemServiceReceiveEvent, hmd.c's frames-back check and vr2.c's render pose gaps. The run is 710's
// agent.log: the hub's frames came back after 4 s (13:24:23.6 -> 27.7), Options held at 48.061 and 52.093, the
// console's own ResetVrPosition 86 and 103 ms later ("out: ... PS4OnResetVrPosition" with no line of ours), ours
// at 50.047 and 54.069; the heads and hands are its "-> game" and "game pose" values.
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
typedef unsigned char u8;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long u64;
struct pose { float pos[3], rot[4]; };

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

static char g_log[16384];
static void LOG(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_log);
  vsnprintf(g_log + n, sizeof g_log - n, fmt, ap);
  va_end(ap);
  n = strlen(g_log);
  if (n + 1 < sizeof g_log)
    g_log[n] = '\n', g_log[n + 1] = 0;
}
#define agent_snprintf snprintf
static u64 g_now;
static u64 now_us(void) { return g_now; }
static struct { float lift, pos[3]; u32 ok; u64 changed; } g_seat;

/* the old code had no watch: nothing to arm, nothing said */
#include "origin_watch_src.inc"
#ifndef HAVE_WATCH
static void vr_watch_head(const char *why) { (void)why; }
static void head_watch(const struct pose *g, u64 now) { (void)g, (void)now; }
static struct { float pos[3]; volatile u32 ok; } g_move_game[2];
#endif

/* system.c's event hook: our owed event and the console's queue */
static u32 g_owed, g_console_event;
static int vr_reset_event(int take) { int had = g_owed; if (take) g_owed = 0; return had; }
static u64 vr_seat_age_ms(void) { return (g_now - g_seat.changed) / 1000; }
static int vr_seat_ok(void) { return g_seat.ok; }
static s32 orig_sceSystemServiceReceiveEvent(u8 *ev) {
  if (!g_console_event)
    return (s32)0x80a10003; /* no event */
  *(u32 *)ev = g_console_event, g_console_event = 0;
  return 0;
}
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
#include "origin_event_src.inc"

/* hmd.c's submit, as far as the frames-back check goes */
static void submit_at(double t) {
  struct { u64 handed_us; } F, *f = &F;
  f->handed_us = g_now = (u64)(t * 1e6);
#include "origin_gap_src.inc"
}

/* the game's head read: what vr_get_pose hands it, then the watch */
static void read_head(double t, float x, float y, float z) {
  g_now = (u64)(t * 1e6);
  struct pose g = {{x, y, z}, {0, 0, 0, 1}};
  head_watch(&g, g_now);
}
static void seat_at(double t, float x, float y, float z) {
  g_now = (u64)(t * 1e6);
  g_seat.pos[0] = x, g_seat.pos[1] = y, g_seat.pos[2] = z, g_seat.ok = 1, g_seat.changed = g_now;
}
static void reads(double t0, double t1, float x, float y, float z) {
  for (double t = t0; t < t1; t += 1.0 / 60)
    read_head(t, x, y, z);
}
static void event_poll(double t) {
  static u8 ev[4 + 8192];
  g_now = (u64)(t * 1e6);
  orig_sceSystemServiceReceiveEvent(ev); /* nothing queued: the console's "no event" */
}
static int has(const char *s) { return strstr(g_log, s) != 0; }

/* vr2.c's render pose gaps */
static float g_head_p[3], g_head_q[4] = {0, 0, 0, 1};
static int vr2_head_pose(u64 t, float p[3], float q[4]) { (void)t; memcpy(p, g_head_p, 12); memcpy(q, g_head_q, 16); return 1; }
#include "origin_pose_src.inc"

int main(void) {
  g_move_game[0].pos[0] = -0.1391f, g_move_game[0].pos[1] = -0.8617f, g_move_game[0].pos[2] = 1.4202f, g_move_game[0].ok = 1;
  g_move_game[1].pos[0] = 0.3675f, g_move_game[1].pos[1] = -0.8467f, g_move_game[1].pos[2] = 1.3509f, g_move_game[1].ok = 1;
  seat_at(11.461, -0.0014f, 1.5148f, -0.0869f);
  /* the first level's frames, then the hub's load: 4.1 s without one */
  for (double t = 13.5; t < 23.6; t += 1.0 / 60)
    submit_at(t);
  reads(13.5, 23.6, 0.0716f, 0.0152f, 1.3578f);
  submit_at(27.7);
  reads(27.71, 29.0, 0.1591f, 0.0025f, 1.3346f);
  EXPECT("the hub's frames coming back arm the watch", has("at the first read after its frames came back (4"));
  EXPECT("that line has the head the game read", has("game 0.159100 0.002500 1.334600"));
  EXPECT("and the hands as the game last had them", has("left Move -0.139100 -0.861700 1.420200, right 0.367500"));
  EXPECT("and the seat", has("seat -0.001400 1.514800 -0.086900 (set)"));
  EXPECT("a second later again", has("a second after its frames came back"));
  /* Options at 48.061: our seat moves; the console hands the game its own reset at 48.147, ours comes at 50.047 */
  seat_at(48.061, -0.0114f, 1.5294f, -0.3747f);
  reads(48.07, 48.147, 0.0f, 0.0f, 1.5f);
  g_owed = 0, g_console_event = 0x1000000a;
  g_now = (u64)(48.147 * 1e6);
  static u8 ev[4 + 8192];
  h_sceSystemServiceReceiveEvent(ev);
  EXPECT("the console's own reset is named", has("system: the console's own ResetVrPosition -> game, 86 ms after our last seat change"));
  reads(48.16, 50.04, -0.0086f, -0.0899f, 1.1098f);
  EXPECT("the head the game read at the console's reset", has("at the first read after the console's ResetVrPosition (")
         && has("game -0.008600 -0.089900 1.109800"));
  g_owed = 1;
  g_now = (u64)(50.047 * 1e6);
  h_sceSystemServiceReceiveEvent(ev);
  reads(50.05, 51.2, 0.0f, 0.0f, 1.5f);
  EXPECT("ours, as before", has("system: ResetVrPosition -> game"));
  EXPECT("and the head the game read at ours", has("at the first read after our ResetVrPosition (3 ms on): game 0.000000 0.000000 1.500000"));
  /* other console events: named by type, and no reset line */
  g_console_event = 0x10000004;
  g_now = (u64)(51.0 * 1e6);
  h_sceSystemServiceReceiveEvent(ev);
  EXPECT("other events the console hands the game", has("system: the console's event 0x10000004 -> game"));
  event_poll(51.1);
  /* a game reading the head with no watch armed says nothing more */
  size_t before = strlen(g_log);
  reads(60.0, 70.0, 0.0628f, 0.0825f, 1.8229f);
  EXPECT("no line without a reset or a load", strlen(g_log) == before);
  /* render poses: handed back as read, then 30 cm off (an origin of its own) */
#ifndef HAVE_POSE_GAP
  EXPECT("a pose handed back as read: no gap", 0);
  EXPECT("a pose from an origin of its own: 30 cm, all of it ahead", 0);
#else
  g_head_p[0] = 0.0596f, g_head_p[1] = 1.5221f, g_head_p[2] = -0.5047f;
  float same[3] = {0.0596f, 1.5221f, -0.5047f}, off[3] = {0.0596f, 1.5221f, -0.8047f}, q[4] = {0, 0, 0, 1};
  for (int i = 0; i < 60; i++)
    pose_err_add(same, q, g_now);
  EXPECT("a pose handed back as read: no gap", g_pose_err.max_cm < 0.5f);
  memset(&g_pose_err, 0, sizeof g_pose_err);
  for (int i = 0; i < 60; i++)
    pose_err_add(off, q, g_now);
  EXPECT("a pose from an origin of its own: 30 cm, all of it ahead", g_pose_err.max_cm > 29.5f && g_pose_err.max_cm < 30.5f
         && g_pose_err.sum_d[2] / g_pose_err.n < -0.29f && g_pose_err.sum_d[0] / g_pose_err.n < 0.01f);
#endif
  if (fails)
    fputs(g_log, stdout);
  printf("%s: %d failed\n", fails ? "test_origin_watch FAILED" : "test_origin_watch ok", fails);
  return fails != 0;
}
