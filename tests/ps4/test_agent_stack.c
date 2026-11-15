// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's vr2_on_agent_stack (vr2.c, extracted by run.sh): a call made from a game thread with little
// stack left runs on the agent's own stack. L.A. Noire (227/228) died in its SubmitThread inside
// sceVrTracker2GetResult with rsp at the stack's end. Here a thread with 64 KB of stack calls a
// stand-in that needs ~256 KB (more than the thread has), through the helper: it must run on the given
// stack, return its value and leave the thread's registers and stack as they were.
#include <pthread.h>
#include <stdio.h>
#include <string.h>
typedef unsigned char u8;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
#include "agent_stack.inc"

static u8 g_stack[0x80000] __attribute__((aligned(64)));
static unsigned long g_seen_rsp;
static int deep(int depth) {
  volatile u8 pad[4096];
  memset((void *)pad, depth, sizeof pad);
  if (depth == 0) {
    unsigned long sp;
    __asm__ volatile("mov %%rsp, %0" : "=r"(sp));
    g_seen_rsp = sp;
    return pad[7];
  }
  return deep(depth - 1) + pad[1] - depth;
}
/* the tracker's shape: (param, result) -> rc */
static int stand_in(const void *param, void *result) {
  int depth = *(const int *)param;
  *(int *)result = deep(depth);
  return 0x5a;
}
static void *thread(void *arg) {
  int depth = 60, out = -1; /* ~60 x 4 KB = 240 KB of stack */
  volatile long canary = 0x1234567890l;
  int rc = vr2_on_agent_stack(stand_in, &depth, &out, g_stack + sizeof g_stack);
  EXPECT("the call returns its value", rc == 0x5a);
  EXPECT("the result came back", out == 0);
  EXPECT("it ran on the agent's stack", g_seen_rsp > (unsigned long)g_stack && g_seen_rsp < (unsigned long)(g_stack + sizeof g_stack));
  EXPECT("the thread's own stack is as it was", canary == 0x1234567890l);
  return 0;
}
int main(void) {
  pthread_attr_t a;
  pthread_attr_init(&a);
  pthread_attr_setstacksize(&a, 64 * 1024); /* less than the stand-in needs */
  pthread_t t;
  pthread_create(&t, &a, thread, 0);
  pthread_join(t, 0);
  printf("%s: agent stack %d failures\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
}
