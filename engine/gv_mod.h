// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// PS5 game file mods on the console, for gv_tool.c. A pack (tools/gvmod.py, which has its format) holds the maker's own
// data and a plan; the rest of each file comes from the player's own copy of the game. The finished files go in
// ShadowMount's backports/<TITLE> folder, which it lays over the game while it runs, so the game itself isn't touched.
//
//   modinfo  title, [root]                        what the game is here and where its mods go
//   modput   title, mod, sha256, from, record,    builds the pack unpacked in `from` and puts it in place;
//            [wait], [reopen], [says], [result],   with `wait` it first lets that title close, for a game in an
//            [stop], [root]                        image only ShadowMount can open, and says how it goes in `result`
//   modout   title, record, [root]                takes out exactly the files `record` lists
//   modmark  title, record, [root]                before a start: marks the title for PS VR2 again if the console forgot
//
// A plan can also take whole files out of the download as they are (`take`), for a mod whose maker hands out finished files:
// the app writes that plan itself, from its own list of what's in the download (data/diskmods.json).
//   A mod whose param.json says PS VR2 needs the console's list of titles to say it too, or the headset stays off: that one
// number is set as the mod goes in, noted in the record as it was, and put back as the mod comes out.
//
// The record is written before the first file moves, with every file that's about to be there, and a file that isn't the
// player's is the only kind that gets moved or removed. A run cut short leaves a record that says so, and modout cleans it up.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <time.h>
#include "../ps4/payload/sqlite/sqlite3.h"

#define MOD_EDGE (1 << 20)
#define MOD_BLOCK (4 << 20)
#define MOD_SPARE (256ll << 20)        // left free beside what the mod needs
#define MOD_SETTLE_S 11                // ShadowMount leaves a folder alone for 10 s after it changed (stability_wait_seconds)
#define MOD_SMP_PORT 10101

// --- SHA-256 ------------------------------------------------------------------------------------

typedef struct { uint32_t h[8]; uint64_t bytes; uint8_t block[64]; } Sha;

static void sha_start(Sha *s) {
  static const uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  memcpy(s->h, h, sizeof h);
  s->bytes = 0;
}

static void sha_block(uint32_t h[8], const uint8_t *p) {
  static const uint32_t k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))
  uint32_t w[64], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], i = h[7];
  for (int t = 0; t < 16; t++) w[t] = (uint32_t)p[t * 4] << 24 | p[t * 4 + 1] << 16 | p[t * 4 + 2] << 8 | p[t * 4 + 3];
  for (int t = 16; t < 64; t++)
    w[t] = w[t - 16] + w[t - 7] + (ROR(w[t - 15], 7) ^ ROR(w[t - 15], 18) ^ w[t - 15] >> 3) + (ROR(w[t - 2], 17) ^ ROR(w[t - 2], 19) ^ w[t - 2] >> 10);
  for (int t = 0; t < 64; t++) {
    const uint32_t x = i + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + k[t] + w[t];
    const uint32_t y = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
    i = g; g = f; f = e; e = d + x; d = c; c = b; b = a; a = x + y;
  }
#undef ROR
  h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += i;
}

static void sha_add(Sha *s, const uint8_t *p, size_t n) {
  size_t have = s->bytes % 64;
  s->bytes += n;
  if (have) {
    const size_t take = n < 64 - have ? n : 64 - have;
    memcpy(s->block + have, p, take);
    if (have + take < 64) return;
    sha_block(s->h, s->block);
    p += take; n -= take;
  }
  for (; n >= 64; p += 64, n -= 64) sha_block(s->h, p);
  memcpy(s->block, p, n);
}

static void sha_text(Sha *s, char out[65]) {
  const uint64_t bits = s->bytes * 8;
  uint8_t end[72] = {0x80}, size[8];
  const size_t have = s->bytes % 64;
  for (int i = 0; i < 8; i++) size[i] = (uint8_t)(bits >> (56 - i * 8));
  sha_add(s, end, (have < 56 ? 56 : 120) - have);
  sha_add(s, size, 8);
  for (int i = 0; i < 8; i++) snprintf(out + i * 8, 9, "%08x", s->h[i]);
}

// --- the plan -----------------------------------------------------------------------------------

typedef struct { int64_t size; char edges[65], *path; int fd; } ModBase;
typedef struct { int64_t size; char *path; } ModFile;
typedef struct {
  ModBase *bases; size_t base_count;
  ModFile *files; size_t file_count;
  int64_t bytes, data, taken;
  int for_title, for_version;
  char versions[256];
} ModPlan;

static char mod_error[512];
static int mod_stop(const char *format, ...) {
  va_list list;
  va_start(list, format);
  vsnprintf(mod_error, sizeof mod_error, format, list);
  va_end(list);
  return 0;
}

static int mod_safe(const char *path) {
  if (!path[0] || strlen(path) > 500) return 0;
  for (const char *at = path; ; ) {
    const size_t n = strcspn(at, "/");
    const char *end = at + n;
    if (!n || n > 250 || (n == 1 && at[0] == '.') || (n == 2 && at[0] == '.' && at[1] == '.')) return 0;
    if (!*end) break;
    at = end + 1;
  }
  for (const unsigned char *c = (const unsigned char *)path; *c; c++) if (*c < 0x20 || *c == 0x7f || *c == '\\') return 0;
  return 1;
}

// A number and the one space (or the end) after it; -1 when it isn't one.
static int64_t mod_number(char **at) {
  char *c = *at;
  int64_t n = 0;
  int digits = 0;
  for (; *c >= '0' && *c <= '9' && digits < 16; c++, digits++) n = n * 10 + (*c - '0');
  if (!digits || digits > 15 || (*c && *c != ' ')) return -1;
  *at = *c ? c + 1 : c;
  return n;
}

static int mod_hex(char **at, char out[65]) {
  for (int i = 0; i < 64; i++) if (!((*at)[i] >= '0' && (*at)[i] <= '9') && !((*at)[i] >= 'a' && (*at)[i] <= 'f')) return 0;
  if ((*at)[64] != ' ') return 0;
  memcpy(out, *at, 64);
  out[64] = 0;
  *at += 65;
  return 1;
}

