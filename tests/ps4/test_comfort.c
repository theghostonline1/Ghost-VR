// SPDX-License-Identifier: GPL-3.0-or-later
// Turning, height and looking further in a PS4 game: the agent's own vr.c (the seat the game's poses are counted from)
// and comfort.c, with a headset, controllers and a game played by this file on a simulated clock. The game reads its
// head several times a frame and hands back the pose it drew one to three frames ago, as games do: whatever the player
// turns, Hmd2 must be told where the head really was then, or the world swims.
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails, checks;
static void expect(const char *what, int ok) {
  checks++;
  if (!ok)
    fails++, printf("FAIL %s\n", what);
}
static int g_lines;
void agent_log(const char *fmt, ...) { (void)fmt, g_lines++; }
static u64 g_clock = 50000000;
static u64 time_stub(void) { return g_clock; }
u64 (*sceKernelGetProcessTime)(void) = time_stub;
struct vr_state g_vr = {.ipd = 0.063f};
struct agent_header tgovr_hdr;
vrset_live g_vrset;
static u32 g_profile;
u32 vr_profile(void) { return g_profile; }
int move_side_of_handle(s32 h) { (void)h; return 0; }
int hand_palm(int side, float p[3]) { (void)side, (void)p; return 0; }
// the head in VrTracker2's space
static float g_at[3] = {0.4f, 1.2f, -0.3f}, g_look = 25, g_down;
static void look_quat(float yaw, float pitch, float q[4]) {
  const float r = 0.017453293f, sy = sinf(yaw * r / 2), cy = cosf(yaw * r / 2), sx = sinf(pitch * r / 2), cx = cosf(pitch * r / 2);
  q[0] = cy * sx, q[1] = sy * cx, q[2] = -sy * sx, q[3] = cy * cx;
}
int vr2_head_pose(u64 t, float p[3], float q[4]) {
  (void)t;
  memcpy(p, g_at, 12), look_quat(g_look, g_down, q);
  return 1;
}
int vr2_device_pose(int w, u64 t, float p[3], float q[4], float v[3], float a[3]) { (void)w, (void)t, (void)p, (void)q, (void)v, (void)a; return 0; }
int sense_read(int side, u64 t, struct sense_state *s) { (void)side, (void)t; memset(s, 0, sizeof *s); return 0; }
int menu_open(void) { return 0; }
int sense_is_pad(void) { return 0; } /* aim.c: test_buttons.c */
static u32 g_made_delay; /* vr2.c's, made_out.h: test_made.c */
u32 vr2_made_delay(void) { return g_made_delay; }
int agent_snprintf(char *out, size_t n, const char *fmt, ...) { /* vr.c's head watch (09affa1) */
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(out, n, fmt, ap);
  va_end(ap);
  return r;
}
#include "vr.c"
#include "standin.c" /* the stand-in headset, off as on every player's console */
#include "comfort.c"
#include "buttons.c"

static float set(int id, float x) { return g_vrset.v[id] = x; }
static void defaults(void) { g_vrset.n = VRSET_N, vrset_defaults(g_vrset.v); }
static u8 g_pad_now[0x78];
static void stick(float x, float y) { g_pad_now[6] = (u8)(128 + 127 * x), g_pad_now[7] = (u8)(128 - 127 * y); }

/* A frame at 60 fps: the pad is read, the head twice (the game's thread and its renderer), a picture drawn three reads
 * ago handed over. Back: how far the pose Hmd2 is told is off the head's at that read (metres and degrees/100). */
