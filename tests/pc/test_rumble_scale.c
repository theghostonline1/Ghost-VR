// SPDX-License-Identifier: GPL-3.0-or-later
// PS5XR's rumble strength (psvr2.c rumble_scale, extracted by run.sh) from the file Ghost VR's Settings write
// (core/rumble.h; RUMBLE_FILE points at a stand-in here): read once, the percent as a scale, no file = the game's
// own strength. Report 405: Move motor 216 felt "a lil too strong" next to the PS VR2 version.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rumble.h"
#define XRLOG(...) (printf(__VA_ARGS__), printf("\n"))

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

#define rumble_scale scale_none
#include "rumble_scale_src.inc"
#undef rumble_scale
#define rumble_scale scale_half
#include "rumble_scale_src.inc"
#undef rumble_scale

static void put(const char *text) {
  FILE *f = fopen(RUMBLE_FILE, "w");
  if (f) fputs(text, f), fclose(f);
}

int main(void) {
  remove(RUMBLE_FILE);
  EXPECT("no file: the game's own strength", scale_none() == 1.0f);
  put("50\n");
  EXPECT("read once: a file written later changes nothing until the next game", scale_none() == 1.0f);
  EXPECT("50: half", scale_half() == 0.5f);
  put("0\n");
  EXPECT("still the first read", scale_half() == 0.5f);
  EXPECT("216 at 50% is 108, as TGOVR", (unsigned char)(216 / 255.0f * scale_half() * 255.0f + 0.5f) == 108);
  remove(RUMBLE_FILE);
  printf("%s: test_rumble_scale\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
