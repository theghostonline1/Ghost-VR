/* TGOVR's read of the kernel log when a game goes (ps4/payload/kernel_end.c), on a real crash block
 * (samples/klog-crash-241.txt: a title that called exit() and took SIGSYS on the way out, 11-03) with
 * another process's exit and crash block around it: only pid 241's lines come out, fingerprints don't,
 * and a pid the log never names gives nothing.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kernel_end.h"

void say(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  va_end(ap);
}

static int failures;
#define CHECK(c)                                                                                   \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                           \
      failures++;                                                                                  \
    }                                                                                              \
  } while (0)

static char got[512][256];
static int ngot;
static void collect(const char *line, void *ctx) {
  (void)ctx;
  if (ngot < 512)
    snprintf(got[ngot++], sizeof got[0], "%s", line);
}
static int has(const char *part) {
  for (int i = 0; i < ngot; i++)
    if (strstr(got[i], part))
      return 1;
  return 0;
}

static const char *OTHER =
    "# process pid=300, payload.elf calls exit() exit_value=1.\n"
    "#\n"
    "# A user thread receives a fatal signal\n"
    "#\n"
    "# signal: 11 (SIGSEGV)\n"
    "# thread ID: 100001\n"
    "# proc ID: 300\n"
    "# rip: 00000000deadbeef  eflags: 00000246\n"
    "<118>[Syscore App] App Crash : PID=0x12c, reason=0xb\n";

int main(void) {
  FILE *f = fopen("tests/ps4/samples/klog-crash-241.txt", "rb");
  if (!f) {
    printf("FAILED kernel_end (no sample)\n");
    return 1;
  }
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  fseek(f, 0, SEEK_SET);
  size_t other = strlen(OTHER);
  char *text = malloc((size_t)len + 2 * other + 1);
  memcpy(text, OTHER, other);
  size_t size = other + fread(text + other, 1, (size_t)len, f);
  fclose(f);
  memcpy(text + size, OTHER, other); /* another process's lines after it too */
  size += other;
  text[size] = 0;
  char *copy = malloc(size + 1);
  memcpy(copy, text, size + 1);

  int n = kernel_end_lines(text, size, 241, "PPSA99196", 300, collect, NULL);
  CHECK(n == ngot && n > 20);
  CHECK(strstr(got[0], "# process pid=241, eboot.bin calls exit() exit_value=0."));
  CHECK(has("# A user thread receives a fatal signal"));
  CHECK(has("# signal: 12 (SIGSYS)"));
  CHECK(has("# proc ID: 241"));
  CHECK(has("# rip: 00000008000003ac"));
  CHECK(has("# /app0/eboot.bin"));
  CHECK(has("#  xotext: 0000000100400000:000000010041c000"));
  CHECK(has("Sending signal(pid: 241, tid: 102368, signo: 0xc)"));
  CHECK(has("App Crash : PID=0xf1, reason=0xc"));
  CHECK(has("AppCrash: pid={0x000000f1}"));
  CHECK(has("sce_coredumps.0/PPSA99196_1793691503"));
  CHECK(!has("fingerprint"));
  CHECK(!has("pid=300"));
  CHECK(!has("PID=0x12c"));
  CHECK(!has("deadbeef"));
  CHECK(!has("SIGSEGV"));
  CHECK(!has("copyin:")); /* the noise between the block's lines */
  for (int i = 0; i < ngot; i++)
    CHECK(strcmp(got[i], "#") != 0);

  /* the cap holds, and the first lines are the same ones */
  ngot = 0;
  memcpy(text, copy, size + 1);
  CHECK(kernel_end_lines(text, size, 241, NULL, 5, collect, NULL) == 5 && ngot == 5);
  CHECK(strstr(got[0], "calls exit() exit_value=0."));

  /* the other process alone */
  ngot = 0;
  memcpy(text, copy, size + 1);
  CHECK(kernel_end_lines(text, size, 300, NULL, 300, collect, NULL) == ngot);
  CHECK(has("exit_value=1.") && has("# signal: 11 (SIGSEGV)") && has("PID=0x12c"));
  CHECK(!has("SIGSYS") && !has("pid: 241"));

  /* a pid the log never names */
  ngot = 0;
  memcpy(text, copy, size + 1);
  CHECK(kernel_end_lines(text, size, 999, "CUSA00001", 300, collect, NULL) == 0 && ngot == 0);

  /* an empty log, and one without a final newline */
  char empty[1] = "";
  CHECK(kernel_end_lines(empty, 0, 241, NULL, 300, collect, NULL) == 0);
  char one[] = "# process pid=7, eboot.bin calls exit() exit_value=3.";
  ngot = 0;
  CHECK(kernel_end_lines(one, strlen(one), 7, NULL, 300, collect, NULL) == 1 && has("exit_value=3."));

  /* SISR: the segment's start as the kernel said it at the game's launch (lines as Astro Bot's launch on
   * our console printed them, run43.log.klog 10-17), another launch's lines after it left out, and a
   * launch that said none */
  {
    char sisr[] =
        "[KERNEL] INFO: unlinked SISR shared memory: 0\n"
        "[KERNEL] INFO: enable SISR memory\n"
        "<118>[Syscore App] processSpawn(pid, 0x6018, 0x160186f0, appParam, processParam, 1, 1, 1, param, debug, 0)\n"
        "<118>[Syscore App] new pid=0x41f[Syscore App] attributeExe= 0\n"
        "[KERNEL] INFO: DMEM size is increased to 0x170000000 for SISR DMEM\n"
        "<118>[AppMgr Trace]: New Process, pid=0x41f, created.\n"
        "[KERNEL] INFO: SISR shared memory was allocated\n"
        "[KERNEL] INFO: SISR DMEM starts from 0x4164000000 cnt 1\n"
        "<118>[Syscore App] new pid=0x41f0[Syscore App] attributeExe= 0\n"
        "[KERNEL] INFO: SISR DMEM starts from 0x4199000000 cnt 1\n"
        "<118>[Syscore App] new pid=0x420[Syscore App] attributeExe= 0\n"
        "<118>[AppMgr Trace]: New Process, pid=0x420, created.\n";
    char again[sizeof sisr];
    memcpy(again, sisr, sizeof sisr);
    unsigned long long base = 1;
    ngot = 0;
    CHECK(kernel_sisr_lines(sisr, strlen(sisr), 0x41f, &base, 8, collect, NULL) == 1);
    CHECK(base == 0x4164000000ull);
    CHECK(has("enable SISR memory") && has("DMEM size is increased to 0x170000000") && has("starts from 0x4164000000"));
    CHECK(!has("0x4199000000")); /* pid 0x41f0's launch, not 0x41f's */
    base = 1;
    ngot = 0;
    memcpy(sisr, again, sizeof sisr);
    CHECK(kernel_sisr_lines(sisr, strlen(sisr), 0x420, &base, 8, collect, NULL) == 1 && base == 0);
    memcpy(sisr, again, sizeof sisr);
    CHECK(kernel_sisr_lines(sisr, strlen(sisr), 0x999, &base, 8, collect, NULL) == 0 && base == 0);
  }

  free(text);
  free(copy);
  printf("%s kernel_end\n", failures ? "FAILED" : "ok");
  return failures != 0;
}