static int mod_line(FILE *f, char *line, size_t capacity) {
  if (!fgets(line, (int)capacity, f)) return 0;
  char *end = strchr(line, '\n');
  if (!end) return -1;
  *end = 0;
  return 1;
}

static void *mod_grow(void *list, size_t count, size_t each) {   // room for one more; doubles at powers of two
  if (count & (count - 1) || (count && count < 16)) return list;
  return realloc(list, (count ? count * 2 : 16) * each);
}

// Reads a whole plan and checks it makes sense before anything is built from it.
static int mod_plan(const char *path, const char *title, const char *version, ModPlan *plan) {
  FILE *f = fopen(path, "r");
  if (!f) return mod_stop("the pack has no plan (%s)", strerror(errno));
  static char line[1024];
  int64_t left = 0;
  int got, number = 0, ended = 0, ok = 1;
  while (ok && (got = mod_line(f, line, sizeof line)) != 0) {
    number++;
    ok = 0;
    if (got < 0 || ended) break;
    char *at = strchr(line, ' ');
    if (!at) break;
    *at++ = 0;
    if (number == 1) {
      if (strcmp(line, "gvmod")) break;
      if (strcmp(at, "1")) { fclose(f); return mod_stop("the pack is made for a newer Ghost VR. Update Ghost VR first"); }
      ok = 1;
    } else if (!strcmp(line, "title")) {
      if (!strcmp(at, title)) plan->for_title = 1;
      ok = !plan->file_count;
    } else if (!strcmp(line, "version")) {
      if (!strcmp(at, version)) plan->for_version = 1;
      const size_t used = strlen(plan->versions);
      snprintf(plan->versions + used, sizeof plan->versions - used, "%s%s", used ? ", " : "", at);
      ok = !plan->file_count;
    } else if (!strcmp(line, "base")) {
      const int64_t n = mod_number(&at), size = mod_number(&at);
      ModBase base = {size, "", NULL, -1};
      if (plan->file_count || n != (int64_t)plan->base_count || size < 0 || !mod_hex(&at, base.edges) || !mod_safe(at)) break;
      plan->bases = mod_grow(plan->bases, plan->base_count, sizeof base);
      base.path = strdup(at);
      if (!plan->bases || !base.path) break;
      plan->bases[plan->base_count++] = base;
      ok = 1;
    } else if (!strcmp(line, "file")) {
      char digest[65];
      const int64_t size = mod_number(&at);
      if (left || size < 0 || !mod_hex(&at, digest) || !mod_safe(at)) break;
      plan->files = mod_grow(plan->files, plan->file_count, sizeof *plan->files);
      char *name = strdup(at);
      if (!plan->files || !name) break;
      plan->files[plan->file_count++] = (ModFile){size, name};
      plan->bytes += left = size;
      ok = 1;
    } else if (!strcmp(line, "copy")) {
      const int64_t base = mod_number(&at), offset = mod_number(&at), length = mod_number(&at);
      if (!plan->file_count || base < 0 || base >= (int64_t)plan->base_count || offset < 0 || length <= 0 || length > left || *at
          || offset + length > plan->bases[base].size) break;
      left -= length;
      ok = 1;
    } else if (!strcmp(line, "data")) {
      const int64_t offset = mod_number(&at), length = mod_number(&at);
      if (!plan->file_count || offset != plan->data || length <= 0 || length > left || *at) break;
      plan->data += length;
      left -= length;
      ok = 1;
    } else if (!strcmp(line, "take")) {   // the whole file, as it is in the download
      const int64_t length = mod_number(&at);
      if (!plan->file_count || length <= 0 || length != left || length != plan->files[plan->file_count - 1].size || !mod_safe(at)) break;
      plan->taken += length;
      left = 0;
      ok = 1;
    } else if (!strcmp(line, "end")) {
      const int64_t files = mod_number(&at), bytes = mod_number(&at);
      ok = ended = !left && files == (int64_t)plan->file_count && bytes == plan->bytes && files > 0;
    }
  }
  fclose(f);
  return ok && ended ? 1 : mod_stop("the pack’s plan isn’t right at line %d", number);
}

// --- the game ------------------------------------------------------------------------------------

typedef struct {
  const char *kind;                 // folder, image, package or none
  char source[PATH_MAX];            // where its files are, with the root
  char version[16];
  int readable;
} ModGame;

static const char *mod_root(void) { return arg("root"); }

static int mod_is_file(const char *path) { struct stat info; return stat(path, &info) == 0 && S_ISREG(info.st_mode); }
static int mod_is_dir(const char *path) { struct stat info; return stat(path, &info) == 0 && S_ISDIR(info.st_mode); }

static size_t mod_text(const char *path, char *out, size_t capacity) {
  const int fd = open(path, O_RDONLY);
  ssize_t n = fd < 0 ? -1 : read(fd, out, capacity - 1);
  if (fd >= 0) close(fd);
  if (n < 0) n = 0;
  out[n] = 0;
  return (size_t)n;
}

// What follows a name in a param.json, or NULL
static const char *mod_param(const char *folder, const char *name) {
  static char text[256 << 10];
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/param.json", folder);
  if (!mod_text(path, text, sizeof text)) return NULL;
  snprintf(path, sizeof path, "\"%s\"", name);
  char *at = strstr(text, path);
  at = at ? strchr(at + strlen(path), ':') : NULL;
  if (at) at++;
  while (at && (*at == ' ' || *at == '\t' || *at == '\r' || *at == '\n')) at++;
  return at;
}

// "contentVersion": "01.000.000"
static int mod_version(const char *folder, char out[16]) {
  const char *at = mod_param(folder, "contentVersion");
  if (!at || *at != '"') return 0;
  const size_t n = strcspn(at + 1, "\"");
  if (n == 0 || n >= 16) return 0;
  snprintf(out, 16, "%.*s", (int)n, at + 1);
  return 1;
}

