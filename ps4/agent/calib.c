/* Blood & Truth's calibration in the log (core/calib_watch.h): reads the game's own state once a second and says it when
 * it changes, and once a minute. It reads and changes nothing.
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
    if (at < end && !(calib_found(&w) && w.feed && w.kind))
      return;
    state = calib_found(&w) ? 2 : 3;
    LOG("calibration: %s (step 0x%lx, tracking 0x%lx, status 0x%lx, head 0x%lx, camera picture 0x%lx, controllers 0x%lx)",
        state == 2 ? "the game's own state goes into this log" : "this version of the game keeps its state elsewhere: not logged", w.step,
        w.tracking, w.status, w.head, w.feed, w.kind);
    return;
  }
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
