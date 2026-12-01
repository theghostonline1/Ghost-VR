// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's check of Hmd2's buffers before the gen1 rewrite (ps4/agent/gen1.c buffer_valid, extracted by run.sh).
// Blood & Truth 479: `gen1: Hmd2 buffer: a type 0 header 0x00000000 at dword 6 of 214 (left as it is)`, then
// GPU_FAULT_BAD_COMMAND_ASYNC: the rewrite stopped there and the buffer went to the GPU half converted. A buffer
// shaped like Hmd2's (packets 79 46 76 ... as Deraciné's 214-dword dump lists them) passes; the same with dword 6
// zeroed, a packet that runs past the end, or a type 1 header doesn't, and the break's dword is named.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
typedef unsigned int u32;
typedef unsigned long long u64;
#include "convert_valid.inc"
/* gen1_dump (491: a timed-out pass says the last buffer in full), with the agent's log into a buffer */
static char logged[16384];
static int log_lines;
#define agent_snprintf snprintf
#define LOG(...) do { size_t used_ = strlen(logged); snprintf(logged + used_, sizeof logged - used_, __VA_ARGS__); \
  strncat(logged, "\n", sizeof logged - strlen(logged) - 1); log_lines++; } while (0)
#include "gen1_dump.inc"

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

static u32 pkt(u32 op, u32 body) { return 0xc0000000u | ((body - 1) << 16) | (op << 8); }

int main(void) {
  u32 cb[214];
  u32 n = 0;
  /* WRITE_DATA (0x37, 4 body dwords), ACQUIRE_MEM (0x58 gfx10: 7), SET_SH_REG (0x76: 3) x many, DISPATCH (0x15: 4), RELEASE_MEM (0x49: 7), fillers */
  cb[n++] = pkt(0x79, 3); cb[n++] = 0x340; cb[n++] = 0; cb[n++] = 0;
  cb[n++] = pkt(0x46, 1); cb[n++] = 0;
  while (n + 4 <= 190) { cb[n++] = pkt(0x76, 3); cb[n++] = 0x240; cb[n++] = 0; cb[n++] = 0; }
  cb[n++] = pkt(0x15, 4); cb[n++] = 1; cb[n++] = 1; cb[n++] = 1; cb[n++] = 0;
  cb[n++] = pkt(0x49, 7); for (int k = 0; k < 7; k++) cb[n++] = 0;
  while (n < 214) cb[n++] = 0x80000000u;
  u32 bad = 99;
  EXPECT("a buffer shaped like Hmd2's passes", buffer_valid(cb, 214, &bad));
  u32 broken[214];
  memcpy(broken, cb, sizeof cb);
  broken[6] = 0; /* 479's buffer: a zero at dword 6 (counted from 0, as the log does), where the 0x76 header is */
  EXPECT("479: a zero header at dword 6 breaks it there", !buffer_valid(broken, 214, &bad) && bad == 6);
  memcpy(broken, cb, sizeof cb);
  broken[0] = pkt(0x79, 400);
  EXPECT("a packet running past the end breaks it", !buffer_valid(broken, 214, &bad) && bad == 0);
  memcpy(broken, cb, sizeof cb);
  broken[4] = 0x40000000u; /* the 0x46 packet's header */
  EXPECT("a type 1 header breaks it", !buffer_valid(broken, 214, &bad) && bad == 4);
  logged[0] = 0, log_lines = 0;
  gen1_dump("Hmd2's last buffer", 0x20be40000ull, cb, 214);
  char last[128];
  snprintf(last, sizeof last, "gen1:   +0d0 %08x %08x %08x %08x %08x %08x\n", cb[208], cb[209], cb[210], cb[211], cb[212], cb[213]);
  EXPECT("491: a timed-out pass says all 214 dwords, 8 a row, the last row short",
         log_lines == 1 + 27 && strstr(logged, "gen1: Hmd2's last buffer at 0x20be40000, 214 dwords:\n") == logged &&
         strstr(logged, last) && strlen(strstr(logged, last)) == strlen(last));
  printf("%s: Hmd2 buffer check %d failures\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
}
