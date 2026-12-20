/* SPDX-License-Identifier: GPL-3.0-or-later
 * core/unity_learn.h over the reports' own lines: which starts of a game get the raised render scale. `old` is 1.4.1's
 * rule (raised from the first start, taken away by a crash within 15 s of the first VR frame only).
 * With an argument: an agent.log, whose session is played through both rules (local check over the reports' logs). */
#include "unity_learn.h"

#include <stdio.h>
#include <stdlib.h>

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { fails++; printf("FAIL %s\n", what); } else printf("ok   %s\n", what); } while (0)

/* a title's starts: every raised start of a game that can't take the raise crashes `after` ms into VR */
struct title { const char *line; int takes_it; uint64_t after; };
static int old_next(uint32_t p, int raised, int crashed, uint64_t ms) { return raised && crashed && ms <= 15000 ? (int)(p | 0x8000) : (int)p; }
static int crashes(const struct title *t, int starts, int new_rule, int *raised_last) {
  uint32_t p = 0;
  int n = 0;
  for (int i = 0; i < starts; i++) {
    int raised = new_rule ? ul_raise(p) : !(p & 0x8000), crash = raised && !t->takes_it;
    if (new_rule) {
      p = ul_eyes_profile(p, ul_eyes(t->line, strlen(t->line)));
      uint32_t next = ul_next_profile(p, raised, crash, 1000);
      p = next ? next : p;
    } else {
      p = (uint32_t)old_next(p, raised, crash, t->after);
    }
    n += crash, *raised_last = raised;
  }
  return n;
}

static char *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); rewind(f);
  char *b = malloc(*n + 1);
  *n = fread(b, 1, *n, f), b[*n] = 0;
  fclose(f);
  return b;
}

int main(int argc, char **argv) {
  if (argc > 1) { /* one session of a report */
    size_t n;
    char *b = slurp(argv[1], &n);
    if (!b) return 2;
    int eyes = ul_eyes(b, n), crash = ul_crash_line(b), raised = strstr(b, "that multiplies the scale by") && strstr(b, "-> ok");
    uint32_t p = ul_eyes_profile(0, eyes);
    printf("raised %d, crashed %d, eyes %s; new: first start its own size, next %s\n", raised, crash,
           eyes == UL_EYES_ONE ? "in one texture" : eyes == UL_EYES_OWN ? "a texture each" : "not said", ul_raise(p) ? "raised" : "its own size");
    free(b);
    return 0;
  }
  const char *k417[] = {"# A user thread receives a fatal signal", "# reason:  abort is called",
                        "[Syscore App] App Crash : PID=0xe4, reason=0xa002000b"};
  int crashed = 0, last;
  for (unsigned i = 0; i < sizeof k417 / sizeof k417[0]; i++)
    crashed |= ul_crash_line(k417[i]);
  EXPECT("417's kernel lines say it crashed", crashed);
  EXPECT("the player closed it (Kill App, no crash)", !ul_crash_line("[Syscore App] Kill App : 0x6018 CUSA12801"));

  /* Rush VR (151, 188, 468, 641): both eyes in one texture, dead 27.6 s after its first VR frame, each time */
  const struct title rush = {"10:06:09.120 vr2: the game's eye pictures are 4032x2268 (layer 0, one shared texture)\n", 0, 27600};
  EXPECT("Rush VR, four starts: 1.4.1 crashed every time (reproduced)", crashes(&rush, 4, 0, &last) == 4 && last == 1);
  EXPECT("Rush VR, four starts: never raised, no crash", crashes(&rush, 4, 1, &last) == 0 && last == 0);
  /* Arca's Path 519: 252.9 s */
  const struct title arca = {"13:19:24.297 vr2: the game's eye pictures are 4032x2268 (layer 0, one shared texture)\n", 0, 252900};
  EXPECT("Arca's Path: 1.4.1 crashed every time, now never", crashes(&arca, 3, 0, &last) == 3 && crashes(&arca, 3, 1, &last) == 0);
  /* No Heroes Allowed! VR (450): a texture per eye, runs raised */
  const struct title heroes = {"vr2: the game's eye pictures are 2016x2268 (layer 0, a texture)\n", 1, 0};
  EXPECT("No Heroes Allowed: raised again from its second start", crashes(&heroes, 3, 1, &last) == 0 && last == 1);
  /* Darkness Rollercoaster 510: a texture per eye, dead at 42.8 s */
  const struct title dark = {"vr2: the game's eye pictures are 2016x2268 (layer 0, a texture)\n", 0, 42800};
  EXPECT("Darkness Rollercoaster: 1.4.1 crashed every time, now once", crashes(&dark, 5, 0, &last) == 5 &&
         crashes(&dark, 5, 1, &last) == 1 && last == 0);

  EXPECT("nothing known: not raised", !ul_raise(0));
  EXPECT("a profile of its own size stays so, whatever its eyes", !ul_raise(ul_eyes_profile(0x8000, UL_EYES_OWN)));
  EXPECT("other flags kept", ul_eyes_profile(0x7, UL_EYES_OWN) == 0x800007 && ul_next_profile(0x800007, 1, 1, 1) == 0x808007);
  EXPECT("a crash without the raise, or before VR, changes nothing", !ul_next_profile(0x800000, 0, 1, 1) && !ul_next_profile(0x800000, 1, 1, 0));
  EXPECT("the two eyes' kind from a piece of the log", ul_eyes("x\nvr2: the game's eye pictures are 10x10 (layer 0, a texture)\ny", 62) == UL_EYES_OWN);
  EXPECT("half a line says nothing", ul_eyes(rush.line, strlen(rush.line) - 20) == UL_EYES_UNKNOWN);
  EXPECT("no such line", ul_eyes("gvr: stats", 10) == UL_EYES_UNKNOWN);

  printf(fails ? "%d FAILED\n" : "unity_learn: all passed\n", fails);
  return fails != 0;
}
