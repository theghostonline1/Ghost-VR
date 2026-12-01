/* How a PC game's tile ended.
 *
 * 21 of 23 PC reports in round 435 had a session log that stops mid-run and none had a kernel.txt: a tile
 * the player closes from the system menu is killed with no chance to write an end line, and gv-tool keeps
 * only crash blocks, only when the app next starts, from a 128 KB buffer that rolls over in minutes. TGOVR's
 * payload stays resident, so while no PS4 game runs it lists the FAKE titles' processes once a second and,
 * when one goes, writes what the kernel said about that pid to /data/ghostvr/ends/<TITLE>.txt, which the
 * app sends with a report (reports.js).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kernel_end.h"
#include "tile_ends.h"

int tile_watch_step(TileWatch *w, const TileSeen *now, int n, TileSeen *gone, int max_gone) {
  int went = 0;
  for (int i = 0; i < w->count;) {
    int still = 0;
    for (int j = 0; j < n && !still; j++)
      still = now[j].pid == w->live[i].pid && !strcmp(now[j].title, w->live[i].title);
    if (still) {
      i++;
      continue;
    }
    if (went < max_gone)
      gone[went++] = w->live[i];
    w->live[i] = w->live[--w->count];
  }
  for (int j = 0; j < n; j++) {
    int known = 0;
    for (int i = 0; i < w->count && !known; i++)
      known = w->live[i].pid == now[j].pid && !strcmp(w->live[i].title, now[j].title);
    if (!known && w->count < TILE_WATCH_MAX)
      w->live[w->count++] = now[j];
  }
  return went;
}

typedef struct {
  char *out;
  size_t size, used;
  int crashed, exited, killed;
  char reason[48], cause[96], exit_value[32];
} Block;

static void put(Block *b, const char *s) {
  size_t n = strlen(s);
  if (b->used + n + 1 >= b->size)
    n = b->size > b->used + 1 ? b->size - b->used - 1 : 0;
  memcpy(b->out + b->used, s, n);
  b->used += n;
  b->out[b->used] = 0;
}

static void collect(const char *line, void *ctx) {
  Block *b = ctx;
  const char *at;
  if (strstr(line, "# A user thread receives a fatal signal"))
    b->crashed = 1;
  if ((at = strstr(line, "App Crash : ")) && (at = strstr(at, "reason="))) {
    b->crashed = 1;
    snprintf(b->reason, sizeof b->reason, "reason=%.30s", at + 7);
  }
  /* the block names either a Sony exception (0xa0d0c006 GPU_FAULT_BAD_COMMAND_ASYNC...) or a signal */
  if (!b->cause[0] && (at = strstr(line, "# exception: ")))
    snprintf(b->cause, sizeof b->cause, "%.80s", at + 13);
  if (!b->cause[0] && (at = strstr(line, "# signal: ")))
    snprintf(b->cause, sizeof b->cause, "signal %.40s", at + 10);
  if ((at = strstr(line, "exit_value="))) {
    b->exited = 1;
    snprintf(b->exit_value, sizeof b->exit_value, "%.20s", at + 11);
    char *dot = strchr(b->exit_value, '.');
    if (dot && dot[1] == 0)
      *dot = 0;
  }
  if (strstr(line, "Kill App"))
    b->killed = 1;
  put(b, "kernel: ");
  put(b, line);
  put(b, "\n");
}

size_t tile_end_block(char *text, size_t size, long pid, const char *title, const char *when, char *out,
                      size_t out_size) {
  if (!out_size)
    return 0;
  out[0] = 0;
  /* the kernel's lines go to a scratch block first: the verdict comes before them */
  size_t scratch_size = out_size;
  char *scratch = malloc(scratch_size);
  Block lines = {scratch, scratch_size, 0, 0, 0, 0, "", "", ""};
  if (scratch)
    scratch[0] = 0;
  int said = text && scratch ? kernel_end_lines(text, size, pid, title, 300, collect, &lines) : 0;
  Block b = {out, out_size, 0, 0, 0, 0, "", "", ""};
  char head[160];
  snprintf(head, sizeof head, "== %s pid %ld ended %s\n", title, pid, when);
  put(&b, head);
  if (lines.crashed)
    snprintf(head, sizeof head, "ended: crashed (%s%s%s)\n", lines.cause[0] ? lines.cause : "",
             lines.cause[0] && lines.reason[0] ? ", " : "", lines.reason[0] || lines.cause[0] ? lines.reason : "no reason given");
  else if (lines.exited)
    snprintf(head, sizeof head, "ended: exit() exit_value=%s\n", lines.exit_value);
  else if (lines.killed)
    snprintf(head, sizeof head, "ended: closed by the system (Kill App, no crash)\n");
  else
    snprintf(head, sizeof head, "ended: not in the kernel log (%d lines about it)\n", said);
  put(&b, head);
  if (scratch)
    put(&b, scratch);
  free(scratch);
  return b.used;
}

int tile_end_append(const char *path, const char *block, size_t keep) {
  char *old = NULL;
  size_t old_len = 0;
  FILE *f = fopen(path, "rb");
  if (f) {
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len > 0 && (old = malloc((size_t)len + 1))) {
      old_len = fread(old, 1, (size_t)len, f);
      old[old_len] = 0;
    }
    fclose(f);
  }
  size_t add = strlen(block);
  /* older blocks go first, whole, until what's left and the new block fit */
  size_t from = 0;
  while (old && old_len - from + add > keep) {
    const char *next = strstr(old + from + 1, "\n== ");
    if (!next) {
      from = old_len;
      break;
    }
    from = (size_t)(next - old) + 1;
  }
  char tmp[512];
  snprintf(tmp, sizeof tmp, "%s.part", path);
  f = fopen(tmp, "wb");
  if (!f) {
    free(old);
    return -1;
  }
  if (old && from < old_len)
    fwrite(old + from, 1, old_len - from, f);
  fwrite(block, 1, add > keep ? keep : add, f);
  free(old);
  if (fclose(f) != 0 || rename(tmp, path) != 0) {
    remove(tmp);
    return -1;
  }
  return 0;
}
