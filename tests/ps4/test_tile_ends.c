/* How a PC game's tile ended (ps4/payload/tile_ends.c): the watch hands back a tile once it leaves the
 * listing, the verdict line reads crash / exit / closed / unknown from the kernel's own lines (the real
 * crash block in samples/klog-crash-241.txt, SysCore's Kill App line as 469's log has it), and the ends
 * file keeps whole blocks within its size.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tile_ends.h"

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

static char *slurp(const char *path, size_t *size) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *t = malloc((size_t)n + 1);
  *size = fread(t, 1, (size_t)n, f);
  t[*size] = 0;
  fclose(f);
  return t;
}

static TileSeen tile(long pid, const char *title) {
  TileSeen t = {pid, "", 0};
  snprintf(t.title, sizeof t.title, "%s", title);
  return t;
}

int main(int argc, char **argv) {
  const char *samples = argc > 1 ? argv[1] : "tests/ps4/samples";
  /* the watch */
  TileWatch w = {0};
  TileSeen gone[8];
  TileSeen a[2] = {tile(300, "FAKE79001"), tile(301, "FAKE79002")};
  CHECK(tile_watch_step(&w, a, 2, gone, 8) == 0 && w.count == 2);
  CHECK(tile_watch_step(&w, a, 2, gone, 8) == 0);
  CHECK(tile_watch_step(&w, a + 1, 1, gone, 8) == 1 && gone[0].pid == 300 && !strcmp(gone[0].title, "FAKE79001"));
  TileSeen b[1] = {tile(301, "FAKE79003")}; /* same pid, another title: the old one went */
  CHECK(tile_watch_step(&w, b, 1, gone, 8) == 1 && !strcmp(gone[0].title, "FAKE79002") && w.count == 1);
  CHECK(tile_watch_step(&w, NULL, 0, gone, 8) == 1 && w.count == 0);

  /* a crash: the real block of pid 241 (exit() on the way out, then SIGSYS and App Crash reason 0xc) */
  char path[512], out[16384];
  size_t size = 0;
  snprintf(path, sizeof path, "%s/klog-crash-241.txt", samples);
  char *text = slurp(path, &size);
  CHECK(text != NULL);
  if (text) {
    tile_end_block(text, size, 241, "FAKE79001", "2026-11-30T20:00:00Z", out, sizeof out);
    CHECK(strstr(out, "== FAKE79001 pid 241 ended 2026-11-30T20:00:00Z\nended: crashed (signal 12 (SIGSYS), reason=0xc)\n") == out);
    CHECK(strstr(out, "kernel: # signal: 12 (SIGSYS)") != NULL);
    CHECK(strstr(out, "fingerprint") == NULL);
    free(text);
  }
  /* closed by the player: only SysCore's Kill App line names the title */
  char killed[] = "[Syscore App] Kill App : 0x4018 FAKE79005\nother line\n";
  tile_end_block(killed, strlen(killed), 77, "FAKE79005", "t", out, sizeof out);
  CHECK(strstr(out, "ended: closed by the system (Kill App, no crash)\n") != NULL);
  CHECK(strstr(out, "kernel: [Syscore App] Kill App : 0x4018 FAKE79005") != NULL);
  /* an exit with no crash */
  char exited[] = "# process pid=88, eboot.bin calls exit() exit_value=3.\n";
  tile_end_block(exited, strlen(exited), 88, "FAKE79006", "t", out, sizeof out);
  CHECK(strstr(out, "ended: exit() exit_value=3\n") != NULL);
  /* the buffer rolled over */
  char nothing[] = "unrelated\n";
  tile_end_block(nothing, strlen(nothing), 99, "FAKE79007", "t", out, sizeof out);
  CHECK(strstr(out, "ended: not in the kernel log (0 lines about it)\n") != NULL);
  /* a tiny output buffer is cut, never overrun */
  char small[24];
  char exited2[] = "# process pid=88, eboot.bin calls exit() exit_value=3.\n";
  size_t n = tile_end_block(exited2, strlen(exited2), 88, "FAKE79006", "t", small, sizeof small);
  CHECK(n == strlen(small) && n < sizeof small);

  /* the ends file keeps whole blocks */
  char file[] = "/tmp/test_tile_ends_XXXXXX";
  int fd = mkstemp(file);
  CHECK(fd >= 0);
  close(fd);
  unlink(file);
  char block[80];
  for (int i = 0; i < 10; i++) {
    snprintf(block, sizeof block, "== FAKE79001 pid %d ended t\nended: closed by the system\n", 1000 + i);
    CHECK(tile_end_append(file, block, 200) == 0);
  }
  char *kept = slurp(file, &size);
  CHECK(kept && size <= 200 && !strncmp(kept, "== ", 3) && strstr(kept, "pid 1009") && !strstr(kept, "pid 1000"));
  free(kept);
  unlink(file);
  printf("test_tile_ends: %s\n", failures ? "FAILED" : "all passed");
  return failures != 0;
}
