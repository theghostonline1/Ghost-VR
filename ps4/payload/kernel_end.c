/* What the kernel said about a game's end, for agent.log.
 *
 * TGOVR only sees a game go ("game gone"), and a crash, an exit() and the player closing it read the
 * same there: Blood & Truth #131/#132, Racket Fury #145, Rush VR #151 and PS VR Worlds #108/#116 all
 * ended with no exit/abort line and no kernel.txt. gv-tool keeps crash blocks from the kernel's message
 * buffer when the app next runs, but the buffer is 128 KB and fills in minutes, so a report sent later
 * often has none. TGOVR reads the buffer the moment the game is gone instead and logs what it says
 * about that pid. Formats from a real crash (tests/ps4/samples/klog-crash-241.txt):
 *   # process pid=241, eboot.bin calls exit() exit_value=0.
 *   # A user thread receives a fatal signal / # signal: 12 (SIGSYS) / # proc ID: 241 / registers ...
 *   mDBG: Sending signal(pid: 241, tid: 102368, signo: 0xc)
 *   [Syscore App] App Crash : PID=0xf1, reason=0xc
 *   [SceLncService] AppCrash: pid={0x000000f1} appId={0x0000e018} ...
 *   [CRS][coredump_seq] prepare() pid=0x000000f1, appId=..., path=devlog/system/sce_coredumps.0/<TITLE>_<time>/...
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/sysctl.h>

#include "kernel_end.h"

void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define BLOCK_SPAN 800 /* lines from a block's start to its end, as gv-tool's CRASH_SPAN */
#define BLOCK_PID 16   /* "# proc ID:" comes within this many lines of the block's first line */

static const char *trimmed(const char *l) {
  while (*l == ' ' || *l == '\t')
    l++;
  return l;
}

/* The pid a fatal-signal block starting at line i is about, or -1. */
static long block_pid(char **lines, size_t n, size_t i) {
  for (size_t j = i + 1; j < n && j <= i + BLOCK_PID; j++) {
    const char *at = strstr(lines[j], "# proc ID: ");
    if (at)
      return strtol(at + 11, NULL, 10);
  }
  return -1;
}

int kernel_end_lines(char *text, size_t size, long pid, const char *title, int max,
                     void (*emit)(const char *line, void *ctx), void *ctx) {
  size_t count = 1;
  for (size_t i = 0; i < size; i++)
    if (text[i] == '\n' || !text[i])
      count++;
  char **lines = malloc(count * sizeof *lines);
  if (!lines)
    return 0;
  size_t n = 0;
  lines[n++] = text;
  for (size_t i = 0; i < size; i++) {
    if (text[i] == '\r')
      text[i] = ' ';
    if (text[i] == '\n' || !text[i]) {
      text[i] = 0;
      if (i + 1 <= size)
        lines[n++] = text + i + 1;
    }
  }
  if (size && n && lines[n - 1] == text + size)
    n--; /* nothing after the last newline */

  char exit_key[48], sys_key[32], signal_key[48], crash_key[40], lnc_key[48], dump_key[40];
  snprintf(exit_key, sizeof exit_key, "# process pid=%ld,", pid);
  snprintf(sys_key, sizeof sys_key, "pid=%ld ", pid);
  snprintf(signal_key, sizeof signal_key, "Sending signal(pid: %ld,", pid);
  snprintf(crash_key, sizeof crash_key, "App Crash : PID=0x%lx,", pid);
  snprintf(lnc_key, sizeof lnc_key, "AppCrash: pid={0x%08lx}", pid);
  snprintf(dump_key, sizeof dump_key, "prepare() pid=0x%08lx,", pid);

  int said = 0;
  size_t block_end = 0; /* lines before this belong to the game's fatal-signal block */
  for (size_t i = 0; i < n && said < max; i++) {
    const char *l = lines[i];
    if (strstr(l, "# A user thread receives a fatal signal")) {
      if (block_pid(lines, n, i) == pid) {
        block_end = i + BLOCK_SPAN;
        emit(trimmed(l), ctx);
        said++;
        continue;
      }
      block_end = 0; /* another process's block starts: ours, if any, has ended */
    }
    int ours = strstr(l, exit_key) || (strstr(l, "directly issued a syscall") && strstr(l, sys_key)) ||
               strstr(l, signal_key) || strstr(l, crash_key) || strstr(l, lnc_key) || strstr(l, dump_key) ||
               (title && title[0] && strstr(l, "Kill App") && strstr(l, title));
    if (!ours && i < block_end) {
      const char *t = trimmed(l);
      /* the block's own lines; each library's fingerprint says nothing a report needs */
      ours = t[0] == '#' && strncmp(t, "#  fingerprint:", 15) != 0 && strcmp(t, "#") != 0 &&
             strncmp(t, "# process pid=", 14) != 0;
    }
    if (ours) {
      emit(trimmed(l), ctx);
      said++;
    }
  }
  free(lines);
  return said;
}