enum { LATE = 5 };
static struct { struct pose game; float at[3], rot[4]; } g_drawn[LATE];
static int g_drawn_n;
static struct tracked g_seen;
static u8 g_got[0x78];
static float frame(void) {
  float worst = 0;
  for (int k = 0; k < 2; k++) {
    g_clock += 8333;
    memcpy(g_got, g_pad_now, sizeof g_got);
    buttons_pad(g_got), comfort_pad(g_got);
    vr_get_pose(1, 0, &g_seen);
    int i = g_drawn_n++ % LATE;
    if (g_drawn_n > LATE) { /* the oldest one's picture is handed over now */
      float p[3], q[4];
      vr_game_to_tracker(&g_drawn[i].game, p, q);
      const float *a = g_drawn[i].at, *r = g_drawn[i].rot;
      float off = fmaxf(fabsf(p[0] - a[0]), fmaxf(fabsf(p[1] - a[1]), fabsf(p[2] - a[2])));
      const float sign = q[0] * r[0] + q[1] * r[1] + q[2] * r[2] + q[3] * r[3] < 0 ? -1 : 1;
      float apart = 0; /* (an arc cosine near 1 has no digits left for small angles) */
      for (int c = 0; c < 4; c++)
        apart += (q[c] - sign * r[c]) * (q[c] - sign * r[c]);
      off = fmaxf(off, 2 * sqrtf(apart) / 0.017453293f / 100);
      worst = fmaxf(worst, off);
    }
    g_drawn[i].game = g_seen.pose;
    memcpy(g_drawn[i].at, g_at, 12);
    look_quat(g_look, g_down, g_drawn[i].rot);
  }
  return worst;
}
static float frames(int n) {
  float worst = 0;
  for (int i = 0; i < n; i++)
    worst = fmaxf(worst, frame());
  return worst;
}
static float yaw_seen(void) { return cmf_yaw(g_seen.pose.rot); }

static void begin(void) {
  defaults(), stick(0, 0), g_profile = 0;
  g_at[0] = 0.4f, g_at[1] = 1.2f, g_at[2] = -0.3f, g_look = 25, g_down = 0, g_drawn_n = 0;
  g_pad_now[0x4c] = 1, g_pad_now[4] = g_pad_now[5] = 128;
  g_clock += 60000000;
  vr_recenter();
  frames(4);
  vr_reset_event(1);
  g_clock += 5000000;
  while (vr_reset_event(0))
    vr_reset_event(1);
  frames(60);
}

