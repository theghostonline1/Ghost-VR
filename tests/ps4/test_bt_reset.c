// SPDX-License-Identifier: GPL-3.0-or-later
// Blood & Truth's calibration screen (reports 695 698 701 702: the player stays on it) on a simulated PS5, with the
// game's own code: its system-event poll (1.10 0x100e9d0, 1.11 0x100e5a0) sends message 0x1ec53f42 when the system
// hands it ResetVrPosition, and its GameInterface (1.10 0x1e11400, 1.11 0x1e10220) fires "Calibrate was pressed" from
// that message, which the screen waits for. A PS4 sent the event when the player held START on a Move ("hold to reset
// your VR position"); TGOVR sent one only after its own first seat, 2 s into VR, before the screen listens (each of
// those reports has exactly that one). The agent's real vr.c and move.c (-DOLD: 1.4.8's, fe22672), its
// sceSystemServiceGetStatus/ReceiveEvent hooks cut out of system.c, a Sense pair on a simulated clock, and the decrypted
// eboots GVR_BT_110 / GVR_BT_111 (kept outside the repo; the game's part is skipped without them). 702's own presses:
// a quick tap of Options (0.33 s, 19:54:29.120) and a hold (1.8 s, 19:54:38.733).
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "eboot_map.h"

static int fails, checks;
#define EXPECT(what, cond) do { checks++; if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } else printf("ok   %s\n", what); } while (0)
static char g_log[1 << 16];
void agent_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_log);
  if (n < sizeof g_log - 512)
    vsnprintf(g_log + n, sizeof g_log - n, fmt, ap), strcat(g_log, "\n");
  va_end(ap);
}
int agent_snprintf(char *out, size_t n, const char *fmt, ...) { /* vr.c's head watch */
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(out, n, fmt, ap);
  va_end(ap);
  return r;
}
static int log_has(const char *s) { return strstr(g_log, s) != 0; }
static int log_count(const char *s) {
  int n = 0;
  for (const char *p = g_log; (p = strstr(p, s)) != 0; p++)
    n++;
  return n;
}
static u64 g_clock = 50000000;
static u64 time_stub(void) { return g_clock; }
u64 (*sceKernelGetProcessTime)(void) = time_stub;
struct vr_state g_vr = {.ipd = 0.063f, .user_id = 1};
struct agent_header tgovr_hdr;
vrset_live g_vrset;
u32 vr_profile(void) { return 0; }
int hand_palm(int side, float p[3]) { (void)side, (void)p; return 0; }
/* the headset: still, the player seated */
int vr2_head_pose(u64 t, float p[3], float q[4]) {
  (void)t;
  p[0] = 0.02f, p[1] = 1.1f, p[2] = -0.09f, q[0] = q[1] = q[2] = 0, q[3] = 1;
  return 1;
}
int vr2_device_pose(int w, u64 t, float p[3], float q[4], float v[3], float a[3]) { (void)w, (void)t, (void)p, (void)q, (void)v, (void)a; return 0; }
/* the Sense pair: the right one's buttons as the player presses them (0x8 its Options) */
static u32 g_right;
int sense_read(int side, u64 t, struct sense_state *s) {
  (void)t;
  memset(s, 0, sizeof *s);
  s->connected = 1, s->rot[3] = 1, s->buttons = side ? g_right : 0;
  return 1;
}
int sense_connected(int side) { (void)side; return 1; }
int sense_is_pad(void) { return 0; }
void sense_vibrate(int side, float amp, u32 ms) { (void)side, (void)amp, (void)ms; }
void sense_start_early(void) {}
int buttons_side(int side) { return side; }
int feel_hand(int side, float amp) { (void)side, (void)amp; return 0; }
int menu_open(void) { return 0; }
u32 vr2_made_delay(void) { return 0; }
void graphics_tick(int status) { (void)status; }
int buttons_crouched(void) { return 0; }
int vr2_tracking_live(void) { return 1; }
#include "vr.c"
#include "standin.c" /* the stand-in headset, off as on every player's console */
#include "comfort.c"
#include "move.c"

