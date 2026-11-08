/* TGOVR keeps each PS VR game's eboot.bin for its reports (ps4/payload/eboot_keep.c): the copy is the
 * file byte for byte, its .txt names the right SHA-256 and size, an unchanged game isn't copied again,
 * a patched one is, and only the newest four stay. The streaming SHA-256 matches the one-shot one.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "eboot_keep.h"
#include "fself.h"

static char g_last[1024];
void say(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_last, sizeof g_last, fmt, ap);
  va_end(ap);
}

static int failures;
#define CHECK(c)                                                                                   \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      printf("FAIL %s:%d %s (last line: %s)\n", __FILE__, __LINE__, #c, g_last);                    \
      failures++;                                                                                  \
    }                                                                                              \
  } while (0)

static unsigned char *slurp(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return NULL;
  fseek(f, 0, SEEK_END);
  *len = (size_t)ftell(f);
  fseek(f, 0, SEEK_SET);
  unsigned char *d = malloc(*len ? *len : 1);
  if (fread(d, 1, *len, f) != *len)
    *len = 0;
  fclose(f);
  return d;
}

static void put(const char *path, const unsigned char *d, size_t n) {
  FILE *f = fopen(path, "wb");
  fwrite(d, 1, n, f);
  fclose(f);
}

static void hex(const unsigned char *d, char *out) {
  for (int i = 0; i < 32; i++)
    snprintf(out + 2 * i, 3, "%02x", d[i]);
}

int main(void) {
  /* streaming == one-shot, over pieces that cross the 64-byte blocks every way */
  size_t big = 1536 * 1024 + 77; /* more than one 1 MB read */
  unsigned char *data = malloc(big);
  for (size_t i = 0; i < big; i++)
    data[i] = (unsigned char)(i * 2654435761u >> 13);
  memcpy(data, "\x4f\x15\x3d\x1d", 4);
  unsigned char one[32], streamed[32];
  for (size_t len = 0; len < 300; len += 7) {
    fself_sha256(data, len, one);
    sha256_stream s;
    sha256_begin(&s);
    for (size_t at = 0, step = 1; at < len; at += step, step = step % 70 + 1)
      sha256_add(&s, data + at, step < len - at ? step : len - at);
    sha256_end(&s, streamed);
    CHECK(!memcmp(one, streamed, 32));
  }
  /* "abc", FIPS 180-2's first example */
  sha256_stream s;
  sha256_begin(&s);
  sha256_add(&s, "abc", 3);
  sha256_end(&s, streamed);
  char h[65];
  hex(streamed, h);
  CHECK(!strcmp(h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

  char root[512];
  snprintf(root, sizeof root, "%s/gvr-eboot-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
  if (!mkdtemp(root)) {
    printf("FAILED eboot_keep: no folder for the test\n");
    return 1;
  }
  char src[256], dir[256], bin[300], txt[300];
  snprintf(src, sizeof src, "%s/app0-eboot.bin", root);
  snprintf(dir, sizeof dir, "%s/eboot", root);
  snprintf(bin, sizeof bin, "%s/CUSA04301.bin", dir);
  snprintf(txt, sizeof txt, "%s/CUSA04301.txt", dir);
  put(src, data, big);

  CHECK(keep_eboot_from(src, dir, "CUSA04301", "01.00") == 0);
  CHECK(strstr(g_last, "kept for reports") != NULL);
  size_t got_len = 0;
  unsigned char *got = slurp(bin, &got_len);
  CHECK(got && got_len == big && !memcmp(got, data, big));
  free(got);
  size_t tl = 0;
  char *t = (char *)slurp(txt, &tl);
  CHECK(t != NULL);
  if (t) {
    t = realloc(t, tl + 1);
    t[tl] = 0;
    fself_sha256(data, big, one);
    hex(one, h);
    char want[200];
    snprintf(want, sizeof want, "sha256 %s\n", h);
    CHECK(strstr(t, want) != NULL);
    snprintf(want, sizeof want, "bytes %zu\n", big);
    CHECK(strstr(t, want) != NULL);
    CHECK(strstr(t, "title CUSA04301\nversion 01.00\nsource ") == t);
    CHECK(strstr(t, "format SELF\n") != NULL);
    free(t);
  }
  struct stat a, b;
  stat(bin, &a);

  /* the same file again: left as it is */
  CHECK(keep_eboot_from(src, dir, "CUSA04301", "01.00") == 0);
  CHECK(strstr(g_last, "is this game's") != NULL);
  stat(bin, &b);
  CHECK(a.st_ino == b.st_ino);

  /* a patch (other bytes, other size): copied again */
  data[100] ^= 0xff;
  put(src, data, big - 5);
  CHECK(keep_eboot_from(src, dir, "CUSA04301", "01.01") == 0);
  CHECK(strstr(g_last, "kept for reports") != NULL);
  got = slurp(bin, &got_len);
  CHECK(got && got_len == big - 5 && !memcmp(got, data, big - 5));
  free(got);

  /* a missing source: nothing kept, said why */
  char none[300];
  snprintf(none, sizeof none, "%s/none.bin", root);
  CHECK(keep_eboot_from(none, dir, "CUSA00001", "01.00") == -1);
  CHECK(strstr(g_last, "can't be read") != NULL);

  /* five more games: the four newest stay, the first one (made the oldest here) goes first */
  struct timespec old[2] = {{0, UTIME_OMIT}, {1690000000, 0}};
  utimensat(AT_FDCWD, bin, old, 0);
  const char *ids[] = {"CUSA00010", "CUSA00011", "CUSA00012", "CUSA00013", "CUSA00014"};
  for (int i = 0; i < 5; i++) {
    data[0] = (unsigned char)i;
    put(src, data, 1000 + i);
    CHECK(keep_eboot_from(src, dir, ids[i], "01.00") == 0);
    char p[300];
    snprintf(p, sizeof p, "%s/%s.bin", dir, ids[i]);
    struct timespec times[2] = {{0, UTIME_OMIT}, {1700000000 + i * 10, 0}};
    utimensat(AT_FDCWD, p, times, 0); /* each newer than the one before, on any file system */
  }
  CHECK(access(bin, F_OK) != 0 && access(txt, F_OK) != 0); /* CUSA04301, the oldest, went first */
  int left = 0;
  for (int i = 0; i < 5; i++) {
    char p[300];
    snprintf(p, sizeof p, "%s/%s.bin", dir, ids[i]);
    left += access(p, F_OK) == 0;
  }
  CHECK(left == 4);
  char cmd[300];
  snprintf(cmd, sizeof cmd, "rm -rf %s", root);
  system(cmd);
  free(data);
  printf("%s eboot_keep\n", failures ? "FAILED" : "ok");
  return failures != 0;
}