/* SISR: the extra 512 MB segment the kernel sets up for a PS4 game as it launches. TGOVR's reserve lives
 * at its top, its start computed as 0x4000000000 + the game's size. WipEout 236 (8.40) and EVEREST 266
 * (13.20) got 0x80020023 there with nothing in use, and the game paid for the reserve out of its own
 * memory (WipEout: its 200 MB heap block then failed with 8 MB left). The kernel prints where the segment
 * starts (`SISR DMEM starts from 0x4164000000 cnt 1`, after `new pid=0x41f`), so it is read, not computed. */
int kernel_sisr_lines(char *text, size_t size, long pid, unsigned long long *base, int max,
                      void (*emit)(const char *line, void *ctx), void *ctx) {
  *base = 0;
  size_t count = 1;
  for (size_t i = 0; i < size; i++)
    if (text[i] == '\n' || !text[i])
      count++;
  char **lines = malloc(count * sizeof *lines);
  if (!lines)
    return 0;
  size_t n = 0;
  lines[n++] = text;
  for (size_t i = 0; i < size; i++) {
    if (text[i] == '\r')
      text[i] = ' ';
    if (text[i] == '\n' || !text[i]) {
      text[i] = 0;
      if (i + 1 <= size)
        lines[n++] = text + i + 1;
    }
  }
  if (size && n && lines[n - 1] == text + size)
    n--;
  char key[40];
  snprintf(key, sizeof key, "new pid=0x%lx", pid);
  size_t klen = strlen(key), launch = n;
  for (size_t i = n; i-- > 0;) {
    const char *at = strstr(lines[i], key);
    if (at && !strchr("0123456789abcdefABCDEF", at[klen] ? at[klen] : 'g')) {
      launch = i;
      break;
    }
  }
  if (launch == n) {
    free(lines);
    return 0;
  }
  /* the launch's own lines: from a little before it ("enable SISR memory" comes first) to the next launch */
  size_t from = launch > 150 ? launch - 150 : 0, to = n;
  for (size_t i = launch + 1; i < n; i++)
    if (strstr(lines[i], "new pid=0x")) {
      to = i;
      break;
    }
  int said = 0;
  for (size_t i = from; i < to; i++) {
    const char *l = lines[i];
    if (!strstr(l, "SISR") && !strstr(l, "DMEM size"))
      continue;
    const char *at = strstr(l, "SISR DMEM starts from 0x");
    if (at && i > launch)
      *base = strtoull(at + 22, NULL, 16);
    if (said < max) {
      emit(trimmed(l), ctx);
      said++;
    }
  }
  free(lines);
  return 1;
}

static void say_line(const char *line, void *ctx) {
  say("kernel: %.480s", line);
  /* a crash, not an exit or a Kill App (core/unity_learn.h reads this) */
  if (ctx && (strstr(line, "# A user thread receives a fatal signal") || strstr(line, "App Crash :") ||
              strstr(line, "AppCrash:")))
    *(int *)ctx = 1;
}

int kernel_end_say(long pid, const char *title) { return kernel_end_say_crash(pid, title, NULL); }

int kernel_end_say_crash(long pid, const char *title, int *crashed) {
  if (crashed)
    *crashed = 0;
  size_t length = 0;
  if (sysctlbyname("kern.msgbuf", NULL, &length, NULL, 0) != 0 || !length) {
    say("kernel: the kernel log can't be read here");
    return -1;
  }
  char *text = malloc(length + 1);
  if (!text)
    return -1;
  if (sysctlbyname("kern.msgbuf", text, &length, NULL, 0) != 0) {
    free(text);
    say("kernel: the kernel log can't be read here");
    return -1;
  }
  text[length] = 0;
  int said = kernel_end_lines(text, length, pid, title, 300, say_line, crashed);
  free(text);
  if (!said)
    say("kernel: nothing about pid %ld in the kernel log (no crash block, no exit() call, no App Crash)", pid);
  return said;
}

int kernel_sisr_say(long pid, unsigned long long *base) {
  *base = 0;
  size_t length = 0;
  if (sysctlbyname("kern.msgbuf", NULL, &length, NULL, 0) != 0 || !length)
    return -1;
  char *text = malloc(length + 1);
  if (!text)
    return -1;
  if (sysctlbyname("kern.msgbuf", text, &length, NULL, 0) != 0) {
    free(text);
    return -1;
  }
  text[length] = 0;
  int found = kernel_sisr_lines(text, length, pid, base, 8, say_line, NULL);
  free(text);
  if (!found)
    say("kernel: the game's launch (new pid=0x%lx) is no longer in the kernel log: SISR segment not read", pid);
  else if (!*base)
    say("kernel: no 'SISR DMEM starts from' line after the game's launch (pid 0x%lx)", pid);
  return found;
}