/* the console's own system calls under TGOVR's: no events of its own */
static s32 console_status(u8 *st) { memset(st, 0, 0x10); return 0; }
static s32 console_event(u8 *ev) { (void)ev; return (s32)0x80a10003; }
void *orig_sceSystemServiceGetStatus = (void *)console_status, *orig_sceSystemServiceReceiveEvent = (void *)console_event;
#ifdef OLD /* 1.4.8's vr.c had no head watch; today's event hook names it */
void vr_watch_head(const char *why) { (void)why; }
u64 vr_seat_age_ms(void) { return 0; }
#endif
#include "bt_reset_src.inc" /* system.c: h_sceSystemServiceGetStatus, h_sceSystemServiceReceiveEvent */

/* -- the game ------------------------------------------------------------------------------------------------- */
static const struct build {
  const char *env, *name;
  u64 poll, get_status, receive_event, send, handler, fire, guard;
} k_builds[] = {
    {"GVR_BT_110", "1.10", 0x100e9d0, 0x2142a60, 0x2142a70, 0xf5cb30, 0x1e11400, 0x10ebf60, 0x2988f80},
    {"GVR_BT_111", "1.11", 0x100e5a0, 0x21418a0, 0x21418b0, 0xf5cb30, 0x1e10220, 0x10ebb30, 0x2988f80},
};
static u64 g_guard = 0x1122334455667788ull, *g_guard_at = &g_guard;
static int g_calibrate_sent; /* messages 0x1ec53f42 the game's poll sent */
static u64 g_sent_at;
static void game_send(const u32 *id, u64 a, u64 b, u64 c) {
  (void)a, (void)b, (void)c;
  if (*id == 0x1ec53f42)
    g_calibrate_sent++, g_sent_at = g_clock;
}
static const void *g_fired;
static void game_fire(const void *event, u64 a, u64 b, u64 c, u64 d) { (void)a, (void)b, (void)c, (void)d, g_fired = event; }
static u8 *g_game;
static const struct build *g_build;
static int game(const struct build *b) {
  u8 *e = eboot_map(getenv(b->env));
  if (!e)
    return 0;
  /* the code is the one read by hand: the poll asks for ResetVrPosition, the handler takes the message */
  static const u8 cmp_event[] = {0x3d, 0x0a, 0x00, 0x00, 0x10}, cmp_msg[] = {0x81, 0x3e, 0x42, 0x3f, 0xc5, 0x1e};
  int found = 0;
  for (u64 at = b->poll; at < b->poll + 0x100; at++)
    found |= !memcmp(e + at, cmp_event, sizeof cmp_event);
  if (!found || memcmp(e + b->handler, cmp_msg, sizeof cmp_msg) || e[b->get_status] != 0xff || e[b->receive_event] != 0xff) {
    printf("FAIL %s: not the code these addresses were read from\n", b->name);
    fails++;
    return 0;
  }
  eboot_put(e, b->guard, (u64)g_guard_at, 8); /* __stack_chk_guard */
  eboot_stub(e, b->get_status, (const void *)h_sceSystemServiceGetStatus);
  eboot_stub(e, b->receive_event, (const void *)h_sceSystemServiceReceiveEvent);
  eboot_stub(e, b->send, (const void *)game_send);
  eboot_stub(e, b->fire, (const void *)game_fire);
  g_game = e, g_build = b;
  return 1;
}
/* What reaches the game when it polls: with the game, its own poll; without, the same two calls the way it makes them */
static void poll_events(void) {
  if (g_game) {
    ((void (*)(void))(g_game + g_build->poll))();
    return;
  }
  u8 st[0x100] = {0}, ev[0x2100];
  if (h_sceSystemServiceGetStatus(st) == 0)
    for (s32 n = *(s32 *)st; n > 0; n--)
      if (h_sceSystemServiceReceiveEvent(ev) == 0 && *(u32 *)ev == 0x1000000a)
        g_calibrate_sent++, g_sent_at = g_clock;
}

