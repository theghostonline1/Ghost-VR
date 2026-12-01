/* How a PC game's tile ended, kept while the kernel still remembers it (tile_ends.c).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <time.h>

/* A running tile: a FAKE title's eboot.bin (the prospero-win shell a PC game runs in). */
typedef struct {
  long pid;
  char title[10];
  time_t since;
} TileSeen;

enum { TILE_WATCH_MAX = 8 };
typedef struct {
  TileSeen live[TILE_WATCH_MAX];
  int count;
} TileWatch;

/* One listing of the tiles running now (`now`, n of them): new ones are tracked, and each tracked tile no
 * longer in the listing is handed back in `gone` (at most max_gone) and forgotten. Returns how many went. */
int tile_watch_step(TileWatch *w, const TileSeen *now, int n, TileSeen *gone, int max_gone);

/* The block a report reads for one ended tile: a header with the pid, title and `when`, a verdict line, then
 * the kernel's own lines about that pid (kernel_end_lines on `text`, which is split in place). The verdict:
 *   ended: crashed (<reason>)          a fatal-signal block or SysCore's App Crash line
 *   ended: exit() exit_value=<n>       the shell left by itself
 *   ended: closed by the system        a Kill App line naming the title, nothing else
 *   ended: not in the kernel log       the buffer had rolled over, or the end said nothing
 * Returns the length written to out (always terminated). */
size_t tile_end_block(char *text, size_t size, long pid, const char *title, const char *when, char *out,
                      size_t out_size);

/* Appends block to the file at path, keeping at most `keep` bytes: older blocks (each starts "== ") go
 * first. Returns 0, or -1 when the file can't be written. */
int tile_end_append(const char *path, const char *block, size_t keep);
