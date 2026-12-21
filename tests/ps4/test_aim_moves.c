// SPDX-License-Identifier: GPL-3.0-or-later
// A PS4 game that reads two Moves and the Aim at once, the way Borderlands 2 VR does (report 668, its program's update at
// 0xaeac00): it opens its DualShock 4, the special port and two Moves, has VrTracker follow the headset and the Moves,
// and adds the buttons and sticks of every connected controller up. With the Sense pair as both, one press came twice
// and a pushed stick both walked and pressed a Move button. Built twice by run.sh: OLD is 1.4.1's aim.c and move.c, which
// must show it; the newest must not, and must still give the Aim to a game that has it tracked (Farpoint, Firewall).
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "agent.h"
#include "vr2.h"

static int fails, checks;
#define EXPECT(what, cond) do { checks++; if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } } while (0)
void agent_log(const char *fmt, ...) { (void)fmt; }
static u64 g_clock = 5000000;
static u64 clock_stub(void) { return g_clock; }
u64 (*sceKernelGetProcessTime)(void) = clock_stub;
static int usleep_stub(u32 us) { return 0; }
int (*sceKernelUsleep)(u32) = usleep_stub;

/* the Sense pair, as sense.c hands it out */
static struct sense_state S[2];
int sense_read(int side, u64 time, struct sense_state *out) { *out = S[side & 1]; return out->connected; }
int sense_connected(int side) { return S[side & 1].connected; }
void sense_poll(void) {}
void sense_start_early(void) {}
void sense_vibrate(int side, float amp, u32 ms) {}
int buttons_side(int side) { return side & 1; }
int menu_open(void) { return 0; }
int feel_hand(int side, float amp) { return 0; }
void feel_pad_rumble(s32 h, const u8 v[2], u8 out[2]) { memcpy(out, v, 2); }
int astro_pad_vibration(s32 h, const u8 *v) { return 0; }
struct agent_header tgovr_hdr;
vrset_live g_vrset;
struct vr_state g_vr = {.user_id = 1};
u32 vr_profile(void) { return 0; }
int vr2_tracking_live(void) { return 1; }
void hand_wanted(void) {}
void vr_move_imu_frame(const float r[4], float out[4]) { memcpy(out, r, 16); }
void vr_world_to_local(const float q[4], const float v[3], float out[3]) { memcpy(out, v, 12); }
void vr_move_pose(int side, u64 time, struct tracked *out) { memset(out, 0, sizeof *out), out->pose.rot[3] = 1; }
int vr_options_held(int who, int down, const char *what) { return 0; } /* vr.c's: test_bt_reset.c */
void vr_device_pose(u32 type, s32 h, u64 t, struct tracked *out) { vr_move_pose(1, t, out); }
int sense_pad_pose(u64 time, struct tracked *out) { vr_move_pose(1, time, out); return 1; }
int player_pad_handle(s32 h) { return h == 0x100; }
#define H(name) void *orig_##name;
#include "hooks.inc"
#undef H
static s32 sim_open(s32 u, s32 type, s32 i, const void *p) { return type == 2 ? -1 : 0x100; }
/* the console's own pad calls, which the Aim asks for a wheel on the special port (aim.c real_on) */
int agent_request(u32 cmd) { return 0; }
int (*scePadGetControllerInformation)(s32, void *);
int (*scePadReadState)(s32, void *);
int (*scePadRead)(s32, void *, s32);
#include "vrt_src.inc" /* vrtracker.c: the devices the game registered */
#include "move_src.inc"
#include "aim_src.inc"

/* -- the game ------------------------------------------------------------------------------------------------- */
#define CRO 0x4000u
#define CIR 0x2000u
#define SQU 0x8000u
#define TRI 0x1000u
static s32 g_aim, g_mv_h[2];
struct frame { int cross, circle, triangle, square, fire, moves, pads; int sx, sy; };
/* one frame: how many controllers have each button down, and the sticks of the pads */
static struct frame frame(void) {
  struct frame f;
  memset(&f, 0, sizeof f);
  g_clock += 16667;
  for (int i = 0; i < 2; i++) {
    struct move_data d;
    if (h_sceMoveReadStateLatest(g_mv_h[i], &d) != 0)
      continue;
    f.moves++;
    f.cross += (d.buttons & MOVE_BTN_CROSS) != 0, f.circle += (d.buttons & MOVE_BTN_CIRCLE) != 0;
    f.triangle += (d.buttons & MOVE_BTN_TRIANGLE) != 0, f.square += (d.buttons & MOVE_BTN_SQUARE) != 0;
    f.fire += (d.buttons & MOVE_BTN_T) != 0;
  }
  u8 info[0x1c], d[0x78];
  s32 got;
  if (h_scePadGetControllerInformation(g_aim, info) == 0 && info[0xc] && aim_read(g_aim, d, 1, &got, 1) && got == 0) {
    const u32 b = *(u32 *)d;
    f.pads++;
    f.cross += (b & CRO) != 0, f.circle += (b & CIR) != 0, f.triangle += (b & TRI) != 0, f.square += (b & SQU) != 0;
    f.fire += (b & 0x300) != 0 || d[8] > 30 || d[9] > 30;
    f.sx = d[4] - 128, f.sy = d[5] - 128;
  }
  return f;
}
static void rest(void) {
  memset(S, 0, sizeof S);
  for (int i = 0; i < 2; i++)
    S[i].connected = S[i].tracked = 1, S[i].rot[3] = 1;
}

