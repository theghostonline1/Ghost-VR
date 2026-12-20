// SPDX-License-Identifier: GPL-3.0-or-later
// The payload's entry wait (main.c entry_keep_tracing, extracted by run.sh) on a start with tens of thousands of system
// calls after its pool, a traced one costing 2.08 ms (20000 in 41638 ms, Densha de GO 175): traced to the end it takes
// past 41.6 s, where the console closes a game that hasn't started. (Densha's own calls were its crash handler's, which
// go on for as long as it is traced: test_entry_handler.c.)
#include <stdint.h>
#include <stdio.h>
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
#include "entry_wait_src.inc"

/* the start: calls before the expand, the expand, then `pool_calls` more before the entry point */
static double start_ms(int (*keep)(unsigned, uint64_t), uint64_t pool, unsigned pool_calls) {
  const double traced = 41638.0 / 20000, untraced = 0.002;
  double ms = 0;
  unsigned n = 0;
  int tracing = 1;
  for (unsigned i = 0; i < 20; i++) { /* up to the question */
    ms += tracing ? traced : untraced;
    if (tracing && !keep(++n, 0)) tracing = 0;
  }
  ms += tracing ? traced : untraced; /* the expand */
  if (tracing && !keep(++n, pool)) tracing = 0;
  for (unsigned i = 0; i < pool_calls; i++) {
    ms += tracing ? traced : untraced;
    if (tracing && !keep(++n, 0)) tracing = 0;
  }
  return ms;
}
/* the rule before: a pool only lengthened the wait */
static int old_keep(unsigned syscalls, uint64_t pool_len) { (void)pool_len; return syscalls < 20000; }

int main(void) {
  const uint64_t densha = 0x145ff0000ull; /* its pool expand's length */
  const unsigned pages = 83440; /* 5215 MB in 64 KB pages, assumed: the logs only say more than 20000 */
  double before = start_ms(old_keep, densha, pages), now = start_ms(entry_keep_tracing, densha, pages);
  printf("Densha de GO's start to its entry point: %.0f ms before, %.0f ms now\n", before, now);
  EXPECT("before: past 41.6 s, where the game ended (175)", before > 41000);
  EXPECT("now: its pool set up untraced, the entry point in well under a second", now < 1000);
  EXPECT("a big pool stops the tracing", !entry_keep_tracing(22, densha));
  EXPECT("a small pool keeps it (its questions still narrowed)", entry_keep_tracing(22, 256ull << 20));
  EXPECT("no pool: traced up to 20000 calls as before", entry_keep_tracing(19999, 0) && !entry_keep_tracing(20000, 0));
  printf("%s: test_entry_wait\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
