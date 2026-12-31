// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// CircuitLord's Titanfall 2 VR brings no file of the game's: 136 of its files are made on the player's side, from the
// game's own archives and small differences (bsdiff) that come with the mod. On a PC its installer runs a Windows
// program for that; a PS5 title can't start a second program, so this reads the same patches/manifest.json and makes
// the same files:
//   files    output, source {vpk, path, sha256}   the source out of vpk/<language><vpk>_dir.vpk, then patches/<output>.bsdiff
//   vpks     output, name, files {path: source}   a small archive of files as they are
//   outputs  output: sha256                       what every one of them has to be
// Each source and each result is held to its SHA-256, so another version of the game stops here with its name and
// nothing half-right gets in.
#include "gv_vpkpatch.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bzlib.h"

#define VPK_MAGIC 0x55aa1234u
#define CHUNK (1u << 20)
#define FILE_MOST (256u << 20)   // the largest source or result taken (the real ones stay under 20 MB)
#define VPKS 24
#define LANGUAGES 6

void bz_internal_error(int code) { (void)code; abort(); }   // BZ_NO_STDIO's hook: a bug in bzip2 itself

static char *g_error;
static size_t g_error_size;

__attribute__((format(printf, 1, 2))) static int no(const char *format, ...) {
  va_list list;
  va_start(list, format);
  vsnprintf(g_error, g_error_size, format, list);
  va_end(list);
  return 1;
}

static uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t u16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint64_t u64(const uint8_t *p) { return u32(p) | (uint64_t)u32(p + 4) << 32; }

// --- SHA-256 and CRC-32 -----------------------------------------------------------------------

static const uint32_t K[64] = {
  0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
  0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
  0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
  0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
  0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
  0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};

static uint32_t ror(uint32_t v, int n) { return v >> n | v << (32 - n); }

