// SPDX-License-Identifier: GPL-3.0-or-later
// Sense rumble from TGOVR (sense.c's sense_vibrate, extracted by run.sh) against a libScePad that
// keeps 13.60's handle rule (ps5vr/research/dump/libScePad.sym.elf, sub_13e0 and sub_199b0):
// scePadSetVibrationMode / scePadSetVibration refuse pad types 3 and 4 (the Sense controllers) with
// 0x80920003, scePadVrControllerSetVibrationMode takes only those types, scePadVrControllerSetVibration
// (handle, one intensity byte) reaches the controller. Reports 235/244 (Beat Saber PS4) logged
// "sense: vibration mode (pad 0x38d0702) -> 0x80920003" and "sense: vibration (pad .., 216) -> 0x80920003":
// sense_old.inc (the 0.9.17 code) has to give exactly that here, the new code has to rumble.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
typedef unsigned char u8;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

/* ---- libScePad as 13.60 has it ---- */
#define LEFT 0x38d0701
#define RIGHT 0x38d0702
#define DS 0x3850700
static int type_of(s32 h) { return h == LEFT ? 3 : h == RIGHT ? 4 : h == DS ? 0 : -1; }
static int is_vr(s32 h) { int t = type_of(h); return t == 3 || t == 4; }
static u8 motor[3]; /* what reached each controller: left, right, DualSense */
static int idx(s32 h) { return h == LEFT ? 0 : h == RIGHT ? 1 : 2; }
static int sim_set_mode(s32 h, s32 mode) {
  if (mode < 1 || mode > 2) return (int)0x80920001;
  if (type_of(h) < 0 || is_vr(h)) return (int)0x80920003; /* sub_13e0 a3: types 3/4 refused */
  return 0;
}
static int sim_set_vib(s32 h, const void *v) {
  if (type_of(h) < 0 || is_vr(h)) return (int)0x80920003;
  const u8 *m = v;
  motor[2] = m[0] > m[1] ? m[0] : m[1];
  return 0;
}
static int sim_vr_set_mode(s32 h, s32 mode) {
  if (mode < 1 || mode > 2) return (int)0x80920001;
  if (!is_vr(h)) return (int)0x80920003; /* sub_13e0 a4: only types 3/4 */
  return 0;
}
static int sim_vr_set_vib(s32 h, u8 v) {
  if (!is_vr(h)) return (int)0x80920003; /* sub_120: not in the VR controller table */
  motor[idx(h)] = v;
  return 0;
}
static int (*scePadSetVibrationMode)(s32, s32) = sim_set_mode;
static int (*scePadSetVibration)(s32, const void *) = sim_set_vib;
static int (*scePadVrControllerSetVibrationMode)(s32, s32) = sim_vr_set_mode;
static int (*scePadVrControllerSetVibration)(s32, u8) = sim_vr_set_vib;

/* ---- what sense_vibrate needs from the agent ---- */
static char g_log[4096];
static void LOGF(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_log);
  vsnprintf(g_log + n, sizeof g_log - n, fmt, ap);
  va_end(ap);
  strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
}
#define LOG_FIRST(counter, n, ...) do { if ((counter) < (n)) { (counter)++; LOGF(__VA_ARGS__); } } while (0)
static u64 now_us(void) { return 1000000; }
static void ps5compat_borrow(int on) { (void)on; }
static struct {
  s32 pad[2];
  float amp[2];
  u64 amp_until[2];
  u32 vib_mode[2];
} g_s;
static void lock(void) {}
static void unlock(void) {}

/* the strength the player chose (core/rumble.h; 0 = a header from before the setting) */
#include "rumble.h"
static struct { unsigned rumble; } tgovr_hdr;
#include "vrset.h"
static float setting(int id) { return vrset_defs[id].def; }

#define sense_vibrate sense_vibrate_old
#include "sense_old.inc"
#undef sense_vibrate
#include "sense_new.inc"

static void reset(void) {
  memset(&g_s, 0, sizeof g_s);
  g_s.pad[0] = LEFT, g_s.pad[1] = RIGHT;
  memset(motor, 0, sizeof motor);
  g_log[0] = 0;
}

int main(void) {
  reset();
  sense_vibrate_old(1, 216 / 255.0f, 100);
  printf("old: %s", g_log);
  EXPECT("0.9.17 code: mode refused as on the console", strstr(g_log, "sense: vibration mode (pad 0x38d0702) -> 0x80920003") != 0);
  EXPECT("0.9.17 code: vibration refused as on the console", strstr(g_log, "sense: vibration (pad 0x38d0702, 216) -> 0x80920003") != 0);
  EXPECT("0.9.17 code: the right Sense never rumbles", motor[1] == 0);

  reset();
  sense_vibrate(1, 216 / 255.0f, 100);
  printf("new: %s", g_log);
  EXPECT("VR mode setter accepted", strstr(g_log, "vibration mode (Sense pad 0x38d0702, VR setter) -> 0x0") != 0);
  EXPECT("right Sense rumbles at 216", motor[1] == 216);
  EXPECT("left Sense untouched", motor[0] == 0);
  EXPECT("no refusal logged", strstr(g_log, "0x80920003") == 0);
  EXPECT("stop time kept", g_s.amp_until[1] == 1000000 + 100000);
  sense_vibrate(1, 0, 0);
  EXPECT("rumble stops", motor[1] == 0 && g_s.amp_until[1] == 0);
  sense_vibrate(4, 1.5f, 0); /* side masked, amplitude clamped */
  EXPECT("side 4 = left, clamped to 255", motor[0] == 255);
  EXPECT("mode set once per controller", g_s.vib_mode[0] == 1 && g_s.vib_mode[1] == 1);

  /* report 405: Move motor 216 "a lil too strong" next to the PS VR2 version: the player's own strength */
  reset();
  tgovr_hdr.rumble = rumble_hdr_value(rumble_pct_parse("50\n"));
  sense_vibrate(1, 216 / 255.0f, 0);
  EXPECT("rumble.txt 50: 216 reaches the Sense as 108", motor[1] == 108);
  reset();
  tgovr_hdr.rumble = rumble_hdr_value(rumble_pct_parse("0"));
  sense_vibrate(1, 1, 0);
  EXPECT("rumble.txt 0: off", motor[1] == 0);
  reset();
  tgovr_hdr.rumble = rumble_hdr_value(rumble_pct_parse("junk"));
  sense_vibrate(1, 216 / 255.0f, 0);
  EXPECT("rumble.txt without a number: the game's own 216", motor[1] == 216);
  reset();
  tgovr_hdr.rumble = 0;
  sense_vibrate(1, 216 / 255.0f, 0);
  EXPECT("a header from before the setting: the game's own 216", motor[1] == 216);
  EXPECT("parse clamps and reads digits", rumble_pct_parse(" 75") == 75 && rumble_pct_parse("250") == 100 && rumble_pct_parse("") == 100);

  reset();
  scePadVrControllerSetVibration = 0; /* a firmware where the import didn't resolve */
  sense_vibrate(0, 1, 0);
  EXPECT("no VR setter: nothing called, nothing logged", motor[0] == 0 && g_log[0] == 0);

  printf("%s: sense rumble %d failures\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
}
