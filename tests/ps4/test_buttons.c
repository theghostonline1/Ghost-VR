// SPDX-License-Identifier: GPL-3.0-or-later
// The player's buttons in a PS4 PS VR game (ps4/agent/buttons.c, core/buttons.h) on a simulated PS5: a DualSense and the
// Sense pair, read by games the way they do it: two Moves (move.c), the Aim (aim.c), a DualShock 4 (aim.c
// sense_into_pad, system.c player_pad). The map, buttons that stay on, the second set, swapped hands with the poses,
// sticks, spheres and rumble, crouching, the menu in the headset and a controller that goes off.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "agent.h"
#include "vr2.h"
#include "comfort.h"

static int fails, checks;
#define EXPECT(what, cond) do { checks++; if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } } while (0)
void agent_log(const char *fmt, ...) { (void)fmt; }
static u64 g_clock = 5000000;
static u64 clock_stub(void) { return g_clock; }
u64 (*sceKernelGetProcessTime)(void) = clock_stub;

/* -- the console: the DualSense 0x100, the Sense pair 0x300 left and 0x400 right ------------------------------ */
static struct { int on[2]; u32 b[2]; u8 stick[2][2], pull[2], motor[2]; } C;
static s32 open_stub(s32 u, s32 type, s32 i, const void *p) { return type >= 3 ? type << 8 : 0x100; }
static s32 handle_stub(s32 u, s32 type, s32 i) { return type >= 3 ? type << 8 : 0x100; }
static s32 read_stub(s32 h, void *s) {
  int side = h == 0x400;
  u8 *r = s;
  memset(r, 0, 0x68);
  *(u32 *)r = C.b[side] | (C.pull[side] > 20 ? side ? 0x200 : 0x100 : 0);
  r[0x40] = (u8)C.on[side], r[4] = C.stick[side][0], r[5] = C.stick[side][1], r[8 + side] = C.pull[side];
  *(float *)(r + 0x14) = side ? 2 : 1; /* the IMU tells them apart */
  return 0;
}
static s32 vib_stub(s32 h, u8 v) { C.motor[h == 0x400] = v; return 0; }
static s32 mode_stub(s32 h, s32 m) { return 0; }
int (*scePadOpen)(s32, s32, s32, const void *) = open_stub;
int (*scePadGetHandle)(s32, s32, s32) = handle_stub;
int (*scePadVrControllerReadState)(s32, void *) = read_stub;
int (*scePadVrControllerSetVibrationMode)(s32, s32) = mode_stub;
int (*scePadVrControllerSetVibration)(s32, u8) = vib_stub;
int (*scePadVrControllerSetTriggerEffects)(s32, s32, const void *);
static int reg_stub(int type, int handle) { return 0; }
static int result_stub(const void *p, void *r) { return 0; }
int (*sceVrTracker2GetResult)(const void *param, void *result) = result_stub;
int (*sceVrTracker2RegisterDevice)(int type, int handle) = reg_stub;
int (*scePthreadCreate)(void *thr, const void *attr, void *(*entry)(void *), void *arg, const char *name);
int (*scePthreadAttrInit)(void *attr);
int (*scePthreadAttrSetstacksize)(void *attr, size_t size);
int (*scePthreadAttrDestroy)(void *attr);
static int usleep_stub(u32 us) { return 0; }
int (*sceKernelUsleep)(u32) = usleep_stub;
/* the left controller is at x = -1, the right at x = 1 */
int vr2_tracker_result(const void *gp, void *res, size_t n) {
  const int right = *(const s32 *)((const u8 *)gp + 4) == 0x400;
  memset(res, 0, n);
  *(u32 *)((u8 *)res + 4) = 1, *(float *)((u8 *)res + 0x60) = right ? 1 : -1, *(float *)((u8 *)res + 0x7c) = 1;
  return 0;
}