/* a frame at 60 fps: the game reads its Moves and its head, and polls the system's events */
static void frames(double seconds) {
  struct move_data m;
  struct tracked head;
  for (int n = (int)(seconds * 60); n > 0; n--) {
    g_clock += 16667;
    h_sceMoveReadStateLatest(MOVE_HANDLE_BASE, &m);
    h_sceMoveReadStateLatest(MOVE_HANDLE_BASE + 1, &m);
    vr_get_pose(1, 0, &head);
    poll_events();
  }
}

static void run(const char *who) {
  printf("-- %s\n", who);
  g_calibrate_sent = 0, g_log[0] = 0;
  vr_recenter();
  /* VR starts: TGOVR's first seat owes the game one ResetVrPosition, 2 s later (695 12:02:31.412, 702 19:53:42.930) */
  frames(9);
  EXPECT("the start: one ResetVrPosition, after the seat settled", g_calibrate_sent == 1);
  /* the calibration screen is up: the player looks around and waits; nothing more comes, as in every report */
  g_calibrate_sent = 0;
  frames(30);
  EXPECT("waiting on the screen: nothing", g_calibrate_sent == 0);
  /* 702 19:54:29.120: a quick tap of Options, which the game takes for a pause press */
  g_right = 0x8, frames(0.33), g_right = 0, frames(5);
  EXPECT("a quick tap: no reset", g_calibrate_sent == 0 && !log_has("Options held"));
  /* 702 19:54:38.733: Options held 1.8 s */
  u64 held = g_clock;
  g_right = 0x8, frames(1.8), g_right = 0, frames(5);
#ifdef OLD
  EXPECT("1.4.8: the hold resets nothing and the game gets no event (the screen stays, 702)", g_calibrate_sent == 0);
#else
  EXPECT("the hold: the view resets", log_has("vr: recentre (Options held on the right Move)"));
  EXPECT("and the game gets one ResetVrPosition, about 3 s after the press", g_calibrate_sent == 1 && g_sent_at - held > 2900000 &&
         g_sent_at - held < 3500000);
  EXPECT("through TGOVR's ReceiveEvent", log_has("system: ResetVrPosition -> game"));
  g_calibrate_sent = 0;
  g_right = 0x8, frames(4), g_right = 0, frames(5);
  EXPECT("held on: one reset for one hold", g_calibrate_sent == 1);
  /* the pad and the Moves at once (a game reading both sees the same Options): still one */
  g_calibrate_sent = 0;
  g_log[0] = 0;
  for (int n = 0; n < 90; n++)
    vr_options_held(0, 1, "OPTIONS held"), g_right = 0x8, frames(1.0 / 60);
  vr_options_held(0, 0, "OPTIONS held"), g_right = 0, frames(5);
  EXPECT("one press read through the pad and a Move: one reset", g_calibrate_sent == 1 && log_count("vr: recentre (") == 1);
#endif
}

int main(void) {
  h_sceMoveInit(), h_sceMoveOpen(1, 0, 0), h_sceMoveOpen(1, 0, 1);
  int games = 0;
  for (size_t i = 0; i < sizeof k_builds / sizeof *k_builds; i++) {
    if (!game(&k_builds[i]))
      continue;
    games++;
    run(k_builds[i].name);
    /* the game's GameInterface takes the message and fires "Calibrate was pressed" (its +0x2c0), nothing else does */
    u8 obj[0x400] = {0};
    static u8 event[16];
    *(u64 *)(obj + 0x2c0) = (u64)event;
    const u32 calibrate = 0x1ec53f42, other = 0xe2d54f4c;
    void (*handler)(void *, const u32 *) = (void (*)(void *, const u32 *))(g_game + g_build->handler);
    g_fired = 0, handler(obj, &other);
    EXPECT("GameInterface: another message fires nothing", g_fired == 0);
    handler(obj, &calibrate);
    EXPECT("GameInterface: the reset's message fires \"Calibrate was pressed\"", g_fired == event);
  }
  if (!games) {
    g_game = 0;
    run("without the game (GVR_BT_110, GVR_BT_111: Blood & Truth's decrypted eboots)");
  }
  if (fails) {
    printf("test_bt_reset: %d of %d FAILED\n", fails, checks);
    return 1;
  }
  printf("test_bt_reset: %d ok%s\n", checks, games ? "" : " (the game's own code skipped)");
  return 0;
}
