// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's ResetVrPosition event (vr.c's vr_reset_event, extracted by run.sh into reset_src.inc) on
// Rick and Morty's start (report 128): the agent re-seated four times in 3 s while the tracker settled
// and the game took the player's height again on each event. Re-seats that close together owe the
// game one event, handed over once the seat has held still for 2 s.
#include <stdio.h>
#include <string.h>
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

static u64 g_now;
static u64 now_us(void) { return g_now; }
static struct { u64 changed; float lift, high; u64 lift_from; } g_seat;
#include "reset_src.inc"

/* what seat_reset does for the event, at a time in seconds */
static void reseat(double t) {
  g_now = (u64)(t * 1e6);
  g_seat.changed = g_now;
  g_reset_after = g_hmd_reads + 2;
  g_reset_owed = 1;
}
/* the game polls each frame (90 Hz) from t0 to t1; how many events it is handed */
static int play(double t0, double t1) {
  int got = 0;
  for (double t = t0; t < t1; t += 1.0 / 90) {
    g_now = (u64)(t * 1e6);
    g_hmd_reads++;
    got += vr_reset_event(0) && vr_reset_event(1);
  }
  return got;
}

int main(void) {
  /* 22:27:23.362, 24.732, 24.998, 26.319 in report 128's agent.log, as seconds from the first */
  int got = 0;
  reseat(0.0);   got += play(0.0, 1.370);
  reseat(1.370); got += play(1.370, 1.636);
  reseat(1.636); got += play(1.636, 2.957);
  reseat(2.957); got += play(2.957, 75.0);
  EXPECT("four re-seats in 3 s hand the game one ResetVrPosition", got == 1);
  /* a player's own recentre much later still gets its event, 2 s on */
  reseat(80.0);
  EXPECT("not before the seat has held still 2 s", play(80.0, 81.9) == 0);
  g_seat.lift = 0.2f; /* the player's height setting: away while the game counts from the head, back half a second later */
  EXPECT("then once", play(81.9, 90.0) == 1);
  EXPECT("and the player's height starts again after it", g_seat.lift == 0 && g_seat.lift_from > 82000000 && g_seat.lift_from < 82700000);
  /* the event waits for the game to read the head in the new seat (two reads) as before */
  reseat(100.0);
  g_now = (u64)(103.0 * 1e6);
  EXPECT("held until the game has read the head twice", vr_reset_event(0) == 0);
  printf("%s: %d failed\n", fails ? "test_reset_event FAILED" : "test_reset_event ok", fails);
  return fails != 0;
}
