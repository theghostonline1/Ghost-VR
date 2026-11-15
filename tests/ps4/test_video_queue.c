// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's decoder-queue lending (video.c's vq_alloc/vq_release, extracted by run.sh) when the game loads
// Videodec2 after VR started (Virry Safari 222, ALTDEUS 280): no queue was made at VR start, the agent's
// own Videodec2 import is still unresolved, the payload's re-patch has put the game's function behind our
// hook (280: "repatched eD+X2SmxUt4 (was 0x801030660)"). 0.9.17's code (video_old.inc) calls address 0
// there, as both consoles did (SIGSEGV rip 0); now the game's own function is called, and with no address
// at all the call fails instead of jumping to 0.
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
typedef unsigned char u8;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long u64;

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

static char g_log[2048];
static void LOG(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_log);
  vsnprintf(g_log + n, sizeof g_log - n, fmt, ap);
  va_end(ap);
  strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
}
#define LOG_FIRST(counter, n, ...) do { if ((counter) < (n)) { (counter)++; LOG(__VA_ARGS__); } } while (0)

static int game_calls;
static int game_alloc(const void *cfg, const void *mem, u64 *out) { game_calls++; *out = 0x77; return 0; }
static int game_release(u64 q) { game_calls++; return 0; }
static void *orig_sceVideodec2AllocateComputeQueue, *orig_sceVideodec2ReleaseComputeQueue;
static int (*sceVideodec2AllocateComputeQueue)(const void *, const void *, u64 *); /* unresolved: 0 */
static int (*sceVideodec2ReleaseComputeQueue)(u64);
#define VQ_N 2
static struct { u64 handle; volatile u32 used; } g_vq[VQ_N]; /* none made at VR start */

#ifdef OLD
/* 0.9.17 called the agent's import with no check: count a call made while it was still 0 (the console
 * jumped to address 0 there) instead of making it */
static int null_calls;
#define sceVideodec2AllocateComputeQueue(...) \
  (sceVideodec2AllocateComputeQueue ? sceVideodec2AllocateComputeQueue(__VA_ARGS__) : (null_calls++, -999))
#endif

#ifdef OLD
#include "video_old.inc"
#else
#include "video_new.inc"
#endif

int main(void) {
  orig_sceVideodec2AllocateComputeQueue = (void *)game_alloc;
  orig_sceVideodec2ReleaseComputeQueue = (void *)game_release;
  u64 q = 0;
#ifdef OLD
  int rc = vq_alloc(0, 0, &q);
  EXPECT("0.9.17: the allocation calls the agent's import while it is 0 (222/280's rip 0)", null_calls == 1 && rc == -999);
  EXPECT("0.9.17: the game's own function is never tried", game_calls == 0);
  printf("%s: video queue (0.9.17 reproduces 222/280) %d failures\n", fails ? "FAIL" : "PASS", fails);
#else
  int rc = vq_alloc(0, 0, &q);
  printf("%s", g_log);
  EXPECT("the game's own function gets the call", rc == 0 && q == 0x77 && game_calls == 1);
  EXPECT("the log says whose", strstr(g_log, "through the game's import -> 0x0") != 0);
  EXPECT("release goes to the game's function", vq_release(q) == 0 && game_calls == 2);
  orig_sceVideodec2AllocateComputeQueue = orig_sceVideodec2ReleaseComputeQueue = 0;
  g_log[0] = 0;
  rc = vq_alloc(0, 0, &q);
  printf("%s", g_log);
  EXPECT("no address at all: an error, no jump to 0", rc == (int)0x80020002 && strstr(g_log, "nothing (no address yet)"));
  EXPECT("release with no address: an error", vq_release(5) == (int)0x80020002);
  g_vq[0].handle = 0x31;
  EXPECT("a queue made at VR start is still lent first", vq_alloc(0, 0, &q) == 0 && q == 0x31);
  printf("%s: video queue %d failures\n", fails ? "FAIL" : "PASS", fails);
#endif
  return fails != 0;
}