/* -- the rest of the agent ------------------------------------------------------------------------------------- */
struct agent_header tgovr_hdr;
vrset_live g_vrset;
struct vr_state g_vr = {.user_id = 1, .wants_sense = 1};
static u32 g_profile;
u32 vr_profile(void) { return g_profile; }
void ps5compat_borrow(int on) {}
void ps5compat_mark_thread(void) {}
void ps5compat_pad(void) {}
static int g_open; /* the menu in the headset */
int menu_open(void) { return g_open; }
static u32 g_menu_saw[2], g_menu_pad;
void menu_sense(int side, struct sense_state *s) {
  g_menu_saw[side] = s->buttons;
  if (g_open)
    s->buttons = s->trigger = s->l2 = s->r2 = 0, s->stick[0] = s->stick[1] = 0;
}
void menu_pad(u8 *d) {
  g_menu_pad = *(u32 *)d;
  if (g_open)
    *(u32 *)d = 0, d[4] = d[5] = d[6] = d[7] = 128, d[8] = d[9] = 0;
}
void perf_sense(int side, const struct sense_state *s) {}
static float g_felt[2]; /* feel.c: the controller in the player's hand */
int feel_hand(int side, float amp) { g_felt[side] = amp; return 0; }
void feel_sense(int side, const struct sense_state *s) { if (s->connected) EXPECT("feel.c sees the controller itself", s->imu_acc[0] == (side ? 2 : 1)); }
void feel_pad_rumble(s32 h, const u8 v[2], u8 out[2]) { memcpy(out, v, 2); }
int astro_pad_vibration(s32 h, const u8 *v) { return 0; }
static float g_imu[4] = {0, 0, 0, 1};
void vr_move_imu_frame(const float r[4], float out[4]) { memcpy(out, g_imu, 16); }
void vr_world_to_local(const float q[4], const float v[3], float out[3]) { memcpy(out, v, 12); }
void vr_move_pose(int side, u64 time, struct tracked *out) { /* vr.c's, as far as these tests look at it */
  struct sense_state s;
  memset(out, 0, sizeof *out);
  sense_read(side, time, &s);
  memcpy(out->pose.pos, s.pos, 12), memcpy(out->pose.rot, s.rot, 16);
}
void vr_device_pose(u32 type, s32 h, u64 t, struct tracked *out) { vr_move_pose(1, t, out); }
int sense_pad_pose(u64 time, struct tracked *out) { vr_move_pose(1, time, out), out->pose.rot[0] = 0.5f; return 1; }
int player_pad_handle(s32 h) { return h == 0x100; }
/* vr.c's: a held Options resets the view (test_bt_reset.c has the real one); what move.c hands it, per controller */
static int g_held[3], g_held_reads[3];
int vr_options_held(int who, int down, const char *what) {
  (void)what;
  if (who >= 0 && who < 3)
    g_held[who] = down, g_held_reads[who] += down;
  return 0;
}
/* the console's own pad calls, which the Aim asks for a wheel on the special port (aim.c real_on) */
int agent_request(u32 cmd) { return 0; }
int (*scePadGetControllerInformation)(s32, void *);
int (*scePadReadState)(s32, void *);
int (*scePadRead)(s32, void *, s32);
static u32 g_tracks, g_tracked; /* what the game had VrTracker follow (vrtracker.c; test_aim_moves.c has the real one) */
int vrt_tracks(u32 type) { return (g_tracks >> type) & 1; }
int vrt_tracked(u32 type) { return (g_tracked >> type) & 1; }
int vr2_tracker_says(void) { return 0; } /* this tracker never says how good its answer is: a place is a place */
#define H(name) void *orig_##name;
#include "hooks.inc"
#undef H
static s32 no_special_pad(s32 u, s32 type, s32 i, const void *p) { return -1; }
#include "comfort.c"
#include "buttons.c"
#include "sense.c"
#include "standin.c" /* the stand-in headset, off as on every player's console */
#include "move.c"
#include "aim.c"
#include "buttons_src.inc" /* system.c player_pad */

