/* How a PC game's tile ended (ps4/payload/tile_ends.c): the watch hands back a tile once it leaves the
 * listing, the verdict line reads crash / exit / closed / unknown from the kernel's own lines (the real
 * crash block in samples/klog-crash-241.txt, SysCore's Kill App line as 469's log has it), and the ends
 * file keeps whole blocks within its size. The guard's mark of a tile's settings is settled by that verdict
 * (tile_trial_settle), replayed with 723's three runs through PS5XR's own guard (core/vrset_file.h).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tile_ends.h"

static char heard[4000];
static void hear(const char *f, ...) {
  va_list a;
  va_start(a, f);
  const size_t n = strlen(heard);
  vsnprintf(heard + n, sizeof heard - n, f, a);
  va_end(a);
  strncat(heard, "\n", sizeof heard - strlen(heard) - 1);
}
#define VRF_SAY(...) hear(__VA_ARGS__)
#include "vrset_file.h"

/* the payload before tile_trial_settle left the mark alone: a build of the old tile_ends.c links this one */
__attribute__((weak)) int tile_trial_settle(const char *dir, const char *block, char *said, size_t said_size) {
  (void)dir, (void)block;
  if (said_size)
    said[0] = 0;
  return 0;
}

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

static char trial_dir[64];
static char mark(void) { /* vr-trial.txt's letter, '-' when there is none */
  char path[128], text[32] = "";
  snprintf(path, sizeof path, "%s/vr-trial.txt", trial_dir);
  FILE *f = fopen(path, "rb");
  size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0;
  if (f)
    fclose(f);
  return n >= 10 ? text[9] : '-';
}
static void put_mark(const char *text) {
  char path[128];
  snprintf(path, sizeof path, "%s/vr-trial.txt", trial_dir);
  FILE *f = fopen(path, "wb");
  fputs(text, f);
  fclose(f);
}
/* one PS5XR start in the tile: its settings once the guard has looked (vrf_open), then on (set_start's vrf_on) */
static int start(vrset_file *f) {
  heard[0] = 0;
  vrf_open(f, trial_dir, VRSET_PC, NULL);
  vrf_on(f);
  return !f->left_off && f->v[VRSET_TRIGGERS] == 3 && f->v[VRSET_FRAMES] == 2;
}
/* the tile goes as the kernel tells it (the payload's tick): its block, then the mark settled by it */
static int gone_as(char *kernel, long pid, char *said) {
  char out[16384], *copy = strdup(kernel); /* split in place: each end reads it afresh */
  tile_end_block(copy, strlen(copy), pid, pid == 241 ? "FAKE79001" : "FAKE79035", "t", out, sizeof out);
  free(copy);
  return tile_trial_settle(trial_dir, out, said, 200);
}

static void trial_tests(const char *samples) {
  char said[200], path[128];
  vrset_file f;
  snprintf(trial_dir, sizeof trial_dir, "/tmp/test_tile_trial_XXXXXX");
  CHECK(mkdtemp(trial_dir) != NULL);
  snprintf(path, sizeof path, "%s/vr.ini", trial_dir);
  FILE *ini = fopen(path, "wb"); /* 723's game page, last: "sharpen = 0.25, headrumble = 1, triggers = 3, frames = 2" */
  fputs("sharpen = 0.25\nheadrumble = 1\ntriggers = 3\nframes = 2\n", ini);
  fclose(ini);

  /* 723: three runs, each closed by the system before the settings were proven (ends.txt: "Kill App : 0x18 FAKE79035") */
  for (long pid = 772; pid <= 782; pid += 5) {
    CHECK(start(&f));
    CHECK(!strstr(heard, "all off"));
    CHECK(mark() == 't');
    char killed[] = "[Syscore App] Kill App : 0x18 FAKE79035\n";
    CHECK(gone_as(killed, pid, said) == 1);
    CHECK(strstr(said, "settings: on trial when the system closed it, no crash (vr-trial.txt ") == said);
    CHECK(strstr(said, "tried again at its next start") != NULL);
    CHECK(mark() == '-');
  }
  /* a crash on trial: off at the next start, and the app's warning (vrLeftOff: /^[0-9a-f]{8} b/) shows at once */
  CHECK(start(&f) && mark() == 't');
  /* the real crash block of pid 241 (samples/klog-crash-241.txt: SIGSYS, App Crash reason 0xc) */
  size_t size = 0;
  snprintf(path, sizeof path, "%s/klog-crash-241.txt", samples);
  char *crashed = slurp(path, &size);
  snprintf(path, sizeof path, "%s/vr.ini", trial_dir);
  CHECK(crashed != NULL);
  if (!crashed)
    return;
  CHECK(gone_as(crashed, 241, said) == 1 && mark() == 'b');
  CHECK(strstr(said, "settings: on trial when it crashed (vr-trial.txt ") == said);
  CHECK(!start(&f) && f.left_off && f.v[VRSET_TRIGGERS] == 0);
  CHECK(strstr(heard, "settings: the game died right after these came on (") != NULL);
  CHECK(strstr(heard, "vr.ini: sharpen 0.25 headrumble 1 triggers 3 frames 2)") != NULL);
  /* put aside already: the next close leaves it so */
  char killed2[] = "[Syscore App] Kill App : 0x2018 FAKE79035\n";
  CHECK(gone_as(killed2, 791, said) == 0 && !said[0] && mark() == 'b');
  /* an end the kernel didn't keep: left on trial, the next start takes it for a crash and says so */
  remove(path);
  ini = fopen(path, "wb");
  fputs("sharpen = 0.25\nheadrumble = 1\ntriggers = 3\nframes = 2\n", ini);
  fclose(ini);
  snprintf(path, sizeof path, "%s/vr-trial.txt", trial_dir);
  remove(path); /* the player changed one on the game page (setVrValues drops it) */
  snprintf(path, sizeof path, "%s/vr.ini", trial_dir);
  CHECK(start(&f) && mark() == 't');
  char nothing[] = "unrelated\n";
  CHECK(gone_as(nothing, 792, said) == 0 && mark() == 't');
  CHECK(strstr(said, "how it ended isn't known") != NULL);
  CHECK(!start(&f) && f.left_off && mark() == 'b');
  CHECK(strstr(heard, "settings: the last start with these ended before 300 frames went to the headset with them, and "
                      "nothing said how (") != NULL);
  CHECK(strstr(heard, "triggers 3 frames 2): taken for a crash, all off until one is changed") != NULL);
  /* proven settings stay proven (300 frames went to the headset); no mark, no folder: nothing to do */
  snprintf(path, sizeof path, "%s/vr-trial.txt", trial_dir);
  remove(path); /* changed on the game page again */
  CHECK(start(&f) && mark() == 't');
  vrf_proven(&f);
  CHECK(gone_as(crashed, 241, said) == 0 && !said[0] && mark() == 'o');
  put_mark("0000abcd t\n"); /* another game's leftovers: nothing about these */
  CHECK(start(&f) && mark() == 't');
  (void)vrf_poll, (void)vrf_over, (void)vrf_buttons;
  remove(path);
  CHECK(gone_as(crashed, 241, said) == 0 && !said[0]);
  CHECK(tile_trial_settle("/no/such/folder", "== x\nended: crashed\n", said, sizeof said) == 0 && !said[0]);
  CHECK(tile_trial_settle(NULL, NULL, said, sizeof said) == 0 && !said[0]);
  free(crashed);
  rmdir(trial_dir);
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

  trial_tests(samples);
  printf("test_tile_ends: %s\n", failures ? "FAILED" : "all passed");
  return failures != 0;
}