int main(void) {
  /* nothing chosen: the stick is the game's, the seat stays */
  begin();
  float was[3];
  memcpy(was, g_seen.pose.pos, 12);
  expect("seated: straight ahead, 1.5 m from the camera", fabsf(yaw_seen()) < 0.01f && fabsf(was[0]) < 1e-4f && fabsf(was[1]) < 1e-4f && fabsf(was[2] - 1.5f) < 1e-4f);
  stick(1, -1);
  expect("nothing chosen: the head's pose comes back as it was", frames(60) < 1e-4f);
  expect("nothing chosen: no turn, the stick is the game's", fabsf(yaw_seen()) < 0.01f && g_got[6] == 255 && g_got[7] == 255);

  /* steps, a step off the middle: on the spot */
  begin(), g_at[0] += 0.15f, g_at[2] += 0.1f, set(VRSET_TURN, 1);
  frames(3);
  memcpy(was, g_seen.pose.pos, 12);
  stick(-1, 0);
  float off = frames(40);
  expect("a push to the left turns 30 degrees, once, on the spot", fabsf(yaw_seen() - 30) < 0.02f &&
         fabsf(g_seen.pose.pos[0] - was[0]) < 1e-3f && fabsf(g_seen.pose.pos[2] - was[2]) < 1e-3f);
  expect("the game doesn't get that stick", g_got[6] == 128);
  expect("pictures drawn before the step keep their place (1 mm, 0.1 degrees)", off < 1e-3f);
  stick(0, 0), frames(3), stick(1, 0), frames(5);
  expect("and back", fabsf(yaw_seen()) < 0.02f);

  /* smooth: 90 degrees a second over two seconds, the head turning against it */
  begin(), set(VRSET_TURN, 2), set(VRSET_TURNSPEED, 120), frames(2);
  stick(1, 0);
  off = 0;
  for (int i = 0; i < 120; i++)
    g_look += 0.7f, g_at[0] += 0.0005f, off = fmaxf(off, frame());
  expect("smooth: 120 degrees a second", fabsf(cmf_wrap(yaw_seen() - (84 - 240))) < 4);
  expect("every picture keeps the head's real pose while it turns (1 mm, 0.1 degrees)", off < 1e-3f);
  stick(0, 0);
  expect("and after", frames(60) < 1e-3f);
  /* a game that hands back its own prediction: a little off the pose it was given */
  stick(1, 0), frames(20);
  struct pose guess = g_seen.pose;
  float p[3], q[4];
  guess.pos[0] += 0.004f;
  vr_game_to_tracker(&guess, p, q);
  expect("a pose of the game's own making lands beside the head too", fabsf(p[0] - g_at[0]) < 0.006f && fabsf(p[2] - g_at[2]) < 0.006f);

  /* round */
  begin(), set(VRSET_TURNBACK, 1), frames(2), stick(0, -1);
  off = frames(30);
  expect("down: round", fabsf(fabsf(yaw_seen()) - 180) < 0.02f && g_got[7] == 128 && off < 1e-3f);
  /* the player's hands turn along: a Move 30 cm ahead stays 30 cm ahead of the face */
  struct pose hand;
  float ahead[3] = {g_at[0] - 0.3f * sinf(g_look * 0.017453293f), g_at[1], g_at[2] - 0.3f * cosf(g_look * 0.017453293f)}, hq[4], f[3], rel[3];
  look_quat(g_look, 0, hq);
  vr_tracker_to_game(ahead, hq, &hand);
  for (int i = 0; i < 3; i++)
    f[i] = hand.pos[i] - g_seen.pose.pos[i];
  vr_world_to_local(g_seen.pose.rot, f, rel);
  expect("the hands turn along", fabsf(rel[0]) < 1e-3f && fabsf(rel[2] + 0.3f) < 1e-3f);

  /* the pad nothing tracks stays in front of the player however they turn */
  begin();
  vr_pad_read(g_got), frames(30);
  struct tracked t;
  for (int i = 0; i < 100; i++)
    frame(), vr_get_pose(0, 0, &t);
  set(VRSET_TURN, 2), frames(2), stick(1, 0);
  for (int i = 0; i < 60; i++)
    frame(), vr_get_pose(0, 0, &t);
  for (int i = 0; i < 3; i++)
    f[i] = t.pose.pos[i] - g_seen.pose.pos[i];
  vr_world_to_local(g_seen.pose.rot, f, rel);
  expect("the DualSense stays half a metre ahead, also halfway through a smooth turn", fabsf(rel[0]) < 0.02f && fabsf(rel[1] + 0.17f) < 0.02f && fabsf(rel[2] + 0.5f) < 0.02f);

  /* looking further */
  begin(), set(VRSET_NECK, 1.5f);
  off = 0;
  for (int i = 0; i < 60; i++)
    g_look += 1, off = fmaxf(off, frame());
  expect("60 degrees to the left count for 90", fabsf(yaw_seen() - 90) < 0.1f && off < 2e-3f);
  for (int i = 0; i < 60; i++)
    g_look -= 1, frame();
  expect("straight ahead is straight ahead again", fabsf(yaw_seen()) < 0.05f && fabsf(g_seen.pose.pos[0]) < 1e-3f);

  /* height: once the game has taken its reset, eased in; a pose still comes back to where it was */
  begin(), set(VRSET_HEIGHT, 20);
  off = frames(4);
  expect("higher, not with a jolt", g_seen.pose.pos[1] > 0.01f && g_seen.pose.pos[1] < 0.1f && off < 0.035f);
  frames(60);
  expect("20 cm", fabsf(g_seen.pose.pos[1] - 0.2f) < 1e-3f && frame() < 1e-4f);
  vr_recenter(), frames(3);
  expect("the reset counts from the head: no height while the game is owed one", fabsf(g_seen.pose.pos[1]) < 1e-4f);
  g_clock += 2100000, frames(2);
  expect("the game takes it", vr_reset_event(1) == 1);
  frames(10);
  expect("still none right after", fabsf(g_seen.pose.pos[1]) < 1e-4f);
  frames(90);
  expect("and then it is there again", fabsf(g_seen.pose.pos[1] - 0.2f) < 1e-3f);

  /* the blinders for the compositor */
  begin();
  float cone[2];
  g_pad_now[5] = 0; /* walking */
  for (int i = 0; i < 40; i++)
    frame(), comfort_cone(0, cone);
  expect("no blinders unless chosen", cone[0] == 0 && cone[1] == 0);
  set(VRSET_BLINDERS, 1);
  for (int i = 0; i < 40; i++)
    frame(), comfort_cone(0, cone);
  expect("walking: closed to 22 degrees", fabsf(cone[0] - tanf(22 * 0.017453293f)) < 1e-3f);
  comfort_cone(1, cone);
  expect("none on a flat screen", cone[1] == 0);
  g_pad_now[5] = 128;
  for (int i = 0; i < 40; i++)
    frame(), comfort_cone(0, cone);
  expect("standing: open", cone[1] == 0);

  /* the Sense pair: a Move game's right stick presses no buttons while it turns */
  begin(), set(VRSET_TURN, 1);
  struct sense_state l = {.connected = 1}, r = {.connected = 1};
  for (int i = 0; i < 3; i++)
    comfort_sense(0, &l), comfort_sense(1, &r), r.stick[0] = r.stick[1] = 0, frame();
  r.stick[0] = 1, r.stick[1] = 0.5f, l.stick[0] = -1;
  comfort_sense(0, &l), comfort_sense(1, &r), frame();
  expect("Sense: sideways is the player's, the rest the game's", r.stick[0] == 0 && r.stick[1] == 0.5f && l.stick[0] == -1 && fabsf(yaw_seen() + 30) < 0.02f);

  /* crouching with a stick's click: the view goes down by half a metre, and Hmd2 is still told where the head really is */
  begin(), set(VRSET_CROUCH, 2), set(VRSET_HEIGHT, 10), frames(90);
  float stood = g_seen.pose.pos[1];
  *(u32 *)g_pad_now = 0x4, off = frames(2), *(u32 *)g_pad_now = 0;
  float down_by = 0, last = g_seen.pose.pos[1];
  int eased = 1;
  for (int i = 0; i < 40; i++) {
    off = fmaxf(off, frame());
    down_by = last - g_seen.pose.pos[1] > down_by ? last - g_seen.pose.pos[1] : down_by, eased &= g_seen.pose.pos[1] <= last + 1e-5f, last = g_seen.pose.pos[1];
  }
  expect("crouched: 55 cm lower than the height picked", fabsf(stood - last - 0.55f) < 1e-3f);
  expect("eased, at most 5 cm a frame", eased && down_by < 0.05f);
  expect("every picture on the way down keeps the head's real pose (1 mm)", off < 1e-3f);
  expect("the click isn't the game's", *(u32 *)g_got == 0);
  vr_recenter(), frames(2), vr_reset_event(1);
  expect("a reset the game asks for counts from the head itself", fabsf(g_seen.pose.pos[1]) < 1e-3f);
  g_clock += 11000000, frames(90);
  expect("and then it is crouched again", fabsf(g_seen.pose.pos[1] - (0.1f - 0.55f)) < 1e-3f);
  *(u32 *)g_pad_now = 0x4, frames(2), *(u32 *)g_pad_now = 0, off = frames(60);
  expect("up again", fabsf(g_seen.pose.pos[1] - 0.1f) < 1e-3f && off < 1e-3f);

  if (fails) {
    printf("test_comfort (PS4): %d of %d FAILED\n", fails, checks);
    return 1;
  }
  printf("test_comfort (PS4): %d ok\n", checks);
  return 0;
}
