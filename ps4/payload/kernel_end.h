/* What the kernel said about a game's end (kernel_end.c).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* The kernel log's lines about process `pid`, oldest first, each handed to `emit`: its exit() line,
 * a raw-syscall line, its fatal-signal block ("#" lines, library fingerprints left out), the signal
 * sent to it, SysCore's App Crash / AppCrash lines, the core dump's prepare line (the dump's path names
 * the title) and Kill App lines naming `title` (may be NULL). At most `max` lines; returns how many.
 * `text` is split into lines in place. */
int kernel_end_lines(char *text, size_t size, long pid, const char *title, int max,
                     void (*emit)(const char *line, void *ctx), void *ctx);

/* On the console: kern.msgbuf (the 128 KB buffer klog serves) read and kernel_end_lines'd into
 * say("kernel: ..."), or one line saying it holds nothing about the pid. Returns the count, -1 when
 * the buffer can't be read. */
int kernel_end_say(long pid, const char *title);
/* The same; *crashed = 1 when a line says the game crashed (a fatal-signal block, App Crash), not an exit. */
int kernel_end_say_crash(long pid, const char *title, int *crashed);

/* The kernel log's lines about the SISR segment set up as process `pid` launched (from shortly before its
 * `new pid=0x<pid>` line to the next launch), at most `max` handed to `emit`; *base = the offset in its
 * `SISR DMEM starts from 0x...` line after the launch, else 0. Returns 1 when the launch is in the log. */
int kernel_sisr_lines(char *text, size_t size, long pid, unsigned long long *base, int max,
                      void (*emit)(const char *line, void *ctx), void *ctx);

/* On the console: the same from kern.msgbuf, into say("kernel: ..."). 1 found, 0 not in the log, -1 unreadable. */
int kernel_sisr_say(long pid, unsigned long long *base);

/* The kernel log's text as it is now (a 0 after it), or NULL when it can't be read. The caller frees it. */
char *kernel_log(size_t *length);
