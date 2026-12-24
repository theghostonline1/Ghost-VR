// SPDX-License-Identifier: GPL-3.0-or-later
// A PS4 game's rumble on a simulated PS5 (ps4/agent/feel.c with the real sense.c, the Move's and the pad's vibration
// calls cut out of move.c and aim.c, and the headset's motor out of astro_head.c): with nothing set the console gets
// exactly the game's calls, then the headset, the triggers, the strength, the watchdog, the test and Astro Bot's own.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "agent.h"
#include "vr2.h"
#include "astro.h"
#include "haptics.h"

static int fails, checks;
#define EXPECT(what, cond) do { checks++; if (!(cond)) { printf("FAIL %s\n", what); fails++; } } while (0)
void agent_log(const char *fmt, ...) {
  if (!getenv("VERBOSE")) return;
  va_list ap; va_start(ap, fmt); printf("  log: "); vprintf(fmt, ap); printf("\n"); va_end(ap);
}
static u64 g_clock = 5000000;
static u64 clock_stub(void) { return g_clock; }
u64 (*sceKernelGetProcessTime)(void) = clock_stub;

/* the console: a DualSense (0x100) and the Sense pair (0x300 left, 0x400 right) */
static struct {
  u8 sense[2]; int nsense[2];      /* the Sense motors and their calls */
  u8 pad[2]; int npad;             /* the DualSense's */
  u32 head; int nhead;             /* the headset's */
  hap_param fx, pad_fx; int nfx, npad_fx, refuse;
  int on[2]; u8 pull[2]; u32 b[2];
} C;
static s32 open_stub(s32 u, s32 type, s32 i, const void *p) { return type >= 3 ? type << 8 : 0x100; }
static s32 handle_stub(s32 u, s32 type, s32 i) { return type >= 3 ? type << 8 : 0x100; }
static s32 read_stub(s32 h, void *s) {
  int side = h == 0x400;
  memset(s, 0, 0x68);
  ((u8 *)s)[0x40] = (u8)C.on[side], ((u8 *)s)[4] = ((u8 *)s)[5] = 128, ((u8 *)s)[8 + side] = C.pull[side];
  return 0;
}
static s32 vib_stub(s32 h, u8 v) { C.sense[h == 0x400] = v, C.nsense[h == 0x400]++; return 0; }
static s32 mode_stub(s32 h, s32 m) { return 0; }
static s32 fx_stub(s32 l, s32 r, const void *e) {
  EXPECT("both Sense controllers, left then right", l == 0x300 && r == 0x400);
  C.nfx++;
  if (C.refuse) return (s32)0x80920003;
  memcpy(&C.fx, e, sizeof C.fx);
  return 0;
}
static s32 pad_fx_stub(s32 h, const void *e) {
  C.npad_fx++;
  if (C.refuse || h != 0x100) return (s32)0x80920003;
  memcpy(&C.pad_fx, e, sizeof C.pad_fx);
  return 0;
}
static s32 pad_vib_stub(s32 h, const void *v) { if (h != 0x100) return (s32)0x80920003; memcpy(C.pad, v, 2), C.npad++; return 0; }
static s32 head_stub(s32 h, u32 level) { C.head = level, C.nhead++; return 0; }
int (*scePadOpen)(s32, s32, s32, const void *) = open_stub;
int (*scePadGetHandle)(s32, s32, s32) = handle_stub;
int (*scePadVrControllerReadState)(s32, void *) = read_stub;
int (*scePadVrControllerSetVibrationMode)(s32, s32) = mode_stub;
int (*scePadVrControllerSetVibration)(s32, u8) = vib_stub;
int (*scePadVrControllerSetTriggerEffects)(s32, s32, const void *) = fx_stub;
int (*scePadSetTriggerEffect)(s32, const void *) = pad_fx_stub;
int (*scePadSetVibration)(s32, const void *) = pad_vib_stub;
int (*sceHmd2SetVibration)(s32, u32) = head_stub;

/* never reached here: the early poller and the poses */
int (*scePthreadCreate)(void *thr, const void *attr, void *(*entry)(void *), void *arg, const char *name);
int (*scePthreadAttrInit)(void *attr);
int (*scePthreadAttrSetstacksize)(void *attr, size_t size);
int (*scePthreadAttrDestroy)(void *attr);
int (*sceVrTracker2GetResult)(const void *param, void *result);
int (*sceVrTracker2RegisterDevice)(int type, int handle);

