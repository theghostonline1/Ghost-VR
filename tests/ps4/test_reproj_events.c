// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's reprojection start and end events against Blood & Truth's event thread (eboot 0x18a40e0): for start
// (0x80) then end (0x81) it calls DeleteUserEvent and AddUserEvent, which drop a trigger already raised, then waits
// for a new one. With end raised microseconds after start, every wait took a full refresh (reports 171, 193, 212,
// 287: 600 + 600 waits a 10 s, 8.3 ms each, Frame 33.33ms). END_AFTER_START_US comes from system.c.
#include <stdio.h>
typedef unsigned long long u64;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
#include "reproj_events_src.inc"

#define REFRESH 8333.0 /* us at 120 Hz */
/* the first trigger of an event raised at k * REFRESH + off that comes after t */
static double next_trigger(double t, double off) {
  double k = (t - off) / REFRESH;
  long n = (long)k + 1;
  if (n < 0) n = 0;
  return n * REFRESH + off;
}
/* one pass of the game's loop (clear + wait start, clear + wait end), the game's own work 50 us between */
static double cycle_us(double end_off) {
  double t = 1000.0, t0 = 0;
  for (int i = 0; i < 100; i++) {
    if (i == 10) t0 = t;
    t = next_trigger(t, 0) + 50;       /* start */
    t = next_trigger(t, end_off) + 50; /* end */
  }
  return (t - t0) / 90;
}

int main(void) {
  double before = cycle_us(5), now = cycle_us(END_AFTER_START_US);
  printf("start + end cycle: %.0f us with end 5 us after start, %.0f us with %d us\n", before, now, END_AFTER_START_US);
  EXPECT("before: a cycle takes two refreshes (a 2-cycle frame 33 ms, as logged)", before > 16000 && before < 17000);
  EXPECT("now: one refresh (a 2-cycle frame 16.7 ms: 60 fps)", now > 8000 && now < 8700);
  EXPECT("the end still comes well inside the refresh", END_AFTER_START_US > 200 && END_AFTER_START_US < 4000);
  printf("%s: test_reproj_events\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
