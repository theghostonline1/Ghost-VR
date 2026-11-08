/* Each PS VR game's own program, kept for its reports. A report of a crash or a stall says where in
 * the game's code it happened, and only the player's console has that code (Squadrons, Playroom and
 * Dreams each needed their eboot read). While the game is held at its first attach its app0 is
 * mounted, so its eboot.bin is copied to OUT/<TITLEID>.bin as it is, beside OUT/<TITLEID>.txt that
 * says what it is (version, where from, size, SHA-256). The app sends the .txt with a report, and the
 * file once theghostonline.dev asks for that SHA-256 (it keeps one copy of each, owner only).
 * Copied again only when the game's file changes (a patch); the newest EBOOT_KEEP games stay.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "eboot_keep.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "fself.h"

void say(const char *fmt, ...);

#define EBOOT_KEEP 4
#define EBOOT_MAX (512ll << 20)
#ifndef FREE_AFTER
#define FREE_AFTER (1ll << 30) /* /data keeps at least this much free after the copy */
#endif

static double now_s(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

/* "source <path> <size> <mtime>": a kept copy with the same line is this file */
static void source_line(char *out, size_t n, const char *src, const struct stat *st) {
  snprintf(out, n, "source %s %lld %lld", src, (long long)st->st_size, (long long)st->st_mtime);
}

static int kept_matches(const char *txt, const char *line, const char *bin) {
  struct stat st;
  if (stat(bin, &st) != 0)
    return 0;
  FILE *f = fopen(txt, "r");
  if (!f)
    return 0;
  char got[600];
  int same = 0;
  while (!same && fgets(got, sizeof got, f)) {
    got[strcspn(got, "\n")] = 0;
    same = !strcmp(got, line);
  }
  fclose(f);
  return same;
}

/* Only the newest EBOOT_KEEP copies stay: they are big, and a report is about a recent run. */
static void prune(const char *dir) {
  for (;;) {
    DIR *d = opendir(dir);
    if (!d)
      return;
    struct dirent *e;
    char oldest[64] = "";
    time_t oldest_t = 0;
    int count = 0;
    while ((e = readdir(d)) != NULL) {
      size_t len = strlen(e->d_name);
      if (len < 5 || len >= sizeof oldest || strcmp(e->d_name + len - 4, ".bin"))
        continue;
      char path[PATH_MAX];
      struct stat st;
      snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
      if (stat(path, &st) != 0)
        continue;
      count++;
      if (!oldest[0] || st.st_mtime < oldest_t) {
        snprintf(oldest, sizeof oldest, "%s", e->d_name);
        oldest_t = st.st_mtime;
      }
    }
    closedir(d);
    if (count <= EBOOT_KEEP)
      return;
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/%s", dir, oldest);
    unlink(path);
    snprintf(path + strlen(path) - 4, 5, ".txt");
    unlink(path);
    say("eboot: %.*s's copy taken out (only the newest %d stay)", (int)(strlen(oldest) - 4), oldest, EBOOT_KEEP);
  }
}

static const char *format_of(const unsigned char m[4]) {
  if (!memcmp(m, "\x4f\x15\x3d\x1d", 4))
    return "SELF";
  if (!memcmp(m, "\x54\x14\xf5\xee", 4))
    return "SELF (PS5)";
  if (!memcmp(m, "\x7f" "ELF", 4))
    return "ELF";
  return "unknown";
}

int keep_eboot_from(const char *src, const char *dir, const char *title, const char *version) {
  struct stat st;
  if (stat(src, &st) != 0) {
    say("eboot: %s can't be read for reports (errno %d)", src, errno);
    return -1;
  }
  char bin[PATH_MAX], txt[PATH_MAX], part[PATH_MAX], line[600];
  snprintf(bin, sizeof bin, "%s/%s.bin", dir, title);
  snprintf(txt, sizeof txt, "%s/%s.txt", dir, title);
  snprintf(part, sizeof part, "%s/%s.part", dir, title);
  source_line(line, sizeof line, src, &st);
  if (kept_matches(txt, line, bin)) {
    say("eboot: the copy kept for reports is this game's (%lld bytes)", (long long)st.st_size);
    return 0;
  }
  if (st.st_size <= 0 || st.st_size > EBOOT_MAX) {
    say("eboot: not kept for reports: %lld bytes", (long long)st.st_size);
    return -1;
  }
  mkdir(dir, 0777);
  chmod(dir, 0777);
  struct statfs fs;
  if (statfs(dir, &fs) == 0 && (long long)fs.f_bavail * (long long)fs.f_bsize < st.st_size + FREE_AFTER) {
    say("eboot: not kept for reports: %lld MB free on %s", (long long)fs.f_bavail * (long long)fs.f_bsize >> 20, dir);
    return -1;
  }
  unlink(txt); /* a .txt only ever describes the .bin beside it */
  double t0 = now_s();
  int in = open(src, O_RDONLY), out = in < 0 ? -1 : open(part, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  static unsigned char buf[1 << 20];
  unsigned char magic[4] = {0};
  sha256_stream sha;
  sha256_begin(&sha);
  long long done = 0;
  ssize_t n = 0;
  while (out >= 0 && (n = read(in, buf, sizeof buf)) > 0) {
    if (!done)
      memcpy(magic, buf, n < 4 ? (size_t)n : 4);
    sha256_add(&sha, buf, (size_t)n);
    if (write(out, buf, (size_t)n) != n) {
      n = -1;
      break;
    }
    done += n;
  }
  int err = errno;
  if (in >= 0)
    close(in);
  if (out >= 0 && close(out) != 0)
    n = -1;
  if (out < 0 || n < 0 || done != st.st_size || rename(part, bin) != 0) {
    unlink(part);
    say("eboot: copy for reports failed at %lld of %lld bytes (errno %d)", done, (long long)st.st_size, err);
    return -1;
  }
  chmod(bin, 0666);
  unsigned char digest[32];
  char hex[65];
  sha256_end(&sha, digest);
  for (int i = 0; i < 32; i++)
    snprintf(hex + 2 * i, 3, "%02x", digest[i]);
  time_t t = time(NULL);
  struct tm tm;
  gmtime_r(&t, &tm);
  snprintf(part, sizeof part, "%s/%s.txt.part", dir, title);
  FILE *f = fopen(part, "w");
  if (f) {
    fprintf(f, "title %s\nversion %s\n%s\nformat %s\nbytes %lld\nsha256 %s\nkept %04d-%02d-%02d %02d:%02d:%02d UTC\n",
            title, version && version[0] ? version : "?", line, format_of(magic), done, hex, tm.tm_year + 1900,
            tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    if (fclose(f) != 0 || rename(part, txt) != 0)
      f = NULL;
  }
  if (!f) {
    unlink(part);
    say("eboot: %s.txt not written (errno %d)", title, errno);
    return -1;
  }
  chmod(txt, 0666);
  say("eboot: kept for reports, %lld bytes (%s), sha256 %s, in %.2f s", done, format_of(magic), hex, now_s() - t0);
  prune(dir);
  return 0;
}

void keep_eboot(const char *title, const char *version) {
  char src[96];
  struct stat st;
  /* what the game runs: its patch over the base when it has one (eboot_entry reads it the same way) */
  snprintf(src, sizeof src, "/mnt/sandbox/pfsmnt/%s-app0-patch0-union/eboot.bin", title);
  if (stat(src, &st) != 0)
    snprintf(src, sizeof src, "/mnt/sandbox/pfsmnt/%s-app0/eboot.bin", title);
  keep_eboot_from(src, EBOOT_DIR, title, version);
}
