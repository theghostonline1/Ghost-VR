// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's move of a game's vblank event to the VR refresh (system.c vbl_calls_ready + vbl_follow_vr, extracted by
// run.sh) when the game sets VR mode before the agent's late imports are filled in: EVEREST VR (report 266) jumped
// to 0 there (sceVideoOutDeleteVblankEvent still empty). Now they are resolved first; if they stay empty the
// event stays the TV's and nothing is called.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
static char g_log[4096];
static void LOG(const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  size_t n = strlen(g_log); vsnprintf(g_log + n, sizeof g_log - n, fmt, ap); va_end(ap);
  strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
}
#define LOG_FIRST(counter, n, ...) do { if ((counter)++ < (n)) LOG(__VA_ARGS__); } while (0)
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
#define VBL_N 8
#define VBL_IN_VR 2
#define VBL_USER_ID 0x7a5b
#define CMD_RESOLVE 2
static struct { void *eq, *udata; s32 vo; volatile s32 moved; u64 last; } g_vbl[VBL_N];
static struct { void *vbl_eq; s32 main_vo; } g_vr;
static void agent_tick(void) {}
static int deleted, added_user;
static s32 del_vblank(void *eq, s32 vo) { deleted++; return 0; }
static s32 add_user_edge(void *eq, int id) { added_user++; return 0; }
static s32 del_user(void *eq, int id) { return 0; }
static s32 add_vblank(void *eq, s32 vo, void *u) { return 0; }
static void *orig_sceVideoOutAddVblankEvent = (void *)add_vblank;
static s32 (*sceVideoOutDeleteVblankEvent)(void *, s32);
static s32 (*sceKernelAddUserEventEdge)(void *, int);
static s32 (*sceKernelDeleteUserEvent)(void *, int);
static int resolvable = 1, requests;
static int agent_request(u32 cmd) {
  requests++;
  if (cmd == CMD_RESOLVE && resolvable)
    sceVideoOutDeleteVblankEvent = del_vblank, sceKernelAddUserEventEdge = add_user_edge, sceKernelDeleteUserEvent = del_user;
  return 0;
}
#include "vbl_follow_src.inc"

int main(void) {
  g_vbl[0].eq = (void *)0xe000000012ull, g_vbl[0].vo = 0x4e100200;   /* EVEREST's queue and port */
  vbl_follow_vr(0x4e100200, 1);
  EXPECT("imports empty at VR mode: resolved first, then the event moves", requests == 1 && deleted == 1 && added_user == 1);
  EXPECT("the queue follows the VR refresh", g_vr.vbl_eq == g_vbl[0].eq && g_vbl[0].moved == 1);
  vbl_follow_vr(0x4e100200, 0);
  EXPECT("back to 2D: no second resolve needed", requests == 1 && g_vbl[0].moved == 0);

  memset(g_vbl, 0, sizeof g_vbl), g_log[0] = 0, requests = deleted = added_user = 0;
  sceVideoOutDeleteVblankEvent = 0, sceKernelAddUserEventEdge = 0, sceKernelDeleteUserEvent = 0, resolvable = 0;
  g_vbl[0].eq = (void *)0xe000000012ull, g_vbl[0].vo = 0x4e100200;
  vbl_follow_vr(0x4e100200, 1);
  EXPECT("still empty: nothing called, the event stays the TV's", deleted == 0 && g_vbl[0].moved == 0);
  EXPECT("and the log says why", strstr(g_log, "aren't resolved") != 0);
  printf("%s: test_vbl_follow\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
