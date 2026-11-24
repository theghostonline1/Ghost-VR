// SPDX-License-Identifier: GPL-3.0-or-later
// Astro Bot 1.00's DualSense extras in TGOVR (ps4/agent/astro_pads.c + astro.c, AstroBotVR2's pads.c and its
// vr.c swipes) on a simulated controller read every 8 ms: R2 past a third presses the touchpad, an R1 press is
// a swipe forward on it (lands at 80% of its depth, goes to 12%, lifts), L2 with the hook rope in hand is the
// same swipe, L2 with the catapult a finger pulled back, the triggers' effects follow the gadget in hand, and
// with the module off (any other game, any other Astro Bot) a sample goes through untouched.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "agent.h"
#include "vr2.h"

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
void agent_log(const char *fmt, ...) {
  if (!getenv("VERBOSE")) return;
  va_list ap; va_start(ap, fmt); printf("  log: "); vprintf(fmt, ap); printf("\n"); va_end(ap);
}
static u64 g_clock = 5000000;
static u64 clock_stub(void) { return g_clock; }
u64 (*sceKernelGetProcessTime)(void) = clock_stub;
static int g_effects;
static u8 g_last_effect[0x78];
static int effect_stub(s32 h, const void *p) { (void)h; g_effects++; memcpy(g_last_effect, p, sizeof g_last_effect); return 0; }
int (*scePadSetTriggerEffect)(s32, const void *) = effect_stub;
/* astro_head.c's side, not under test here */
void head_start(void) {}
void head_ready(void) {}
void head_worn(void) {}
void head_off(void) {}
void head_tick(u64 now) { (void)now; }
void head_watchdog_try(u64 now) { (void)now; }
void head_motion(const float w[3]) { (void)w; }
#include "astro_pads.c"
#include "astro.c"

#define B_R1 0x0800u
static u8 s[0x78];
/* one read: buttons, L2, R2; back: the sample as the game gets it */
static const u8 *read_pad(u32 buttons, u8 l2, u8 r2) {
  memset(s, 0, sizeof s);
  *(u32 *)s = buttons;
  s[4] = s[5] = s[6] = s[7] = 128;
  s[8] = l2, s[9] = r2;
  s[0x4c] = 1; /* connected */
  astro_pad_read(1, s, 1, 1);
  g_clock += 8000;
  return s;
}

int main(void) {
  g_astro.on = 1, g_astro.pads = 16; /* PADS_TRIGGER_PAD, adaptive triggers on */
  pads_start();
  /* R2 */
  EXPECT("R2 a little pulled: not the touchpad", !(*(const u32 *)read_pad(0, 0, 0x20) & B_TOUCHPAD));
  EXPECT("R2 past a third: the touchpad pressed", *(const u32 *)read_pad(0, 0, 0x60) & B_TOUCHPAD);
  read_pad(0, 0, 0);
  /* R1: a swipe forward */
  float first = -1, last = -1;
  int touched = 0, lifted_after = 0;
  read_pad(B_R1, 0, 0);
  for (int i = 0; i < 60; i++) {
    const u8 *d = read_pad(0, 0, 0);
    if (d[0x34]) {
      float y = *(const u16 *)(d + 0x3e) / 941.0f;
      if (first < 0) first = y;
      last = y, touched++;
    } else if (touched)
      lifted_after = 1;
  }
  printf("  R1 swipe: %d samples on the pad, from %.2f to %.2f\n", touched, first, last);
  EXPECT("R1: a swipe forward on the touchpad, 80% to 12% of its depth, then lifted",
         touched > 10 && first > 0.79f && first < 0.81f && last < 0.13f && lifted_after);
  /* the hook rope in hand: L2 is the same swipe */
  g_gadget_hooked = 1, g_gadget_type = 1; /* G_HOOK, as gadget_entry keeps it */
  read_pad(0, 0, 0);
  read_pad(0, 0xff, 0);
  touched = 0;
  for (int i = 0; i < 60; i++)
    touched += read_pad(0, 0xff, 0)[0x34] != 0;
  EXPECT("hook rope: L2 pulled is one swipe on the touchpad", touched > 10 && touched < 60);
  /* the catapult in hand: L2 is a finger pulled back */
  g_gadget_type = 8; /* G_CATAPULT */
  for (int i = 0; i < 20; i++) read_pad(0, 0, 0);
  const u8 *d = 0;
  for (int i = 0; i < 20; i++) d = read_pad(0, 0x40 + i * 8, 0);
  float y = *(const u16 *)(d + 0x3e) / 941.0f;
  EXPECT("catapult: L2 pulled keeps a finger on the pad, pulled back past where it landed",
         d[0x34] == 1 && (d[0x40] & 0x40) && y > 0.20f);
  /* the triggers' effects follow the gadget */
  int before = g_effects;
  u8 catapult[0x78];
  memcpy(catapult, g_last_effect, sizeof catapult);
  g_gadget_type = 2; /* G_WATER */
  for (int i = 0; i < 40; i++) read_pad(0, 0, 0);
  EXPECT("adaptive triggers: set, and changed with the gadget (catapult -> water cannon)",
         g_effects > before && memcmp(catapult, g_last_effect, sizeof catapult) != 0);
  /* off: another game, or another Astro Bot */
  g_astro.on = 0;
  d = read_pad(B_R1, 0x80, 0x80);
  int untouched = !(*(const u32 *)d & B_TOUCHPAD) && !d[0x34];
  for (int i = 0; i < 30; i++)
    untouched &= !read_pad(0, 0x80, 0x80)[0x34];
  EXPECT("module off: samples go through as they are", untouched);
  printf("%s: test_astro_pads\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