static ModGame mod_game(const char *title) {
  ModGame game = {"none", "", "", 0};
  static const char *const drives[] = {"/user/app", "/mnt/ext0/user/app", "/mnt/ext1/user/app"};
  char path[PATH_MAX], link[PATH_MAX];
  for (size_t i = 0; i < 3 && !strcmp(game.kind, "none"); i++) {
    snprintf(path, sizeof path, "%s%s/%s/mount.lnk", mod_root(), drives[i], title);
    if (mod_text(path, link, sizeof link)) {   // ShadowMount's: the folder the game runs from
      link[strcspn(link, "\r\n")] = 0;
      for (size_t n = strlen(link); n > 1 && link[n - 1] == '/'; ) link[--n] = 0;
      if (link[0] != '/' || strstr(link, "/..")) continue;
      game.kind = strncmp(link, "/mnt/shadowmnt/", 15) ? "folder" : "image";
      snprintf(game.source, sizeof game.source, "%s%s", mod_root(), link);
    } else {
      snprintf(path, sizeof path, "%s%s/%s/app.pkg", mod_root(), drives[i], title);
      if (mod_is_file(path)) game.kind = "package";
    }
  }
  if (game.source[0]) {
    snprintf(path, sizeof path, "%s/sce_sys", game.source);
    game.readable = mod_version(path, game.version);
  }
  static const char *const copies[] = {"/user/appmeta", "/system_data/priv/appmeta"};
  for (size_t i = 0; i < 2 && !game.version[0]; i++) {
    snprintf(path, sizeof path, "%s%s/%s", mod_root(), copies[i], title);
    mod_version(path, game.version);
  }
  return game;
}

// ShadowMount's folders for games, in the order it looks for backports in them: config.ini's scanpath lines, or its own
// list, then /data/homebrew either way (sm_scan.c resolve_backport_path_for_title).
static int mod_scan_path(int index, char out[PATH_MAX]) {
  static char list[64][256];
  static int count = -1;
  if (count < 0) {
    static char text[256 << 10];
    char path[PATH_MAX];
    count = 0;
    snprintf(path, sizeof path, "%s/data/shadowmount/config.ini", mod_root());
    mod_text(path, text, sizeof text);
    char *save = NULL;
    for (char *line = strtok_r(text, "\r\n", &save); line && count < 60; line = strtok_r(NULL, "\r\n", &save)) {
      line += strspn(line, " \t");
      if (strncasecmp(line, "scanpath", 8)) continue;
      line += 8;
      line += strspn(line, " \t");
      if (*line++ != '=') continue;
      line += strspn(line, " \t");
      size_t n = strlen(line);
      while (n && (line[n - 1] == ' ' || line[n - 1] == '\t' || (n > 1 && line[n - 1] == '/'))) n--;
      if (n && n < sizeof list[0] && line[0] == '/') snprintf(list[count++], sizeof list[0], "%.*s", (int)n, line);
    }
    if (!count) {
      static const char *const own[] = {"/data/homebrew", "/data/etaHEN/games", "/mnt/ext0/homebrew", "/mnt/ext0/etaHEN/games", "/mnt/ext1/homebrew", "/mnt/ext1/etaHEN/games"};
      for (size_t i = 0; i < sizeof own / sizeof own[0]; i++) snprintf(list[count++], sizeof list[0], "%s", own[i]);
      for (int usb = 0; usb < 8; usb++) snprintf(list[count++], sizeof list[0], "/mnt/usb%d/homebrew", usb);
      for (int usb = 0; usb < 8; usb++) snprintf(list[count++], sizeof list[0], "/mnt/usb%d/etaHEN/games", usb);
      for (int usb = 0; usb < 8; usb++) snprintf(list[count++], sizeof list[0], "/mnt/usb%d", usb);
      for (int ext = 0; ext < 2; ext++) snprintf(list[count++], sizeof list[0], "/mnt/ext%d", ext);
    }
    snprintf(list[count++], sizeof list[0], "/data/homebrew");
  }
  if (index >= count) return 0;
  snprintf(out, PATH_MAX, "%s%s", mod_root(), list[index]);
  return 1;
}

// The title's backports folder: the one ShadowMount would use when there is one, or else a new one in /data/homebrew, or
// beside the game when only that drive has the room.
static int mod_target(const char *title, const ModGame *game, int64_t need, char out[PATH_MAX]) {
  char scan[PATH_MAX], beside[PATH_MAX] = "";
  for (int i = 0; mod_scan_path(i, scan); i++) {
    snprintf(out, PATH_MAX, "%.900s/backports/%s", scan, title);
    if (mod_is_dir(out)) return 1;
    const size_t n = strlen(scan);
    if (!strncmp(game->source, scan, n) && game->source[n] == '/' && n > strlen(beside)) snprintf(beside, sizeof beside, "%s", scan);
  }
  snprintf(scan, sizeof scan, "%s/data/homebrew", mod_root());
  struct statvfs disk;
  char data[PATH_MAX];
  snprintf(data, sizeof data, "%s/data", mod_root());
  if (beside[0] && statvfs(data, &disk) == 0 && (int64_t)disk.f_bavail * (int64_t)disk.f_frsize < need + MOD_SPARE) snprintf(scan, sizeof scan, "%s", beside);
  snprintf(out, PATH_MAX, "%.900s/backports/%s", scan, title);
  return 0;
}

// --- ShadowMount --------------------------------------------------------------------------------

// One request to its API. Returns the HTTP status, 0 when it doesn't answer.
static int mod_smp(const char *path, const char *body) {
  struct sockaddr_in to = {0};
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int port = MOD_SMP_PORT;
#ifndef GV_CONSOLE
  if (getenv("GV_SMP_PORT")) port = atoi(getenv("GV_SMP_PORT"));   // the tests' own
#endif
  to.sin_port = htons((uint16_t)port);
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return 0;
  struct timeval wait = {120, 0};   // a big image takes its time to mount
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
  char text[1024];
  int status = 0;
  const int n = snprintf(text, sizeof text, "POST %s HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",
                         path, strlen(body), body);
  if (connect(fd, (struct sockaddr *)&to, sizeof to) == 0 && write(fd, text, (size_t)n) == n) {
    size_t have = 0;
    ssize_t got;
    while (have < sizeof text - 1 && (got = read(fd, text + have, sizeof text - 1 - have)) > 0) have += (size_t)got;
    text[have] = 0;
    if (sscanf(text, "HTTP/1.%*d %d", &status) != 1) status = 0;
  }
  close(fd);
  return status;
}

