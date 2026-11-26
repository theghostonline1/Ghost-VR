// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's flips on the game's main port, on the host: system.c's sceVideoOutSubmitFlip,
// sceVideoOutGetFlipStatus and sceKernelWaitEqueue (extracted from the source by run.sh into
// flip_src.inc), over a stand-in equeue. Replays Squadrons' exit from the headset in reports 33-68:
// its frames on the TV mirror, ReprojectionFinalize, then a blank flip on its main port and a wait
// for that flip's event. Before 0.9.6 the blank flip was dropped while the mirror ran and the
// event never came (Job1 stuck in WaitEqueue [flip], then the Heartbeat watchdog). Report 436
// (CUSA15089 01.00, 1.0.12): the event and status TGOVR made up for a blank kept off the TV still
// left Job1 waiting, where the same blank sent to the port after Finalize (twice, earlier in that
// log) let it go on at once: once the game has left VR the port is its own again.
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

void agent_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  printf("  log: ");
  vprintf(fmt, ap);
  printf("\n");
  va_end(ap);
}
struct vr_state g_vr;
static u64 g_now = 1000000;
static u64 clock_now(void) { return g_now; }
u64 (*sceKernelGetProcessTime)(void) = clock_now;

/* the stand-in equeue: user events the agent triggers, real flip events the port raises */
#define Q ((void *)0x1cb0000004eull)
static struct { u64 ident; s16 filter; u64 data, udata; int pending; } g_ev[4];
static int g_real_flips; /* flips that reached the port */
static s64 g_port_arg = 333; /* the port's last flipArg: the mirror's frames */
static s32 g_port_buf = 4;   /* the port's buffer on screen: one of the mirror's */
static int g_port_raises;    /* the port raises its flip event on the game's queue, as the console does */
static int trigger(void *eq, int id, void *ud) {
  (void)ud;
  if (eq != Q) return -1;
  for (int i = 0; i < 4; i++)
    if (g_ev[i].ident == (u64)id && g_ev[i].filter == -11) { g_ev[i].pending = 1; return 0; }
  return -1;
}
int (*sceKernelTriggerUserEvent)(void *, int, void *) = trigger;
static s32 orig_wait(void *eq, u8 *ev, s32 num, s32 *out, u32 *timo) {
  (void)timo;
  *out = 0;
  for (int i = 0; i < 4 && *out < num; i++)
    if (eq == Q && g_ev[i].pending) {
      u8 *e = ev + (u64)*out * 32;
      memset(e, 0, 32);
      *(u64 *)e = g_ev[i].ident;
      *(s16 *)(e + 8) = g_ev[i].filter;
      *(u64 *)(e + 16) = g_ev[i].data;
      *(u64 *)(e + 24) = g_ev[i].udata;
      g_ev[i].pending = 0;
      (*out)++;
    }
  return *out ? 0 : (s32)0x80020050; /* timed out */
}
static s32 orig_flip(s32 vo, s32 index, u32 mode, s64 arg) {
  (void)vo, (void)index, (void)mode;
  g_real_flips++;
  g_port_arg = arg;
  g_port_buf = index;
  if (g_port_raises)
    g_ev[2].ident = 6ull << 48, g_ev[2].filter = -13, g_ev[2].data = (u64)arg << 16 | 1u << 12,
    g_ev[2].udata = 0x1234, g_ev[2].pending = 1;
  return 0;
}
static s32 orig_status(s32 vo, u64 *st) {
  (void)vo;
  memset(st, 0, 0x40);
  st[3] = (u64)g_port_arg;
  st[7] = (u32)g_port_buf; /* currentBuffer */
  return 0;
}
static void *orig_sceKernelWaitEqueue = (void *)orig_wait;
static void *orig_sceVideoOutSubmitFlip = (void *)orig_flip;
static void *orig_sceVideoOutGetFlipStatus = (void *)orig_status;
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))

