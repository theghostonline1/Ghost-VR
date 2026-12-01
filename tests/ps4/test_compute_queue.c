// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's compute queue moves (system.c's cq_psvr2/cq_map, extracted by run.sh). Moss (report 205) maps its
// own compute queue on pipe 5 queue 0, the queue VrHand submits on when hand tracking is on (hand.c
// HAND_PIPE/HAND_QUEUE, Agc queue 0x48): agent.log `gnm: MapComputeQueue(pipe 5, queue 0, ...)` and then
// `hand: submit on queue 0x48 -> 0x8a6d0103`, the orb never following the hands. With hands on, the game's
// queue goes to another queue of pipe 5; with hands off it stays where the game asked. 1.0's code
// (cq_old.inc, -DOLD) leaves it on pipe 5 queue 0: the test reproduces the report there.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
typedef unsigned char u8;
typedef unsigned int u32;
typedef int s32;

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

static char g_log[4096];
static void LOG(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_log);
  vsnprintf(g_log + n, sizeof g_log - n, fmt, ap);
  va_end(ap);
  strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
}
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))

static struct { u32 hands; } tgovr_hdr;
static u32 last_pipe = 99, last_queue = 99;
static s32 game_map(u32 pipe, u32 queue, void *ring, u32 dw, void *rptr) {
  last_pipe = pipe, last_queue = queue;
  return 0x20 + 8 * (s32)pipe + (s32)queue;
}
static s32 game_map_prio(u32 pipe, u32 queue, void *ring, u32 dw, void *rptr, u32 prio) {
  return game_map(pipe, queue, ring, dw, rptr);
}
static void *orig_sceGnmMapComputeQueue = (void *)game_map;
static void *orig_sceGnmMapComputeQueueWithPriority = (void *)game_map_prio;
static struct { s32 vqid; u32 pipe, queue; volatile u32 lent; } g_cqs[1];
/* the one spare the test has: on pipe lend_pipe, -1 for none */
static int lend_pipe = -1, lent;
static int cq_lend_impl(u32 pipe, int any) {
  if (lend_pipe < 0 || lent || (!any && (u32)lend_pipe != pipe))
    return -1;
  lent = 1;
  g_cqs[0].vqid = 0x70, g_cqs[0].pipe = (u32)lend_pipe, g_cqs[0].queue = 6;
  return 0;
}
#if defined(OLD) || defined(PREV)
#define cq_lend(p, r, d, rp) cq_lend_impl(p, 1)
#else
#define cq_lend(p, r, d, rp, any) cq_lend_impl(p, any)
#endif
static int cq_lent(u32 vqid) { return -1; }
static s32 game_unmap(u32 vqid) { return 0; }
static void *orig_sceGnmUnmapComputeQueue = (void *)game_unmap;

#ifdef OLD
#include "cq_old.inc"
#elif defined(PREV)
#include "cq_prev.inc"
#else
#include "cq_new.inc"
#endif

static void reset(void) {
  memset(g_cq_used, 0, sizeof g_cq_used);
  g_log[0] = 0;
  last_pipe = last_queue = 99;
  lend_pipe = -1, lent = 0;
}

#ifndef OLD
/* Dreams 480: hand tracking on, every other queue of pipe 5 taken, pipe 5's spare free: its camera tracker's
 * queue must take the spare, never another pipe (its pipe-5 end-of-work event would never come). */
static int dreams_480(u32 *pipe_out) {
  static u32 ring[64], rptr;
  reset();
  tgovr_hdr.hands = 1;
  for (u32 q = 1; q < 8; q++)
    g_cq_used[5][q] = 1;
  lend_pipe = 5;
  s32 id = h_sceGnmMapComputeQueueWithPriority(5, 0, ring, 64, &rptr, 1);
  *pipe_out = last_pipe;
  return id == 0x70 && last_pipe == 99;
}
#endif