// How a job done while Ghost VR is closed is going, for the app when it opens: "busy <time> <percent> <mod>" while it runs (a
// time long past is a job that died with the console), then "ok <mod>" or "fail <reason>".
static void mod_result(const char *format, ...) {
  const char *path = arg("result");
  if (!path[0]) return;
  char part[PATH_MAX];
  snprintf(part, sizeof part, "%s.part", path);
  FILE *f = fopen(part, "w");
  if (!f) return;
  va_list list;
  va_start(list, format);
  vfprintf(f, format, list);
  va_end(list);
  fputc('\n', f);
  if (fclose(f) == 0) { chmod(part, 0666); rename(part, path); }
}

static void mod_beat(int64_t done, int64_t total) {
  if (quiet) mod_result("busy %lld %d %s", (long long)time(NULL), total ? (int)(done * 100 / total) : 0, arg("mod"));
  else say("p %lld %lld", (long long)done, (long long)total);
}

// --- the PS VR2 mark -----------------------------------------------------------------------------
// The console only gives a title its headset when the title is a PS VR2 game (sceHmd2 answers 0x8A72001F otherwise), and it goes
// by its own list of titles, not by the param.json that's over the game: ATTRIBUTE3 in appinfo.db, which it reads at every start.
// The game was added to that list from its own param.json, so a mod that brings PS VR2 to it has to set the bit there.

#define MOD_VR2 0x400ll
#define MOD_LIST "/system_data/priv/mms/appinfo.db"

static sqlite3 *vr2_list(int how) {
  static int up;
  sqlite3 *db = NULL;
  char path[PATH_MAX];
  if (!up && sqlite3_initialize() != SQLITE_OK) return NULL;
  up = 1;
  snprintf(path, sizeof path, "%s%s", mod_root(), MOD_LIST);
  if (sqlite3_open_v2(path, &db, how, NULL) != SQLITE_OK) { sqlite3_close(db); return NULL; }
  sqlite3_busy_timeout(db, 5000);   // the console writes there as a title starts or ends
  return db;
}

// What the list says of a title: 1, or 0 when there isn't exactly one such number.
static int vr2_look(const char *title, long long *value) {
  sqlite3 *db = vr2_list(SQLITE_OPEN_READONLY);
  sqlite3_stmt *ask = NULL;
  int rows = 0, status = SQLITE_ERROR, number = 1;
  if (db && sqlite3_prepare_v2(db, "SELECT val FROM tbl_appinfo WHERE titleId=?1 AND key='ATTRIBUTE3'", -1, &ask, NULL) == SQLITE_OK) {
    sqlite3_bind_text(ask, 1, title, -1, SQLITE_STATIC);
    while ((status = sqlite3_step(ask)) == SQLITE_ROW) {
      rows++;
      number = number && sqlite3_column_type(ask, 0) == SQLITE_INTEGER;
      *value = sqlite3_column_int64(ask, 0);
    }
  }
  sqlite3_finalize(ask);
  sqlite3_close(db);
  return status == SQLITE_DONE && rows == 1 && number && *value >= 0;
}

// From `was` to `now` and only from there: 1 done, 0 it says something else by now, -1 it can't be written.
static int vr2_set(const char *title, long long was, long long now) {
  sqlite3 *db = vr2_list(SQLITE_OPEN_READWRITE);
  sqlite3_stmt *change = NULL;
  int done = -1;
  if (db && sqlite3_prepare_v2(db, "UPDATE tbl_appinfo SET val=?1 WHERE titleId=?2 AND key='ATTRIBUTE3' AND val=?3", -1, &change, NULL) == SQLITE_OK) {
    sqlite3_bind_int64(change, 1, now);
    sqlite3_bind_text(change, 2, title, -1, SQLITE_STATIC);
    sqlite3_bind_int64(change, 3, was);
    if (sqlite3_step(change) == SQLITE_DONE) done = sqlite3_changes(db) == 1;
  }
  sqlite3_finalize(change);
  sqlite3_close(db);
  return done;
}

// --- the record ----------------------------------------------------------------------------------
// record: "gvmod-in 1", then mod, sha256, title, version, root (the backports/<TITLE> folder, without the test root), state
// (placing, then on), made (1: that folder is ours), vr2 <number> (what the console's list of titles said before we marked it),
// dir <path> (folders we made) and file <size> <path>.

typedef struct {
  char mod[80], target[PATH_MAX], state[16], sha256[65], version[16];
  int made, vr2;
  long long vr2_was;
  char **dirs; size_t dir_count;
  ModFile *files; size_t file_count;
} ModRecord;

static int mod_read_record(const char *path, ModRecord *record) {
  FILE *f = fopen(path, "r");
  if (!f) return 0;
  static char line[PATH_MAX];
  int first = 1, ok = 0;
  while (mod_line(f, line, sizeof line) > 0) {
    char *at = strchr(line, ' ');
    if (!at) break;
    *at++ = 0;
    if (first) {
      if (strcmp(line, "gvmod-in") || strcmp(at, "1")) break;
      first = 0;
    } else if (!strcmp(line, "mod")) snprintf(record->mod, sizeof record->mod, "%s", at);
    else if (!strcmp(line, "root")) {
      snprintf(record->target, sizeof record->target, "%s%s", mod_root(), at);
      ok = strstr(at, "/backports/") && !strstr(at, "/..");
    }
    else if (!strcmp(line, "state")) snprintf(record->state, sizeof record->state, "%s", at);
    else if (!strcmp(line, "made")) record->made = at[0] == '1';
    else if (!strcmp(line, "sha256")) snprintf(record->sha256, sizeof record->sha256, "%s", at);
    else if (!strcmp(line, "version")) snprintf(record->version, sizeof record->version, "%s", at);
    else if (!strcmp(line, "vr2")) { record->vr2_was = mod_number(&at); record->vr2 = record->vr2_was >= 0 && !(record->vr2_was & MOD_VR2); }
    else if (!strcmp(line, "dir") && mod_safe(at)) {
      record->dirs = mod_grow(record->dirs, record->dir_count, sizeof *record->dirs);
      record->dirs[record->dir_count++] = strdup(at);
    } else if (!strcmp(line, "file")) {
      const int64_t size = mod_number(&at);
      if (size < 0 || !mod_safe(at)) continue;
      record->files = mod_grow(record->files, record->file_count, sizeof *record->files);
      record->files[record->file_count++] = (ModFile){size, strdup(at)};
    }
  }
  fclose(f);
  return ok;
}