int main(void) {
  g_vrset.n = VRSET_N, vrset_defaults(g_vrset.v);
  orig_scePadOpen = sim_open;
  rest();
  /* as 668's log has it: the special port, the headset, then both Moves, on the tracker at once */
  g_aim = h_scePadOpen(1, PAD_PORT_SPECIAL, 0, 0);
  h_sceVrTrackerInit("");
  h_sceVrTrackerRegisterDevice(VRT_DEVICE_HMD, 0xf000000);
  h_sceMoveInit();
  for (int i = 0; i < 2; i++)
    g_mv_h[i] = h_sceMoveOpen(1, 0, i), h_sceVrTrackerRegisterDevice(VRT_DEVICE_MOVE, g_mv_h[i]);
  struct frame f = frame();
  EXPECT("both Moves and the Aim are there, nothing pressed", f.moves == 2 && f.pads == 1 && !f.cross && !f.fire && !f.sx);

  S[1].buttons = CRO, f = frame();
  const int cross = f.cross;
  rest(), S[1].trigger = S[1].r2 = 200, S[1].buttons = 0x200, f = frame();
  const int fire = f.fire;
  rest(), S[0].stick[1] = 1, f = frame(); /* the left stick ahead: to walk */
  const int walked = f.sy, pressed = f.triangle;
  printf("668: one press of Cross is %d, one pull of the trigger %d; the stick pushed ahead walks %d and presses %d\n", cross, fire, walked, pressed);
#ifdef OLD
  EXPECT("1.4.1: every press comes twice", cross == 2 && fire == 2);
  EXPECT("1.4.1: the stick walks and presses", walked == -127 && pressed == 1);
#else
  EXPECT("one press is one press", cross == 1 && fire == 1);
  EXPECT("the stick is the Move's button, and doesn't walk", walked == 0 && pressed == 1);
  g_vrset.v[VRSET_MOVESTICK] = 1, f = frame();
  EXPECT("left a stick, it walks and presses nothing", f.sy == -127 && !f.triangle && !f.cross);
  rest(), S[0].buttons = SQU, f = frame();
  EXPECT("and a press is still one", f.square == 1);
  g_vrset.v[VRSET_MOVESTICK] = 0;

  /* the player has the pair as the game's DualShock 4: no Move, no Aim */
  rest(), S[1].buttons = CRO, g_vrset.v[VRSET_GAMEPAD] = 1, g_clock += 600000, f = frame();
  EXPECT("as the gamepad: no Moves, no Aim", !f.moves && !f.pads && !f.cross);
  u8 d[0x78] = {0};
  d[4] = d[5] = d[6] = d[7] = 128, d[0x4c] = 1;
  sense_into_pad(d);
  EXPECT("the press is the DualShock 4's", *(u32 *)d == CRO);
  g_vrset.v[VRSET_GAMEPAD] = 0, g_clock += 600000;

  /* a game that has the Aim tracked plays with it, Moves or not, also between two levels */
  h_sceVrTrackerRegisterDevice(VRT_DEVICE_GUN, g_aim);
  S[0].stick[1] = 1, f = frame();
  EXPECT("a game that tracks the Aim gets all of it", f.cross == 2 && f.sy == -127);
  h_sceVrTrackerUnregisterDevice(g_aim), f = frame();
  EXPECT("also when it has let go of it for a while", f.cross == 2);
#endif
  if (fails)
    return printf("test_aim_moves: %d of %d FAILED\n", fails, checks), 1;
  return printf("test_aim_moves: %d ok\n", checks), 0;
}