/* the rest of the agent */
struct agent_header tgovr_hdr;
vrset_live g_vrset;
struct astro_cfg g_astro;
struct vr_state g_vr;
int vr2_hmd_handle(void) { return 1; }
static int usleep_stub(u32 us) { return 0; }
int (*sceKernelUsleep)(u32) = usleep_stub;
void ps5compat_borrow(int on) {}
void ps5compat_mark_thread(void) {}
void ps5compat_pad(void) {}
int vr2_tracker_result(const void *gp, void *res, size_t n) { return -1; }
void comfort_sense(int side, struct sense_state *s) { (void)side, (void)s; }
void perf_sense(int side, const struct sense_state *s) { (void)side, (void)s; } /* perf.c: test_menu.c */
void menu_sense(int side, struct sense_state *s) { s->trigger = 0; /* open: the game sees none of it */ }
int astro_pad_vibration(s32 h, const u8 *v) { return 0; }
int aim_handle(s32 h) { return h == 0x41494d00; }
static int real_on(void) { return 0; }
static s32 g_real;
#define CALL_ORIG(type, name, ...) name(__VA_ARGS__)
#define PADS_NO_BUZZ 64u
#define MOVE_HANDLE_BASE 0x700
#define MOVE_ERR_INVALID_HANDLE -1
static struct { struct { u8 motor; } m[2]; } g_mv;
int move_side_of_handle(s32 h) { return h == 0x700 ? 1 : h == 0x701 ? 0 : -1; }
int menu_open(void) { return 1; }
static int g_pair; /* aim.c: the Sense pair is the game's DualShock 4, in the player's hands */
int sense_pad_held(u64 now) { return g_pair; }
int sense_is_pad(void) { return g_pair; }
#include "buttons.c" /* nothing chosen: test_buttons.c has the rest */
#include "sense.c"
#include "standin.c" /* the stand-in headset, off as on every player's console */
#include "feel_src.inc" /* the motor; h_sceMoveSetVibration, h_scePadSetVibration */
#include "feel.c"

static int g_reads = 1; /* the game reads its controllers */
static void frames(int n, u8 l2, u8 r2, int pad_on) {
  for (int i = 0; i < n; i++) {
    if (g_reads) {
      struct sense_state s;
      sense_read(0, 0, &s), sense_read(1, 0, &s);
      EXPECT("a read through the menu: the game gets no trigger", s.trigger == 0);
      u8 d[0x78] = {0};
      d[8] = l2, d[9] = r2, d[0x4c] = (u8)pad_on;
      feel_pad(0x100, d);
    }
    for (int k = 0; k < 8; k++) /* the VR loop, every ms or so */
      g_clock += 1389, sense_poll(), feel_tick(g_clock);
  }
}
static void set_all(float rumble, float head, int triggers, float force, float stop) {
  g_vrset.n = VRSET_N;
  vrset_defaults(g_vrset.v);
  g_vrset.v[VRSET_RUMBLE] = rumble, g_vrset.v[VRSET_HEADRUMBLE] = head, g_vrset.v[VRSET_TRIGGERS] = (float)triggers;
  g_vrset.v[VRSET_FORCE] = force, g_vrset.v[VRSET_RUMBLESTOP] = stop;
}
static void pad_rumble(u8 large, u8 small) { u8 v[2] = {large, small}; h_scePadSetVibration(0x100, v); }