/* what the extracted functions use from the rest of system.c */
#define WQ_N 1
static struct { void *eq; u32 calls, timeouts, timo_us; u64 waited_us; } g_wq[WQ_N];
static void wait_report(u64 now) { (void)now; }
static int vbl_queue(void *eq) { (void)eq; return -1; }
static struct { u64 last; void *udata; u32 handed, refreshes, multi; } g_vbl[1];
int waitprof_enter(int kind, u64 site, u64 caller, u64 arg) { (void)kind, (void)site, (void)caller, (void)arg; return -1; }
void waitprof_leave(int slot) { (void)slot; }
void hmd_distortion_flipped(s64 arg) { (void)arg; }
static s32 g_main_port = 0x4e100200;
static volatile u32 g_mirror_flips_dropped;
#include "flip_src.inc"

/* one wait as the game's Job1 makes it: the flip_arg its flip event carries, or -2 for none */
static s64 game_wait(void) {
  u8 ev[4 * 32];
  s32 n = 0;
  u32 t = 0;
  if (h_sceKernelWaitEqueue(Q, ev, 4, &n, &t) != 0 || n < 1) return -2;
  for (s32 i = 0; i < n; i++) {
    u8 *e = ev + (u64)i * 32;
    if (*(s16 *)(e + 8) == EVFILT_VIDEO_OUT_ && (*(u64 *)e >> 48) == 6)
      return (s64)(*(u64 *)(e + 16)) >> 16;
  }
  return -2;
}

