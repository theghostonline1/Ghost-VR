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