static int mod_write_record(const char *path, const ModRecord *record) {
  char part[PATH_MAX];
  snprintf(part, sizeof part, "%s.part", path);
  FILE *f = fopen(part, "w");
  if (!f) return 0;
  fprintf(f, "gvmod-in 1\nmod %s\nsha256 %s\ntitle %s\nversion %s\nroot %s\nstate %s\nmade %d\n", record->mod, record->sha256, arg("title"), record->version,
          record->target + strlen(mod_root()), record->state, record->made);
  if (record->vr2) fprintf(f, "vr2 %lld\n", record->vr2_was);
  for (size_t i = 0; i < record->dir_count; i++) fprintf(f, "dir %s\n", record->dirs[i]);
  for (size_t i = 0; i < record->file_count; i++) fprintf(f, "file %lld %s\n", (long long)record->files[i].size, record->files[i].path);
  const int ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
  if (fclose(f) != 0 || !ok) { unlink(part); return 0; }
  chmod(part, 0666);
  return rename(part, path) == 0;
}

// Takes a record's files out. A file of another size isn't the one we put there, so it stays.
static size_t mod_take_out(const ModRecord *record, const ModPlan *keep) {
  char path[PATH_MAX * 2];
  struct stat info;
  size_t gone = 0;
  for (size_t i = 0; i < record->file_count; i++) {
    int kept = 0;
    for (size_t k = 0; keep && k < keep->file_count && !kept; k++) kept = !strcmp(keep->files[k].path, record->files[i].path);
    snprintf(path, sizeof path, "%s/%s", record->target, record->files[i].path);
    if (!kept && lstat(path, &info) == 0 && S_ISREG(info.st_mode) && info.st_size == record->files[i].size && unlink(path) == 0) gone++;
  }
  return gone;
}

static int mod_deeper(const void *a, const void *b) { return (int)strlen(*(char *const *)b) - (int)strlen(*(char *const *)a); }

static void mod_take_dirs(ModRecord *record) {
  char path[PATH_MAX * 2];
  qsort(record->dirs, record->dir_count, sizeof *record->dirs, mod_deeper);
  for (size_t i = 0; i < record->dir_count; i++) {
    snprintf(path, sizeof path, "%s/%s", record->target, record->dirs[i]);
    rmdir(path);   // only an empty one goes
  }
  if (record->made) rmdir(record->target);
}

static void mod_stage_of(const char *target, char out[PATH_MAX]) {
  const char *name = strrchr(target, '/');
  snprintf(out, PATH_MAX, "%.*s/.ghostvr-%s", (int)(name - target), target, name + 1);
}

// --- building ----------------------------------------------------------------------------------

static int mod_parents(const char *root, const char *path) {
  char full[PATH_MAX * 2];
  for (const char *slash = strchr(path, '/'); slash; slash = strchr(slash + 1, '/')) {
    snprintf(full, sizeof full, "%s/%.*s", root, (int)(slash - path), path);
    if (mkdir(full, 0777) != 0 && errno != EEXIST) return 0;
    chmod(full, 0777);
  }
  return 1;
}

static int mod_mkdirs(const char *path) {
  char full[PATH_MAX];
  snprintf(full, sizeof full, "%s", path);
  for (char *slash = strchr(full + 1, '/'); ; slash = strchr(slash + 1, '/')) {
    if (slash) *slash = 0;
    if (mkdir(full, 0777) == 0) chmod(full, 0777);
    else if (errno != EEXIST && !mod_is_dir(full)) return 0;
    if (!slash) return 1;
    *slash = '/';
  }
}

static int mod_open_bases(ModPlan *plan, const ModGame *game) {
  static uint8_t edge[MOD_EDGE];
  char path[PATH_MAX * 2], digest[65];
  struct stat info;
  for (size_t i = 0; i < plan->base_count; i++) {
    ModBase *base = &plan->bases[i];
    snprintf(path, sizeof path, "%s/%s", game->source, base->path);
    if (stat(path, &info) != 0 || !S_ISREG(info.st_mode)) return mod_stop("this copy of the game has no %s, so the mod wasn’t made for it", base->path);
    int same = info.st_size == base->size;
    const int fd = same ? open(path, O_RDONLY) : -1;
    if (same && fd < 0) return mod_stop("%s can’t be read (%s)", base->path, strerror(errno));
    Sha sha;
    sha_start(&sha);
    for (int part = 0; same && part < 2; part++) {
      const int64_t start = part ? (base->size - MOD_EDGE > MOD_EDGE ? base->size - MOD_EDGE : MOD_EDGE) : 0;
      const int64_t want = base->size - start < MOD_EDGE ? base->size - start : MOD_EDGE;
      if (want > 0 && pread(fd, edge, (size_t)want, start) != (ssize_t)want) same = 0;
      else if (want > 0) sha_add(&sha, edge, (size_t)want);
    }
    if (fd >= 0) close(fd);
    sha_text(&sha, digest);
    if (!same || strcmp(digest, base->edges)) return mod_stop("%s isn’t the one this mod was made from. Another mod or another dump of the game changed it", base->path);
  }
  return 1;
}

// One game file open at a time is enough: a plan stays with a file for long stretches.
static ssize_t mod_read_base(ModPlan *plan, const ModGame *game, int64_t n, void *out, size_t size, int64_t offset) {
  static int open_fd = -1;
  static int64_t open_n = -1;
  if (n != open_n) {
    char path[PATH_MAX * 2];
    if (open_fd >= 0) close(open_fd);
    snprintf(path, sizeof path, "%s/%s", game->source, plan->bases[n].path);
    open_fd = open(path, O_RDONLY);
    open_n = open_fd < 0 ? -1 : n;
  }
  return open_fd < 0 ? -1 : pread(open_fd, out, size, offset);
}