int main(void) {
  /* AddFlipEvent: the real event and TGOVR's user event on the game's queue */
  g_vr.flip_eq = Q, g_vr.flip_vo = g_main_port, g_vr.flip_udata = 0x1234;
  g_ev[0].ident = FLIP_USER_ID, g_ev[0].filter = EVFILT_USER_;

  /* VR on: a frame shown on the headset (vblank_thread) is a flip event with that frame's arg */
  g_vr.vr_active = 1, g_vr.vbl_flip_arg = 340;
  trigger(Q, FLIP_USER_ID, 0);
  EXPECT("a frame shown on the headset reaches the game as its flip (arg 340)", game_wait() == 340);

  /* in VR the mirror flips the main port: a blank flip there would blank the headset's picture on the TV */
  g_vr.mirror_flip_us = g_now - 20000;
  int real = g_real_flips;
  s32 rc = h_sceVideoOutSubmitFlip(g_main_port, -1, 1, -1);
  EXPECT("the blank flip succeeds for the game", rc == 0);
  EXPECT("in VR the blank flip stays off the TV while the mirror runs", g_real_flips == real);
  EXPECT("the game's wait gets that flip's event, with its own arg -1", game_wait() == -1);
  EXPECT("only once", game_wait() == -2);
  /* the game ends its reprojection after that blank (ReprojectionStop / Finalize clear vr_active) */
  g_vr.vr_active = 0;
  u64 st[8];
  h_sceVideoOutGetFlipStatus(g_main_port, st);
  EXPECT("flip status says the game's last flip was its own (flipArg -1)", (s64)st[3] == -1);

  /* the game's own picture next: it goes to the port as before, and the status is the port's */
  rc = h_sceVideoOutSubmitFlip(g_main_port, 0, 1, 7);
  EXPECT("a picture flip goes to the port", rc == 0 && g_real_flips == real + 1);
  h_sceVideoOutGetFlipStatus(g_main_port, st);
  EXPECT("flip status is the port's again (flipArg 7)", (s64)st[3] == 7);

  /* with the mirror off for 300 ms a blank flip goes to the port as it is */
  g_now += 400000;
  rc = h_sceVideoOutSubmitFlip(g_main_port, -1, 1, -1);
  EXPECT("a blank flip with no mirror reaches the port", g_real_flips == real + 2);
  EXPECT("and owes no event of ours", game_wait() == -2);

  /* the event's other fields are the console's flip event: udata from AddFlipEvent, count 1 (a blank in VR) */
  g_now += 1, g_vr.mirror_flip_us = g_now, g_vr.vr_active = 1;
  h_sceVideoOutSubmitFlip(g_main_port, -1, 1, 41);
  u8 ev[4 * 32];
  s32 n = 0;
  u32 t = 0;
  h_sceKernelWaitEqueue(Q, ev, 4, &n, &t);
  EXPECT("event udata and count as the console's", n == 1 && *(u64 *)(ev + 24) == 0x1234 &&
         ((*(u64 *)(ev + 16) >> 12) & 0xf) == 1 && (s64)(*(u64 *)(ev + 16)) >> 16 == 41);

  /* WipEout (report 141): the console's own flip event for each of the mirror's flips reached the game
   * beside TGOVR's one per refresh, so it counted extra flips (160 a second) and ran at 80 fps */
  g_ev[1].ident = 6ull << 48, g_ev[1].filter = EVFILT_VIDEO_OUT_, g_ev[1].data = 999ull << 16;
  g_now += 1, g_vr.mirror_flip_us = g_now, g_vr.vbl_flip_arg = 350, g_vr.vr_active = 1;
  g_ev[1].pending = 1;
  EXPECT("WipEout: the mirror's own flip event alone is not a flip for the game", game_wait() == -2 &&
         g_mirror_flips_dropped == 1 && !g_ev[1].pending);
  g_ev[1].pending = 1;
  trigger(Q, FLIP_USER_ID, 0);
  n = 0;
  rc = h_sceKernelWaitEqueue(Q, ev, 4, &n, &t);
  EXPECT("WipEout: beside TGOVR's, only TGOVR's is handed over", rc == 0 && n == 1 &&
         (s64)(*(u64 *)(ev + 16)) >> 16 == 350 && g_mirror_flips_dropped == 2);
  g_now += 400000;   /* mirror stopped: the console's flip events are the game's again */
  g_ev[1].pending = 1;
  EXPECT("no mirror: the console's flip event goes to the game", game_wait() == 999 && g_mirror_flips_dropped == 2);

  /* Squadrons 436 (01.00): in VR it never waits on its flip queue, so TGOVR's flip event for the frames shown is
   * still set there; then ReprojectionStop, Finalize and a blank flip 20 ms after the mirror's last flip, and Job1
   * waits on that queue until the blank is done. Kept off the TV, that blank stopped the game for good. */
  memset(g_ev, 0, sizeof g_ev);
  g_ev[0].ident = FLIP_USER_ID, g_ev[0].filter = EVFILT_USER_;
  g_ev[1].ident = 6ull << 48, g_ev[1].filter = EVFILT_VIDEO_OUT_, g_ev[1].data = 999ull << 16;
  g_port_raises = 1, g_port_arg = 1542, g_port_buf = 5;
  g_now += 1000000, g_vr.vr_active = 1, g_vr.vbl_flip_arg = 1542, g_vr.last_flip_dropped = 0;
  trigger(Q, FLIP_USER_ID, 0);
  g_vr.mirror_flip_us = g_now - 20000;
  g_vr.vr_active = 0; /* ReprojectionStop, ReprojectionFinalize */
  real = g_real_flips;
  rc = h_sceVideoOutSubmitFlip(g_main_port, -1, 1, -1);
  EXPECT("436: after the game left VR its blank flip goes to the port, the mirror's flip 20 ms before or not",
         rc == 0 && g_real_flips == real + 1);
  EXPECT("436: and no event of ours is owed for it", !g_vr.owed_flip && !g_vr.last_flip_dropped);
  /* Job1 as its loop reads in the 01.10 build (eboot 0x2e21b1b..0x2e21b57): wait, flip status, again while a flip
   * is queued or pending, the buffer on screen isn't -1 (blank) or the last flipArg isn't -1 */
  int waits = 0, left = 0;
  while (!left && waits < 4) {
    waits++;
    game_wait();
    h_sceVideoOutGetFlipStatus(g_main_port, st);
    left = !(u32)st[6] && !(u32)(st[6] >> 32) && (s32)(u32)st[7] == -1 && (s64)st[3] == -1;
  }
  EXPECT("436: Job1 leaves its wait (the console's own event and status for the blank)", left);
  /* the mirror's flip events are the game's too once it is out of VR, the mirror's last flip 20 ms ago or not */
  g_ev[1].pending = 1;
  EXPECT("436: out of VR the console's flip events go to the game", game_wait() == 999);

  printf("%s: %d failed\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
}
