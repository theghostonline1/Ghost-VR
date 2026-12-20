// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's Aim (aim.c, extracted by run.sh) on a PS5 whose special port has a racing wheel: the game
// must get the console's port (class 6, its reads, its parse) while the wheel is in, and the Aim made
// from the Sense controllers when the port is empty, as before (Farpoint). 0.9.20's aim.c answered
// every special-port open with the Aim, so a PS4 racing game never saw a wheel.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
static char g_log[8192];
static void LOG(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_log);
  vsnprintf(g_log + n, sizeof g_log - n, fmt, ap);
  va_end(ap);
  strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
}
#define LOG_FIRST(counter, n, ...) do { if ((counter)++ < (n)) LOG(__VA_ARGS__); } while (0)
static u64 g_now = 1000000;
static u64 now_us(void) { return g_now; }

/* the Sense controllers */
static int g_sense_on;
static struct { u32 wants_sense; } g_vr; /* a game with Move or Aim controllers (sense_into_pad leaves it alone) */
struct pose { float pos[3], rot[4]; };
struct tracked { struct pose pose, head, eye[2]; float vel[3], ang_vel[3], acc[3]; u32 status, quality; };
struct sense_state { u32 connected, tracked, intercepted, buttons, touch, trigger, l2, r2; float stick[2], pos[3], rot[4], vel[3], angvel[3], imu_acc[3], imu_gyro[3]; };
static void sense_poll(void) {}
static int sense_connected(int side) { return g_sense_on; }
static int sense_read(int side, int x, struct sense_state *s) { memset(s, 0, sizeof *s); s->connected = g_sense_on; s->buttons = side ? 0x2000 : 0; return g_sense_on; }
static void sense_vibrate(int side, float amp, u32 ms) {}
static int buttons_side(int side) { return side; } /* buttons.c */
static int feel_hand(int side, float amp) { return 0; } /* feel.c */
static void feel_pad_rumble(s32 h, const u8 v[2], u8 out[2]) { out[0] = v[0], out[1] = v[1]; }
#define VRT_DEVICE_GUN 3
#define VRT_DEVICE_MOVE 2
/* the player's settings at their defaults, and a game that tracks no Move (test_aim_moves.c, test_buttons.c) */
enum { VRSET_GAMEPAD, VRSET_MOVESTICK };
static float setting(int id) { return 0; }
static int vrt_tracks(u32 type) { return 0; }
static int vrt_tracked(u32 type) { return 0; }
static int menu_open(void) { return 0; }
static int player_pad_handle(s32 h) { return h == 0x400; }
static int sense_pad_pose(u64 time, struct tracked *out) { return 0; }
#include "sense_pad.h"
static void vr_device_pose(u32 type, s32 handle, u64 time, struct tracked *out) { memset(out, 0, sizeof *out); }