/* -- the payload's side: the game's buttons.txt */
#define VRF_SAY(...) ((void)0)
#include "vrset_file.h"
static vrset_file g_set;
static vrf_btn g_btn;
static char g_dir[300];
static void map(const char *text) {
  char path[340];
  static int n;
  snprintf(path, sizeof path, "%s/buttons.txt", g_dir);
  remove(path);
  if (text) {
    FILE *f = fopen(path, "wb");
    for (int i = n++ % 5; i; i--)
      fputc('\n', f); /* another size, however fast the files follow each other */
    fputs(text, f), fclose(f);
  }
  if (vrf_buttons(&g_set, &g_btn))
    g_buttons.map = g_btn.map, g_buttons.serial++;
}
static void set(int id, float x) { g_vrset.v[id] = x; }
static void all_off(void) {
  g_vrset.n = VRSET_N, vrset_defaults(g_vrset.v), g_profile = 0;
  memset(&C, 0, sizeof C), memset(&g_b, 0, sizeof g_b);
  C.on[0] = C.on[1] = 1;
  memset(C.stick, 128, sizeof C.stick);
}

/* a game with two Moves: 0 in the right hand, 1 in the left */
static struct move_data g_mv_now[2];
static u32 moves(int which) {
  g_clock += 8000;
  for (int i = 0; i < 2; i++)
    h_sceMoveReadStateLatest(MOVE_HANDLE_BASE + i, &g_mv_now[i]);
  return g_mv_now[which].buttons;
}
enum { RIGHT, LEFT };
static u32 press(int side, u32 b) { C.b[side] = b; const u32 got = moves(side ? RIGHT : LEFT); return got; }
#define CRO 0x4000u
#define CIR 0x2000u
#define SQU 0x8000u
#define TRI 0x1000u

static u8 g_d[0x78];
static u32 pad(u32 b) { /* the game's DualShock 4, without a Sense pair */
  g_clock += 8000;
  *(u32 *)g_d = b;
  player_pad(g_d);
  return *(u32 *)g_d;
}
static void rest_pad(void) { memset(g_d, 0, sizeof g_d), g_d[4] = g_d[5] = g_d[6] = g_d[7] = 128, g_d[0x4c] = 1; }

