// SPDX-License-Identifier: GPL-3.0-or-later
// A Sense trigger as a Move's T (move.c move_trigger, extracted by run.sh). Iron Man VR's thrusters follow how
// far T is pulled: with the pad's L2/R2 bit (set on a light pull) read as a full pull, "triggers always boost"
// (report 273) and 413's trigger lines were only 0 or 255. The analog value once it has moved; the bit alone
// stands for a full pull only on a trigger whose analog channel never moved.
#include <stdio.h>
typedef unsigned char u8;
typedef unsigned int u32;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
#include "move_trigger_src.inc"
/* the code before: bit set and under half -> 255 */
static u32 old_trigger(u32 analog, int bit) { return bit && analog < 128 ? 255 : analog; }

int main(void) {
  EXPECT("old code: a light pull (analog 60, bit on) boosts fully", old_trigger(60, 1) == 255);
  u8 seen = 0;
  EXPECT("at rest: 0", move_trigger(0, 0, &seen) == 0);
  EXPECT("a light pull: the analog 60, not 255", move_trigger(60, 1, &seen) == 60);
  EXPECT("half way: 128", move_trigger(128, 1, &seen) == 128);
  EXPECT("full: 255", move_trigger(255, 1, &seen) == 255);
  EXPECT("let go with the bit still on a moment: what the analog says", move_trigger(5, 1, &seen) == 5);
  u8 never = 0;
  EXPECT("a trigger whose analog never moved: the bit is a full pull", move_trigger(0, 1, &never) == 255);
  EXPECT("and off without it", move_trigger(0, 0, &never) == 0);
  printf("%s: test_move_trigger\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