/* the console's libScePad: user 0x10000101's special port; a wheel when g_wheel */
#define REAL 0x2a0300
static int g_wheel, g_real_open, g_real_open_rc;
static s32 sim_open(s32 user, s32 type, s32 index, const void *p) {
  if (g_real_open_rc) return g_real_open_rc;
  if (type != 2) return 0x400 + type;
  if (g_real_open) return (s32)0x80920004;
  g_real_open = 1;
  return REAL;
}
static s32 sim_close(s32 h) { if (h == REAL) { g_real_open = 0; return 0; } return (s32)0x80920003; }
static s32 sim_info(s32 h, u8 *info) {
  if (h != REAL || !g_real_open) return (s32)0x80920003;
  memset(info, 0, 0x1c);
  info[0xc] = (u8)g_wheel;
  *(s32 *)(info + 0x10) = g_wheel ? 6 : 0;
  return 0;
}
static s32 sim_read_state(s32 h, u8 *d) {
  if (h != REAL) return (s32)0x80920003;
  memset(d, 0, 0x78);
  *(u32 *)d = 0x4000;
  d[0x4c] = (u8)g_wheel;
  d[0x6b] = 12;
  d[0x6c] = 0x00, d[0x6d] = 0xc0; /* the wheel, right */
  return 0;
}
static s32 sim_read(s32 h, u8 *d, s32 n) { return sim_read_state(h, d) == 0 ? 1 : (s32)0x80920003; }
static s32 sim_parse(s32 h, const u8 *d, u8 *out) {
  if (h != REAL) return (s32)0x80920003;
  memset(out, 0, 24);
  *(s32 *)out = 6, out[4] = 1;
  memcpy(out + 0xc, d + 0x6c, 2);
  return 0;
}
static s32 sim_ext(s32 h, u8 *info) {
  if (h != REAL) return (s32)0x80920003;
  memset(info, 0, 20);
  *(s32 *)info = 6, *(u16 *)(info + 0xa) = 900;
  return 0;
}
static s32 sim_light(s32 h, const void *c) { return h == REAL ? 0 : (s32)0x80920003; }
static s32 sim_vib(s32 h, const u8 *v) { return h == REAL ? 0 : (s32)0x80920003; }
static s32 sim_reset(s32 h) { return h == REAL ? 0 : (s32)0x80920003; }
static void *orig_scePadOpen = sim_open, *orig_scePadClose = sim_close, *orig_scePadGetControllerInformation = sim_info,
            *orig_scePadReadState = sim_read_state, *orig_scePadRead = sim_read, *orig_scePadDeviceClassParseData = sim_parse,
            *orig_scePadDeviceClassGetExtendedInformation = sim_ext, *orig_scePadSetLightBar = sim_light,
            *orig_scePadSetVibration = sim_vib, *orig_scePadResetOrientation = sim_reset;
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
/* the agent's own imports (imports.def), filled in once libScePad is loaded */
static void *scePadGetControllerInformation, *scePadReadState, *scePadRead;
static int g_lib_in, g_resolves;
#define CMD_RESOLVE 1
static void agent_request(int cmd) {
  g_resolves++;
  if (g_lib_in)
    scePadGetControllerInformation = sim_info, scePadReadState = sim_read_state, scePadRead = sim_read;
}
#include "real_calls.inc" /* REAL_FN, HAVE_REAL, CALL_REAL */

int astro_pad_vibration(s32 h, const u8 *v) { (void)h; (void)v; return 0; } /* astro.c: Astro Bot 1.00's only */
#include "aim_src.inc"

