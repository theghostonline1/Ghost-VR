// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's compositor upscale step-down (compose.c compose_filter_next, extracted by run.sh) on the 10 s numbers the
// reports logged: average pass time (compose: N passes, N us each) and refreshes that showed a frame again
// (gvr: stats again / refreshes). DRIVECLUB VR (275) at 9336 us and 25% came out at 43 fps; Statik (393) at 6555 us
// kept 60 with none missed.
#include <stdio.h>
typedef unsigned int u32;
typedef unsigned long long u64;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
#include "compose_filter_src.inc"

int main(void) {
  EXPECT("DRIVECLUB VR 275: 9336 us, 25% again -> bilinear", compose_filter_next(2, 0, 9336, 120, 25) == 0);
  EXPECT("Blood & Truth 335: 5744 us, 50% again -> bilinear", compose_filter_next(2, 0, 5744, 120, 50) == 0);
  EXPECT("Mortal Blitz 301: 6831 us, 18% again -> bilinear", compose_filter_next(2, 0, 6831, 120, 18) == 0);
  EXPECT("Statik 393: 6555 us, none missed -> Lanczos-3 kept", compose_filter_next(2, 0, 6555, 120, 0) == 2);
  EXPECT("Spider-Man 120: 7001 us, 2% -> Lanczos-3 kept", compose_filter_next(2, 0, 7001, 120, 2) == 2);
  EXPECT("Rush VR 188: 4913 us, 7% -> Lanczos-3 kept", compose_filter_next(2, 0, 4913, 120, 7) == 2);
  EXPECT("a light game: 2990 us -> Lanczos-3 kept", compose_filter_next(2, 0, 2990, 120, 30) == 2);
  EXPECT("90 Hz: half a refresh is 5.5 ms", compose_filter_next(2, 0, 5000, 90, 20) == 2 && compose_filter_next(2, 0, 5600, 90, 20) == 0);
  EXPECT("a profile's own filter stays", compose_filter_next(2, 1, 9336, 120, 25) == 2 && compose_filter_next(1, 0, 9336, 120, 25) == 1);
  EXPECT("bilinear stays bilinear", compose_filter_next(0, 0, 9336, 120, 25) == 0);
  printf("%s: test_compose_filter\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
