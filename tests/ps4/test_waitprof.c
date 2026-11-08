// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's list of waits going on (waitprof.c, the real file): a thread held in a wait shows in
// waitprof_stalls() with its name, the call and how long, and is gone once its wait returns. That
// list is what a game that stops sending frames leaves in agent.log (Squadrons, report 33).
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

static char g_log[16384];
void agent_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_log);
  vsnprintf(g_log + n, sizeof g_log - n, fmt, ap);
  strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
  va_end(ap);
}
static void *self_stub(void) { return (void *)pthread_self(); }
static int name_stub(void *t, char *name) { return pthread_getname_np((pthread_t)t, name, 32); }
static u64 time_stub(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (u64)ts.tv_sec * 1000000 + (u64)ts.tv_nsec / 1000; }
void *(*scePthreadSelf)(void) = self_stub;
int (*scePthreadGetname)(void *, char *) = name_stub;
u64 (*sceKernelGetProcessTime)(void) = time_stub;
struct vr_state g_vr;
u64 vr2_module_of(u64 addr, const char **name) { *name = "eboot.bin"; return addr & ~0xffffull; }
void flip_trace_report(void) {} /* system.c's, not under test here */

/* the "kernel" call the hook wraps: holds the thread until released */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int released;
static s64 sema_stub(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f) {
  (void)a, (void)b, (void)c, (void)d, (void)e, (void)f;
  pthread_mutex_lock(&mu);
  while (!released)
    pthread_cond_wait(&cv, &mu);
  pthread_mutex_unlock(&mu);
  return 0;
}
#define H(name) void *orig_##name;
#include "hooks.inc"
#undef H
s64 h_sceKernelWaitSema(u64, u64, u64, u64, u64, u64);

static void *game_thread(void *arg) {
  (void)arg;
  pthread_setname_np("MainThread");
  u32 timeout = 0x1234;
  h_sceKernelWaitSema(7, 1, (u64)&timeout, 0, 0, 0);
  return 0;
}

int main(void) {
  orig_sceKernelWaitSema = (void *)sema_stub;
  pthread_t t;
  pthread_create(&t, 0, game_thread, 0);
  usleep(300000);
  g_log[0] = 0;
  waitprof_stalls(200000, "no frame from the game for 10 s");
  printf("%s", g_log);
  EXPECT("the reason heads the list", strstr(g_log, "stall: no frame from the game for 10 s; the game's threads waiting 200 ms or more:") != 0);
  EXPECT("the held thread, by name, in its call", strstr(g_log, "stall:   MainThread waits in sceKernelWaitSema from eboot.bin+0x") != 0);
  EXPECT("with its timeout argument", strstr(g_log, "(arg 0x1234)") != 0);
  EXPECT("one waiting", strstr(g_log, "stall: 1 waiting\n") != 0);
  g_log[0] = 0;
  waitprof_stalls(5000000, "longer");
  EXPECT("a shorter wait than asked isn't listed", strstr(g_log, "stall: 0 waiting\n") != 0);
  pthread_mutex_lock(&mu);
  released = 1;
  pthread_cond_broadcast(&cv);
  pthread_mutex_unlock(&mu);
  pthread_join(t, 0);
  g_log[0] = 0;
  waitprof_stalls(0, "after");
  EXPECT("a wait that returned is gone", strstr(g_log, "stall: 0 waiting\n") != 0);
  /* many threads at once: the table holds them, and every one leaves */
  int slots[200], n = 0;
  for (int i = 0; i < 200; i++)
    if ((slots[i] = waitprof_enter(0, 0x400000 + i, 0, 0)) >= 0)
      n++;
  for (int i = 0; i < 200; i++)
    waitprof_leave(slots[i]);
  g_log[0] = 0;
  waitprof_stalls(0, "full");
  EXPECT("a full table says so, and empties", n == 128 && strstr(g_log, "stall: 0 waiting (some waits weren't noted: the table was full)") != 0);
  printf(fails ? "test_waitprof: %d failed\n" : "test_waitprof: all passed\n", fails);
  return fails != 0;
}