int main(void) {
  u8 info[0x1c], d[0x78], parsed[24], ext[20];
  s32 got;
  /* 1. Farpoint as before: no wheel, Sense on: the Aim, class Gun */
  g_sense_on = 1;
  s32 h = h_scePadOpen(0x10000101, 2, 0, 0);
  EXPECT("the game's special open gets the Aim's handle", h == AIM_HANDLE);
  EXPECT("the console's special port is opened behind it", g_real_open);
  h_scePadGetControllerInformation(h, info);
  EXPECT("empty port: the Aim answers, connected, class Gun", info[0xc] == 1 && *(s32 *)(info + 0x10) == 9);
  EXPECT("empty port: reads come from the Sense controllers", aim_read(h, d, 1, &got, 1) && got == 0 && *(u32 *)d == 0x2000);
  EXPECT("a second open by that user: ALREADY_OPENED", h_scePadOpen(0x10000101, 2, 0, 0) == (s32)0x80920004);
  /* 2. a wheel goes in: after the 0.5 s look, everything on the Aim's handle is the wheel's */
  g_wheel = 1, g_now += 600000;
  h_scePadGetControllerInformation(h, info);
  EXPECT("wheel in: info is the console's, class 6", info[0xc] == 1 && *(s32 *)(info + 0x10) == 6);
  EXPECT("wheel in: ReadState is the console's (cross, connected)", aim_read(h, d, 1, &got, 1) && got == 0 && *(u32 *)d == 0x4000 && d[0x4c] == 1);
  EXPECT("wheel in: Read is the console's (1 sample)", aim_read(h, d, 4, &got, 0) && got == 1 && *(u32 *)d == 0x4000);
  EXPECT("wheel in: ParseData parses the wheel", h_scePadDeviceClassParseData(h, d, parsed) == 0 && *(s32 *)parsed == 6 && parsed[0xd] == 0xc0);
  EXPECT("wheel in: extended information says 900 degrees", h_scePadDeviceClassGetExtendedInformation(h, ext) == 0 && *(u16 *)(ext + 0xa) == 900);
  EXPECT("wheel in: light bar and vibration reach the wheel", h_scePadSetLightBar(h, "") == 0 && h_scePadSetVibration(h, (const u8 *)"\x10\x10") == 0);
  EXPECT("the log says the game gets the controller", strstr(g_log, "has a controller: the game gets it, not the Aim") != 0);
  /* 3. the wheel comes out: the Aim again */
  g_wheel = 0, g_now += 600000;
  h_scePadGetControllerInformation(h, info);
  EXPECT("wheel out: the Aim answers again (Gun)", *(s32 *)(info + 0x10) == 9);
  EXPECT("wheel out: ParseData on the Aim fails as it always did", h_scePadDeviceClassParseData(h, d, parsed) == (s32)0x80920003);
  /* 4. closing the Aim closes the console's port */
  EXPECT("close the Aim", h_scePadClose(h) == 0 && !g_real_open);
  /* 5. a console whose special port won't open: the Aim works on its own */
  g_real_open_rc = (s32)0x80920001;
  h = h_scePadOpen(0x10000101, 2, 0, 0);
  g_now += 600000;
  h_scePadGetControllerInformation(h, info);
  EXPECT("port refused: still the Aim", h == AIM_HANDLE && *(s32 *)(info + 0x10) == 9);
  EXPECT("port refused: the log has its code", strstr(g_log, "special port -> 0x80920001") != 0);
  h_scePadClose(h);
  /* 6. Everybody's Golf VR (report 604): opens the special port and reads it with scePadReadState, without importing
   * scePadGetControllerInformation or scePadRead. 1.0.24's aim.c called address 0 from the first read. */
  g_real_open_rc = 0, g_now += 600000, g_log[0] = 0;
  orig_scePadGetControllerInformation = orig_scePadRead = 0;
  h = h_scePadOpen(0x10000101, 2, 0, 0);
  EXPECT("604: the first read answers with the Aim while the calls have no address", aim_read(h, d, 1, &got, 1) && got == 0);
  EXPECT("604: it asked for the address, and says so", g_resolves == 1 && strstr(g_log, "no address yet") != 0);
  g_lib_in = 1, g_now += 2100000, g_wheel = 1;
  EXPECT("604: resolved, a wheel there reaches the game", aim_read(h, d, 1, &got, 1) && got == 0 && *(u32 *)d == 0x4000);
  g_wheel = 0, g_now += 600000;
  EXPECT("604: nothing there: the Sense controllers", aim_read(h, d, 1, &got, 1) && got == 0 && *(u32 *)d == 0x2000);
  h_scePadClose(h);
  /* sense_into_pad: a DualShock 4 game (no Move, no Aim) gets the Sense controllers' presses too (Invasion! 213) */
  {
    g_sense_on = 1, g_aim_open = 0, g_vr.wants_sense = 0;
    unsigned char pad[0x78] = {0};
    pad[4] = pad[5] = pad[6] = pad[7] = 128;
    pad[0x4c] = 1;
    *(u32 *)pad = 0x0008; /* the DualSense's own OPTIONS */
    sense_into_pad(pad);
    EXPECT("DS4 game: the right Sense's cross reaches the DualShock 4, its own press kept", *(u32 *)pad == (0x2000 | 0x0008));
    g_vr.wants_sense = 1;
    *(u32 *)pad = 0;
    sense_into_pad(pad);
    EXPECT("a game with Moves: the DualShock 4 left alone", *(u32 *)pad == 0);
    g_vr.wants_sense = 0, g_sense_on = 0;
    sense_into_pad(pad);
    EXPECT("no Sense controller on: nothing added", *(u32 *)pad == 0);
  }
  printf("%s\n", fails ? "FAILED" : "all passed");
  return fails != 0;
}
