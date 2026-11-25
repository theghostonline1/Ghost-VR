/* SPDX-License-Identifier: GPL-3.0-or-later
 * core/unity_learn.h against the runs in reports 417 (Shadow Legend VR, 1.0.10) and 401/145 (the raise at 2.7),
 * and the runs it must leave alone. Kernel lines are 417's own (agent.log, "tgovr: kernel:" lines). */
#include "unity_learn.h"

#include <stdio.h>

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { fails++; printf("FAIL %s\n", what); } else printf("ok   %s\n", what); } while (0)

/* hh:mm:ss.mmm of 417's log to ms */
static uint64_t at(int h, int m, int s, int ms) { return ((uint64_t)(h * 60 + m) * 60 + s) * 1000 + ms; }

int main(void) {
  /* 417: "hmd: VR frames start (StartMultilayer)" 18:42:27.773, "tgovr: game gone" 18:42:29.814, then the
   * kernel's "# A user thread receives a fatal signal" / "# reason:  abort is called" and App Crash */
  const char *k417[] = {"# A user thread receives a fatal signal", "# reason:  abort is called",
                        "[Syscore App] App Crash : PID=0xe4, reason=0xa002000b"};
  int crashed = 0;
  for (unsigned i = 0; i < sizeof k417 / sizeof k417[0]; i++)
    crashed |= ul_crash_line(k417[i]);
  EXPECT("417's kernel lines say it crashed", crashed);
  EXPECT("417: raised, crashed 2.0 s after its first VR frame -> its own size next time (0x8000)",
         ul_next_profile(0, 1, crashed, at(18, 42, 27, 773), at(18, 42, 29, 814)) == 0x8000);
  EXPECT("an Astro Bot-style built-in profile keeps its flags", ul_next_profile(0x7, 1, 1, 1000, 3000) == 0x8007);
  EXPECT("already at its own size: nothing to write", ul_next_profile(0x8000, 1, 1, 1000, 3000) == 0);

  /* runs it leaves alone */
  EXPECT("the player closed it (Kill App, no crash): nothing", !ul_crash_line("[Syscore App] Kill App : 0x6018 CUSA12801"));
  EXPECT("not raised (its own scale, UE4, render.txt off): nothing", ul_next_profile(0, 0, 1, 1000, 3000) == 0);
  EXPECT("crashed before any VR frame: nothing", ul_next_profile(0, 1, 1, 0, 3000) == 0);
  EXPECT("crashed 20 minutes into play: nothing", ul_next_profile(0, 1, 1, 1000, 1000 + 20 * 60 * 1000) == 0);
  EXPECT("15 s is still soon", ul_next_profile(0, 1, 1, 1000, 1000 + UL_WINDOW_MS) == 0x8000);
  EXPECT("clock out of order: nothing", ul_next_profile(0, 1, 1, 5000, 3000) == 0);

  printf(fails ? "%d FAILED\n" : "unity_learn: all passed\n", fails);
  return fails != 0;
}