static int mod_build(const char *from, const char *stage, ModPlan *plan, const ModGame *game) {
  static uint8_t block[MOD_BLOCK];
  static char line[1024];
  char path[PATH_MAX * 2];
  snprintf(path, sizeof path, "%s/gvmod.bin", from);
  const int data = open(path, O_RDONLY);
  struct stat info;
  if (plan->data && (data < 0 || fstat(data, &info) != 0 || info.st_size != plan->data)) { if (data >= 0) close(data); return mod_stop("the pack isn’t whole"); }
  snprintf(path, sizeof path, "%s/gvmod.txt", from);
  FILE *f = fopen(path, "r");
  if (!f) { if (data >= 0) close(data); return mod_stop("the pack has no plan"); }
  Sha sha;
  char want[65] = "", got[65], source[PATH_MAX * 2];
  const char *name = "";
  const dev_t here = stat(stage, &info) == 0 ? info.st_dev : 0;
  int out = -1, ok = 1;
  int64_t done = 0, told = 0;
  size_t index = 0;
  const char *stop = arg("stop");
  while (ok && mod_line(f, line, sizeof line) > 0) {
    char *at = strchr(line, ' ') + 1;
    at[-1] = 0;
    const int is_file = !strcmp(line, "file"), is_copy = !strcmp(line, "copy");
    if (is_file || !strcmp(line, "end")) {
      if (out >= 0) {   // the one before it is done
        sha_text(&sha, got);
        ok = fsync(out) == 0;
        if (close(out) != 0 || !ok) ok = mod_stop("%s can’t be written (%s)", name, strerror(errno));
        else if (strcmp(got, want)) ok = plan->base_count ? mod_stop("%s didn’t come out right, so this copy of the game isn’t the one the mod was made from", name)
                                                         : mod_stop("%s isn’t the one that was checked", name);
        out = -1;
      }
      if (!ok || !is_file) continue;
      mod_number(&at);
      mod_hex(&at, want);
      name = plan->files[index++].path;
      snprintf(path, sizeof path, "%s/%s", stage, name);
      if (!mod_parents(stage, name) || (out = open(path, O_WRONLY | O_CREAT | O_EXCL, 0777)) < 0) ok = mod_stop("%s can’t be written (%s)", name, strerror(errno));
      else fchmod(out, 0777);
      sha_start(&sha);
    } else if (is_copy || !strcmp(line, "data")) {
      const int64_t base = is_copy ? mod_number(&at) : -1;
      int64_t offset = mod_number(&at), length = mod_number(&at);
      while (ok && length) {
        const size_t size = length < MOD_BLOCK ? (size_t)length : MOD_BLOCK;
        const ssize_t n = is_copy ? mod_read_base(plan, game, base, block, size, offset) : pread(data, block, size, offset);
        if (n <= 0) { ok = mod_stop("%s can’t be read (%s)", is_copy ? plan->bases[base].path : "the pack", n ? strerror(errno) : "it ends too early"); break; }
        if (write(out, block, (size_t)n) != n) { ok = mod_stop("%s can’t be written (%s)", name, strerror(errno)); break; }
        sha_add(&sha, block, (size_t)n);
        offset += n; length -= n; done += n;
        if (done - told >= 16 << 20) { told = done; mod_beat(done, plan->bytes); }
        if (stop[0] && access(stop, F_OK) == 0) ok = mod_stop("Cancelled");
      }
    } else if (!strcmp(line, "take")) {   // read once for its digest, and moved when it's on the same drive
      const int64_t length = mod_number(&at);
      snprintf(source, sizeof source, "%s/%s", from, at);
      const int in = open(source, O_RDONLY | O_NOFOLLOW);
      if (in < 0 || fstat(in, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size != length) ok = mod_stop("the download has no whole %s", name);
      const int move = ok && info.st_dev == here;
      for (int64_t offset = 0; ok && offset < length; ) {
        const ssize_t n = pread(in, block, MOD_BLOCK, offset);
        if (n <= 0) { ok = mod_stop("the download can’t be read (%s)", n ? strerror(errno) : "it ends too early"); break; }
        if (!move && write(out, block, (size_t)n) != n) { ok = mod_stop("%s can’t be written (%s)", name, strerror(errno)); break; }
        sha_add(&sha, block, (size_t)n);
        offset += n; done += n;
        if (done - told >= 16 << 20) { told = done; mod_beat(done, plan->bytes); }
        if (stop[0] && access(stop, F_OK) == 0) ok = mod_stop("Cancelled");
      }
      if (ok && move && (fchmod(in, 0777) != 0 || fsync(in) != 0 || rename(source, path) != 0)) ok = mod_stop("%s can’t be moved (%s)", name, strerror(errno));
      if (in >= 0) close(in);
    }
  }
  if (out >= 0) close(out);
  if (data >= 0) close(data);
  fclose(f);
  return ok;
}

// Puts back what the list said before the mod. A number that isn't the one we wrote is somebody else's and stays.
static int mod_unmark(const char *title, const ModRecord *record) {
  return !record->vr2 || vr2_set(title, record->vr2_was | MOD_VR2, record->vr2_was) >= 0;
}

// --- in and out ----------------------------------------------------------------------------------

// The overlay is on while the game runs, and for a moment after: its files aren't changed under it.
static int mod_in_use(const char *title) {
#ifdef GV_CONSOLE
  char path[64];
  struct statfs mounted;
  snprintf(path, sizeof path, "/system_ex/app/%s", title);
  return statfs(path, &mounted) == 0 && !strcmp(mounted.f_mntonname, path) && !strcmp(mounted.f_fstypename, "unionfs");
#else
  (void)title;
  return 0;
#endif
}

static int mod_has(char **list, size_t count, const char *what, size_t n) {
  for (size_t i = 0; i < count; i++) if (strlen(list[i]) == n && !strncmp(list[i], what, n)) return 1;
  return 0;
}

// Every check that can be made before anything is written, then the files: in a folder of their own first, then moved.
static int mod_put(const char *title, ModPlan *plan, const ModGame *game) {
  char target[PATH_MAX], stage[PATH_MAX], path[PATH_MAX * 2], to[PATH_MAX * 2];
  struct stat info;
  struct statvfs disk;
  const char *record_path = arg("record");
  if (!plan->for_title) return mod_stop("the mod isn’t for %s", title);
  if (!plan->for_version) return mod_stop("the mod is for game version %s, and this console has %s", plan->versions, game->version[0] ? game->version : "another one");
  if (!strcmp(game->kind, "package") && plan->base_count) return mod_stop("the mod changes the game’s own files, which takes the game as a folder or an image in ShadowMount. This one is an installed package");
  if (!strcmp(game->kind, "package") && plan->file_count > 256) return mod_stop("the mod has %zu files, and an installed package takes 256", plan->file_count);
  if (plan->base_count && !game->readable) return mod_stop("the game’s files can’t be read");
  if (mod_in_use(title)) return mod_stop("close the game first");
  if (!mod_open_bases(plan, game)) return 0;

  ModRecord old = {0}, now = {0};
  const int had = mod_read_record(record_path, &old);
  const int there = mod_target(title, game, plan->bytes, target);
  if (had && strcmp(old.target, target) && mod_is_dir(old.target)) return mod_stop("ShadowMount now uses %s for this game. Remove the mod there first", target + strlen(mod_root()));
  // The folder can hold somebody's backport already. Its files stay as they are: one that's in the way stops the mod.
  for (size_t i = 0; there && i < plan->file_count; i++) {
    const char *name = plan->files[i].path;
    int ours = 0;
    for (size_t k = 0; had && k < old.file_count && !ours; k++) ours = !strcmp(old.files[k].path, name);
    snprintf(path, sizeof path, "%s/%s", target, name);
    if (!ours && lstat(path, &info) == 0) return mod_stop("the game has a backport with its own %s already, and the two don’t go together", name);
    for (const char *slash = strchr(name, '/'); slash; slash = strchr(slash + 1, '/')) {
      snprintf(path, sizeof path, "%s/%.*s", target, (int)(slash - name), name);
      if (lstat(path, &info) == 0 && !S_ISDIR(info.st_mode)) return mod_stop("the game’s backport has a file called %.*s, where the mod has a folder", (int)(slash - name), name);
    }
  }
  mod_stage_of(target, stage);
  snprintf(path, sizeof path, "%.*s", (int)(strrchr(target, '/') - target), target);
  if (!mod_mkdirs(path)) return mod_stop("%s can’t be made (%s)", path + strlen(mod_root()), strerror(errno));
  if (remove_tree(stage) != 0) return mod_stop("%s can’t be cleared (%s)", stage + strlen(mod_root()), strerror(errno));
  if (statvfs(path, &disk) != 0) return mod_stop("%s: %s", path + strlen(mod_root()), strerror(errno));
  const int64_t free_bytes = (int64_t)disk.f_bavail * (int64_t)disk.f_frsize;
  // files taken from a download on the same drive are moved, so they need no room of their own
  const dev_t drive = stat(path, &info) == 0 ? info.st_dev : 0;
  const int64_t need = plan->bytes - (stat(arg("from"), &info) == 0 && info.st_dev == drive ? plan->taken : 0) + MOD_SPARE;
  if (free_bytes < need) return mod_stop("the mod needs %.1f GB free, and there’s %.1f GB", need / 1e9, free_bytes / 1e9);
  if (mkdir(stage, 0777) != 0) return mod_stop("%s can’t be made (%s)", stage + strlen(mod_root()), strerror(errno));
  chmod(stage, 0777);
  if (!mod_build(arg("from"), stage, plan, game)) { remove_tree(stage); return 0; }
  snprintf(path, sizeof path, "%s/sce_sys", stage);
  const char *attribute = mod_param(path, "attribute3");
  const int vr2 = attribute && strtoll(attribute, NULL, 10) & MOD_VR2;
  long long listed = 0;
  if (vr2 && !vr2_look(title, &listed)) { remove_tree(stage); return mod_stop("the console’s list of titles has no entry for the game. Start the game once, then install the mod again"); }

  // Everything is built. The record first, with what was there of ours and what comes, so a cut from here on is cleaned up.
  snprintf(now.mod, sizeof now.mod, "%s", arg("mod"));
  snprintf(now.target, sizeof now.target, "%s", target);
  snprintf(now.state, sizeof now.state, "placing");
  snprintf(now.sha256, sizeof now.sha256, "%s", arg("sha256"));
  snprintf(now.version, sizeof now.version, "%s", game->version);
  now.vr2 = vr2 && (!(listed & MOD_VR2) || (had && old.vr2));   // a game that was one already isn't ours to unmark
  now.vr2_was = listed & MOD_VR2 ? old.vr2_was : listed;
  now.made = !there || (had && old.made);
  for (size_t i = 0; had && i < old.dir_count; i++) { now.dirs = mod_grow(now.dirs, now.dir_count, sizeof *now.dirs); now.dirs[now.dir_count++] = old.dirs[i]; }
  for (size_t i = 0; i < plan->file_count; i++) {
    const char *name = plan->files[i].path;
    for (const char *slash = strchr(name, '/'); slash; slash = strchr(slash + 1, '/')) {
      const size_t n = (size_t)(slash - name);
      snprintf(path, sizeof path, "%s/%.*s", target, (int)n, name);
      if (mod_has(now.dirs, now.dir_count, name, n) || lstat(path, &info) == 0) continue;
      now.dirs = mod_grow(now.dirs, now.dir_count, sizeof *now.dirs);
      now.dirs[now.dir_count++] = strndup(name, n);
    }
  }
  for (size_t i = 0; i < plan->file_count; i++) { now.files = mod_grow(now.files, now.file_count, sizeof *now.files); now.files[now.file_count++] = plan->files[i]; }
  const size_t own = now.file_count;
  for (size_t i = 0; had && i < old.file_count; i++) { now.files = mod_grow(now.files, now.file_count, sizeof *now.files); now.files[now.file_count++] = old.files[i]; }
  if (!mod_write_record(record_path, &now)) { remove_tree(stage); return mod_stop("the mod’s record can’t be written (%s)", strerror(errno)); }
  int ok = 1;
  const int marked = !now.vr2 || listed & MOD_VR2 || vr2_set(title, listed, listed | MOD_VR2) == 1;
  if (!marked) {
    ok = 0;
  } else if (!there) {
    ok = rename(stage, target) == 0;
  } else {
    if (had) mod_take_out(&old, plan);
    for (size_t i = 0; ok && i < plan->file_count; i++) {
      snprintf(path, sizeof path, "%s/%s", stage, plan->files[i].path);
      snprintf(to, sizeof to, "%s/%s", target, plan->files[i].path);
      ok = mod_parents(target, plan->files[i].path) && rename(path, to) == 0;
    }
  }
  if (!ok) {   // as if it never was: the old version's files are gone already, so nothing half stays
    if (marked) mod_stop("the files can’t be put in place (%s)", strerror(errno));
    else mod_stop("the console’s list of titles can’t be changed right now, and without that the headset stays off. Try again");
    mod_unmark(title, &now);
    mod_take_out(&now, NULL);
    mod_take_dirs(&now);
    remove_tree(stage);
    unlink(record_path);
    return 0;
  }
  remove_tree(stage);
  // the dirs only the old version had go when they're empty
  for (size_t i = 0; i < now.dir_count; ) {
    snprintf(path, sizeof path, "%s/%s", target, now.dirs[i]);
    if (rmdir(path) == 0) now.dirs[i] = now.dirs[--now.dir_count]; else i++;
  }
  if (had && !vr2) mod_unmark(title, &old);   // the one before it was for PS VR2
  now.file_count = own;
  snprintf(now.state, sizeof now.state, "on");
  return mod_write_record(record_path, &now) ? 1 : mod_stop("the mod’s record can’t be written (%s)", strerror(errno));
}

static int do_modinfo(void) {
  const char *title = arg("title");
  if (!valid_title(title)) return fail("modinfo: bad title id");
  const ModGame game = mod_game(title);
  char target[PATH_MAX], path[PATH_MAX];
  const int there = mod_target(title, &game, 0, target);
  struct statvfs disk;
  snprintf(path, sizeof path, "%s/data", mod_root());
  const long long free_mb = statvfs(path, &disk) == 0 ? (long long)disk.f_bavail * (long long)disk.f_frsize >> 20 : -1;
  say("ok {\"kind\":\"%s\",\"version\":\"%s\",\"readable\":%s,\"backport\":%s,\"target\":\"%s\",\"freeMb\":%lld,\"shadowmount\":%s}", game.kind, game.version,
      game.readable ? "true" : "false", there ? "true" : "false", target + strlen(mod_root()), free_mb, mod_smp("/api/v1/version", "{}") ? "true" : "false");
  return 0;
}

static int do_modput(void) {
  const char *title = arg("title"), *wait = arg("wait"), *from = arg("from");
  if (!valid_title(title) || from[0] != '/' || arg("record")[0] != '/' || strlen(arg("sha256")) != 64 || !arg("mod")[0]) return fail("modput: bad request");
  ModGame game = mod_game(title);
  ModPlan plan = {0};
  char path[PATH_MAX], body[96];
  snprintf(path, sizeof path, "%s/gvmod.txt", from);
  int ok = mod_plan(path, title, game.version, &plan), mounted = 0, away = 0;
  if (ok && !strcmp(game.kind, "none")) ok = mod_stop("the game isn’t on this console any more");
  if (ok && plan.base_count && !strcmp(game.kind, "image") && !game.readable) {
    // Only ShadowMount opens the image, and only while no game or app of its own runs: not Ghost VR either.
    if (!valid_title(wait)) return fail("closed");
    say("ready");
    quiet = away = 1;
    mod_beat(0, 0);
    ok = title_closed(wait) ? 1 : mod_stop("Ghost VR didn’t close");
    if (ok) console_says(arg("says"));
    snprintf(body, sizeof body, "{\"title_id\":\"%s\",\"mode\":\"ro\"}", title);
    int status = 0;
    for (int tries = 0; ok && tries < 30; tries++) {   // it takes a moment to see that the app is gone
      status = mod_smp("/api/v1/games/mount", body);
      if ((status != 409 && status != 0) || (status == 0 && tries >= 5)) break;
      mod_beat(0, 0);
      sleep(1);
    }
    if (ok && status != 200) ok = status ? mod_stop("ShadowMount couldn’t open the game’s image (it answered %d)", status) : mod_stop("ShadowMount isn’t running");
    mounted = ok;
    if (ok) {
      game = mod_game(title);
      plan.for_version = strstr(plan.versions, game.version) && game.version[0];
    }
  }
  ok = ok && mod_put(title, &plan, &game);
  if (mounted) {
    snprintf(body, sizeof body, "{\"title_id\":\"%s\"}", title);
    mod_smp("/api/v1/games/unmount", body);
  }
  if (ok && !arg("root")[0]) sleep(MOD_SETTLE_S);
  if (away) {
    mod_result("%s %s", ok ? "ok" : "fail", ok ? arg("mod") : mod_error);
    if (valid_title(arg("reopen"))) open_title(arg("reopen"));
  }
  if (!ok) return fail("%s", mod_error);
  say("ok {\"files\":%zu,\"bytes\":%lld}", plan.file_count, (long long)plan.bytes);
  return 0;
}

static int do_modout(void) {
  const char *title = arg("title"), *path = arg("record");
  char stage[PATH_MAX];
  if (!valid_title(title) || path[0] != '/') return fail("modout: bad request");
  ModRecord record = {0};
  if (!mod_read_record(path, &record)) return fail("there’s no record of what the mod put in");
  if (mod_in_use(title)) return fail("close the game first");
  const char *name = strrchr(record.target, '/');
  if (!name || strcmp(name + 1, title)) return fail("the mod’s record is for another game");
  if (!mod_unmark(title, &record)) return fail("the console’s list of titles can’t be changed right now. Try again");
  const size_t gone = mod_take_out(&record, NULL);
  mod_take_dirs(&record);
  mod_stage_of(record.target, stage);
  remove_tree(stage);
  if (unlink(path) != 0) return fail("the mod’s record can’t be removed (%s)", strerror(errno));
  say("ok {\"files\":%zu}", gone);
  return 0;
}

// The console makes a title's entry anew when the game is added again (moved, or its database rebuilt): the mark is gone then.
static int do_modmark(void) {
  const char *title = arg("title"), *path = arg("record");
  if (!valid_title(title) || path[0] != '/') return fail("modmark: bad request");
  ModRecord record = {0};
  if (!mod_read_record(path, &record) || !record.vr2 || strcmp(record.state, "on") || !mod_is_dir(record.target)) { say("ok {\"marked\":false}"); return 0; }
  long long listed = 0;
  if (!vr2_look(title, &listed)) return fail("the console’s list of titles has no entry for the game");
  if (listed & MOD_VR2) { say("ok {\"marked\":false}"); return 0; }
  record.vr2_was = listed;
  if (!mod_write_record(path, &record) || vr2_set(title, listed, listed | MOD_VR2) != 1) return fail("the console’s list of titles can’t be changed right now");
  say("ok {\"marked\":true}");
  return 0;
}
