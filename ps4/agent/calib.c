/* Blood & Truth's calibration in the log (core/calib_watch.h): reads the game's own state once a second and says it when
 * it changes, and once a minute; the screen after it 20 times a second, said when it changes and when the game takes OPTIONS
 * pressed (695 tapped in 0.226 s and nothing in its log said why the screen stayed). It reads and changes nothing.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"
#include "calib_watch.h"

#ifndef CODE_AT
#define CODE_AT 0x400000ul
#endif
#define PIECE 0x100000ul /* of the code per refresh, about 0.3 ms: this is the thread of the game's vblank events */

struct vm_info { /* SceKernelVirtualQueryInfo */
  u64 start, end, offset;
  s32 prot, type;
  u64 rest[8];
};

static int question(u64 at, struct vm_info *vm) {
  memset(vm, 0, sizeof *vm);
  return orig_sceKernelVirtualQuery && at &&
         CALL_ORIG(s32(*)(const void *, s32, void *, u64), sceKernelVirtualQuery, (const void *)at, 0, vm, 0x48) == 0 && (vm->prot & 1) &&
         vm->start <= at && vm->end > at;
}

/* the game's memory may be gone between two looks */
static int get(u64 at, void *out, u64 n) {
  struct vm_info vm;
  if (!question(at, &vm) || vm.end - at < n)
    return 0;
  memcpy(out, (const void *)at, n);
  return 1;
}

static int ours(void) {
  static const char ids[][10] = {"CUSA11098", "CUSA11108"};
  for (u32 i = 0; i < sizeof ids / sizeof ids[0]; i++)
    if (!memcmp(g_vr.title_id, ids[i], 9))
      return 1;
  return 0;
}

struct calib_now {
  u32 step, status;
  s32 kind;
  u8 tracking, head, seen, good, was_good, feed;
  u32 scene[3];
  u8 picture;
};

/* the game's own state (GameInterface) and what a quick OPTIONS tap (a pause) waits for, 20 times a second */
static void front_tick(const calib_where *w) {
  static int first = 1, list, there_was; /* list: 0 not looked, 1 found, 2 not this function */
  static u64 obj_was, list_at[2];
  static float timer_was;
  static calib_front last;
  static u8 flags_was[8];
  static u32 lines;
  static u64 next;
  if (!w->front || lines >= 200 || now_us() < next)
    return;
  next = now_us() + 50000; /* 20 looks a second: a tap is 0.2 s and more (695), and each look asks the kernel about 10 times */
  if (!list) {
    u8 b[CALIB_READY];
    list = w->ready && get(w->ready, b, sizeof b) && calib_ready_list(b, w->ready, &list_at[0], &list_at[1]) ? 1 : 2;
  }
  calib_front f;
  memset(&f, 0, sizeof f);
  u64 obj = 0, o = 0;
  u8 flags[8], b[64];
  float timer = 0, window = 0;
  memset(flags, 0, sizeof flags);
  u32 lo = w->tap & ~7u, hi = w->screen > w->window ? w->screen : w->window;
  hi = (hi > w->timer ? hi : w->timer) + 4;
  int there = get(w->front, &obj, 8) && obj && lo < hi && hi - lo <= sizeof b && w->tap - lo < 8 && get(obj + lo, b, hi - lo);
  if (there) {
    memcpy(&f.screen, b + (w->screen - lo), 4), memcpy(&timer, b + (w->timer - lo), 4), memcpy(&window, b + (w->window - lo), 4);
    memcpy(flags, b, sizeof flags), f.tap = b[w->tap - lo];
  }
  get(w->setting, &f.setting, 1), get(w->done, &f.done, 1), get(w->allow, &f.allow, 1);
  if (get(w->owner, &o, 8) && o)
    f.owner = 1, get(o + w->busy, &f.busy, 1), get(o + w->count, &f.count, 4);
  u64 be[2] = {0, 0};
  f.list = 2;
  if (list == 1 && get(list_at[0], &be[0], 8) && get(list_at[1], &be[1], 8))
    f.list = be[0] != be[1];
  /* the game sets the time to 0 when it takes OPTIONS pressed, and adds each frame's time after */
  int took = there && there_was && obj == obj_was && timer < timer_was;
  int changed = first || obj != obj_was || there != there_was || memcmp(&f, &last, sizeof f) || memcmp(flags, flags_was, sizeof flags);
  obj_was = obj, there_was = there, timer_was = timer;
  if (!changed && !took)
    return;
  first = 0, last = f, memcpy(flags_was, flags, sizeof flags), lines++;
  if (!there) {
    LOG("calibration: screen: %s", obj ? "its object can't be read" : "no object (the game shows none of these screens)");
    return;
  }
  LOG("calibration: screen %u%s%s; a quick OPTIONS tap (under %.2f s) pauses: %s; bytes +0x%x %02x %02x %02x %02x %02x %02x %02x %02x; "
      "setting %u, done %u, allow %u, object waited for %s (busy %u, count %u), waiting list %s (%lu bytes); %.2f s since the last press",
      f.screen, f.screen == 7 ? " (playing; the calibration screen goes on at a held Options)" : "", took ? ", the game took OPTIONS pressed" : "", window, calib_tap_says(&f), lo,
      flags[0], flags[1], flags[2], flags[3], flags[4], flags[5], flags[6], flags[7], f.setting, f.done, f.allow,
      f.owner ? "there" : "none", f.busy, f.count, f.list == 2 ? "not read" : f.list ? "not empty" : "empty", be[1] - be[0], timer);
}