int main(void) {
  static u32 ring[64], rptr;
  /* report 205: hand tracking on, Moss asks for pipe 5 queue 0 */
  reset();
  tgovr_hdr.hands = 1;
  s32 id = h_sceGnmMapComputeQueue(5, 0, ring, 64, &rptr);
  const int moved = last_pipe == 5 && last_queue != 0 && id == 0x20 + 8 * 5 + (s32)last_queue;
#ifdef PREV
  u32 prev_went = 99;
  const int ok = dreams_480(&prev_went);
  printf("%s: 1.0.15 maps Dreams' pipe-5 queue on pipe %u while pipe 5's spare is free (480)\n",
         !ok && prev_went != 5 && prev_went != 99 ? "reproduced" : "NOT reproduced", prev_went);
  return !ok && prev_went != 5 && prev_went != 99 ? 0 : 1;
#else
#ifdef OLD
  printf("%s: 1.0 maps Moss's queue on pipe %u queue %u (VrHand's 0x48: report 205)\n",
         !moved && last_pipe == 5 && last_queue == 0 ? "reproduced" : "NOT reproduced", last_pipe, last_queue);
  return !moved && last_pipe == 5 && last_queue == 0 ? 0 : 1;
#else
  EXPECT("hands on: Moss's pipe 5 queue 0 goes to another queue of pipe 5", moved);
  EXPECT("hands on: the log says PS VR2 needs that queue", strstr(g_log, "PS VR2 needs that queue") != 0);
  /* a second queue on pipe 5 doesn't land on 0 either, nor on the first one's */
  u32 first = last_queue;
  h_sceGnmMapComputeQueueWithPriority(5, 0, ring, 64, &rptr, 2);
  EXPECT("hands on: a second pipe 5 queue avoids 0 and the first", last_pipe == 5 && last_queue != 0 && last_queue != first);
  /* hands off: the game keeps the queue it asked for */
  reset();
  tgovr_hdr.hands = 0;
  h_sceGnmMapComputeQueue(5, 0, ring, 64, &rptr);
  EXPECT("hands off: pipe 5 queue 0 stays the game's", last_pipe == 5 && last_queue == 0);
  /* Hmd2's and Videodec2's queues move as before, hands or not */
  reset();
  h_sceGnmMapComputeQueue(1, 0, ring, 64, &rptr);
  EXPECT("Hmd2's pipe 1 queue 0 still moves", last_pipe == 1 && last_queue != 0);
  h_sceGnmMapComputeQueue(2, 1, ring, 64, &rptr);
  EXPECT("Videodec2's pipe 2 queue 1 still moves", last_pipe == 2 && last_queue > 1);
  h_sceGnmMapComputeQueue(3, 4, ring, 64, &rptr);
  EXPECT("any other queue stays where asked", last_pipe == 3 && last_queue == 4);
  /* 480 */
  u32 went = 99;
  EXPECT("480: pipe 5 full, its spare free: the spare, never another pipe", dreams_480(&went));
  EXPECT("480: the log says the pipe's spare was lent", strstr(g_log, "its pipe has no free queue: lent spare") != 0);
  /* the hand memory went back to the game at VR start: VrHand never runs, its queue is the game's */
  reset();
  tgovr_hdr.hands = 1;
  g_cq_hands_off = 1;
  h_sceGnmMapComputeQueue(5, 0, ring, 64, &rptr);
  EXPECT("hands given back: pipe 5 queue 0 stays the game's", last_pipe == 5 && last_queue == 0);
  g_cq_hands_off = 0;
  /* an unmapped queue frees its place: the same request lands where it asked again */
  reset();
  s32 vq = h_sceGnmMapComputeQueue(3, 4, ring, 64, &rptr);
  h_sceGnmUnmapComputeQueue((u32)vq);
  h_sceGnmMapComputeQueue(3, 4, ring, 64, &rptr);
  EXPECT("an unmapped queue's place is free again", last_pipe == 3 && last_queue == 4);
  printf("%s: compute queues %d failures\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
#endif
#endif
}