static void sha_block(uint32_t h[8], const uint8_t *p) {
  uint32_t w[64], s[8];
  for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
  for (int i = 16; i < 64; i++)
    w[i] = w[i - 16] + w[i - 7] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ w[i - 15] >> 3) + (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ w[i - 2] >> 10);
  memcpy(s, h, sizeof s);
  for (int i = 0; i < 64; i++) {
    const uint32_t a = s[7] + (ror(s[4], 6) ^ ror(s[4], 11) ^ ror(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
    const uint32_t b = (ror(s[0], 2) ^ ror(s[0], 13) ^ ror(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
    memmove(s + 1, s, 7 * sizeof s[0]);
    s[4] += a;
    s[0] = a + b;
  }
  for (int i = 0; i < 8; i++) h[i] += s[i];
}

static void sha256_text(const uint8_t *data, size_t size, char text[65]) {
  uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
  uint8_t last[128] = {0};
  size_t at = 0;
  for (; size - at >= 64; at += 64) sha_block(h, data + at);
  const size_t rest = size - at, padded = rest < 56 ? 64 : 128;
  if (rest) memcpy(last, data + at, rest);
  last[rest] = 0x80;
  for (int i = 0; i < 8; i++) last[padded - 1 - i] = (uint8_t)((uint64_t)size * 8 >> 8 * i);
  sha_block(h, last);
  if (padded == 128) sha_block(h, last + 64);
  for (int i = 0; i < 8; i++) snprintf(text + i * 8, 9, "%08x", h[i]);
}

static uint32_t crc32_of(const uint8_t *data, size_t size) {
  static uint32_t table[256];
  if (!table[1])
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t v = i;
      for (int k = 0; k < 8; k++) v = v & 1 ? v >> 1 ^ 0xedb88320u : v >> 1;
      table[i] = v;
    }
  uint32_t crc = ~0u;
  while (size--) crc = table[(crc ^ *data++) & 0xff] ^ crc >> 8;
  return ~crc;
}

// --- the manifest -----------------------------------------------------------------------------
// Only what this file has: objects, arrays and strings, read in place (each string is ended where its quote was).

typedef struct Node { char type; const char *key, *text; struct Node *first, *next; } Node;   // '{' '[' '"' or '0' (anything else)

typedef struct { char *at, *end; Node *nodes; size_t used, most; int deep; } Reader;

static void skip(Reader *r) { while (r->at < r->end && strchr(" \t\r\n", *r->at) && *r->at) r->at++; }

static char *read_string(Reader *r) {
  char *start = ++r->at, *to = start;
  while (r->at < r->end && *r->at != '"') {
    if (*r->at == '\\') {
      if (++r->at >= r->end || !strchr("\"\\/", *r->at) || !*r->at) return NULL;   // paths and hashes need no other escape
    }
    *to++ = *r->at++;
  }
  if (r->at >= r->end) return NULL;
  r->at++;
  *to = 0;
  return start;
}

static Node *read_node(Reader *r) {
  skip(r);
  if (r->at >= r->end || r->used >= r->most || r->deep > 12) return NULL;
  Node *node = &r->nodes[r->used++];
  *node = (Node){0};
  const char open = *r->at;
  if (open == '"') { node->type = '"'; return (node->text = read_string(r)) ? node : NULL; }
  if (open != '{' && open != '[') {
    node->type = '0';
    const char *start = r->at;
    while (r->at < r->end && !strchr(",]} \t\r\n", *r->at)) r->at++;
    return r->at > start ? node : NULL;
  }
  const char shut = open == '{' ? '}' : ']';
  node->type = open;
  r->at++;
  r->deep++;
  Node **tail = &node->first;
  for (int first = 1;; first = 0) {
    skip(r);
    if (r->at < r->end && *r->at == shut) { r->at++; break; }
    if (!first) {
      if (r->at >= r->end || *r->at++ != ',') return NULL;
      skip(r);
    }
    const char *key = NULL;
    if (open == '{') {
      if (r->at >= r->end || *r->at != '"' || !(key = read_string(r))) return NULL;
      skip(r);
      if (r->at >= r->end || *r->at++ != ':') return NULL;
    }
    Node *item = read_node(r);
    if (!item) return NULL;
    item->key = key;
    *tail = item;
    tail = &item->next;
  }
  r->deep--;
  return node;
}

static const Node *get(const Node *node, const char *key) {
  if (!node || node->type != '{') return NULL;
  for (const Node *item = node->first; item; item = item->next) if (!strcmp(item->key, key)) return item;
  return NULL;
}

static const char *text_of(const Node *node, const char *key) {
  const Node *item = get(node, key);
  return item && item->type == '"' ? item->text : "";
}

// a path of the manifest's, below the folder it is put in
static int inside(const char *path) {
  if (!path[0] || path[0] == '/' || strchr(path, '\\') || strchr(path, ':') || strlen(path) > 400) return 0;
  for (const char *part = path; part; part = strchr(part, '/') ? strchr(part, '/') + 1 : NULL) {
    const size_t length = strcspn(part, "/");
    if (!length || (length == 1 && part[0] == '.') || (length == 2 && !strncmp(part, "..", 2))) return 0;
  }
  return 1;
}

// --- files ------------------------------------------------------------------------------------

static uint8_t *read_file(const char *path, size_t *size) {
  struct stat st;
  const int file = open(path, O_RDONLY);
  if (file < 0) { no("%s: %s", path, strerror(errno)); return NULL; }
  uint8_t *data = NULL;
  if (fstat(file, &st) || !S_ISREG(st.st_mode) || st.st_size > FILE_MOST) no("%s isn't a file this can read", path);
  else if (!(data = malloc((size_t)st.st_size + 1))) no("no memory for %s (%lld bytes)", path, (long long)st.st_size);
  else {
    size_t at = 0;
    ssize_t got;
    while (at < (size_t)st.st_size && (got = read(file, data + at, (size_t)st.st_size - at)) > 0) at += (size_t)got;
    if (at != (size_t)st.st_size) { no("%s: %s", path, errno ? strerror(errno) : "it got shorter"); free(data); data = NULL; }
    else { data[at] = 0; *size = at; }
  }
  close(file);
  return data;
}

static int write_file(const char *root, const char *rel, const uint8_t *data, size_t size) {
  char path[PATH_MAX];
  if (snprintf(path, sizeof path, "%s/%s", root, rel) >= (int)sizeof path) return no("%s: the path is too long", rel);
  for (char *cut = path + strlen(root) + 1; (cut = strchr(cut, '/')); cut++) {
    *cut = 0;
    const int made = mkdir(path, 0777);
    const int why = errno;
    if (made && why != EEXIST) return no("%s: %s", path, strerror(why));
    if (!made) chmod(path, 0777);
    *cut = '/';
  }
  const int file = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0777);
  if (file < 0) return no("%s: %s", path, strerror(errno));
  size_t at = 0;
  ssize_t put = 0;
  while (at < size && (put = write(file, data + at, size - at)) > 0) at += (size_t)put;
  const int why = errno;
  fchmod(file, 0777);
  if (close(file) || at != size) return no("%s: %s", path, at != size ? strerror(why) : strerror(errno));
  return 0;
}

// --- the game's archives ----------------------------------------------------------------------
// Respawn's VPK 2.3: <language><name>_dir.vpk lists the files (extension, folder, name, then CRC, preload, archive and
// chunks), <name>_000.vpk and on hold the chunks, each of 1 MiB at most and LZHAM when its two sizes differ.

typedef struct { char name[80]; int loaded, count; struct { uint8_t *data; size_t size; } dir[LANGUAGES]; } Vpk;
typedef struct { const char *game; Vpk vpk[VPKS]; int count; } Game;

static int load_vpk(const Game *game, Vpk *vpk) {
  char folder[PATH_MAX], tail[96], path[PATH_MAX];
  snprintf(folder, sizeof folder, "%s/vpk", game->game);
  snprintf(tail, sizeof tail, "%s_dir.vpk", vpk->name);
  DIR *dir = opendir(folder);
  if (!dir) return no("%s: %s", folder, strerror(errno));
  char names[LANGUAGES][64];
  int count = 0;
  for (struct dirent *item; (item = readdir(dir)) && count < LANGUAGES;) {
    const size_t length = strlen(item->d_name), end = strlen(tail);
    if (length < end || length - end >= sizeof names[0] || strcmp(item->d_name + length - end, tail)) continue;
    // what's in front is the language alone: "client_frontend" is also the end of "englishclient_frontend"
    if (strspn(item->d_name, "abcdefghijklmnopqrstuvwxyz") < length - end) continue;
    snprintf(names[count++], sizeof names[0], "%.*s", (int)(length - end), item->d_name);
  }
  closedir(dir);
  if (!count) return no("this copy of the game has no vpk/...%s", tail);
  for (int i = 1; i < count; i++)   // English first, as the mod's own tool looks
    if (!strcmp(names[i], "english")) { char swap[64]; memcpy(swap, names[0], 64); memcpy(names[0], names[i], 64); memcpy(names[i], swap, 64); }
  for (int i = 0; i < count; i++) {
    snprintf(path, sizeof path, "%s/%s%s", folder, names[i], tail);
    uint8_t *data = read_file(path, &vpk->dir[vpk->count].size);
    if (!data) return 1;
    vpk->dir[vpk->count++].data = data;
    if (vpk->dir[vpk->count - 1].size < 16 || u32(data) != VPK_MAGIC || u16(data + 4) != 2 || u16(data + 6) != 3 ||
        u32(data + 8) > vpk->dir[vpk->count - 1].size - 16)
      return no("%s isn't one of Titanfall 2's archives", path);
  }
  vpk->loaded = 1;
  return 0;
}

static const char *next_text(const uint8_t *data, size_t end, size_t *at) {
  const uint8_t *stop = *at < end ? memchr(data + *at, 0, end - *at) : NULL;
  if (!stop) return NULL;
  const char *text = (const char *)data + *at;
  *at = (size_t)(stop - data) + 1;
  return text;
}

// The file's entry (its CRC on) in a list: 1 found, 0 not there, -1 the list is broken.
static int find_entry(const uint8_t *data, size_t size, const char *want, size_t *found) {
  const size_t end = 16 + u32(data + 8);
  size_t at = 16;
  (void)size;
  for (;;) {
    const char *extension = next_text(data, end, &at);
    if (!extension) return -1;
    if (!extension[0]) return 0;
    for (;;) {
      const char *folder = next_text(data, end, &at);
      if (!folder) return -1;
      if (!folder[0]) break;
      for (;;) {
        const char *name = next_text(data, end, &at);
        if (!name) return -1;
        if (!name[0]) break;
        const size_t entry = at;
        if (end - at < 8 || u16(data + at + 4)) return -1;   // no preloaded bytes in this game
        for (at += 8;;) {
          if (end - at < 32) return -1;
          at += 32;
          if (u16(data + at - 2) == 0xffff) break;
        }
        char path[1024];
        snprintf(path, sizeof path, "%s%s%s.%s", strcmp(folder, " ") ? folder : "", strcmp(folder, " ") ? "/" : "", name, extension);
        if (!strcmp(path, want)) { *found = entry; return 1; }
      }
    }
  }
}

static uint8_t *unpack(const Game *game, const Vpk *vpk, const uint8_t *data, size_t end, size_t at, const char *want, size_t *size) {
  const uint32_t crc = u32(data + at), archive = u16(data + at + 6);
  uint64_t total = 0;
  size_t chunks = 0;
  for (size_t i = at + 8;; i += 32) {
    total += u64(data + i + 22);
    chunks++;
    if (u64(data + i + 22) > CHUNK || u64(data + i + 14) > 2 * CHUNK || total > FILE_MOST) { no("%s in %s has a chunk of the wrong size", want, vpk->name); return NULL; }
    if (u16(data + i + 30) == 0xffff) break;
  }
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/vpk/%s_%03u.vpk", game->game, vpk->name, archive);
  if (archive == 0x7fff) { no("%s keeps %s inside its list, which isn't read here", vpk->name, want); return NULL; }
  (void)end;
  const int file = open(path, O_RDONLY);
  if (file < 0) { no("%s: %s", path, strerror(errno)); return NULL; }
  uint8_t *out = malloc((size_t)total + 1), *packed = malloc(2 * CHUNK);
  int bad = !out || !packed ? no("no memory for %s (%llu bytes)", want, (unsigned long long)total) : 0;
  size_t done = 0;
  for (size_t k = 0; k < chunks && !bad; k++) {
    const uint8_t *chunk = data + at + 8 + k * 32;
    const uint64_t from = u64(chunk + 6), in = u64(chunk + 14), of = u64(chunk + 22);
    uint8_t *into = in == of ? out + done : packed;
    size_t got = 0;
    ssize_t n = 0;
    while (got < in && (n = pread(file, into + got, (size_t)in - got, (off_t)(from + got))) > 0) got += (size_t)n;
    if (got != in) bad = no("%s ends before %s does: check the game's files", path, want);
    else if (in != of && gv_lzham(out + done, (size_t)of, packed, (size_t)in)) bad = no("%s in %s doesn't unpack: check the game's files", want, path);
    done += (size_t)of;
  }
  free(packed);
  close(file);
  if (!bad && crc32_of(out, done) != crc) bad = no("%s in %s is damaged: check the game's files", want, path);
  if (bad) { free(out); return NULL; }
  *size = done;
  return out;
}

// A source of the manifest's, out of whichever language's list has the bytes the mod was made with.
static uint8_t *read_source(Game *game, const Node *source, size_t *size) {
  const char *name = text_of(source, "vpk"), *path = text_of(source, "path"), *sha = text_of(source, "sha256");
  if (!name[0] || strlen(name) >= sizeof game->vpk[0].name || strpbrk(name, "/\\") || !path[0] || strlen(sha) != 64) { no("the mod's list has a source without its place"); return NULL; }
  Vpk *vpk = NULL;
  for (int i = 0; i < game->count && !vpk; i++) if (!strcmp(game->vpk[i].name, name)) vpk = &game->vpk[i];
  if (!vpk) {
    if (game->count == VPKS) { no("the mod's list names more than %d archives", VPKS); return NULL; }
    vpk = &game->vpk[game->count++];
    snprintf(vpk->name, sizeof vpk->name, "%s", name);
  }
  if (!vpk->loaded && load_vpk(game, vpk)) return NULL;
  int there = 0;
  for (int i = 0; i < vpk->count; i++) {
    size_t at = 0;
    const int found = find_entry(vpk->dir[i].data, vpk->dir[i].size, path, &at);
    if (found < 0) { no("the list of %s is damaged: check the game's files", name); return NULL; }
    if (!found) continue;
    there = 1;
    uint8_t *data = unpack(game, vpk, vpk->dir[i].data, vpk->dir[i].size, at, path, size);
    if (!data) return NULL;
    char got[65];
    sha256_text(data, *size, got);
    if (!strcmp(got, sha)) return data;
    free(data);
  }
  if (there) no("%s in %s isn't the version the mod was made for: update the game, then try again", path, name);
  else no("%s has no %s: update the game, then try again", name, path);
  return NULL;
}

// --- bsdiff -----------------------------------------------------------------------------------

static int64_t offt(const uint8_t *p) {   // bsdiff's own: the sign is the top bit
  const uint64_t v = u64(p), most = v & INT64_MAX;
  return v >> 63 ? -(int64_t)most : (int64_t)most;
}

// one bzip2 stream, which may come out at `most` bytes at most
static uint8_t *bunzip(const uint8_t *in, size_t in_size, size_t most, size_t *size) {
  uint8_t *out = malloc(most + 1);
  unsigned int got = (unsigned int)most;
  if (out && BZ2_bzBuffToBuffDecompress((char *)out, &got, (char *)(uintptr_t)in, (unsigned int)in_size, 0, 0) == BZ_OK) { *size = got; return out; }
  free(out);
  return NULL;
}

static uint8_t *patch(const uint8_t *old, size_t old_size, const uint8_t *diff, size_t diff_size, size_t *size, const char *name) {
  if (diff_size < 32 || memcmp(diff, "BSDIFF40", 8)) { no("the mod's %s.bsdiff isn't a patch", name); return NULL; }
  const uint64_t steps_size = u64(diff + 8), add_size = u64(diff + 16), want = u64(diff + 24);
  if (steps_size > diff_size - 32 || add_size > diff_size - 32 - steps_size || want > FILE_MOST) { no("the mod's %s.bsdiff is damaged", name); return NULL; }
  const uint8_t *body = diff + 32;
  size_t steps_n = 0, add_n = 0, extra_n = 0;
  uint8_t *steps = bunzip(body, (size_t)steps_size, 24 * 65536, &steps_n);
  uint8_t *add = bunzip(body + steps_size, (size_t)add_size, (size_t)want, &add_n);
  uint8_t *extra = bunzip(body + steps_size + add_size, diff_size - 32 - (size_t)steps_size - (size_t)add_size, (size_t)want, &extra_n);
  uint8_t *out = malloc((size_t)want + 1);
  int64_t from = 0;
  size_t to = 0, a = 0, e = 0, s = 0;
  int good = steps && add && extra && out;
  while (good && to < want) {
    if (steps_n - s < 24) { good = 0; break; }
    const int64_t mix = offt(steps + s), copy = offt(steps + s + 8), seek = offt(steps + s + 16);
    s += 24;
    if (mix < 0 || copy < 0 || (uint64_t)mix > want - to || (uint64_t)mix > add_n - a) { good = 0; break; }
    for (int64_t i = 0; i < mix; i++) out[to + (size_t)i] = add[a + (size_t)i] + (from + i >= 0 && from + i < (int64_t)old_size ? old[from + i] : 0);
    to += (size_t)mix;
    a += (size_t)mix;
    if ((uint64_t)copy > want - to || (uint64_t)copy > extra_n - e || seek > (int64_t)FILE_MOST || seek < -(int64_t)FILE_MOST) { good = 0; break; }
    memcpy(out + to, extra + e, (size_t)copy);
    to += (size_t)copy;
    e += (size_t)copy;
    from += mix + seek;
    if (from > (int64_t)FILE_MOST * 4 || from < -(int64_t)FILE_MOST * 4) { good = 0; break; }
  }
  free(steps);
  free(add);
  free(extra);
  if (!good) { free(out); no("the mod's %s.bsdiff is damaged", name); return NULL; }
  *size = (size_t)want;
  return out;
}

// --- the results ------------------------------------------------------------------------------

typedef struct { const char *out; const Node *outputs; GvVpkPatchDone *done; } Results;

static int put(const Results *results, const char *rel, const uint8_t *data, size_t size) {
  char got[65];
  const char *want = text_of(results->outputs, rel);
  sha256_text(data, size, got);
  if (strcmp(got, want)) return no("%s didn't come out as the mod's list says", rel);
  if (write_file(results->out, rel, data, size)) return 1;
  results->done->files++;
  results->done->bytes += size;
  return 0;
}

typedef struct { uint8_t *data; size_t size, room; } Bytes;

static int add_bytes(Bytes *b, const void *data, size_t size) {
  if (b->size + size > b->room) {
    const size_t room = (b->size + size) * 2;
    uint8_t *more = room <= FILE_MOST * 2ull ? realloc(b->data, room) : NULL;
    if (!more) return no("no memory for a small archive of the mod's");
    b->data = more;
    b->room = room;
  }
  memcpy(b->data + b->size, data, size);
  b->size += size;
  return 0;
}

static int add_number(Bytes *b, uint64_t value, int bytes) {
  uint8_t text[8];
  for (int i = 0; i < bytes; i++) text[i] = (uint8_t)(value >> 8 * i);
  return add_bytes(b, text, (size_t)bytes);
}

typedef struct { const Node *source; char extension[32], folder[300], name[120]; } Packed;

static int packed_order(const void *left, const void *right) {
  const Packed *a = left, *b = right;
  int by = strcmp(a->extension, b->extension);
  if (!by) by = strcmp(a->folder, b->folder);
  return by ? by : strcmp(a->name, b->name);
}

static int split(Packed *file, const char *path) {
  const char *slash = strrchr(path, '/'), *base = slash ? slash + 1 : path, *dot = strrchr(base, '.');
  if (!dot || strlen(dot + 1) >= sizeof file->extension || (size_t)(dot - base) >= sizeof file->name || (slash && (size_t)(slash - path) >= sizeof file->folder)) return 1;
  snprintf(file->extension, sizeof file->extension, "%s", dot + 1);
  snprintf(file->folder, sizeof file->folder, "%.*s", slash ? (int)(slash - path) : 1, slash ? path : " ");
  snprintf(file->name, sizeof file->name, "%.*s", (int)(dot - base), base);
  return 0;
}

// The mod's archive of files it takes as they are: stored, flags 0x101, as its own tool writes it. The data goes in the
// order of the paths, the list in the order of extension, folder and name.
static int by_path(const void *left, const void *right) { return strcmp((*(const Node *const *)left)->key, (*(const Node *const *)right)->key); }

static int build_vpk(Game *game, const Results *results, const Node *vpk) {
  const char *name = text_of(vpk, "name"), *folder = text_of(vpk, "output");
  const Node *files = get(vpk, "files");
  enum { MOST = 64 };
  if (!inside(name) || strchr(name, '/') || strlen(name) > 80 || !inside(folder) || !files || files->type != '{' || !files->first) return no("the mod's list has an archive without its files");
  const Node *order[MOST];
  static Packed packed[MOST];
  struct { uint32_t crc; size_t at, size; } where[MOST];
  int count = 0;
  for (const Node *file = files->first; file; file = file->next) {
    if (count == MOST) return no("the mod's list has an archive of more than %d files", MOST);
    order[count++] = file;
  }
  qsort(order, (size_t)count, sizeof order[0], by_path);
  Bytes data = {0}, list = {0}, tree = {0};
  int bad = 0;
  for (int i = 0; i < count && !bad; i++) {
    size_t size = 0;
    uint8_t *source = read_source(game, order[i], &size);
    if (!source) { bad = 1; break; }
    if (!size) bad = no("%s is empty", order[i]->key);
    where[i].crc = crc32_of(source, size);
    where[i].at = data.size;
    where[i].size = size;
    packed[i].source = order[i];
    if (!bad) bad = split(&packed[i], order[i]->key) ? no("%s doesn't fit an archive", order[i]->key) : add_bytes(&data, source, size);
    free(source);
  }
  if (!bad) qsort(packed, (size_t)count, sizeof packed[0], packed_order);
  for (int i = 0; i < count && !bad; i++) {
    const Packed *file = &packed[i], *before = i ? &packed[i - 1] : NULL;
    const int extension = !before || strcmp(before->extension, file->extension), path = extension || strcmp(before->folder, file->folder);
    int k = 0;
    while (order[k] != file->source) k++;
    if (before && path) bad |= add_number(&tree, 0, 1);
    if (before && extension) bad |= add_number(&tree, 0, 1);
    if (extension) bad |= add_bytes(&tree, file->extension, strlen(file->extension) + 1);
    if (path) bad |= add_bytes(&tree, file->folder, strlen(file->folder) + 1);
    bad |= add_bytes(&tree, file->name, strlen(file->name) + 1);
    bad |= add_number(&tree, where[k].crc, 4) | add_number(&tree, 0, 2) | add_number(&tree, 0, 2);
    for (size_t at = 0; at < where[k].size && !bad; at += CHUNK) {
      const size_t size = where[k].size - at < CHUNK ? where[k].size - at : CHUNK;
      if (at) bad |= add_number(&tree, 0, 2);
      bad |= add_number(&tree, 0x101, 4) | add_number(&tree, 0, 2) | add_number(&tree, where[k].at + at, 8) | add_number(&tree, size, 8) | add_number(&tree, size, 8);
    }
    bad |= add_number(&tree, 0xffff, 2);
  }
  if (!bad) bad = add_number(&tree, 0, 3);
  if (!bad) bad = add_number(&list, VPK_MAGIC, 4) | add_number(&list, 2, 2) | add_number(&list, 3, 2) | add_number(&list, tree.size, 4) | add_number(&list, 0, 4) | add_bytes(&list, tree.data, tree.size);
  char rel[600];
  if (!bad) {
    snprintf(rel, sizeof rel, "%s/%s_000.vpk", folder, name);
    bad = put(results, rel, data.data, data.size);
  }
  if (!bad) {
    snprintf(rel, sizeof rel, "%s/english%s_dir.vpk", folder, name);
    bad = put(results, rel, list.data, list.size);
  }
  free(data.data);
  free(list.data);
  free(tree.data);
  return bad;
}

static int run(Game *game, const char *patches, const Results *results, const Node *list, void (*said)(unsigned long long, unsigned long long)) {
  const Node *files = get(list, "files"), *vpks = get(list, "vpks");
  unsigned long long total = 0, at = 0;
  if (!files || files->type != '[' || !results->outputs || results->outputs->type != '{') return no("the mod's list has no files");
  for (const Node *file = files->first; file; file = file->next) total++;
  for (const Node *vpk = vpks ? vpks->first : NULL; vpk; vpk = vpk->next) total++;
  if (said) said(0, total);
  for (const Node *file = files->first; file; file = file->next) {
    const char *rel = text_of(file, "output");
    if (!inside(rel)) return no("the mod's list has a file outside its folder");
    char path[PATH_MAX];
    if (snprintf(path, sizeof path, "%s/%s.bsdiff", patches, rel) >= (int)sizeof path) return no("%s: the path is too long", rel);
    size_t old_size = 0, diff_size = 0, size = 0;
    uint8_t *old = read_source(game, get(file, "source"), &old_size);
    uint8_t *diff = old ? read_file(path, &diff_size) : NULL;
    uint8_t *made = diff ? patch(old, old_size, diff, diff_size, &size, rel) : NULL;
    const int bad = !made || put(results, rel, made, size);
    free(old);
    free(diff);
    free(made);
    if (bad) return 1;
    if (said) said(++at, total);
  }
  for (const Node *vpk = vpks ? vpks->first : NULL; vpk; vpk = vpk->next) {
    if (build_vpk(game, results, vpk)) return 1;
    if (said) said(++at, total);
  }
  return 0;
}

int gv_vpkpatch(const char *game, const char *patches, const char *out, void (*said)(unsigned long long, unsigned long long),
                GvVpkPatchDone *done, char *error, size_t error_size) {
  char path[PATH_MAX];
  size_t size = 0;
  g_error = error;
  g_error_size = error_size;
  *done = (GvVpkPatchDone){0, 0};
  snprintf(path, sizeof path, "%s/manifest.json", patches);
  uint8_t *text = read_file(path, &size);
  if (!text) return 1;
  Reader reader = {.at = (char *)text, .end = (char *)text + size, .most = size / 4 + 16};
  reader.nodes = calloc(reader.most, sizeof *reader.nodes);
  const Node *list = reader.nodes ? read_node(&reader) : NULL;
  Game *state = calloc(1, sizeof *state);
  int bad = !list || !state ? no("the mod's patches/manifest.json can't be read") : 0;
  if (!bad) {
    state->game = game;
    const Results results = {out, get(list, "outputs"), done};
    bad = run(state, patches, &results, list, said);
  }
  for (int i = 0; state && i < state->count; i++)
    for (int k = 0; k < state->vpk[i].count; k++) free(state->vpk[i].dir[k].data);
  free(state);
  free(reader.nodes);
  free(text);
  return bad;
}