void calib_tick(void) {
  static int state; /* 0 not looked yet, 1 looking through the code, 2 found, 3 nothing to do */
  static u64 at, end, next, said_at;
  static calib_where w;
  static struct calib_now last;
  static u32 lines;
  if (state == 3 || !g_vr.hmd_open_us)
    return;
  if (state == 0) {
    struct vm_info vm;
    state = 3;
    if (!ours() || !question(CODE_AT, &vm))
      return;
    at = CODE_AT, end = vm.end, state = 1;
  }
  if (state == 1) {
    u64 n = end - at < PIECE + CALIB_SPAN ? end - at : PIECE + CALIB_SPAN;
    if (n >= CALIB_SPAN)
      calib_scan(&w, (const u8 *)at, n, at);
    at += PIECE;
    if (at < end && !(calib_found(&w) && w.feed && w.kind && calib_front_found(&w)))
      return;
    state = calib_found(&w) || calib_front_found(&w) ? 2 : 3;
    if (!calib_front_found(&w))
      w.front = 0;
    LOG("calibration: %s (step 0x%lx, tracking 0x%lx, status 0x%lx, head 0x%lx, camera picture 0x%lx, controllers 0x%lx; "
        "the screen after it 0x%lx, its tap 0x%lx/0x%lx/0x%lx/0x%lx/0x%lx)",
        state == 2 ? "the game's own state goes into this log" : "this version of the game keeps its state elsewhere: not logged", w.step,
        w.tracking, w.status, w.head, w.feed, w.kind, w.front, w.setting, w.ready, w.owner, w.allow, w.done);
    return;
  }
  front_tick(&w);
  if (!calib_found(&w))
    return;
  u64 now = now_us();
  if (now < next)
    return;
  next = now + 1000000;
  struct calib_now c;
  memset(&c, 0, sizeof c);
  if (!get(w.step, &c.step, 4) || !get(w.status, &c.status, 4) || !get(w.tracking, &c.tracking, 1))
    return;
  c.kind = -1;
  if (w.kind)
    get(w.kind, &c.kind, 4);
  u64 p = 0, o = 0;
  u8 b[10];
  float since = 0;
  if (get(w.head, &p, 8) && get(p, &o, 8) && get(o + 0x472, b, sizeof b)) {
    c.head = 1, c.seen = b[0], c.good = b[1], c.was_good = b[2];
    memcpy(&since, b + 6, 4);
  }
  u64 s = 0;
  if (w.feed && get(w.feed, &s, 8) && get(s + 0x2c0, c.scene, sizeof c.scene))
    c.feed = 1, get(s + 0x379, &c.picture, 1);
  int same = !memcmp(&c, &last, sizeof c);
  if (lines >= 200 || (same && lines && now - said_at < 60000000))
    return;
  last = c, said_at = now, lines++;
  LOG("calibration: step %u (%s); headset tracked %u, tracker %u; head object %u: data %u, good %u, good before %u, for %f s; "
      "camera picture %u: %u %u, square %u, shown %u; controllers %d",
      c.step, calib_step_says(c.step), c.tracking, c.status, c.head, c.seen, c.good, c.was_good, since, c.feed, c.scene[0],
      c.scene[1], c.scene[2], c.picture, c.kind);
}