int main(int argc, char **argv) {
  snprintf(g_dir, sizeof g_dir, "%s", argc > 1 ? argv[1] : ".");
  memset(&g_set, 0, sizeof g_set);
  snprintf(g_set.dir, sizeof g_set.dir, "%s", g_dir);
  all_off();
  g_clock += 3000000, sense_poll();
  g_s.vr_polls = 1; /* no early poller */
  h_sceMoveInit(), h_sceMoveOpen(1, 0, 0), h_sceMoveOpen(1, 0, 1);

  /* a DualSense that lies on its R2 from before the game's first read (Blood & Truth 652): nothing to the game until it is
   * let go, its other buttons count at once, and R2 counts from its next press on */
  rest_pad(), g_d[0x4c] = 0, pad(0x8); /* not connected yet: says nothing about the buttons */
  rest_pad(), g_d[9] = 255;
  EXPECT("held since before the first read: no press, no pull", pad(0x200) == 0 && g_d[9] == 0);
  g_d[9] = 255;
  EXPECT("a button pressed beside it counts", pad(0x200 | CRO) == CRO && g_d[9] == 0);
  g_d[9] = 0;
  EXPECT("let go", pad(0) == 0);
  g_d[9] = 200;
  EXPECT("the next press counts", pad(0x200) == 0x200 && g_d[9] == 200);
  rest_pad(), pad(0);

  /* nothing chosen, also with a payload that never wrote a map */
  EXPECT("a payload without a map: as they come", press(1, CRO) == MOVE_BTN_CROSS && press(0, SQU) == MOVE_BTN_SQUARE && !press(0, 0) && !press(1, 0));
  map(NULL);
  EXPECT("no map: as they come", press(1, CRO) == MOVE_BTN_CROSS && press(1, 0x800) == MOVE_BTN_MOVE && press(0, TRI) == MOVE_BTN_TRIANGLE && !press(0, 0) && !press(1, 0));
  C.pull[1] = 140, moves(0);
  EXPECT("the trigger as far as it is pulled", g_mv_now[RIGHT].trigger == 140 && g_mv_now[RIGHT].buttons == MOVE_BTN_T && g_mv_now[LEFT].trigger == 0);
  C.pull[1] = 0, moves(0);
  /* Options held on a Sense controller is a Move's START held, which reset the view on a PS4 (Blood & Truth 702) */
  EXPECT("the right Sense's Options: START to the game, and held as Options", press(1, 0x8) == MOVE_BTN_START && g_held[2] && !g_held[1] && !g_held[0]);
  EXPECT("let go", !press(1, 0) && !g_held[2]);
  memset(g_held_reads, 0, sizeof g_held_reads);
  EXPECT("a stick press is START too, but not a held Options", press(1, 0x4) == MOVE_BTN_START && !g_held_reads[2] && !press(1, 0));
  EXPECT("nor is the left's Create", press(0, 0x1) == MOVE_BTN_SELECT && !g_held_reads[1] && !g_held_reads[2] && !press(0, 0));

  /* the map, with two Moves: a button made into another stays in its hand */
  map("cross = circle\nl1 = r2\nsquare = r1 stays\nshift = l3\nshift+circle = options\n");
  EXPECT("Cross is Circle", press(1, CRO) == MOVE_BTN_CIRCLE && !press(1, 0));
  press(0, 0x400);
  EXPECT("L1 is the trigger of the hand that pressed it", g_mv_now[LEFT].buttons == MOVE_BTN_T && g_mv_now[LEFT].trigger == 255 && !g_mv_now[RIGHT].buttons);
  press(0, SQU), press(0, 0);
  EXPECT("Square is the Move button of its hand, and stays on", g_mv_now[LEFT].buttons == MOVE_BTN_MOVE && !g_mv_now[RIGHT].buttons);
  press(0, SQU);
  EXPECT("off with the next press", !press(0, 0));
  press(0, 0x2), press(1, CIR);
  EXPECT("the second set: L3 held in the left hand, Circle of the right is Options", moves(RIGHT) == MOVE_BTN_START && !g_mv_now[LEFT].buttons);
  C.b[0] = 0, moves(0);
  EXPECT("it keeps the set it was pressed with", moves(RIGHT) == MOVE_BTN_START);
  EXPECT("and is Circle the next time", !press(1, 0) && press(1, CIR) == MOVE_BTN_CIRCLE && !press(1, 0));
  EXPECT("the menu sees the player's own button", press(1, CRO) == MOVE_BTN_CIRCLE && g_menu_saw[1] == CRO && !press(1, 0));
  /* nothing stays on past the menu or a controller that goes off */
  press(0, SQU), press(0, 0);
  g_open = 1, moves(0);
  EXPECT("the menu open: nothing", !g_mv_now[LEFT].buttons && !g_mv_now[RIGHT].buttons);
  g_open = 0;
  EXPECT("closed: nothing stayed on", !moves(LEFT));
  press(0, SQU), press(0, 0);
  C.on[0] = 0, moves(0), C.on[0] = 1;
  EXPECT("a controller that went off: nothing stayed on", !moves(LEFT));
  map(NULL);

  /* swapped hands with two Moves */
  set(VRSET_HANDS, 1);
  moves(0);
  EXPECT("the right Move is the left controller, its motion too", g_mv_now[RIGHT].accelerometer[0] != 0 && fabsf(fabsf(g_mv_now[RIGHT].accelerometer[0]) - 1) < 1e-6f &&
         fabsf(fabsf(g_mv_now[LEFT].accelerometer[0]) - 2) < 1e-6f);
  struct tracked at;
  vr_move_pose(1, 0, &at);
  EXPECT("and its place", at.pose.pos[0] == -1);
  C.b[0] = SQU, C.pull[0] = 90, C.b[1] = CIR, moves(0);
  EXPECT("Square there is Cross, its trigger the trigger", g_mv_now[RIGHT].buttons == (MOVE_BTN_CROSS | MOVE_BTN_T) && g_mv_now[RIGHT].trigger == 90 &&
         g_mv_now[LEFT].buttons == MOVE_BTN_TRIANGLE);
  C.b[0] = C.b[1] = 0, C.pull[0] = 0;
  h_sceMoveSetVibration(MOVE_HANDLE_BASE, 200);
  EXPECT("the right Move's rumble shakes the left controller", C.motor[0] == 200 && !C.motor[1] && g_felt[0] > 0.7f);
  h_sceMoveSetVibration(MOVE_HANDLE_BASE, 0);
  C.on[0] = 0, moves(0);
  h_sceMoveSetLightSphere(MOVE_HANDLE_BASE, 9, 0, 0), h_sceMoveSetLightSphere(MOVE_HANDLE_BASE + 1, 0, 9, 0);
  struct cam_sphere sp[4];
  EXPECT("the left controller off: the right Move isn't there, the left one is", h_sceMoveReadStateLatest(MOVE_HANDLE_BASE, &g_mv_now[0]) != 0 &&
         h_sceMoveReadStateLatest(MOVE_HANDLE_BASE + 1, &g_mv_now[1]) == 0 && move_camera_spheres(sp, 4) == 1 && sp[0].rgb[1] == 9);
  C.on[0] = 1;

  /* a game with the DualShock 4 only, played with the Sense pair */
  g_vr.wants_sense = 0;
  all_off(), rest_pad();
  C.pull[0] = 200, C.stick[0][0] = 255, sense_into_pad(g_d);
  EXPECT("the Sense pair as a DualShock 4", g_d[8] == 200 && g_d[9] == 0 && g_d[4] == 255 && g_d[6] == 128 && *(u32 *)g_d & 0x100);
  set(VRSET_HANDS, 1), rest_pad(), sense_into_pad(g_d);
  EXPECT("swapped: L2 and the stick are the right hand's", g_d[8] == 0 && g_d[9] == 200 && g_d[4] == 128 && g_d[6] == 255 && (*(u32 *)g_d & 0x300) == 0x200);
  set(VRSET_HANDS, 2), rest_pad(), sense_into_pad(g_d), rest_pad(), sense_into_pad(g_d);
  EXPECT("swapped, the sticks where they are", g_d[9] == 200 && g_d[4] == 255 && g_d[6] == 128);
  set(VRSET_HANDS, 0), C.pull[0] = 0, C.stick[0][0] = 128, C.stick[0][1] = 0;
  map("l1 = r2\nshift = r1\nshift+stick = dpad\n");
  C.b[0] = 0x400, rest_pad(), sense_into_pad(g_d);
  EXPECT("L1 is R2, all the way", g_d[9] == 255 && g_d[8] == 0 && (*(u32 *)g_d & 0x300) == 0x200);
  C.b[0] = 0, C.b[1] = 0x800, rest_pad(), sense_into_pad(g_d), rest_pad(), sense_into_pad(g_d);
  EXPECT("the left stick is the D-pad while R1 is held", *(u32 *)g_d == 0x10 && g_d[5] == 128);
  map(NULL), g_vr.wants_sense = 1;

  /* the same pair as the DualShock 4 of a game with Moves, by the player's choice (Monster of the Deep 669) */
  all_off(), rest_pad();
  C.b[1] = CRO, sense_into_pad(g_d);
  EXPECT("a game with Moves: its DualShock 4 is the DualSense alone", *(u32 *)g_d == 0 && moves(RIGHT) == MOVE_BTN_CROSS);
  set(VRSET_GAMEPAD, 1);
  EXPECT("the pair is the gamepad: the Moves aren't connected", h_sceMoveReadStateLatest(MOVE_HANDLE_BASE, &g_mv_now[0]) == (s32)0x80ee0008 && !g_mv_now[0].buttons &&
         move_camera_spheres(sp, 4) == 0);
  sense_into_pad(g_d);
  EXPECT("its Cross is the DualShock 4's", *(u32 *)g_d == CRO);
  C.b[1] = 0, C.stick[0][1] = 255, rest_pad(), sense_into_pad(g_d);
  EXPECT("its stick down is the stick down, no button", *(u32 *)g_d == 0 && g_d[5] == 255);
  C.b[1] = 0x8, g_clock += 8000, rest_pad(), sense_into_pad(g_d);
  EXPECT("Options held with the left stick is the D-pad", *(u32 *)g_d == 0x40 && g_d[5] == 128);
  C.b[1] = 0, C.stick[0][1] = 128, g_clock += 8000, rest_pad(), sense_into_pad(g_d);
  EXPECT("and no Options when it is let go", *(u32 *)g_d == 0);
  C.b[1] = 0x8, g_clock += 8000, rest_pad(), sense_into_pad(g_d);
  EXPECT("Options by itself waits for the stick", *(u32 *)g_d == 0);
  C.b[1] = 0, g_clock += 8000, rest_pad(), sense_into_pad(g_d);
  EXPECT("and is a press when let go", *(u32 *)g_d == 0x8);
  g_clock += 100000, rest_pad(), sense_into_pad(g_d);
  EXPECT("that ends", *(u32 *)g_d == 0);
  C.b[0] = 0x1, g_clock += 8000, rest_pad(), sense_into_pad(g_d), C.b[0] = 0, g_clock += 8000, rest_pad(), sense_into_pad(g_d);
  EXPECT("Create is the touch pad's click", *(u32 *)g_d == PAD_BTN_TOUCH);
  g_clock += 100000;
  rest_pad(), sense_motion_into_pad(g_d);
  EXPECT("it moves as the right controller does", *(float *)(g_d + 0xc) == 0.5f && *(float *)(g_d + 0x1c) == 2);
  C.b[1] = CRO, memset(g_d, 0, sizeof g_d), sense_into_pad(g_d);
  EXPECT("the DualSense off: the pair is the controller", g_d[0x4c] == 1 && g_d[0x68] == 1 && g_d[4] == 128 && g_d[7] == 128 && *(u32 *)g_d == CRO && *(float *)(g_d + 0x18) == 1);
  EXPECT("in the player's hands", sense_pad_held(g_clock) && !sense_pad_held(g_clock + 31000000));
  C.on[0] = C.on[1] = 0, memset(g_d, 0, sizeof g_d), sense_into_pad(g_d);
  EXPECT("the pair off as well: no controller", !g_d[0x4c]);
  C.on[0] = C.on[1] = 1, set(VRSET_GAMEPAD, 2), g_vr.wants_sense = 0, rest_pad(), sense_into_pad(g_d);
  EXPECT("never the gamepad, if the player says so", *(u32 *)g_d == 0);
  C.b[1] = 0, set(VRSET_GAMEPAD, 0), g_vr.wants_sense = 1;

  /* the stick as a Move's other buttons */
  all_off();
  C.stick[1][0] = 235, C.stick[1][1] = 30;
  EXPECT("a push a little off the straight is one button", moves(RIGHT) == MOVE_BTN_CIRCLE);
  C.stick[1][0] = 225, C.stick[1][1] = 25;
  EXPECT("and stays that one on the line between two", moves(RIGHT) == MOVE_BTN_CIRCLE);
  C.stick[1][0] = 150;
  EXPECT("until it is clearly the other", moves(RIGHT) == MOVE_BTN_TRIANGLE);
  C.stick[1][0] = 128, C.stick[1][1] = 65;
  EXPECT("held half way back", moves(RIGHT) == MOVE_BTN_TRIANGLE);
  C.stick[1][1] = 80;
  EXPECT("let go", moves(RIGHT) == 0);
  C.stick[1][1] = 65;
  EXPECT("a half push is none", moves(RIGHT) == 0);
  C.stick[1][1] = 0, set(VRSET_MOVESTICK, 1);
  EXPECT("a stick, by the player's choice: no button", moves(RIGHT) == 0);
  C.stick[1][1] = 128, set(VRSET_MOVESTICK, 0);

  /* the Aim */
  all_off();
  orig_scePadOpen = no_special_pad;
  h_scePadOpen(1, PAD_PORT_SPECIAL, 0, 0);
  set(VRSET_HANDS, 1);
  C.b[0] = 0x400, C.pull[0] = 77, C.stick[0][1] = 0;
  u8 a[0x78];
  s32 got;
  g_clock += 600000;
  aim_read(AIM_HANDLE, a, 1, &got, 0);
  EXPECT("the Aim, held left-handed: L1 and L2 are R1 and R2, the motion the left hand's", (*(u32 *)a & 0xf00) == 0xa00 && a[9] == 77 && a[8] == 0 && a[7] == 0 && a[5] == 128 && *(float *)(a + 0x1c) == 1);
  u8 v[2] = {128, 0};
  h_scePadSetVibration(AIM_HANDLE, v);
  EXPECT("and shakes the left controller", C.motor[0] == 128 && !C.motor[1]);

  /* the player's DualSense */
  all_off(), rest_pad();
  g_d[4] = 37, g_d[7] = 201, g_d[8] = 13;
  u8 same[0x78];
  *(u32 *)g_d = CRO | 0x40000000u, memcpy(same, g_d, sizeof same);
  pad(CRO | 0x40000000u);
  EXPECT("nothing chosen: to the last bit as it comes", !memcmp(g_d, same, sizeof same));
  map("cross = square\nl2 = r2 stays\nshift = touchpad\nshift+stick = dpad\n");
  rest_pad();
  EXPECT("Cross is Square", pad(CRO) == SQU && g_menu_pad == CRO && !pad(0));
  g_d[8] = 30, pad(0x100);
  EXPECT("a light pull of L2 does nothing yet", !(*(u32 *)g_d & 0x200) && g_d[9] == 0);
  rest_pad(), g_d[8] = 230, pad(0x100), rest_pad(), pad(0);
  EXPECT("pulled and let go: R2 stays", *(u32 *)g_d == 0x200 && g_d[9] == 255 && g_d[8] == 0);
  rest_pad(), g_d[5] = 0, pad(0x100000);
  EXPECT("the stick is the D-pad while the touchpad is pressed", *(u32 *)g_d == 0x210 && g_d[5] == 128);
  g_open = 1, rest_pad(), pad(0), g_open = 0, rest_pad();
  EXPECT("after the menu nothing stayed on", !pad(0) && g_d[9] == 0);
  rest_pad(), g_d[8] = 230, pad(0x100), rest_pad(), *(u32 *)g_d = 0x80000000u, player_pad(g_d);
  EXPECT("the console's own screen: the sample as it is", *(u32 *)g_d == 0x80000000u && g_d[9] == 0);
  rest_pad();
  EXPECT("and nothing stays on past it", !pad(0));
  map(NULL);
  set(VRSET_DEADZONE, 0.25f), rest_pad(), g_d[4] = 150, g_d[6] = 255, pad(0);
  EXPECT("a dead zone: a small drift is none, all the way stays all the way", g_d[4] == 128 && g_d[6] == 255);
  set(VRSET_DEADZONE, 0), set(VRSET_TURN, 1), map("shift = l3\n"), rest_pad(), g_d[6] = 255, pad(0);
  EXPECT("turning takes the stick after the map", g_d[6] == 128);
  map(NULL), set(VRSET_TURN, 0);

  /* crouching, on whichever controller */
  set(VRSET_CROUCH, 1), rest_pad();
  EXPECT("standing", !buttons_crouched() && !pad(0x2) && buttons_crouched());
  pad(0);
  EXPECT("still crouched", buttons_crouched() && !pad(0x2) && !buttons_crouched() && !pad(0));
  press(0, 0x2);
  EXPECT("with the left Sense's stick, and the click isn't the game's", buttons_crouched() && !g_mv_now[LEFT].buttons);
  press(0, 0), set(VRSET_CROUCH, 0);
  EXPECT("switched off: standing", !buttons_crouched());

  if (fails) {
    printf("test_buttons (PS4): %d of %d FAILED\n", fails, checks);
    return 1;
  }
  printf("test_buttons (PS4): %d ok\n", checks);
  return 0;
}