int main(void) {
  C.on[0] = C.on[1] = 1;
  /* nothing set (also with a payload that never wrote the settings) */
  for (int own = 0; own < 2; own++) {
    if (own) set_all(1, 0, 0, 0.6f, 0);
    int calls = C.nsense[0] + C.nsense[1], pads = C.npad;
    frames(50, 255, 255, 1);
    h_sceMoveSetVibration(0x700, (u8)(200 + own)), h_sceMoveSetVibration(0x700, (u8)(200 + own)), h_sceMoveSetVibration(0x701, (u8)(90 + own));
    pad_rumble(255, 70), frames(400, 255, 255, 1);
    EXPECT("nothing set: the Moves' motors as the game set them, once each", C.sense[1] == 200 + own && C.sense[0] == 90 + own && C.nsense[0] + C.nsense[1] == calls + 2);
    EXPECT("the pad's as they are", C.pad[0] == 255 && C.pad[1] == 70 && C.npad == pads + 1);
    EXPECT("the headset and the triggers are never touched", !C.nhead && !C.nfx && !C.npad_fx);
  }
  h_sceMoveSetVibration(0x700, 0), h_sceMoveSetVibration(0x701, 0), pad_rumble(0, 0);

  /* this game's strength */
  set_all(0.5f, 0, 0, 0.6f, 0);
  h_sceMoveSetVibration(0x700, 200), pad_rumble(200, 100);
  EXPECT("half as strong on the Sense controllers and the pad", C.sense[1] == 100 && C.pad[0] == 100 && C.pad[1] == 50);
  set_all(1.5f, 0, 0, 0.6f, 0);
  h_sceMoveSetVibration(0x700, 201), pad_rumble(200, 100);
  EXPECT("half again, at most full", C.sense[1] == 255 && C.pad[0] == 255 && C.pad[1] == 150);
  tgovr_hdr.rumble = rumble_hdr_value(50), h_sceMoveSetVibration(0x700, 100);
  EXPECT("on top of the strength for every game", C.sense[1] == 75);
  tgovr_hdr.rumble = 0, h_sceMoveSetVibration(0x700, 0), pad_rumble(0, 0);

  /* the headset */
  set_all(1, 1, 0, 0.6f, 0);
  h_sceMoveSetVibration(0x700, 255), frames(30, 0, 0, 1);
  EXPECT("one Move: not the head", !C.nhead);
  h_sceMoveSetVibration(0x701, 255), frames(30, 0, 0, 1);
  EXPECT("both Moves hard: the headset at full", C.head == 25 && C.nhead == 1);
  g_reads = 0, frames(300, 0, 0, 1);
  EXPECT("a game that hangs with them on: off after 2 s", C.head == 0 && C.nhead == 2);
  g_reads = 1, h_sceMoveSetVibration(0x700, 0), h_sceMoveSetVibration(0x701, 0), frames(10, 0, 0, 1);
  h_sceMoveSetVibration(0x700, 255), h_sceMoveSetVibration(0x701, 255), frames(10, 0, 0, 1);
  EXPECT("the next blow again", C.head == 25);
  feel_worn(0), frames(10, 0, 0, 1);
  EXPECT("taken off: still at once, and stays so", C.head == 0 && C.nhead == 4);
  feel_worn(1), h_sceMoveSetVibration(0x700, 0), h_sceMoveSetVibration(0x701, 0), frames(10, 0, 0, 1);
  C.on[0] = C.on[1] = 0, pad_rumble(255, 0), frames(10, 0, 0, 1);
  EXPECT("a DualShock 4 game's hard rumble reaches the head", C.head == 25);
  pad_rumble(0, 0), frames(10, 0, 0, 1);
  EXPECT("and ends with it", C.head == 0);

  /* the triggers */
  C.on[0] = C.on[1] = 1;
  set_all(1, 0, HAP_TRIG_GUN, 0.6f, 0), frames(20, 0, 0, 1);
  EXPECT("a gun's trigger on the Sense pair and on the DualSense", C.fx.command[1].mode == HAP_FX_WEAPON && C.fx.command[0].p[0] == 4 && C.pad_fx.command[1].mode == HAP_FX_WEAPON && C.pad_fx.mask == 3);
  int n = C.nfx, np = C.npad_fx;
  frames(300, 0, 0, 1);
  EXPECT("sent once each", C.nfx == n && C.npad_fx == np);
  C.pull[1] = 220, frames(5, 0, 0, 1), h_sceMoveSetVibration(0x700, 255), frames(8, 0, 0, 1);
  EXPECT("a shot shakes the Sense trigger that is held", C.fx.command[1].mode == HAP_FX_VIBRATION && C.fx.command[0].mode == HAP_FX_WEAPON);
  h_sceMoveSetVibration(0x700, 0), C.pull[1] = 0, frames(30, 0, 0, 1);
  EXPECT("then it is a gun's again", C.fx.command[1].mode == HAP_FX_WEAPON);
  pad_rumble(255, 0), frames(8, 0, 200, 1);
  EXPECT("and on the DualSense its own held trigger", C.pad_fx.command[1].mode == HAP_FX_VIBRATION && C.pad_fx.command[0].mode == HAP_FX_WEAPON);
  pad_rumble(0, 0), frames(30, 0, 0, 1);
  C.on[0] = 0, frames(10, 0, 0, 0), n = C.nfx, np = C.npad_fx, frames(50, 0, 0, 0);
  EXPECT("controllers that are away get nothing", C.nfx == n && C.npad_fx == np);
  C.on[0] = 1, frames(10, 0, 0, 1);
  EXPECT("back again: told once more", C.nfx == n + 1 && C.npad_fx == np + 1);
  C.refuse = 1, g_vrset.v[VRSET_TRIGGERS] = HAP_TRIG_BOW, n = C.nfx, np = C.npad_fx, frames(480, 0, 0, 1);
  EXPECT("refused: asked again every 5 s, not every read", C.nfx == n + 2 && C.npad_fx == np + 2);
  C.refuse = 0, frames(500, 0, 0, 1);
  EXPECT("and then it comes", C.fx.command[0].mode == HAP_FX_SLOPE && C.pad_fx.command[0].mode == HAP_FX_SLOPE);
  g_vrset.v[VRSET_TRIGGERS] = 0, frames(20, 0, 0, 1);
  EXPECT("off in the menu: free on both", !C.fx.command[0].mode && !C.fx.command[1].mode && !C.pad_fx.command[1].mode);

  /* the watchdog */
  set_all(1, 0, 0, 0.6f, 3);
  h_sceMoveSetVibration(0x701, 130), pad_rumble(0, 90), frames(200, 0, 0, 1);
  EXPECT("rumble left on for 2 s is the game's", C.sense[0] == 130 && C.pad[1] == 90);
  frames(150, 0, 0, 1);
  EXPECT("after 3 s it is ended, on both", C.sense[0] == 0 && C.pad[0] == 0 && C.pad[1] == 0);
  n = C.nsense[0];
  h_sceMoveSetVibration(0x701, 130);
  EXPECT("the game asks for the same one again: it gets it", C.sense[0] == 130 && C.nsense[0] == n + 1);
  for (int i = 0; i < 600; i++)
    h_sceMoveSetVibration(0x701, 130), frames(1, 0, 0, 1);
  EXPECT("one it asks for every frame goes on, and isn't sent again", C.sense[0] == 130 && C.nsense[0] == n + 1);
  h_sceMoveSetVibration(0x701, 0);

  /* the Aim's rumble */
  u8 v[2] = {60, 180};
  h_scePadSetVibration(0x41494d00, v);
  EXPECT("the Aim's rumble on the right Sense controller", C.sense[1] == 180);
  v[0] = v[1] = 0, h_scePadSetVibration(0x41494d00, v);

  /* the Sense pair as the game's DualShock 4: its rumble is felt there too, for as long as the game leaves it on */
  set_all(1, 0, 0, 0.6f, 0), g_pair = 1;
  pad_rumble(200, 80), frames(2, 0, 0, 1);
  EXPECT("the large motor in the left hand, the small one in the right", C.sense[0] == 200 && C.sense[1] == 80 && C.pad[0] == 200);
  n = C.nsense[0], frames(400, 0, 0, 1); /* 4.4 s */
  EXPECT("asked for again every half second, and never off between", C.sense[0] == 200 && C.nsense[0] >= n + 8 && C.nsense[0] <= n + 10);
  pad_rumble(0, 0), frames(2, 0, 0, 1);
  EXPECT("it ends with the game's", !C.sense[0] && !C.sense[1]);
  n = C.nsense[0] + C.nsense[1], frames(200, 0, 0, 1);
  EXPECT("and nothing more is sent", C.nsense[0] + C.nsense[1] == n);
  g_vrset.v[VRSET_RUMBLESTOP] = 3, pad_rumble(200, 0), frames(350, 0, 0, 1);
  EXPECT("one that is stuck is ended in the pair too", !C.sense[0] && !C.pad[0]);
  pad_rumble(0, 0), g_vrset.v[VRSET_RUMBLESTOP] = 0, pad_rumble(200, 0), frames(2, 0, 0, 1), g_pair = 0, frames(2, 0, 0, 1);
  EXPECT("the pair put down: still", !C.sense[0] && C.pad[0] == 200);
  pad_rumble(0, 0), frames(2, 0, 0, 1);

  /* the menu's test */
  set_all(1, 0.4f, HAP_TRIG_LIGHT, 0.6f, 0);
  char order[32];
  int k = 0;
  u8 was[3] = {0, 0, 0};
  feel_test();
  for (int i = 0; i < 200; i++) {
    frames(1, 0, 0, 1);
    u8 is[3] = {C.sense[0], C.sense[1], (u8)C.head};
    for (int j = 0; j < 3; j++)
      if (is[j] != was[j] && k < 30) order[k++] = is[j] ? "LRH"[j] : "lrh"[j], was[j] = is[j];
  }
  order[k] = 0;
  EXPECT("the test: left, right, headset", !strcmp(order, "LlRrHh"));
  C.pull[0] = 255, frames(6, 0, 0, 1);
  EXPECT("then a pulled trigger kicks", C.fx.command[0].mode == HAP_FX_VIBRATION);
  C.pull[0] = 0, frames(900, 0, 0, 1);

  /* Astro Bot with its own extras */
  set_all(1, 1, HAP_TRIG_BOW, 1, 0), g_astro.on = 1;
  frames(20, 0, 0, 1), n = C.nhead, np = C.npad_fx;
  EXPECT("Astro Bot's extras have the triggers", !C.fx.command[0].mode);
  pad_rumble(255, 255), frames(100, 255, 255, 1);
  EXPECT("and the motor", C.nhead == n && C.npad_fx == np && C.pad[0] == 255);

  printf(fails ? "test_feel: %d of %d FAILED\n" : "test_feel (PS4): all %d ok\n", fails ? fails : checks, checks);
  return fails != 0;
}
