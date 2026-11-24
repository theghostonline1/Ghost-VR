// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's sceVideoOutGetFlipStatus (system.c, extracted by run.sh) after a game leaves the headset while the TV
// mirror still flips the main port. Squadrons (eboot 0x2e21aed..0x2e21b4a) submits a blank flip, then loops:
// WaitEqueue on its flip queue, GetFlipStatus, again while gcQueueNum | flipPendingNum. With the mirror's queued
// flips counted it woke once on the blank's event and waited for ever (reports 163, 209, 210, 274).
#include <stdio.h>
#include <string.h>
typedef unsigned int u32;
typedef int s32;
typedef long long s64;
typedef unsigned long long u64;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
static u64 now_us(void) { return 1000; }
static struct {
  u32 vr_active;
  void *flip_eq, *vbl_eq;
  s32 flip_vo, main_vo;
  u64 flip_count, vbl_count, vbl_time, vbl_tsc;
  s64 vbl_flip_arg, owed_flip_arg;
  u32 last_flip_dropped;
} g_vr;
static s32 g_main_port = 0x4e100200;
/* the console's status for the main port: two of the mirror's flips queued, its buffer 1 on screen */
static s32 console(s32 vo, u64 *st) { memset(st, 0, 0x40); st[0] = 900; st[3] = 77; st[6] = 2ull << 32; st[7] = 1; return 0; }
static void *orig_sceVideoOutGetFlipStatus = (void *)console;
#include "flip_status_src.inc"

/* Squadrons' loop after its blank flip: how many events it waits for (each wake re-reads the status) */
static int waits_needed(int events) {
  for (int i = 1; i <= events; i++) {
    u64 st[8];
    h_sceVideoOutGetFlipStatus(g_main_port, st);
    u32 gc = (u32)st[6], pending = (u32)(st[6] >> 32);
    if (!(gc | pending))
      return i;
  }
  return -1; /* still waiting after every event there is */
}

int main(void) {
  u64 st[8];
  h_sceVideoOutGetFlipStatus(g_main_port, st);
  EXPECT("a game flip of its own: the console's status as it is", (st[6] >> 32) == 2 && st[3] == 77);
  g_vr.last_flip_dropped = 1, g_vr.owed_flip_arg = -1; /* the blank kept off the TV, its event owed */
  h_sceVideoOutGetFlipStatus(g_main_port, st);
  EXPECT("after the blank: nothing of the game's pending", st[6] == 0);
  EXPECT("after the blank: its flip_arg and no buffer on screen", (s64)st[3] == -1 && (s32)(u32)st[7] == -1);
  EXPECT("after the blank: the console's count kept", st[0] == 900);
  EXPECT("Squadrons leaves its wait on the blank's one event", waits_needed(1) == 1);
  h_sceVideoOutGetFlipStatus(0x4e100100, st);
  EXPECT("another port: as the console says", (st[6] >> 32) == 2);
  printf("%s: test_flip_status\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
