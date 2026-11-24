// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's sceVideoOutAddFlipEvent (system.c, extracted by run.sh) with Touhou Kobuto V's order (report 327): flip
// events for the main port, then for the social screen's port (bus 5) on the same queue. The stand-in event for
// the headset's frames stays the main port's; the social port's flips stay the console's.
#include <stdarg.h>
#include <stdio.h>
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
static void LOG(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); }
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
#define FLIP_USER_ID 0x7a5d
static struct { s32 port, last_index; } g_social = {-1, -1};
static struct { s32 flip_vo; u64 flip_udata; void *flip_eq; } g_vr;
static u64 g_social_flip_udata;
static int user_events;
static s32 sceKernelAddUserEventEdge(void *eq, int id) { user_events++; return 0; }
static void agent_tick(void) {}
static s32 console_add(void *eq, s32 vo, void *u) { return 0; }
static void *orig_sceVideoOutAddFlipEvent = (void *)console_add;
static int social_port(s32 vo) { return g_social.port >= 0 && vo == g_social.port; }
#include "flip_event_src.inc"

int main(void) {
  void *eq = (void *)0x14900000022ull;
  g_social.port = 0x4e500201;
  h_sceVideoOutAddFlipEvent(eq, 0x4e100100, (void *)0x1111);
  h_sceVideoOutAddFlipEvent(eq, 0x4e500201, (void *)0x2222);
  EXPECT("the stand-in stays the main port's", g_vr.flip_vo == 0x4e100100 && g_vr.flip_udata == 0x1111 && g_vr.flip_eq == eq);
  EXPECT("one stand-in event on the queue", user_events == 1);
  EXPECT("the social port's udata kept for the counts", g_social_flip_udata == 0x2222);
  printf("%s: test_flip_event_port\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
