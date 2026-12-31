// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// What Ghost VR's interface can't do from JavaScript: pictures, root's files, the console's title
// services. On the console this is a loader payload: the app (engine/gv_bridge.cpp) sends it to
// 127.0.0.1:9021, and the rest of that connection is its standard input and output, as PS5 React's
// pkg-installer works. On the Mac the same file is a command the dev bridge runs (tests/app).
//
// Request: "GVT1", the verb, then key=value lines, then an empty line.
// Answer lines: "p <done> <total>" while it works, then "ok <json>" or "fail <reason>".
//
//   art     out, color, [cover], [hero], [title] icon0.png, pic0/pic1 .png + .dds in out (+ /user/appmeta/<title>)
//   copy    from, to, [names]                   the folder, each file written whole, all 777 (names: only these files of it)
//   allow   list, titles                        the helper's allow-list, owned by root
//   remove  title                               takes a title out of the console's inventory
//   rmtree  path                                deletes a folder; links are removed, not followed
//   launch  title, [wait]                       starts a title (a tile or a PS5 game) once `wait` has closed
//   exports out                                 PS VR2 library exports by NID from the kernel, for PS5XR
//   crashes out, [from]                         each game's crash block from the kernel log, one file each
//   titles  ids, out, [root]                    installed titles' names from their param.sfo, as JSON in out
//   shots   titles, out, list, [root]           the titles' screenshots with small JPEGs, as JSON in list (reports)
//   shot    path, titles, out, [root]           one of them as a JPEG to send, base64 text in out (reports)
//   modinfo, modput, modout, modmark            PS5 game file mods (gv_mod.h)
//   vpkpatch game, patches, out                 a mod's files made from the game's own archives (gv_vpkpatch.c)
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_THREAD_LOCALS
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
#include "dds.h"      // home screen backgrounds as BC7 DDS (pic0.dds / pic1.dds)
#include "JXRGlue.h"   // jxrlib (third_party/jxrlib, BSD-2-Clause): the PS5's clip thumbnails are JPEG XR
#include "gv_ownmem.h" // a program may read its own memory through a handle on itself (kernelbase.dll)
#include "gv_ownwrite.h" // and write it (kernelbase.dll)
#include "gv_unixcall.h" // code scanners stay out of the PS5's own modules (ntdll.dll)
#include "gv_gles32.h" // a game may ask Mesa's WGL for OpenGL ES 3.2 (libgallium_wgl.dll)
#include "gv_unbind.h" // SteamStub (Steam DRM) unwrap for a player's own copy (gv_unbind.h + gv_aes256.h)
#include "gv_unpack7z.h" // a 7z the app's own unpacker refuses for memory (gv_unpack7z.c, third_party/lzma)
#include "gv_vpkpatch.h" // files a mod makes from the player's own Titanfall 2 (gv_vpkpatch.c, third_party/bzip2 + lzham)

#define MAX_KEYS 16

static struct { char key[32]; char value[PATH_MAX * 2]; } keys[MAX_KEYS];
static int key_count;

static const char *arg(const char *key) {
  for (int i = 0; i < key_count; i++)
    if (!strcmp(keys[i].key, key)) return keys[i].value;
  return "";
}

static int quiet;   // the app that asked has closed, so there's nobody to answer

static void say(const char *format, ...) {
  char line[1024];
  if (quiet) return;
  va_list list;
  va_start(list, format);
  int length = vsnprintf(line, sizeof line - 1, format, list);
  va_end(list);
  if (length < 0) return;
  if (length > (int)sizeof line - 2) length = sizeof line - 2;
  line[length++] = '\n';
  if (write(STDOUT_FILENO, line, (size_t)length) < 0) _exit(1);
}

static int fail(const char *format, ...) {
  char reason[512];
  va_list list;
  va_start(list, format);
  vsnprintf(reason, sizeof reason, format, list);
  va_end(list);
  say("fail %s", reason);
  return 1;
}

static int read_line(char *line, size_t capacity) {
  size_t length = 0;
  for (;;) {
    char byte;
    if (read(STDIN_FILENO, &byte, 1) != 1) return 0;
    if (byte == '\n') { line[length] = 0; return 1; }
    if (length + 1 >= capacity) return 0;
    line[length++] = byte;
  }
}

// --- pictures --------------------------------------------------------------------------------

typedef struct { int w, h; unsigned char *rgb; } Picture;

// A file's picture on black, or an empty one.
static Picture load(const char *path) {
  Picture picture = {0, 0, NULL};
  int channels;
  if (!path[0]) return picture;
  unsigned char *rgba = stbi_load(path, &picture.w, &picture.h, &channels, 4);
  if (!rgba) { picture.w = picture.h = 0; return picture; }
  const size_t pixels = (size_t)picture.w * (size_t)picture.h;
  picture.rgb = malloc(pixels * 3);
  for (size_t i = 0; picture.rgb && i < pixels; i++) {
    const unsigned a = rgba[i * 4 + 3];
    for (int c = 0; c < 3; c++) picture.rgb[i * 3 + c] = (unsigned char)(rgba[i * 4 + c] * a / 255);
  }
  stbi_image_free(rgba);
  if (!picture.rgb) picture.w = picture.h = 0;
  return picture;
}

static Picture blank(int w, int h) {
  Picture picture = {w, h, calloc((size_t)w * (size_t)h, 3)};
  return picture;
}

// src over the whole of dst, keeping its shape: the centre part that fills dst, averaged going down
// and blended between pixels going up.
static void fill(Picture *dst, const Picture *src) {
  const double scale = (double)dst->w / src->w > (double)dst->h / src->h ? (double)dst->w / src->w : (double)dst->h / src->h;
  const double step = 1.0 / scale, left = (src->w - dst->w * step) / 2, top = (src->h - dst->h * step) / 2;
  for (int y = 0; y < dst->h; y++) {
    for (int x = 0; x < dst->w; x++) {
      unsigned char *out = dst->rgb + ((size_t)y * dst->w + x) * 3;
      const double sx = left + x * step, sy = top + y * step;
      if (step > 1) {
        int x0 = (int)sx, y0 = (int)sy, x1 = (int)(sx + step), y1 = (int)(sy + step);
        if (x1 > src->w) x1 = src->w;
        if (y1 > src->h) y1 = src->h;
        unsigned sum[3] = {0, 0, 0}, count = 0;
        for (int j = y0; j < y1; j++)
          for (int i = x0; i < x1; i++, count++)
            for (int c = 0; c < 3; c++) sum[c] += src->rgb[((size_t)j * src->w + i) * 3 + c];
        for (int c = 0; c < 3; c++) out[c] = count ? (unsigned char)(sum[c] / count) : 0;
      } else {
        int x0 = (int)sx, y0 = (int)sy, x1 = x0 + 1 < src->w ? x0 + 1 : x0, y1 = y0 + 1 < src->h ? y0 + 1 : y0;
        const double fx = sx - x0, fy = sy - y0;
        for (int c = 0; c < 3; c++) {
          const unsigned char *row0 = src->rgb + (size_t)y0 * src->w * 3, *row1 = src->rgb + (size_t)y1 * src->w * 3;
          const double a = row0[x0 * 3 + c] * (1 - fx) + row0[x1 * 3 + c] * fx;
          const double b = row1[x0 * 3 + c] * (1 - fx) + row1[x1 * 3 + c] * fx;
          out[c] = (unsigned char)(a * (1 - fy) + b * fy);
        }
      }
    }
  }
}

// Top to bottom from the type colour to near black, for a game with no art.
static void plate(Picture *dst, const unsigned char color[3]) {
  for (int y = 0; y < dst->h; y++) {
    const double k = 0.55 * (1 - (double)y / dst->h) + 0.08;
    for (int x = 0; x < dst->w; x++)
      for (int c = 0; c < 3; c++) dst->rgb[((size_t)y * dst->w + x) * 3 + c] = (unsigned char)(color[c] * k);
  }
}

static void darken(Picture *picture, double k) {
  const size_t bytes = (size_t)picture->w * picture->h * 3;
  for (size_t i = 0; i < bytes; i++) picture->rgb[i] = (unsigned char)(picture->rgb[i] * k);
}

static void png_bytes(void *context, void *data, int size) {
  if (write(*(int *)context, data, (size_t)size) != size) *(int *)context = -1;
}

// --- 14.23's owners ------------------------------------------------------------------------------
// On 14.23 a payload is user 0 without root's override, so a folder the app made 0755 refused gv-tool a file
// ("copy: .../drive_c/windows/system32/version.dll: Permission denied", 12-24), as a folder a game made 0755
// refuses gv-tool what's in it; but a payload may chmod any folder. A create or removal refused there opens the
// folder to everyone, as Ghost VR makes its own (PS5 React's shared_files.hpp), and is tried once more.
// Only Ghost VR's folders, under /data, on the console; the Mac build (the preview's, tests/fw1423) takes any.
static int open_up(const char *folder) {
#ifdef GV_CONSOLE
  if (strncmp(folder, "/data/", 6)) return 0;
#endif
  return chmod(folder, 0777) == 0;
}

static int open_up_parent(const char *path) {
  char folder[PATH_MAX];
  snprintf(folder, sizeof folder, "%s", path);
  char *slash = strrchr(folder, '/');
  if (!slash || slash == folder) return 0;
  *slash = 0;
  return open_up(folder);
}

// A .part file of ours, made new: one left by someone else that can't be opened goes first.
static int create_part(const char *part, mode_t mode) {
  int fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, mode);
  if (fd < 0 && errno == EACCES && open_up_parent(part)) {
    fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0 && errno == EACCES && unlink(part) == 0) fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, mode);
  }
  return fd;
}

static int make_folder(const char *path, mode_t mode) {
  const int status = mkdir(path, mode);
  return status != 0 && errno == EACCES && open_up_parent(path) ? mkdir(path, mode) : status;
}

static int take_away(const char *path, int folder) {
  const int status = folder ? rmdir(path) : unlink(path);
  if (status == 0 || errno != EACCES || !open_up_parent(path)) return status;
  return folder ? rmdir(path) : unlink(path);
}

// Written beside its name and renamed in, open to every user: the console's services read it.
static int save_png(const char *folder, const char *name, const Picture *picture) {
  char path[PATH_MAX], part[PATH_MAX];
  snprintf(path, sizeof path, "%s/%s", folder, name);
  snprintf(part, sizeof part, "%s.part", path);
  int fd = create_part(part, 0777);
  if (fd < 0) return -1;
  const int file = fd;
  const int ok = stbi_write_png_to_func(png_bytes, &fd, picture->w, picture->h, 3, picture->rgb, picture->w * 3);
  close(file);
  if (!ok || fd < 0 || chmod(part, 0777) != 0 || rename(part, path) != 0) { unlink(part); return -1; }
  return 0;
}

// Written beside its name and renamed in, like save_png.
static int save_bytes(const char *folder, const char *name, const unsigned char *data, size_t size) {
  char path[PATH_MAX], part[PATH_MAX];
  snprintf(path, sizeof path, "%s/%s", folder, name);
  snprintf(part, sizeof part, "%s.part", path);
  int fd = create_part(part, 0777);
  if (fd < 0) return -1;
  size_t done = 0;
  while (done < size) {
    const ssize_t n = write(fd, data + done, size - done);
    if (n <= 0) break;
    done += (size_t)n;
  }
  close(fd);
  if (done != size || chmod(part, 0777) != 0 || rename(part, path) != 0) { unlink(part); return -1; }
  return 0;
}

static int color_of(const char *text, unsigned char color[3]) {
  unsigned value;
  if (text[0] != '#' || sscanf(text + 1, "%6x", &value) != 1) return 0;
  color[0] = (unsigned char)(value >> 16);
  color[1] = (unsigned char)(value >> 8);
  color[2] = (unsigned char)value;
  return 1;
}

static int do_art(void) {
  unsigned char color[3];
  const char *out = arg("out");
  if (!out[0] || !color_of(arg("color"), color)) return fail("art: out and color are needed");
  Picture cover = load(arg("cover")), hero = load(arg("hero"));
  Picture icon = blank(512, 512), wide = blank(1920, 1080);
  if (!icon.rgb || !wide.rgb) return fail("art: out of memory");
  say("p 0 4");
  if (cover.rgb) fill(&icon, &cover);
  else plate(&icon, color);
  if (save_png(out, "icon0.png", &icon)) return fail("art: can't write icon0.png in %s: %s", out, strerror(errno));
  say("p 1 4");
  if (hero.rgb) fill(&wide, &hero);
  else if (cover.rgb) { fill(&wide, &cover); darken(&wide, 0.45); }
  else plate(&wide, color);
  if (save_png(out, "pic0.png", &wide)) return fail("art: can't write pic0.png in %s: %s", out, strerror(errno));
  say("p 2 4");
  if (save_png(out, "pic1.png", &wide)) return fail("art: can't write pic1.png in %s: %s", out, strerror(errno));
  // The background Home shows behind the focused tile and while it starts: a DDS like a retail install's
  // (dds.h). Made from the source at 4K, not from the 1080p PNG.
  say("p 3 4");
  Picture big = blank(3840, 2160);
  if (!big.rgb) return fail("art: out of memory");
  if (hero.rgb) fill(&big, &hero);
  else if (cover.rgb) { fill(&big, &cover); darken(&big, 0.45); }
  else plate(&big, color);
  size_t dds_size = 0;
  unsigned char *dds = dds_encode(big.rgb, big.w, big.h, &dds_size);
  free(big.rgb);
  if (!dds) return fail("art: out of memory");
  const int written = save_bytes(out, "pic0.dds", dds, dds_size) == 0 && save_bytes(out, "pic1.dds", dds, dds_size) == 0;
  if (!written) { free(dds); return fail("art: can't write pic0.dds in %s: %s", out, strerror(errno)); }
  // An installed tile: Home reads its copy in /user/appmeta, which ShadowMount fills at install only, so the
  // new pictures go there too (as Game Updater refreshes its own tile).
  const char *title = arg("title");
  int meta = 0;
  if (title[0]) {
    char folder[PATH_MAX];
    struct stat st;
    snprintf(folder, sizeof folder, "/user/appmeta/%s", title);
    if (stat(folder, &st) == 0 && S_ISDIR(st.st_mode)) {
      meta = save_bytes(folder, "pic0.dds", dds, dds_size) == 0 && save_bytes(folder, "pic1.dds", dds, dds_size) == 0
          ? 1 : -1;
      if (meta > 0) {
        if (save_png(folder, "pic0.png", &wide) || save_png(folder, "pic1.png", &wide) || save_png(folder, "icon0.png", &icon))
          meta = -1;
      }
    }
  }
  free(dds);
  say("ok {\"cover\":%s,\"hero\":%s,\"dds\":true,\"appmeta\":%s}", cover.rgb ? "true" : "false",
      hero.rgb ? "true" : "false", meta > 0 ? "\"written\"" : meta < 0 ? "\"failed\"" : "null");
  return 0;
}

// --- files -----------------------------------------------------------------------------------

static unsigned long done_count;

static void tick(void) {
  if (++done_count % 256 == 0) say("p %lu 0", done_count);
}

// Whole files only: a run stopped half way leaves a .part, never a short file under the real name.
static int copy_file(const char *from, const char *to) {
  static char buffer[1 << 20];
  char part[PATH_MAX];
  snprintf(part, sizeof part, "%s.part", to);
  int in = open(from, O_RDONLY), out = in < 0 ? -1 : create_part(part, 0777);
  ssize_t count = 0;
  int ok = out >= 0;
  while (ok && (count = read(in, buffer, sizeof buffer)) > 0) ok = write(out, buffer, (size_t)count) == count;
  if (count < 0) ok = 0;
  if (in >= 0) close(in);
  if (out >= 0) close(out);
  if (ok) ok = chmod(part, 0777) == 0 && rename(part, to) == 0;
  return ok ? 0 : -1;
}

// The console's drives have no hard links (EOPNOTSUPP), so every tile has its own files. Everything
// is copied every time: a size check would miss a same-size update.
static int copy_tree(const char *from, const char *to) {
  DIR *dir = opendir(from);
  if (!dir) return -1;
  if (make_folder(to, 0777) != 0 && errno != EEXIST) { closedir(dir); return -1; }
  chmod(to, 0777);
  int status = 0;
  for (struct dirent *entry; status == 0 && (entry = readdir(dir));) {
    if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
    char source[PATH_MAX], target[PATH_MAX];
    struct stat info;
    snprintf(source, sizeof source, "%s/%s", from, entry->d_name);
    snprintf(target, sizeof target, "%s/%s", to, entry->d_name);
    if (lstat(source, &info) != 0) { status = -1; break; }
    if (S_ISDIR(info.st_mode)) { status = copy_tree(source, target); continue; }
    if (!S_ISREG(info.st_mode)) continue;
    if (copy_file(source, target) != 0) status = -1;
    tick();
  }
  closedir(dir);
  return status;
}

static int do_copy(void) {
  if (!arg("from")[0] || !arg("to")[0]) return fail("copy: from and to are needed");
  // Only these, into a folder that is there already: the console's own copy of an app's pictures.
  if (arg("names")[0]) {
    char names[512], *rest = NULL;
    snprintf(names, sizeof names, "%s", arg("names"));
    for (char *name = strtok_r(names, " ", &rest); name; name = strtok_r(NULL, " ", &rest)) {
      char source[PATH_MAX], target[PATH_MAX];
      if (strchr(name, '/')) return fail("copy: %s is not a file's name", name);
      snprintf(source, sizeof source, "%s/%s", arg("from"), name);
      snprintf(target, sizeof target, "%s/%s", arg("to"), name);
      if (access(source, R_OK) != 0) continue;
      if (copy_file(source, target) != 0) return fail("copy: %s: %s", target, strerror(errno));
      tick();
    }
    say("ok {\"files\":%lu}", done_count);
    return 0;
  }
  if (copy_tree(arg("from"), arg("to")) != 0) return fail("copy: %s to %s: %s", arg("from"), arg("to"), strerror(errno));
  say("ok {\"files\":%lu}", done_count);
  return 0;
}

static void unpack_said(unsigned long long done, unsigned long long total) { say("p %llu %llu", done, total); }

// A 7z the app can't unpack in its own heap (PS5 React stops at 64 MiB of decoder windows), here in a process of its
// own. limit= caps the unpacked size, as Archives.extract's maxBytes does; the answer says the memory it took.
static int do_unpack7z(void) {
  if (!arg("from")[0] || !arg("to")[0]) return fail("unpack7z: from and to are needed");
  const unsigned long long limit = arg("limit")[0] ? strtoull(arg("limit"), NULL, 10) : 8ULL << 30;
  const GvUnpack7zHow how = {make_folder, create_part, unpack_said};
  GvUnpack7zDone done;
  char error[512];
  if (gv_unpack7z(arg("from"), arg("to"), limit, &how, &done, error, sizeof error)) return fail("%s", error);
  say("ok {\"files\":%llu,\"bytes\":%llu,\"memory\":%llu}", done.files, done.bytes, done.memory);
  return 0;
}

// The files CircuitLord's Titanfall 2 VR makes from the game's own archives, each held to the mod's SHA-256.
static int do_vpkpatch(void) {
  if (!arg("game")[0] || !arg("patches")[0] || !arg("out")[0]) return fail("vpkpatch: game, patches and out are needed");
  GvVpkPatchDone done;
  char error[1024];
  make_folder(arg("out"), 0777);
  if (gv_vpkpatch(arg("game"), arg("patches"), arg("out"), unpack_said, &done, error, sizeof error)) return fail("%s", error);
  say("ok {\"files\":%llu,\"bytes\":%llu}", done.files, done.bytes);
  return 0;
}

// What a Windows program draws with, from its import table, as Playden's probe does: an OpenGL game
// needs Mesa in its Wine prefix. Reads only the headers and the table, so a 130 MB program is no slower.
static uint32_t read_u32(const uint8_t *at) { return at[0] | at[1] << 8 | at[2] << 16 | (uint32_t)at[3] << 24; }
static uint32_t read_u16(const uint8_t *at) { return at[0] | at[1] << 8; }

static off_t pe_offset(const uint8_t *sections, unsigned count, uint32_t rva) {
  for (unsigned i = 0; i < count; i++) {
    const uint8_t *section = sections + i * 40;
    const uint32_t start = read_u32(section + 12), size = read_u32(section + 8);
    if (rva >= start && rva < start + size) return (off_t)read_u32(section + 20) + (rva - start);
  }
  return -1;
}

// Unreal's bootstrap (the small <Game>.exe in a packaged game's folder) names the program it starts and that program's
// arguments in two RCDATA resources, 201 and 202 (UTF-16 strings, BootstrapPackagedGame). The install follows them as
// the bootstrap would, instead of guessing by name: Ziggy's Cosmic Adventures (546, 553, 559) has both
// Ziggy/Binaries/Win64/ZiggyGame.exe and ZiggyGame-Win64-Shipping.exe, and both stopped at "Failed to open descriptor file".
// Writes the string as UTF-8 with / for \; "" when the program has no such resource.
static void rcdata_string(int file, const uint8_t *head, uint32_t got, uint32_t pe, uint32_t id, char *out, size_t size) {
  out[0] = 0;
  const int wide = read_u16(head + pe + 24) == 0x20b;
  const unsigned count = read_u16(head + pe + 6), optional = read_u16(head + pe + 20);
  const uint32_t table = pe + 24 + optional, dirs = pe + 24 + (wide ? 112 : 96);
  if (dirs + 3 * 8 > got || table + count * 40 > got) return;
  const uint32_t rva = read_u32(head + dirs + 2 * 8), length = read_u32(head + dirs + 2 * 8 + 4);
  const off_t base = rva ? pe_offset(head + table, count, rva) : -1;
  static uint8_t res[1 << 16];
  const uint32_t want = length < sizeof res ? length : (uint32_t)sizeof res;
  if (base < 0 || !want || pread(file, res, want, base) != (ssize_t)want) return;
  // three levels: type, name, language; an entry's offset has the top bit set when it is another directory
  uint32_t at = 0;
  const uint32_t path[2] = {10 /* RT_RCDATA */, id};
  for (int level = 0; level < 3; level++) {
    if (at + 16 > want) return;
    const unsigned entries = read_u16(res + at + 12) + read_u16(res + at + 14);
    uint32_t next = 0;
    for (unsigned i = 0; i < entries && at + 16 + (i + 1) * 8 <= want; i++) {
      const uint32_t name = read_u32(res + at + 16 + i * 8), to = read_u32(res + at + 16 + i * 8 + 4);
      if (level < 2 && (name & 0x80000000u || name != path[level])) continue;
      next = to;
      break;
    }
    if (!next) return;
    if (level < 2) {
      if (!(next & 0x80000000u)) return;
      at = next & 0x7fffffffu;
    } else {
      if (next & 0x80000000u || next + 8 > want) return;
      const uint32_t data = read_u32(res + next), bytes = read_u32(res + next + 4);
      const off_t where = pe_offset(head + table, count, data);
      uint8_t text[1024];
      const uint32_t n = bytes < sizeof text ? bytes : (uint32_t)sizeof text;
      if (where < 0 || pread(file, text, n, where) != (ssize_t)n) return;
      size_t o = 0;
      for (uint32_t k = 0; k + 1 < n && o + 1 < size; k += 2) {
        const unsigned c = text[k] | text[k + 1] << 8;
        if (!c) break;
        out[o++] = c == '\\' ? '/' : (c < 0x20 || c > 0x7e || c == '"') ? '?' : (char)c;
      }
      out[o] = 0;
      return;
    }
  }
}

static int do_api(void) {
  const int file = open(arg("path"), O_RDONLY);
  if (file < 0) return fail("api: %s: %s", arg("path"), strerror(errno));
  static uint8_t head[16384];
  const ssize_t got = pread(file, head, sizeof head, 0);
  const uint32_t pe = got >= 64 ? read_u32(head + 0x3c) : 0;
  if (got < 64 || head[0] != 'M' || head[1] != 'Z' || pe + 136 > (uint32_t)got || memcmp(head + pe, "PE\0\0", 4)) {
    close(file);
    return fail("api: %s isn't a Windows program", arg("path"));
  }
  const unsigned count = read_u16(head + pe + 6), optional = read_u16(head + pe + 20);
  const uint32_t table = pe + 24 + optional;
  const uint32_t imports = read_u32(head + pe + 24 + (read_u16(head + pe + 24) == 0x20b ? 112 : 96) + 8);
  int opengl = 0, direct3d = 0, openvr = 0, openxr = 0, dotnet = 0, bind = -1;
  // Steam's DRM wrapper (SteamStub) adds a .bind section and points the entry point (or, in one form,
  // the first TLS callback) into it; that program needs the Steam client and ends at once without it.
  // A .bind section alone is not that: copies from Steam keep .bind with the entry point already the
  // program's own (RE2, Stray: they run), so only a start inside .bind counts (gv_unbind.h).
  for (unsigned i = 0; table + (i + 1) * 40 <= (uint32_t)got && i < count; i++)
    if (!memcmp(head + table + i * 40, ".bind\0", 6)) bind = (int)i;
  const char *stub = "none";
  uint32_t stub_appid = 0, stub_flags = 0;
  if (bind >= 0 && table + count * 40 <= (uint32_t)got) {
    const uint8_t *b = head + table + bind * 40;
    const uint32_t bind_va = read_u32(b + 12), bind_end = bind_va + (read_u32(b + 8) ? read_u32(b + 8) : read_u32(b + 16));
    const int wide = read_u16(head + pe + 24) == 0x20b;
    const uint32_t entry = read_u32(head + pe + 24 + 16);
    const uint64_t base = wide ? ((uint64_t)read_u32(head + pe + 24 + 28) << 32 | read_u32(head + pe + 24 + 24)) : read_u32(head + pe + 24 + 28);
    if (entry >= bind_va && entry < bind_end) {
      stub = "entry";
      // the v3.1 header (0xF0 bytes before the entry point, SteamXor-coded) names the Steam app
      uint8_t header[GV_STUB_HDR];
      const off_t at = pe_offset(head + table, count, entry);
      struct gv_stub_header h;
      if (at >= (off_t)GV_STUB_HDR && pread(file, header, sizeof header, at - GV_STUB_HDR) == (ssize_t)sizeof header) {
        gv_steam_xor(header, GV_STUB_HDR, 0);
        if (gv_parse_header(header, &h)) { stub_appid = h.steam_app_id; stub_flags = h.flags; }
      }
    } else {
      const uint32_t dirs = pe + 24 + (wide ? 112 : 96), tls = dirs + 9 * 8 + 8 <= (uint32_t)got ? read_u32(head + dirs + 9 * 8) : 0;
      uint8_t dir[40], first[8];
      const off_t tls_at = tls ? pe_offset(head + table, count, tls) : -1;
      if (tls_at >= 0 && pread(file, dir, sizeof dir, tls_at) == (ssize_t)sizeof dir) {
        const uint64_t list = wide ? ((uint64_t)read_u32(dir + 28) << 32 | read_u32(dir + 24)) : read_u32(dir + 12);
        const off_t list_at = list > base ? pe_offset(head + table, count, (uint32_t)(list - base)) : -1;
        if (list_at >= 0 && pread(file, first, wide ? 8 : 4, list_at) == (wide ? 8 : 4)) {
          const uint64_t callback = wide ? ((uint64_t)read_u32(first + 4) << 32 | read_u32(first)) : read_u32(first);
          if (callback > base && callback - base >= bind_va && callback - base < bind_end) stub = "tls";
        }
      }
    }
  }
  const int steamstub = strcmp(stub, "none") != 0;
  if (table + count * 40 <= (uint32_t)got) {
    const off_t start = pe_offset(head + table, count, imports);
    for (int i = 0; start >= 0 && i < 512; i++) {
      uint8_t descriptor[20];
      char name[64] = "";
      if (pread(file, descriptor, sizeof descriptor, start + i * 20) != sizeof descriptor || !read_u32(descriptor + 12)) break;
      const off_t at = pe_offset(head + table, count, read_u32(descriptor + 12));
      if (at < 0 || pread(file, name, sizeof name - 1, at) <= 0) continue;
      opengl |= !strcasecmp(name, "opengl32.dll");
      // OpenVR linked in: Fallout 4 VR's program imports openvr_api.dll, and a copy without the DLL beside it
      // (report 207) found no VR files; the install puts OpenComposite's there instead
      openvr |= !strcasecmp(name, "openvr_api.dll");
      openxr |= !strcasecmp(name, "openxr_loader.dll");
      // a .NET program: its entry is mscoree's _CorExeMain, and the kit's Wine has no Mono to run it (VRChat 705:
      // Steam's entry launch.exe stopped at "Wine Mono is not installed", VRChat.exe never started)
      dotnet |= !strcasecmp(name, "mscoree.dll");
      direct3d |= !strncasecmp(name, "d3d", 3) && strcasecmp(name, "d3dcompiler_47.dll") && strncasecmp(name, "d3dx", 4);
      direct3d |= !strcasecmp(name, "dxgi.dll");
    }
  }
  // xr=1: OpenXR's loader built into the program (no openxr_loader.dll anywhere: FlatOut 4 VR 415, which Steam lists
  // as OpenXR). Only the loader asks a runtime for xrNegotiateLoaderRuntimeInterface; a program that only calls
  // OpenXR never names it. The loader finds wineopenxr by the prefix's ActiveRuntime key, as the DLL does.
  int xr_built_in = 0;
  if (arg("xr")[0] && !openxr) {
    // the payload SDK's libc has no memmem
    static const char want[] = "xrNegotiateLoaderRuntimeInterface";
    static uint8_t chunk[1 << 20];
    const size_t keep = sizeof want - 2;
    off_t at = 0;
    ssize_t n;
    while (!xr_built_in && (n = pread(file, chunk, sizeof chunk, at)) > (ssize_t)keep) {
      for (ssize_t i = 0; !xr_built_in && i + (ssize_t)sizeof want - 1 <= n; i++)
        xr_built_in = chunk[i] == (uint8_t)want[0] && !memcmp(chunk + i, want, sizeof want - 1);
      at += n - (ssize_t)keep;
    }
  }
  static char boot_exe[512], boot_args[512];
  rcdata_string(file, head, (uint32_t)got, pe, 201, boot_exe, sizeof boot_exe);
  rcdata_string(file, head, (uint32_t)got, pe, 202, boot_args, sizeof boot_args);
  close(file);
  say("ok {\"opengl\":%s,\"direct3d\":%s,\"openvr\":%s,\"openxr\":%s,\"openxr_built_in\":%s,\"steamstub\":%s,\"bind\":%s,\"stub\":\"%s\",\"stub_appid\":%u,\"stub_flags\":%u,\"machine\":%u,\"boot_exe\":\"%s\",\"boot_args\":\"%s\",\"dotnet\":%s}",
      opengl ? "true" : "false", direct3d ? "true" : "false", openvr ? "true" : "false", openxr ? "true" : "false",
      xr_built_in ? "true" : "false", steamstub ? "true" : "false", bind >= 0 ? "true" : "false",
      stub, stub_appid, stub_flags, read_u16(head + pe + 4), boot_exe, boot_args, dotnet ? "true" : "false");
  return 0;
}

// Patches one of a Wine runtime's own DLLs, whichever build it is. Written beside it and moved into place; one already
// done is left.  <verb> {"path": "<the DLL>"}  ->  ok {"patched":true|false,"code":N,"reason":"..."}
static int patch_dll(const char *verb, int (*patch)(uint8_t *, size_t), const char *(*why)(int)) {
  const char *path = arg("path");
  if (!path[0]) return fail("%s: path is needed", verb);
  const int file = open(path, O_RDONLY);
  if (file < 0) return fail("%s: %s: %s", verb, path, strerror(errno));
  struct stat info;
  if (fstat(file, &info) != 0 || info.st_size <= 0 || info.st_size > 64 * 1024 * 1024) {
    close(file);
    return fail("%s: %s isn't a readable DLL", verb, path);
  }
  const size_t size = (size_t)info.st_size;
  uint8_t *image = malloc(size);
  size_t got = 0;
  ssize_t n = 0;
  while (image && got < size && (n = pread(file, image + got, size - got, (off_t)got)) > 0) got += (size_t)n;
  close(file);
  if (got != size) { free(image); return fail("%s: %s couldn't be read whole", verb, path); }
  const int code = patch(image, size);
  if (code != GV_OWNMEM_OK) {
    free(image);
    say("ok {\"patched\":false,\"code\":%d,\"reason\":\"%s\"}", code, why(code));
    return 0;
  }
  char tmp[PATH_MAX];
  if (snprintf(tmp, sizeof tmp, "%s.ghostvr-new", path) >= (int)sizeof tmp) { free(image); return fail("%s: path too long", verb); }
  const int out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, info.st_mode & 0777);
  if (out < 0) { free(image); return fail("%s: writing %s: %s", verb, tmp, strerror(errno)); }
  size_t wrote = 0;
  while (wrote < size && (n = write(out, image + wrote, size - wrote)) > 0) wrote += (size_t)n;
  const int synced = fsync(out) == 0;
  close(out);
  free(image);
  if (wrote != size || !synced) { unlink(tmp); return fail("%s: %s couldn't be written whole", verb, tmp); }
  if (rename(tmp, path) != 0) { const int e = errno; unlink(tmp); return fail("%s: %s: %s", verb, path, strerror(e)); }
  say("ok {\"patched\":true,\"code\":0,\"reason\":\"%s\"}", why(code));
  return 0;
}
// ownmem: kernelbase.dll lets a program read its own memory through a handle it opened on itself (gv_ownmem.h)
static int do_ownmem(void) { return patch_dll("ownmem", gv_ownmem, gv_ownmem_why); }
// ownwrite: kernelbase.dll's WriteProcessMemory writes the program's own memory in the program (gv_ownwrite.h)
static int do_ownwrite(void) { return patch_dll("ownwrite", gv_ownwrite, gv_ownwrite_why); }
// unixcall: ntdll.dll doesn't lead code scanners into the PS5's own modules (gv_unixcall.h)
static int do_unixcall(void) { return patch_dll("unixcall", gv_unixcall, gv_unixcall_why); }
// gles32: Mesa's wglCreateContextAttribsARB takes OpenGL ES 3.2 as well as 3.1 (gv_gles32.h)
static int do_gles32(void) { return patch_dll("gles32", gv_gles32, gv_gles32_why); }

// Unwrap a player's own SteamStub-wrapped copy: a .bind section means Steam's DRM wrapper, which
// closes the program at once without the Steam client. We reverse the wrapper (Steamless's
// v3.1 x64 algorithm, reimplemented in gv_unbind.h) on the player's OWN file: the original is kept as
// <path>.ghostvr-orig and <path> becomes the unwrapped program, which then runs offline through
// gbe_fork like a DRM-free copy. No licence is read, skipped or forged past the player's ownership.
// unbind {"path": "<program>"}  ->  ok {"stripped":true|false,"appid":N,"reason":"..."}
static int do_unbind(void) {
  const char *path = arg("path");
  if (!path[0]) return fail("unbind: path is needed");
  int file = open(path, O_RDONLY);
  if (file < 0) return fail("unbind: %s: %s", path, strerror(errno));
  struct stat info;
  if (fstat(file, &info) != 0 || info.st_size <= 0 || info.st_size > 512 * 1024 * 1024) {
    close(file);
    return fail("unbind: %s isn't a readable program", path);
  }
  uint32_t len = (uint32_t)info.st_size;
  uint8_t *img = malloc(len);
  if (!img) { close(file); return fail("unbind: out of memory"); }
  ssize_t got = 0, n;
  while (got < (ssize_t)len && (n = pread(file, img + got, len - got, got)) > 0) got += n;
  close(file);
  if (got != (ssize_t)len) { free(img); return fail("unbind: %s couldn't be read whole", path); }

  struct gv_unbind_result out;
  int rc = gv_unbind(img, len, &out);
  const char *why = rc == GV_UNBIND_NO_BIND ? "no SteamStub wrapper"
    : rc == GV_UNBIND_NOT_PE ? "not a 64-bit Windows program"
    : rc == GV_UNBIND_INACTIVE ? "a .bind section, but the program starts at its own entry point (it runs without Steam)"
    : rc == GV_UNBIND_TLS ? "a SteamStub form that starts from a TLS callback, which Ghost VR doesn't unwrap"
    : rc == GV_UNBIND_NO_SIGNATURE ? "a .bind section but not a known SteamStub variant"
    : rc != GV_UNBIND_OK ? "the SteamStub wrapper couldn't be read" : NULL;
  if (why) { free(img); say("ok {\"stripped\":false,\"code\":%d,\"reason\":\"%s\"}", rc, why); return 0; }

  // Keep the player's original beside it as <path>.ghostvr-orig (only if we don't already have one).
  char kept[PATH_MAX];
  if (snprintf(kept, sizeof kept, "%s.ghostvr-orig", path) >= (int)sizeof kept) { free(img); return fail("unbind: path too long"); }
  // Write the unwrapped program beside it first, then move the original aside and this into its place.
  char tmp[PATH_MAX];
  if (snprintf(tmp, sizeof tmp, "%s.ghostvr-new", path) >= (int)sizeof tmp) { free(img); return fail("unbind: path too long"); }
  int dst = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (dst < 0) { free(img); return fail("unbind: writing %s: %s", tmp, strerror(errno)); }
  ssize_t wrote = 0;
  while (wrote < (ssize_t)len && (n = write(dst, img + wrote, len - wrote)) > 0) wrote += n;
  const int synced = fsync(dst) == 0;
  close(dst);
  free(img);
  if (wrote != (ssize_t)len || !synced) { unlink(tmp); return fail("unbind: %s couldn't be written whole", tmp); }
  if (access(kept, F_OK) != 0 && rename(path, kept) != 0) { unlink(tmp); return fail("unbind: keeping the original %s: %s", kept, strerror(errno)); }
  if (rename(tmp, path) != 0) { unlink(tmp); return fail("unbind: replacing %s: %s", path, strerror(errno)); }
  say("ok {\"stripped\":true,\"appid\":%u,\"decrypted\":%s}", out.app_id, out.decrypted ? "true" : "false");
  return 0;
}

// open: a folder of Ghost VR's and the folders in it (three down) open to everyone, whoever made them. The app opens its
// own; /data/ghostvr/mods from a firmware or an app that ran as another user stayed 0755, and a mod's download ended with
// "fs.mkdir /data/ghostvr/mods/REFramework-nightly/...: Permission denied" (RESIDENT EVIL 7 on 14.23, 12-28).
static unsigned open_down(const char *folder, int depth) {
  struct stat st;
  if (lstat(folder, &st) != 0 || !S_ISDIR(st.st_mode)) return 0;
  unsigned n = (st.st_mode & 0777) != 0777 && open_up(folder);
  DIR *dir = depth ? opendir(folder) : NULL;
  for (struct dirent *e; dir && (e = readdir(dir));) {
    char path[PATH_MAX];
    if (e->d_name[0] == '.' || snprintf(path, sizeof path, "%s/%s", folder, e->d_name) >= (int)sizeof path) continue;
    n += open_down(path, depth - 1);
  }
  if (dir) closedir(dir);
  return n;
}

static int do_open(void) {
  const char *path = arg("path");
  const char *own = strstr(path, "/data/ghostvr/");
#ifdef GV_CONSOLE
  if (own != path) own = NULL;
#endif
  if (!own || strstr(path, "..")) return fail("open: only a folder of Ghost VR's");
  say("ok {\"opened\":%u}", open_down(path, 3));
  return 0;
}

// The Lapy helper's title rule takes the list only when it and its folder belong to root and nobody
// else can write them, and the file is whole and has one name.
static int do_allow(void) {
  const char *list = arg("list"), *titles = arg("titles");
  char folder[PATH_MAX], part[PATH_MAX];
  const char *slash = strrchr(list, '/');
  if (list[0] != '/' || !slash) return fail("allow: list must be a full path");
  snprintf(folder, sizeof folder, "%.*s", (int)(slash - list), list);
  snprintf(part, sizeof part, "%s/.allow-list.new", folder);
  if (mkdir(folder, 0755) != 0 && errno != EEXIST) return fail("allow: %s: %s", folder, strerror(errno));
  if (chmod(folder, 0755) != 0) return fail("allow: %s: %s", folder, strerror(errno));
  unlink(part);
  int fd = open(part, O_WRONLY | O_CREAT | O_EXCL, 0644);
  if (fd < 0) return fail("allow: %s: %s", part, strerror(errno));
  unsigned count = 0;
  int ok = 1;
  for (const char *at = titles; ok && *at;) {
    const char *end = strchr(at, ' ');
    const size_t length = end ? (size_t)(end - at) : strlen(at);
    if (length) {
      ok = write(fd, at, length) == (ssize_t)length && write(fd, "\n", 1) == 1;
      count++;
    }
    at += length + (end ? 1 : 0);
  }
  if (ok) ok = fchmod(fd, 0644) == 0 && fsync(fd) == 0;
  close(fd);
  if (!ok || rename(part, list) != 0) { unlink(part); return fail("allow: %s: %s", list, strerror(errno)); }
  say("ok {\"titles\":%u}", count);
  return 0;
}

static int remove_tree(const char *path) {
  struct stat info;
  if (lstat(path, &info) != 0) return errno == ENOENT ? 0 : -1;
  if (!S_ISDIR(info.st_mode)) { tick(); return take_away(path, 0); }
  DIR *dir = opendir(path);
  if (!dir && errno == EACCES && open_up(path)) dir = opendir(path);
  if (!dir) return -1;
  int status = 0;
  for (struct dirent *entry; status == 0 && (entry = readdir(dir));) {
    if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
    char inner[PATH_MAX];
    snprintf(inner, sizeof inner, "%s/%s", path, entry->d_name);
    status = remove_tree(inner);
  }
  closedir(dir);
  return status == 0 ? take_away(path, 1) : status;
}

static int do_rmtree(void) {
  const char *path = arg("path");
  if (path[0] != '/' || strstr(path, "/..")) return fail("rmtree: a full path is needed");
  if (remove_tree(path) != 0) return fail("rmtree: %s: %s", path, strerror(errno));
  say("ok {\"files\":%lu}", done_count);
  return 0;
}

// --- the console's title services --------------------------------------------------------------

static int valid_title(const char *id) {
  if (strlen(id) != 9) return 0;
  for (int i = 0; i < 4; i++) if (id[i] < 'A' || id[i] > 'Z') return 0;
  for (int i = 4; i < 9; i++) if (id[i] < '0' || id[i] > '9') return 0;
  return 1;
}

#ifdef GV_CONSOLE
#include <ps5/kernel.h>
#include <sys/sysctl.h>

#define INSTALLER_AUTHID 0x4800000000000006ull   // the id the console's installer runs under
#define CLOSE_TIMEOUT_MS 30000
#define POLL_MS 100
#define SETTLE_MS 500
#define INSTALL_TIMEOUT_MS 60000
#define INSTALL_SETTLE_MS 3000

typedef struct { uint32_t size, user_id, app_opt; uint64_t crash_report; uint32_t check_flag; } LncAppParam;
int sceUserServiceInitialize(void *);
int sceUserServiceGetForegroundUser(int *);
int sceLncUtilGetAppId(const char *title_id);
int sceLncUtilLaunchApp(const char *title_id, const char **argv, LncAppParam *param);
int sceKernelSendNotificationRequest(int device, void *request, size_t size, int blocking);
int sceAppInstUtilInitialize(void);
int sceAppInstUtilAppUnInstall(const char *title_id);

// PS5XR's exports of the PS VR2 libraries, by NID (the first 8 bytes of sha1(name + Sony's suffix),
// reversed, base64 with - for /; tests/fw/test_nids.py checks them). PS5XR binds these from tables
// of known firmware; on any other firmware it reads the offsets this writes, taken from the kernel's
// copy of each library's symbol table in a process that has it loaded, as PS5VR's helper does.
static const struct { const char *lib, *name, *nid; } kExports[] = {
  {"libSceHmd2.sprx", "sceHmd2Initialize", "c812oYs7Vsc"},
  {"libSceHmd2.sprx", "sceHmd2Open", "f3kPeoTZnIE"},
  {"libSceHmd2.sprx", "sceHmd2GetDeviceInformation", "bIi4YUfSRys"},
  {"libSceHmd2.sprx", "sceHmd2GetFieldOfViewWithoutHandle", "gF8+lvc7GuQ"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionQueryBufferSizeAlign", "U-CnbmeyYaA"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionQueryDisplayBufferSizeAlign", "-C2nkoEYOnU"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionInitialize", "C0rPwER-yxg"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionEnableVrMode", "VVvFh51o20s"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionDisableVrMode", "wj1kOyNF4vM"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionBeginFrame", "Ocf081WpBpA"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionGetPredictedDisplayTime", "SVEG+1D7qHA"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionSetParam", "xMo9ENEu2E0"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionSetRenderConfig", "hA9LshbSkzw"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign", "Pb1d+j-bBSc"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign", "wEO+gMHs9NU"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionSetMirroringOption", "+seEJVlljr0"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionEnableMirroring", "Qx7SkcgAzok"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionDisableMirroring", "asilo8VNGvg"},
  {"libSceHmd2.sprx", "sceHmd2ReprojectionTerminate", "4Q11W4M2h5Q"},
  {"libSceHmd2.sprx", "sceHmd2Close", "oPhtjySuHa8"},
  {"libSceHmd2.sprx", "sceHmd2Terminate", "QU2M1pPNbaY"},
  {"libSceHmd2.sprx", "sceHmd2SetVibration", "Al4qjNREVQQ"},
  {"libSceVrTracker2.sprx", "sceVrTracker2QueryMemory", "TwqZnaIjWv4"},
  {"libSceVrTracker2.sprx", "sceVrTracker2Initialize", "6Jy73SRfG-o"},
  {"libSceVrTracker2.sprx", "sceVrTracker2RegisterDevice", "Dog+g25QYjw"},
  {"libSceVrTracker2.sprx", "sceVrTracker2GetResult", "J4Vh3VVX0iU"},
  {"libSceVrTracker2.sprx", "sceVrTracker2UnregisterDevice", "kFt4MB3SUEk"},
  {"libSceVrTracker2.sprx", "sceVrTracker2Finalize", "IQ3UD6SZbXo"},
  {"libScePad.sprx", "scePadVrControllerSetTriggerEffects", "v8P+9PRqg10"},
};
static const char *const kExportLibs[] = {"libSceHmd2.sprx", "libSceVrTracker2.sprx", "libScePad.sprx"};
#define NEXPORT_LIBS (sizeof kExportLibs / sizeof kExportLibs[0])
int sceKernelLoadStartModule(const char *path, size_t args, const void *argp, uint32_t flags, void *opt, int *res);

// A process with every library loaded (the system loads them for VR), or else this one, made to.
static pid_t exports_host(uint32_t handles[NEXPORT_LIBS]) {
  int mib[4] = {1, 14, 8, 0};
  size_t size = 0;
  if (sysctl(mib, 4, NULL, &size, NULL, 0) == 0 && size) {
    uint8_t *buf = malloc(size);
    if (buf && sysctl(mib, 4, buf, &size, NULL, 0) == 0)
      for (uint8_t *p = buf; p + 76 <= buf + size;) {
        const int structsize = *(int *)p;
        const pid_t pid = *(pid_t *)&p[72];
        if (structsize <= 0) break;
        p += structsize;
        size_t found = 0;
        while (found < NEXPORT_LIBS && kernel_dynlib_handle(pid, kExportLibs[found], &handles[found]) == 0) found++;
        if (found == NEXPORT_LIBS) { free(buf); return pid; }
      }
    free(buf);
  }
  for (size_t i = 0; i < NEXPORT_LIBS; i++) {
    char path[96];
    int res = 0;
    snprintf(path, sizeof path, "/system/common/lib/%s", kExportLibs[i]);
    if (kernel_dynlib_handle(getpid(), kExportLibs[i], &handles[i]) == 0) continue;
    sceKernelLoadStartModule(path, 0, NULL, 0, NULL, &res);
    if (kernel_dynlib_handle(getpid(), kExportLibs[i], &handles[i]) != 0) return -1;
  }
  return getpid();
}

static int do_exports(void) {
  const char *out = arg("out");
  if (!out || out[0] != '/') return fail("exports: bad out");
  uint32_t handles[NEXPORT_LIBS];
  const pid_t pid = exports_host(handles);
  if (pid < 0) return fail("exports: no process has the PS VR2 libraries");
  char tmp[PATH_MAX];
  snprintf(tmp, sizeof tmp, "%s", out);
  char *slash = strrchr(tmp, '/');
  if (slash && slash != tmp) { *slash = 0; mkdir(tmp, 0777); }
  snprintf(tmp, sizeof tmp, "%s.new", out);
  FILE *file = fopen(tmp, "w");
  if (!file) return fail("exports: can't write %s (%s)", tmp, strerror(errno));
  fprintf(file, "# PS VR2 library exports read from this console's kernel (gv-tool exports, pid %d)\n", (int)pid);
  fprintf(file, "fw %x\n", kernel_get_fw_version() >> 16);
  size_t found = 0;
  for (size_t i = 0; i < sizeof kExports / sizeof kExports[0]; i++) {
    size_t lib = 0;
    while (strcmp(kExportLibs[lib], kExports[i].lib)) lib++;
    const intptr_t base = kernel_dynlib_mapbase_addr(pid, handles[lib]);
    const intptr_t at = kernel_dynlib_resolve(pid, handles[lib], kExports[i].nid);
    if (!base || !at || at < base) continue;
    fprintf(file, "%s %s %lx\n", kExports[i].lib, kExports[i].name, (unsigned long)(at - base));
    found++;
  }
  fclose(file);
  chmod(tmp, 0777);
  if (rename(tmp, out) != 0) return fail("exports: can't write %s (%s)", out, strerror(errno));
  say("ok {\"found\":%zu,\"of\":%zu,\"pid\":%d}", found, sizeof kExports / sizeof kExports[0], (int)pid);
  return 0;
}

// A tile Ghost VR made, or an app it put in for a mod (app/ghost-vr/src/data/apps.js keeps a record of each): never a game
// the player installed.
static int is_ours(const char *title) {
  char record[64];
  if (!valid_title(title)) return 0;
  if (strncmp(title, "FAKE79", 6) == 0) return 1;
  snprintf(record, sizeof record, "/data/ghostvr/apps/%s.json", title);
  return access(record, F_OK) == 0;
}

static int do_remove(void) {
  const char *title = arg("title");
  if (!is_ours(title)) return fail("remove: only Ghost VR's own titles");
  // In this order: the library first, then the installer's id.
  int code = sceAppInstUtilInitialize();
  if (code) return fail("remove: the install service refused to start (0x%08x)", (unsigned)code);
  kernel_set_ucred_authid(-1, INSTALLER_AUTHID);
  code = sceAppInstUtilAppUnInstall(title);
  if (code) return fail("remove: the console refused (0x%08x)", (unsigned)code);
  say("ok {}");
  return 0;
}

static int title_closed(const char *title) {
  for (int waited = 0; sceLncUtilGetAppId(title) >= 0; waited += POLL_MS) {
    if (waited >= CLOSE_TIMEOUT_MS) return 0;
    usleep(POLL_MS * 1000);
  }
  usleep(SETTLE_MS * 1000);
  return 1;
}

static int open_title(const char *title) {
  sceUserServiceInitialize(NULL);
  LncAppParam param = {sizeof param, 0, 0, 0, 0};
  sceUserServiceGetForegroundUser((int *)&param.user_id);
  return sceLncUtilLaunchApp(title, NULL, &param);
}

static void console_says(const char *text) {
  static struct { char head[45], text[3075]; } message;
  if (!text[0]) return;
  snprintf(message.text, sizeof message.text, "%s", text);
  sceKernelSendNotificationRequest(0, &message, sizeof message, 0);
}

static int do_launch(void) {
  const char *title = arg("title"), *wait = arg("wait");
  if (!valid_title(title)) return fail("launch: bad title id");
  // The app that asked closes after this line; it can't start a big app from behind itself.
  say("ready");
  if (valid_title(wait) && !title_closed(wait)) return fail("launch: %s did not close", wait);
  // A tile added just now isn't installed: ShadowMount doesn't scan while a title runs, so it only
  // starts when the app has closed, and it installs the tile twice in a row (LESSONS). Only Ghost
  // VR's own tiles wait, and an app it just put in (`fresh`, data/launch.js); a PS5 game is installed
  // already, often with no mount.lnk or on the M.2.
  char mount_link[PATH_MAX];
  struct stat info;
  snprintf(mount_link, sizeof mount_link, "/user/app/%s/mount.lnk", title);
  if ((strncmp(title, "FAKE79", 6) == 0 || arg("fresh")[0]) && lstat(mount_link, &info) != 0) {
    for (int waited = 0; lstat(mount_link, &info) != 0; waited += POLL_MS) {
      if (waited >= INSTALL_TIMEOUT_MS) return fail("launch: %s isn't installed yet", title);
      usleep(POLL_MS * 1000);
    }
    usleep(INSTALL_SETTLE_MS * 1000);
  }
  const int code = open_title(title);
  if (code < 0) return fail("launch: the console refused (0x%08x)", (unsigned)code);
  say("ok {}");
  return 0;
}
#else
static int title_closed(const char *title) { (void)title; return 1; }
static int open_title(const char *title) { (void)title; return 0; }
static void console_says(const char *text) { (void)text; }

static int do_exports(void) {
  if (!arg("out")) return fail("exports: bad out");
  say("ok {\"preview\":true}");
  return 0;
}

static int do_remove(void) {
  if (!valid_title(arg("title"))) return fail("remove: bad title id");
  say("ok {\"preview\":true}");
  return 0;
}

static int do_launch(void) {
  if (!valid_title(arg("title"))) return fail("launch: bad title id");
  say("ready");
  say("ok {\"preview\":true}");
  return 0;
}
#endif

#include "gv_mod.h"   // PS5 game file mods

// --- clips ------------------------------------------------------------------------------------
// The PS5 files each video clip under the title it was recorded in:
//   <root>/video/{NPXS40087,_QkVidEdt}/<TITLEID>/<dir>/<YYYYMMDD_HHMMSS_n>.webm|.mp4
// with <name>.meta beside it ({"appVerTitleId": ..., "segmentInfo": {"start", "end"}}) and its thumbnail,
// a 1920x1080 JPEG XR, at <root>/thumbnails/video/<same path>.<ext>.jxr. `clips` lists the clips of the
// titles asked for, keeps only those whose .meta names the same title as their folder (the showcase
// sends a clip only for the game it was recorded in), writes each thumbnail as a small JPEG once, and
// puts the list in a JSON file, since an answer line is short.

// stb's JPEG writer hands over a few bytes at a time; one write() each costs seconds per thumbnail on
// the console, so they're gathered in memory and written once.
typedef struct { unsigned char *data; size_t size, capacity; } Bytes;

static void jpeg_bytes(void *context, void *data, int size) {
  Bytes *bytes = context;
  if (!bytes->data && bytes->capacity) return;   // an earlier allocation failed
  if (bytes->size + (size_t)size > bytes->capacity) {
    size_t capacity = bytes->capacity ? bytes->capacity * 2 : 64 * 1024;
    while (capacity < bytes->size + (size_t)size) capacity *= 2;
    unsigned char *grown = realloc(bytes->data, capacity);
    if (!grown) { free(bytes->data); bytes->data = NULL; bytes->capacity = 1; return; }
    bytes->data = grown;
    bytes->capacity = capacity;
  }
  memcpy(bytes->data + bytes->size, data, (size_t)size);
  bytes->size += (size_t)size;
}

// An HDR clip's thumbnail is PQ in BT.2020 (10 bits a channel): each box-averaged pixel goes to linear
// light, BT.709, a soft roll-off above SDR white (203 nits) and sRGB, so it looks like the game did.
static double pq_nits(double e) {
  const double m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
  const double p = pow(e < 0 ? 0 : e, 1 / m2), x = (p - c1 > 0 ? p - c1 : 0) / (c2 - c3 * p);
  return 10000 * pow(x, 1 / m1);
}

static unsigned char srgb8(double linear) {
  const double t = linear <= 0 ? 0 : linear >= 1 ? 1 : linear;
  const double e = t <= 0.0031308 ? 12.92 * t : 1.055 * pow(t, 1 / 2.4) - 0.055;
  return (unsigned char)(e * 255 + 0.5);
}

static void hdr_to_sdr(unsigned char *rgb, size_t pixels) {
  double nits[256];
  for (int v = 0; v < 256; v++) nits[v] = pq_nits(v / 255.0) / 203;
  for (size_t i = 0; i < pixels; i++) {
    unsigned char *px = rgb + i * 3;
    const double r = nits[px[0]], g = nits[px[1]], b = nits[px[2]];
    const double out[3] = {1.6605 * r - 0.5876 * g - 0.0728 * b, -0.1246 * r + 1.1329 * g - 0.0083 * b,
                           -0.0182 * r - 0.1006 * g + 1.1187 * b};
    for (int c = 0; c < 3; c++) {
      const double x = out[c] < 0 ? 0 : out[c];
      px[c] = srgb8(x * (1 + x / 16) / (1 + x));
    }
  }
}

// Decodes the JPEG XR at `in` into `small` (w x h RGB, box-averaged down; HDR toned to SDR). 0 when done.
static int jxr_small(const char *in, int w, int h, unsigned char *small) {
  PKCodecFactory *codecs = NULL;
  PKImageDecode *decoder = NULL;
  PKFormatConverter *converter = NULL;
  unsigned char *rgb = NULL;
  int ok = 0;
  I32 iw = 0, ih = 0;
  if (PKCreateCodecFactory(&codecs, WMP_SDK_VERSION) < 0) goto done;
  if (codecs->CreateDecoderFromFile(in, &decoder) < 0) goto done;
  if (codecs->CreateFormatConverter(&converter) < 0) goto done;
  // JPEG XR keeps lower resolutions in its bands: a quarter of 1920x1080 is decoded straight, about 16
  // times less work than the whole picture (as JxrDecApp's -T 2).
  CWMImageInfo *info = &decoder->WMP.wmiI;
  const int quarter = (int)info->cWidth / 4 >= w && (int)info->cHeight / 4 >= h;
  info->cThumbnailWidth = quarter ? (info->cWidth + 3) / 4 : info->cWidth;
  info->cThumbnailHeight = quarter ? (info->cHeight + 3) / 4 : info->cHeight;
  info->bSkipFlexbits = FALSE;
  if (quarter && (info->cfColorFormat == YUV_420 || info->cfColorFormat == YUV_422)) info->cfColorFormat = YUV_444;
  info->cROILeftX = info->cROITopY = 0;
  info->cROIWidth = info->cThumbnailWidth;
  info->cROIHeight = info->cThumbnailHeight;
  // 8-bit pictures come as BGRA or BGR (PS5 screenshots: 32bppBGRA), which jxrlib won't turn into RGB: they are
  // read as they are and their channels swapped below. 10-bit HDR (clip thumbnails) is converted to RGB.
  int px = 3, order[3] = {0, 1, 2};
  PKPixelFormatGUID own;
  if (decoder->GetPixelFormat(decoder, &own) >= 0 &&
      (IsEqualGUID(&own, &GUID_PKPixelFormat32bppBGRA) || IsEqualGUID(&own, &GUID_PKPixelFormat32bppBGR))) {
    if (converter->Initialize(converter, decoder, NULL, own) < 0) goto done;
    px = 4, order[0] = 2, order[2] = 0;
  } else if (converter->Initialize(converter, decoder, NULL, GUID_PKPixelFormat24bppRGB) < 0) {
    goto done;
  }
  iw = (I32)info->cThumbnailWidth;
  ih = (I32)info->cThumbnailHeight;
  PKPixelFormatGUID format;
  const int hdr = decoder->GetPixelFormat(decoder, &format) >= 0 && IsEqualGUID(&format, &GUID_PKPixelFormat32bppRGB101010);
  if (iw < w || ih < h || iw > 8192 || ih > 8192) goto done;
  // The decoder writes its own pixels (up to 4 bytes) and the converter packs them to RGB in place, so
  // each row has room for the wider of the two.
  const size_t stride = (size_t)iw * 4;
  rgb = malloc(stride * ih);
  if (!rgb) goto done;
  PKRect rect = {0, 0, iw, ih};
  if (converter->Copy(converter, &rect, rgb, (U32)stride) < 0) goto done;
  for (int y = 0; y < h; y++) {
    const int y0 = y * ih / h, y1 = (y + 1) * ih / h;
    for (int x = 0; x < w; x++) {
      const int x0 = x * iw / w, x1 = (x + 1) * iw / w;
      unsigned sum[3] = {0, 0, 0}, n = 0;
      for (int sy = y0; sy < y1; sy++)
        for (int sx = x0; sx < x1; sx++, n++)
          for (int c = 0; c < 3; c++) sum[c] += rgb[(size_t)sy * stride + (size_t)sx * px + order[c]];
      for (int c = 0; c < 3; c++) small[((size_t)y * w + x) * 3 + c] = (unsigned char)(sum[c] / (n ? n : 1));
    }
  }
  if (hdr) hdr_to_sdr(small, (size_t)w * h);
  ok = 1;
done:
  free(rgb);
  if (converter) converter->Release(&converter);
  else if (decoder) decoder->Release(&decoder);
  if (codecs) codecs->Release(&codecs);
  return ok ? 0 : -1;
}

// Writes `bytes` to `out` through a .part file, readable by the app. 0 when done.
static int write_whole(const char *out, const unsigned char *bytes, size_t size) {
  char part[PATH_MAX];
  snprintf(part, sizeof part, "%s.part", out);
  const int fd = create_part(part, 0666);
  if (fd < 0) return -1;
  const int written = write(fd, bytes, size) == (ssize_t)size;
  close(fd);
  const int ok = written && chmod(part, 0666) == 0 && rename(part, out) == 0;
  if (!ok) unlink(part);
  return ok ? 0 : -1;
}

// w x h RGB as a JPEG in memory (quality q); jpeg->data NULL when it failed.
static void jpeg_of(const unsigned char *rgb, int w, int h, int q, Bytes *jpeg) {
  memset(jpeg, 0, sizeof *jpeg);
  if (!stbi_write_jpg_to_func(jpeg_bytes, jpeg, w, h, 3, rgb, q) || !jpeg->data) {
    free(jpeg->data);
    memset(jpeg, 0, sizeof *jpeg);
  }
}

// Decodes the JPEG XR at `in` and writes it as a w x h JPEG at `out` (box-averaged down).
static int jxr_thumbnail(const char *in, const char *out, int w, int h) {
  unsigned char *small = malloc((size_t)w * h * 3);
  int ok = 0;
  if (small && jxr_small(in, w, h, small) == 0) {
    Bytes jpeg;
    jpeg_of(small, w, h, 82, &jpeg);
    ok = jpeg.data && write_whole(out, jpeg.data, jpeg.size) == 0;
    free(jpeg.data);
  }
  free(small);
  return ok ? 0 : -1;
}

// A number after "key": in a small JSON text, or -1.
static double json_number(const char *text, const char *key) {
  const char *at = strstr(text, key);
  return at ? strtod(at + strlen(key), NULL) : -1;
}

static int do_clips(void) {
  const char *root = arg("root")[0] ? arg("root") : "/user/av_contents";
  const char *out = arg("out"), *list = arg("list");
  if (!out[0] || !list[0]) return fail("clips: out and list are needed");
  char titles[PATH_MAX * 2];
  snprintf(titles, sizeof titles, "%s", arg("titles"));
  char folder_path[PATH_MAX];
  snprintf(folder_path, sizeof folder_path, "%s", out);
  for (char *slash = folder_path + 1; (slash = strchr(slash, '/')); slash++) { *slash = 0; mkdir(folder_path, 0777); *slash = '/'; }
  mkdir(folder_path, 0777);
  char part[PATH_MAX];
  snprintf(part, sizeof part, "%s.part", list);
  FILE *json = fopen(part, "w");
  if (!json) return fail("clips: %s: %s", part, strerror(errno));
  fputs("[", json);
  int count = 0, made = 0;
  static const char *groups[] = {"NPXS40087", "_QkVidEdt"};
  for (char *title = strtok(titles, " "); title; title = strtok(NULL, " ")) {
    if (strlen(title) != 9) continue;
    for (int g = 0; g < 2; g++) {
      char folder[PATH_MAX];
      snprintf(folder, sizeof folder, "%s/video/%s/%s", root, groups[g], title);
      DIR *dirs = opendir(folder);
      if (!dirs) continue;
      for (struct dirent *d; (d = readdir(dirs));) {
        if (d->d_name[0] == '.') continue;
        char sub[PATH_MAX];
        snprintf(sub, sizeof sub, "%s/%s", folder, d->d_name);
        DIR *files = opendir(sub);
        if (!files) continue;
        for (struct dirent *f; (f = readdir(files));) {
          const char *dot = strrchr(f->d_name, '.');
          if (!dot || (strcmp(dot, ".webm") && strcmp(dot, ".mp4")) || strlen(f->d_name) != 24 + strlen(dot)) continue;
          char path[PATH_MAX], meta_path[PATH_MAX], meta[2048] = "";
          snprintf(path, sizeof path, "%s/%s", sub, f->d_name);
          snprintf(meta_path, sizeof meta_path, "%s/%.24s.meta", sub, f->d_name);
          struct stat st;
          if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
          const int mfd = open(meta_path, O_RDONLY);
          if (mfd >= 0) {
            const ssize_t got = read(mfd, meta, sizeof meta - 1);
            meta[got > 0 ? got : 0] = 0;
            close(mfd);
          }
          // The game check: the .meta has to name the title of the folder the clip is in.
          char expect[48];
          snprintf(expect, sizeof expect, "\"appVerTitleId\":\"%s\"", title);
          if (!strstr(meta, expect)) continue;
          const double start = json_number(meta, "\"start\":"), end = json_number(meta, "\"end\":");
          const double seconds = start >= 0 && end > start ? (end - start) / 1000 : 0;
          char thumb[PATH_MAX], jxr[PATH_MAX];
          snprintf(thumb, sizeof thumb, "%s/%s-%.24s.jpg", out, title, f->d_name);
          snprintf(jxr, sizeof jxr, "%s/thumbnails/video/%s/%s/%s/%s.jxr", root, groups[g], title, d->d_name, f->d_name);
          if (access(thumb, F_OK) != 0 && jxr_thumbnail(jxr, thumb, 384, 216) == 0) made++;
          fprintf(json, "%s\n{\"path\":\"%s\",\"title\":\"%s\",\"name\":\"%s\",\"bytes\":%lld,\"seconds\":%.1f,"
                  "\"edited\":%s,\"thumb\":\"%s\"}", count ? "," : "", path, title, f->d_name, (long long)st.st_size,
                  seconds, g ? "true" : "false", access(thumb, F_OK) == 0 ? thumb : "");
          count++;
        }
        closedir(files);
      }
      closedir(dirs);
    }
  }
  fputs("\n]\n", json);
  if (fclose(json) != 0 || chmod(part, 0666) != 0 || rename(part, list) != 0) return fail("clips: %s: %s", list, strerror(errno));
  say("ok {\"count\":%d,\"thumbnails\":%d}", count, made);
  return 0;
}

// --- shots, shot --------------------------------------------------------------------------------
// Screenshots, for a report's evidence (the app's Report a problem). The PS5 files each one under the
// title it was taken in, as the clips:
//   <root>/photo/NPXS40087/<TITLEID>/<dir>/<YYYYMMDD_HHMMSS_n>.jxr|.jpg|.png
// (JPEG XR for HDR, as /user/av_contents/photo/NPXS40087/CUSA12392/04e/20261031_222627_00531277.jxr on the
// test console 10-31). `shots` lists the titles' screenshots with a small JPEG of each, as `clips` does; `shot`
// makes one of them a JPEG to send (1600 wide at most, under SHOT_MAX), written as base64 text, since the app
// reads files only as UTF-8. Only a screenshot under the titles asked for is read.
#define SHOT_MAX (700 * 1024)

// The picture at `in` (JPEG XR, JPEG or PNG) as RGB at most `width` wide (or exactly w x h for JPEG XR,
// which can't be asked its size here): *w, *h set; NULL if it can't be read.
static unsigned char *picture_rgb(const char *in, int width, int *w, int *h) {
  const char *dot = strrchr(in, '.');
  if (dot && !strcmp(dot, ".jxr")) {
    static const int sizes[][2] = {{1600, 900}, {1280, 720}, {960, 540}, {384, 216}};
    for (size_t k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
      if (sizes[k][0] > width) continue;
      unsigned char *small = malloc((size_t)sizes[k][0] * sizes[k][1] * 3);
      if (small && jxr_small(in, sizes[k][0], sizes[k][1], small) == 0) {
        *w = sizes[k][0], *h = sizes[k][1];
        return small;
      }
      free(small);
    }
    return NULL;
  }
  int iw = 0, ih = 0, channels = 0;
  unsigned char *rgb = stbi_load(in, &iw, &ih, &channels, 3);
  if (!rgb || iw < 1 || ih < 1) { stbi_image_free(rgb); return NULL; }
  const int ow = iw > width ? width : iw, oh = (int)((long long)ih * ow / iw) > 0 ? (int)((long long)ih * ow / iw) : 1;
  unsigned char *small = malloc((size_t)ow * oh * 3);
  if (small) {
    for (int y = 0; y < oh; y++) {
      const int y0 = (int)((long long)y * ih / oh), y1 = (int)((long long)(y + 1) * ih / oh);
      for (int x = 0; x < ow; x++) {
        const int x0 = (int)((long long)x * iw / ow), x1 = (int)((long long)(x + 1) * iw / ow);
        unsigned sum[3] = {0, 0, 0}, n = 0;
        for (int sy = y0; sy < (y1 > y0 ? y1 : y0 + 1); sy++)
          for (int sx = x0; sx < (x1 > x0 ? x1 : x0 + 1); sx++, n++)
            for (int c = 0; c < 3; c++) sum[c] += rgb[((size_t)sy * iw + sx) * 3 + c];
        for (int c = 0; c < 3; c++) small[((size_t)y * ow + x) * 3 + c] = (unsigned char)(sum[c] / (n ? n : 1));
      }
    }
    *w = ow, *h = oh;
  }
  stbi_image_free(rgb);
  return small;
}

static int is_shot_name(const char *name) {
  const char *dot = strrchr(name, '.');
  return dot && (!strcmp(dot, ".jxr") || !strcmp(dot, ".jpg") || !strcmp(dot, ".png")) && strlen(name) == 24 + strlen(dot);
}

static int do_shots(void) {
  const char *root = arg("root")[0] ? arg("root") : "/user/av_contents";
  const char *out = arg("out"), *list = arg("list");
  if (!out[0] || !list[0]) return fail("shots: out and list are needed");
  char titles[PATH_MAX * 2];
  snprintf(titles, sizeof titles, "%s", arg("titles"));
  char folder_path[PATH_MAX];
  snprintf(folder_path, sizeof folder_path, "%s", out);
  for (char *slash = folder_path + 1; (slash = strchr(slash, '/')); slash++) { *slash = 0; mkdir(folder_path, 0777); *slash = '/'; }
  mkdir(folder_path, 0777);
  char part[PATH_MAX];
  snprintf(part, sizeof part, "%s.part", list);
  FILE *json = fopen(part, "w");
  if (!json) return fail("shots: %s: %s", part, strerror(errno));
  fputs("[", json);
  int count = 0, made = 0;
  for (char *title = strtok(titles, " "); title; title = strtok(NULL, " ")) {
    if (strlen(title) != 9 || strchr(title, '/') || strchr(title, '.')) continue;
    char folder[PATH_MAX];
    snprintf(folder, sizeof folder, "%s/photo/NPXS40087/%s", root, title);
    DIR *dirs = opendir(folder);
    if (!dirs) continue;
    for (struct dirent *d; (d = readdir(dirs));) {
      if (d->d_name[0] == '.') continue;
      char sub[PATH_MAX];
      snprintf(sub, sizeof sub, "%s/%s", folder, d->d_name);
      DIR *files = opendir(sub);
      if (!files) continue;
      for (struct dirent *f; (f = readdir(files));) {
        if (!is_shot_name(f->d_name)) continue;
        char path[PATH_MAX], thumb[PATH_MAX];
        snprintf(path, sizeof path, "%s/%s", sub, f->d_name);
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        snprintf(thumb, sizeof thumb, "%s/%s-%.24s.jpg", out, title, f->d_name);
        if (access(thumb, F_OK) != 0) {
          int w = 0, h = 0;
          unsigned char *small = picture_rgb(path, 384, &w, &h);
          if (small) {
            Bytes jpeg;
            jpeg_of(small, w, h, 82, &jpeg);
            if (jpeg.data && write_whole(thumb, jpeg.data, jpeg.size) == 0) made++;
            free(jpeg.data);
            free(small);
          }
        }
        fprintf(json, "%s\n{\"path\":\"%s\",\"title\":\"%s\",\"name\":\"%s\",\"bytes\":%lld,\"thumb\":\"%s\"}", count ? "," : "",
                path, title, f->d_name, (long long)st.st_size, access(thumb, F_OK) == 0 ? thumb : "");
        count++;
      }
      closedir(files);
    }
    closedir(dirs);
  }
  fputs("\n]\n", json);
  if (fclose(json) != 0 || chmod(part, 0666) != 0 || rename(part, list) != 0) return fail("shots: %s: %s", list, strerror(errno));
  say("ok {\"count\":%d,\"thumbnails\":%d}", count, made);
  return 0;
}

static int do_shot(void) {
  const char *root = arg("root")[0] ? arg("root") : "/user/av_contents";
  const char *path = arg("path"), *out = arg("out");
  if (!path[0] || !out[0]) return fail("shot: path and out are needed");
  // Only a screenshot filed under one of the titles asked for (the game the report is about).
  const char *name = strrchr(path, '/');
  int allowed = 0;
  char titles[PATH_MAX * 2];
  snprintf(titles, sizeof titles, "%s", arg("titles"));
  for (char *title = strtok(titles, " "); title && !allowed; title = strtok(NULL, " ")) {
    char prefix[PATH_MAX];
    snprintf(prefix, sizeof prefix, "%s/photo/NPXS40087/%s/", root, title);
    allowed = strlen(title) == 9 && !strncmp(path, prefix, strlen(prefix)) && !strstr(path, "/..") &&
              name && strchr(path + strlen(prefix), '/') == name && is_shot_name(name + 1);
  }
  if (!allowed) return fail("shot: not a screenshot of this game");
  Bytes jpeg = {0};
  int w = 0, h = 0;
  static const int widths[] = {1600, 1280, 960};
  for (size_t k = 0; k < sizeof widths / sizeof widths[0]; k++) {
    unsigned char *rgb = picture_rgb(path, widths[k], &w, &h);
    if (!rgb) return fail("shot: %s can't be read", path);
    free(jpeg.data);
    jpeg_of(rgb, w, h, 80, &jpeg);
    free(rgb);
    if (jpeg.data && jpeg.size <= SHOT_MAX) break;
  }
  if (!jpeg.data || jpeg.size > SHOT_MAX) { free(jpeg.data); return fail("shot: too big to send"); }
  static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  const size_t n = (jpeg.size + 2) / 3 * 4;
  char *text = malloc(n);
  if (!text) { free(jpeg.data); return fail("shot: out of memory"); }
  for (size_t i = 0, o = 0; i < jpeg.size; i += 3) {
    const unsigned v = (unsigned)jpeg.data[i] << 16 | (i + 1 < jpeg.size ? (unsigned)jpeg.data[i + 1] << 8 : 0) |
                       (i + 2 < jpeg.size ? jpeg.data[i + 2] : 0);
    text[o++] = table[v >> 18 & 63], text[o++] = table[v >> 12 & 63];
    text[o++] = i + 1 < jpeg.size ? table[v >> 6 & 63] : '=';
    text[o++] = i + 2 < jpeg.size ? table[v & 63] : '=';
  }
  const int ok = write_whole(out, (const unsigned char *)text, n) == 0;
  free(text);
  const size_t bytes = jpeg.size;
  free(jpeg.data);
  if (!ok) return fail("shot: %s: %s", out, strerror(errno));
  say("ok {\"bytes\":%zu,\"width\":%d,\"height\":%d}", bytes, w, h);
  return 0;
}

// --- the kernel's crash reports -------------------------------------------------------------------
// When a title dies the kernel prints a block of "#" lines into its message buffer (what klog serves):
//   PPRBUG-22859: the process pid=N directly issued a syscall S at <rip>     (game code's raw syscall)
//   # A user thread receives a fatal signal
//   # exception: 0xa002030a (SYSTEM_ILLEGAL_FUNCTION_CALL), # proc ID: N, registers, dynamic libraries
// then "[Syscore App] App Crash : PID=0x.., reason=0x.." and the core dump's path,
// "devlog/system/sce_coredumps.0/<TITLE>_<unix time>/...", which names the title and the time. `crashes`
// keeps each game's block as <out>/<TITLE>_<time>.txt, so a problem report sent later still says why the
// game died: the buffer is 128 KB and the app's own frame log fills it in minutes. On the console the
// buffer is sysctl kern.msgbuf; `from` reads a saved klog instead (the Mac's tests).

#define KEEP_CRASHES 24
#define CRASH_SPAN 800   // lines from a block's start to its title

static char *kernel_log(size_t *size) {
  const char *from = arg("from");
  if (from[0]) {
    FILE *f = fopen(from, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long length = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = length >= 0 ? malloc((size_t)length + 1) : NULL;
    *size = text ? fread(text, 1, (size_t)length, f) : 0;
    fclose(f);
    if (text) text[*size] = 0;
    return text;
  }
#ifdef GV_CONSOLE
  size_t length = 0;
  if (sysctlbyname("kern.msgbuf", NULL, &length, NULL, 0) != 0 || !length) return NULL;
  char *text = malloc(length + 1);
  if (!text) return NULL;
  if (sysctlbyname("kern.msgbuf", text, &length, NULL, 0) != 0) { free(text); return NULL; }
  text[length] = 0;
  *size = length;
  return text;
#else
  return NULL;
#endif
}

// "<TITLE>_<digits>" at `at` into title and stamp; 1 when it is a game's title.
static int crash_title(const char *at, char title[10], char stamp[16]) {
  snprintf(title, 10, "%.9s", at);
  if (!valid_title(title) || (strncmp(title, "CUSA", 4) && strncmp(title, "PPSA", 4) && strncmp(title, "FAKE", 4))) return 0;
  stamp[0] = 0;
  if (at[9] == '_') {
    size_t n = 0;
    while (n < 15 && at[10 + n] >= '0' && at[10 + n] <= '9') { stamp[n] = at[10 + n]; n++; }
    stamp[n] = 0;
  }
  return 1;
}

typedef struct { time_t at; char name[NAME_MAX + 1]; } CrashFile;

static int by_time(const void *a, const void *b) {
  const CrashFile *x = a, *y = b;
  return x->at < y->at ? -1 : x->at > y->at;
}

// Only the newest KEEP_CRASHES stay.
static void prune_crashes(const char *out) {
  static CrashFile files[256];
  size_t count = 0;
  DIR *dir = opendir(out);
  if (!dir) return;
  for (struct dirent *entry; count < 256 && (entry = readdir(dir));) {
    struct stat info;
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/%s", out, entry->d_name);
    if (!strstr(entry->d_name, ".txt") || stat(path, &info) != 0) continue;
    files[count].at = info.st_mtime;
    snprintf(files[count].name, sizeof files[count].name, "%s", entry->d_name);
    count++;
  }
  closedir(dir);
  qsort(files, count, sizeof files[0], by_time);
  for (size_t i = 0; i + KEEP_CRASHES < count; i++) {
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/%s", out, files[i].name);
    unlink(path);
  }
}

static int do_crashes(void) {
  const char *out = arg("out");
  if (out[0] != '/') return fail("crashes: a full out path is needed");
  size_t size = 0;
  char *text = kernel_log(&size);
  if (!text) return fail("crashes: the kernel log can't be read here");
  size_t count = 1;
  for (size_t i = 0; i < size; i++) {
    if (text[i] == '\n' || !text[i]) count++;
  }
  char **lines = malloc(count * sizeof *lines);
  if (!lines) { free(text); return fail("crashes: out of memory"); }
  size_t n = 0;
  lines[n++] = text;
  for (size_t i = 0; i < size; i++) {
    if (text[i] == '\r') text[i] = ' ';
    if (text[i] == '\n' || !text[i]) { text[i] = 0; lines[n++] = text + i + 1; }
  }
  char folder_path[PATH_MAX];
  snprintf(folder_path, sizeof folder_path, "%s", out);
  for (char *slash = folder_path + 1; (slash = strchr(slash, '/')); slash++) { *slash = 0; mkdir(folder_path, 0777); *slash = '/'; }
  mkdir(folder_path, 0777);
  int found = 0, saved = 0;
  for (size_t i = 0; i < n; i++) {
    if (!strstr(lines[i], "# A user thread receives a fatal signal")) continue;
    long pid = -1;
    char title[10] = "", stamp[16] = "";
    size_t end = i;
    for (size_t j = i + 1; j < n && j < i + CRASH_SPAN; j++) {
      const char *at;
      if (strstr(lines[j], "# A user thread receives a fatal signal")) break;
      if (pid < 0 && (at = strstr(lines[j], "# proc ID: "))) pid = strtol(at + 11, NULL, 10);
      if ((at = strstr(lines[j], "sce_coredumps.0/")) && crash_title(at + 16, title, stamp)) { end = j; break; }
      if (!title[0] && (at = strstr(lines[j], "Kill App : 0x")) && (at = strchr(at + 13, ' ')) && crash_title(at + 1, title, stamp)) end = j;
    }
    if (!title[0]) continue;
    found++;
    char name[PATH_MAX], part[PATH_MAX];
    if (stamp[0]) snprintf(name, sizeof name, "%s/%s_%s.txt", out, title, stamp);
    else snprintf(name, sizeof name, "%s/%s_p%ld.txt", out, title, pid);
    if (access(name, F_OK) == 0) continue;
    snprintf(part, sizeof part, "%s.part", name);
    FILE *f = fopen(part, "w");
    if (!f) continue;
    fprintf(f, "title %s\ntime %s\n", title, stamp[0] ? stamp : "?");
    // A raw syscall is printed just before the block, under the same pid.
    char syscall_pid[32];
    snprintf(syscall_pid, sizeof syscall_pid, "pid=%ld ", pid);
    for (size_t k = i > 80 ? i - 80 : 0; k < i; k++)
      if (strstr(lines[k], "directly issued a syscall") && strstr(lines[k], syscall_pid)) fprintf(f, "%s\n", lines[k]);
    for (size_t k = i > 0 ? i - 1 : 0; k <= end; k++) {
      const char *l = lines[k];
      while (*l == ' ' || *l == '\t') l++;
      if (*l == '#' || strstr(l, "App Crash") || strstr(l, "AppCrash") || strstr(l, "Kill App") || strstr(l, "coredump_seq"))
        fprintf(f, "%s\n", l);
    }
    if (fclose(f) != 0 || chmod(part, 0666) != 0 || rename(part, name) != 0) { unlink(part); continue; }
    saved++;
  }
  free(lines);
  free(text);
  prune_crashes(out);
  // The kernel's own firmware: the system's version number can be spoofed (testers on 10.01 and 10.60
  // reported "12.090.001"), so reports take this one. The Mac has none.
#ifdef GV_CONSOLE
  const unsigned fw = kernel_get_fw_version() >> 16;
#else
  const unsigned fw = 0;
#endif
  if (fw) say("ok {\"found\":%d,\"saved\":%d,\"firmware\":\"%x.%02x\"}", found, saved, fw >> 8, fw & 0xff);
  else say("ok {\"found\":%d,\"saved\":%d}", found, saved);
  return 0;
}

// --- installed games' names ----------------------------------------------------------------------
// A PS4 game the catalog has no title ID for (The Last Guardian VR Demo, a region it lacks) is found by
// its name: the TITLE in the console's copy of its param.sfo, which only root can read. `titles` writes
// {"<id>": "<name>"} for the IDs asked for to `out`, since an answer line is short.

static int sfo_title(const char *id, char *title, size_t capacity) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/%s/param.sfo", arg("root")[0] ? arg("root") : "/system_data/priv/appmeta", id);
  static uint8_t sfo[64 * 1024];
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return 0;
  const ssize_t size = read(fd, sfo, sizeof sfo);
  close(fd);
  if (size < 20 || memcmp(sfo, "\0PSF", 4)) return 0;
  const uint32_t keys = read_u32(sfo + 8), data = read_u32(sfo + 12), count = read_u32(sfo + 16);
  for (uint32_t i = 0; i < count && 20 + (i + 1) * 16 <= (uint32_t)size; i++) {
    const uint8_t *entry = sfo + 20 + i * 16;
    const uint32_t key = keys + read_u16(entry), length = read_u32(entry + 4), at = data + read_u32(entry + 12);
    if (key + 6 > (uint32_t)size || memcmp(sfo + key, "TITLE", 6) || at >= (uint32_t)size || length > (uint32_t)size - at) continue;
    snprintf(title, capacity, "%.*s", (int)length, (const char *)sfo + at);
    return title[0] != 0;
  }
  return 0;
}

static int do_titles(void) {
  const char *out = arg("out");
  if (out[0] != '/') return fail("titles: a full out path is needed");
  char part[PATH_MAX], ids[PATH_MAX * 2];
  snprintf(part, sizeof part, "%s.part", out);
  snprintf(ids, sizeof ids, "%s", arg("ids"));
  FILE *json = fopen(part, "w");
  if (!json) return fail("titles: %s: %s", part, strerror(errno));
  fputc('{', json);
  int count = 0;
  for (char *id = strtok(ids, " "); id; id = strtok(NULL, " ")) {
    char title[256];
    if (!valid_title(id) || !sfo_title(id, title, sizeof title)) continue;
    fprintf(json, "%s\"%s\":\"", count++ ? "," : "", id);
    for (const unsigned char *c = (const unsigned char *)title; *c; c++) {
      if (*c == '"' || *c == '\\') fprintf(json, "\\%c", *c);
      else if (*c < 0x20) fprintf(json, "\\u%04x", *c);
      else fputc(*c, json);
    }
    fputc('"', json);
  }
  fputs("}\n", json);
  if (fclose(json) != 0 || chmod(part, 0666) != 0 || rename(part, out) != 0) return fail("titles: %s: %s", out, strerror(errno));
  say("ok {\"count\":%d}", count);
  return 0;
}

// --- apk: what a Quest game is, read from its APK ---------------------------------------------------
// A Quest game added from a folder is an APK (and its OBBs). Venture needs the package name in the
// game's plan.json; it and the version are in the APK's AndroidManifest.xml, compiled Android XML
// inside the zip. path=<apk> -> ok {"package","versionCode","versionName","arm64","armv7"}.

static uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* One entry's bytes, inflated; NULL if absent. */
static unsigned char *zip_entry(FILE *f, const char *want, int *size, int *arm64, int *armv7) {
  unsigned char tail[65536 + 22];
  if (fseeko(f, 0, SEEK_END) != 0) return NULL;
  off_t length = ftello(f), from = length > (off_t)sizeof tail ? length - (off_t)sizeof tail : 0;
  size_t got;
  if (fseeko(f, from, SEEK_SET) != 0 || !(got = fread(tail, 1, sizeof tail, f)) || got < 22) return NULL;
  long eocd = -1;
  for (long i = (long)got - 22; i >= 0; i--)
    if (le32(tail + i) == 0x06054b50) { eocd = i; break; }
  if (eocd < 0) return NULL;
  uint32_t dir_size = le32(tail + eocd + 12), dir_at = le32(tail + eocd + 16);
  if (dir_size > 64u << 20) return NULL;
  unsigned char *dir = malloc(dir_size ? dir_size : 1);
  if (!dir || fseeko(f, dir_at, SEEK_SET) != 0 || fread(dir, 1, dir_size, f) != dir_size) { free(dir); return NULL; }
  unsigned char *out = NULL;
  for (uint32_t at = 0; at + 46 <= dir_size && le32(dir + at) == 0x02014b50;) {
    uint16_t method = le16(dir + at + 10), name_len = le16(dir + at + 28), extra = le16(dir + at + 30), note = le16(dir + at + 32);
    uint32_t packed = le32(dir + at + 20), plain = le32(dir + at + 24), local = le32(dir + at + 42);
    const char *name = (const char *)dir + at + 46;
    if (at + 46 + name_len > dir_size) break;
    if (name_len > 18 && !strncmp(name, "lib/arm64-v8a/", 14)) *arm64 = 1;
    if (name_len > 20 && !strncmp(name, "lib/armeabi-v7a/", 16)) *armv7 = 1;
    if (!out && name_len == strlen(want) && !memcmp(name, want, name_len) && packed < (32u << 20) && plain < (32u << 20)) {
      unsigned char head[30];
      if (fseeko(f, local, SEEK_SET) == 0 && fread(head, 1, 30, f) == 30 && le32(head) == 0x04034b50 &&
          fseeko(f, local + 30 + le16(head + 26) + le16(head + 28), SEEK_SET) == 0) {
        unsigned char *raw = malloc(packed ? packed : 1);
        if (raw && fread(raw, 1, packed, f) == packed) {
          if (method == 0) { out = raw; raw = NULL; *size = (int)packed; }
          else if (method == 8) out = (unsigned char *)stbi_zlib_decode_noheader_malloc((const char *)raw, (int)packed, size);
        }
        free(raw);
      }
    }
    at += 46 + name_len + extra + note;
  }
  free(dir);
  return out;
}

/* A string of the manifest's pool as UTF-8. */
static void axml_string(const unsigned char *xml, int size, uint32_t pool, uint32_t index, char *out, size_t capacity) {
  out[0] = 0;
  if (pool + 28 > (uint32_t)size) return;
  uint32_t count = le32(xml + pool + 8), flags = le32(xml + pool + 16), start = le32(xml + pool + 20);
  if (index >= count || pool + 28 + 4 * (index + 1) > (uint32_t)size) return;
  uint32_t at = pool + start + le32(xml + pool + 28 + 4 * index);
  size_t n = 0;
  if (flags & 0x100) {   /* UTF-8: char count, byte count (1 or 2 bytes each), bytes */
    if (at + 2 > (uint32_t)size) return;
    at += (xml[at] & 0x80) ? 2 : 1;
    uint32_t bytes = xml[at];
    if (bytes & 0x80) { bytes = ((bytes & 0x7f) << 8) | xml[at + 1]; at += 2; } else at += 1;
    for (uint32_t i = 0; i < bytes && at + i < (uint32_t)size && n + 1 < capacity; i++) out[n++] = (char)xml[at + i];
  } else {               /* UTF-16 */
    if (at + 2 > (uint32_t)size) return;
    uint32_t chars = le16(xml + at);
    at += 2;
    for (uint32_t i = 0; i < chars && at + 2 * i + 2 <= (uint32_t)size; i++) {
      unsigned c = le16(xml + at + 2 * i);
      if (c < 0x80 && n + 1 < capacity) out[n++] = (char)c;
      else if (c < 0x800 && n + 2 < capacity) { out[n++] = (char)(0xc0 | c >> 6); out[n++] = (char)(0x80 | (c & 0x3f)); }
      else if (n + 3 < capacity) { out[n++] = (char)(0xe0 | c >> 12); out[n++] = (char)(0x80 | ((c >> 6) & 0x3f)); out[n++] = (char)(0x80 | (c & 0x3f)); }
    }
  }
  out[n] = 0;
}

static void json_text(char *out, size_t capacity, const char *in) {
  size_t n = 0;
  for (const unsigned char *c = (const unsigned char *)in; *c && n + 7 < capacity; c++) {
    if (*c == '"' || *c == '\\') { out[n++] = '\\'; out[n++] = (char)*c; }
    else if (*c < 0x20) n += (size_t)snprintf(out + n, capacity - n, "\\u%04x", *c);
    else out[n++] = (char)*c;
  }
  out[n] = 0;
}

static int do_apk(void) {
  const char *path = arg("path");
  FILE *f = fopen(path, "rb");
  if (!f) return fail("apk: %s: %s", path, strerror(errno));
  int size = 0, arm64 = 0, armv7 = 0;
  unsigned char *xml = zip_entry(f, "AndroidManifest.xml", &size, &arm64, &armv7);
  fclose(f);
  if (!xml || size < 8 || le16(xml) != 0x0003) { free(xml); return fail("apk: %s has no Android manifest", path); }
  char package[256] = "", version_name[128] = "";
  long long version_code = -1;
  uint32_t pool = 0;
  for (uint32_t at = 8; at + 8 <= (uint32_t)size;) {
    uint16_t type = le16(xml + at), header = le16(xml + at + 2);
    uint32_t chunk = le32(xml + at + 4);
    if (chunk < 8 || at + chunk > (uint32_t)size) break;
    if (type == 0x0001 && !pool) pool = at;
    if (type == 0x0102 && pool && at + 36 <= (uint32_t)size) {   /* start element */
      char element[64];
      axml_string(xml, size, pool, le32(xml + at + 20), element, sizeof element);
      if (!strcmp(element, "manifest")) {
        uint16_t first = le16(xml + at + 24), step = le16(xml + at + 26), count = le16(xml + at + 28);
        for (uint32_t i = 0; i < count; i++) {
          uint32_t a = at + 16 + first + i * step;
          if (a + 20 > (uint32_t)size) break;
          char key[64];
          axml_string(xml, size, pool, le32(xml + a + 4), key, sizeof key);
          uint32_t raw = le32(xml + a + 8), data = le32(xml + a + 16);
          uint8_t kind = xml[a + 15];
          if (!strcmp(key, "package")) axml_string(xml, size, pool, raw != 0xffffffffu ? raw : data, package, sizeof package);
          else if (!strcmp(key, "versionName") && (raw != 0xffffffffu || kind == 3))
            axml_string(xml, size, pool, raw != 0xffffffffu ? raw : data, version_name, sizeof version_name);
          else if (!strcmp(key, "versionCode")) version_code = kind >= 0x10 && kind <= 0x1f ? (long long)data : -1;
        }
        break;
      }
    }
    at += type == 0x0003 ? header : chunk;
  }
  free(xml);
  for (const char *c = package; *c; c++)
    if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '.' || *c == '_'))
      return fail("apk: %s: odd package name", path);
  if (!package[0]) return fail("apk: %s: no package name in its manifest", path);
  char name_json[256];
  json_text(name_json, sizeof name_json, version_name);
  say("ok {\"package\":\"%s\",\"versionCode\":%lld,\"versionName\":\"%s\",\"arm64\":%s,\"armv7\":%s}", package,
      version_code < 0 ? 0 : version_code, name_json, arm64 ? "true" : "false", armv7 ? "true" : "false");
  return 0;
}

// --- meta: Meta's sign-in callback from the PS5 browser ------------------------------------------------
/* Meta's sign-in (Venture's native SSO: app data/meta.js, quest/jitmap) ends when its Continue button sends
 * the browser to oculus://...?token=<16 hex>&blob=<...>, an address only a Quest or PC app can open. On the
 * console the app opens Meta's page in the system browser and this waits for that address in the browser's
 * processes, read-only, the way PS5 React's BrowserCapture reads a download link (after Orbit Store):
 * anonymous read/write non-executable pages (named ones too: the console names its heaps, the page's
 * script heap among them), no writes, nothing else of the browser's kept. token= picks this
 * sign-in's callback (Venture's own check: the first 16 hex of sha256(challenge)), so an older one in memory
 * never counts. "waiting" each second keeps the bridge's socket (60 s timeout) open.
 *
 * The address isn't always written plainly. A redirect's Location header is (the 11-09 console test), but a
 * page that gets it from a JSON reply holds `oculus:\/\/...?token=..&blob=..`, an HTML link holds
 * `&amp;`, and an address passed inside another one is percent-encoded; Venture's own parser also takes
 * `oculus-client://`. Every form is read back to the plain address. Answers ok {"url":"oculus://..."}. */
#define META_URL_MAX 65536

/* Lowercase ASCII compare of n bytes. */
static int meta_ieq(const unsigned char *a, const char *b, size_t n) {
  for (size_t i = 0; i < n; i++) {
    unsigned char c = a[i];
    if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
    if (c != (unsigned char)b[i]) return 0;
  }
  return 1;
}

static int meta_hex(unsigned char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

/* The ASCII text at `at` (every second byte when wide, whose high bytes must be 0), at most cap bytes. */
static size_t meta_narrow(const unsigned char *at, size_t avail, int wide, unsigned char *out, size_t cap) {
  const size_t step = wide ? 2 : 1;
  size_t n = 0;
  for (; n < cap && (n + 1) * step <= avail; n++) {
    if (wide && at[n * step + 1]) break;
    out[n] = at[n * step];
  }
  return n;
}

enum { META_NONE = 0, META_FOUND, META_OTHER_TOKEN, META_NO_BLOB };

/* The address in text[0..n) (which starts at its scheme), read back to a plain one in out. */
static void link_decode(const unsigned char *text, size_t n, int percent, char *out) {
  size_t o = 0, i = 0;
  while (i < n && o < META_URL_MAX - 1) {
    unsigned char c = text[i];
    if (percent) {
      if (c == '&' || c < 33 || c > 126 || c == '"' || c == '\'' || c == '<' || c == '>' || c == '\\') break;
      if (c == '%' && i + 2 < n && meta_hex(text[i + 1]) >= 0 && meta_hex(text[i + 2]) >= 0) {
        out[o++] = (char)(meta_hex(text[i + 1]) * 16 + meta_hex(text[i + 2]));
        i += 3;
        continue;
      }
      out[o++] = (char)c;
      i++;
      continue;
    }
    if (c == '\\') {  // JSON / JavaScript escapes
      if (i + 1 < n && text[i + 1] == '/') { out[o++] = '/'; i += 2; continue; }
      if (i + 5 < n && (text[i + 1] == 'u' || text[i + 1] == 'U') && meta_hex(text[i + 2]) == 0 && meta_hex(text[i + 3]) == 0 &&
          meta_hex(text[i + 4]) >= 0 && meta_hex(text[i + 5]) >= 0) {
        const int v = meta_hex(text[i + 4]) * 16 + meta_hex(text[i + 5]);
        if (v < 33 || v > 126 || v == '"' || v == '\'') break;
        out[o++] = (char)v;
        i += 6;
        continue;
      }
      if (i + 3 < n && text[i + 1] == 'x' && meta_hex(text[i + 2]) >= 0 && meta_hex(text[i + 3]) >= 0) {
        const int v = meta_hex(text[i + 2]) * 16 + meta_hex(text[i + 3]);
        if (v < 33 || v > 126 || v == '"' || v == '\'') break;
        out[o++] = (char)v;
        i += 4;
        continue;
      }
      break;
    }
    if (c == '&') {  // HTML entities for &
      if (i + 4 < n && meta_ieq(text + i, "&amp;", 5)) { out[o++] = '&'; i += 5; continue; }
      if (i + 4 < n && meta_ieq(text + i, "&#38;", 5)) { out[o++] = '&'; i += 5; continue; }
      if (i + 5 < n && meta_ieq(text + i, "&#x26;", 6)) { out[o++] = '&'; i += 6; continue; }
    }
    if (c < 33 || c > 126 || c == '"' || c == '\'' || c == '<' || c == '>' || c == '`') break;
    out[o++] = (char)c;
    i++;
  }
  out[o] = 0;
}

/* Meta's callback: META_FOUND when it is this sign-in's (token=<token> and a non-empty blob=), else why not. */
static int meta_decode(const unsigned char *text, size_t n, const char *token, char *out) {
  // Percent-encoded inside another address: decode it all, and an unencoded & ends it.
  link_decode(text, n, n > 9 && (meta_ieq(text, "oculus%3a", 9) || (n > 16 && meta_ieq(text, "oculus-client%3a", 16))), out);
  const char *query = strchr(out, '?');
  if (!query) return META_NONE;
  int token_seen = 0, token_ok = 0, blob_ok = 0;
  for (const char *p = query + 1; *p;) {
    const char *end = strchr(p, '&');
    const size_t len = end ? (size_t)(end - p) : strlen(p);
    if (len >= 6 && !strncmp(p, "token=", 6)) {
      token_seen = 1;
      if (len == 6 + 16 && !strncmp(p + 6, token, 16)) token_ok = 1;
    }
    if (len > 5 && !strncmp(p, "blob=", 5)) blob_ok = 1;
    if (!end) break;
    p = end + 1;
  }
  if (token_ok && blob_ok) return META_FOUND;
  if (token_seen && !token_ok) return META_OTHER_TOKEN;
  return token_ok ? META_NO_BLOB : META_NONE;
}

/* What the scan saw, for the answer when nothing matched. */
struct meta_seen { unsigned long long hits, other_token, no_blob; };

/* The schemes as they can be written; the scan matches case-insensitively, plain and UTF-16LE. */
static const char *const meta_needles[] = {
  "oculus://", "oculus:\\/\\/", "oculus%3a%2f%2f", "oculus-client://", "oculus-client:\\/\\/", "oculus-client%3a%2f%2f",
};

static int meta_debug;

/* Nexus Mods' download link, the other address only a PC app can open (do_nxm): what the file's own "Mod manager download"
 * button sends the browser to, nxm://<game>/mods/<mod>/files/<file>?key=<key>&expires=<time>&user_id=<id>. `want` is the
 * part before the ?, and the link has to be good for a while yet: the page's older links stay in the browser's memory. */
static const char *const nxm_needles[] = {"nxm://", "nxm:\\/\\/", "nxm%3a%2f%2f"};
static long long nxm_after;

static int nxm_decode(const unsigned char *text, size_t n, const char *want, char *out) {
  link_decode(text, n, n > 6 && meta_ieq(text, "nxm%3a", 6), out);
  char *query = strchr(out, '?');
  if (!query) return META_NONE;
  const size_t path = (size_t)(query - out);
  if (path != strlen(want) || !meta_ieq((const unsigned char *)out, want, path)) return META_OTHER_TOKEN;
  int key_ok = 0;
  long long expires = 0;
  for (const char *p = query + 1; *p;) {
    const char *end = strchr(p, '&');
    const size_t len = end ? (size_t)(end - p) : strlen(p);
    if (len > 4 && !strncmp(p, "key=", 4)) key_ok = 1;
    if (len > 8 && !strncmp(p, "expires=", 8)) expires = atoll(p + 8);
    if (!end) break;
    p = end + 1;
  }
  return key_ok && expires > nxm_after ? META_FOUND : META_NO_BLOB;
}

/* Which address the scan looks for: Meta's callback, or Nexus's download link. */
static int link_nxm;

/* Looks through bytes[0..length) for this sign-in's callback (or this file's link); *found_at gets its offset. */
static int meta_scan(const unsigned char *bytes, size_t length, const char *token, char *url, struct meta_seen *seen,
                     size_t *found_at) {
  static unsigned char text[META_URL_MAX];
  for (size_t i = 0; i < length; i++) {
    const unsigned char c = bytes[i];
    if (link_nxm ? c != 'n' && c != 'N' : c != 'o' && c != 'O') continue;
    for (int wide = 0; wide < 2; wide++) {
      const size_t got = meta_narrow(bytes + i, length - i, wide, text, 24);
      int match = 0;
      const char *const *needles = link_nxm ? nxm_needles : meta_needles;
      const size_t count = link_nxm ? sizeof nxm_needles / sizeof nxm_needles[0] : sizeof meta_needles / sizeof meta_needles[0];
      for (size_t k = 0; k < count && !match; k++) {
        const size_t len = strlen(needles[k]);
        if (got >= len && meta_ieq(text, needles[k], len)) match = 1;
      }
      if (!match) continue;
      seen->hits++;
      const size_t n = meta_narrow(bytes + i, length - i, wide, text, META_URL_MAX - 1);
      const int verdict = link_nxm ? nxm_decode(text, n, token, url) : meta_decode(text, n, token, url);
      if (verdict == META_FOUND) {
        *found_at = i;
        return 1;
      }
      if (verdict == META_OTHER_TOKEN) seen->other_token++;
      if (verdict == META_NO_BLOB) seen->no_blob++;
      if (meta_debug && seen->hits <= 12) say("hit %s %.120s", wide ? "utf16" : "ascii", url);
    }
  }
  return 0;
}

static int meta_token_ok(const char *token) {
  if (strlen(token) != 16) return 0;
  for (const char *c = token; *c; c++) if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'f'))) return 0;
  return 1;
}

/* nxm: want=<the link up to its ?>, after=<now, in seconds>. Only what a Nexus address holds. */
static int link_wanted(const char **token) {
  link_nxm = *arg("want") != 0;
  if (!link_nxm) { *token = arg("token"); return meta_token_ok(*token); }
  *token = arg("want");
  nxm_after = atoll(arg("after"));
  if (strncmp(*token, "nxm://", 6) || strlen(*token) > 200) return 0;
  for (const char *c = *token + 6; *c; c++)
    if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') || *c == '/' || *c == '-' || *c == '_')) return 0;
  return 1;
}

static int meta_answer(const char *url) {
  static char line[META_URL_MAX + 32];
  int length = snprintf(line, sizeof line, "ok {\"url\":\"%s\"}\n", url);
  if (length <= 0 || length >= (int)sizeof line) return fail("meta: the address is too long");
  for (int sent = 0; sent < length;) {
    ssize_t count = write(STDOUT_FILENO, line + sent, (size_t)(length - sent));
    if (count <= 0) return 1;
    sent += (int)count;
  }
  return 0;
}

#ifdef GV_CONSOLE
#include <stddef.h>
#include <sys/user.h>
#include <time.h>
int sceSystemServiceLaunchWebBrowser(const char *uri, void *parameters);

static time_t meta_now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec;
}

static void meta_heartbeat(time_t *last) {
  const time_t now = meta_now();
  if (now != *last) { say("waiting"); *last = now; }
}

static void *meta_sysctl(int kind, int pid, size_t *size) {
  int mib[] = {CTL_KERN, KERN_PROC, kind, pid};
  *size = 0;
  if (sysctl(mib, 4, NULL, size, NULL, 0) || !*size || *size > (16u << 20)) return NULL;
  *size += *size / 4;
  void *bytes = calloc(1, *size);
  if (bytes && sysctl(mib, 4, bytes, size, NULL, 0)) { free(bytes); bytes = NULL; }
  return bytes;
}

/* The browser's processes (network first: a redirect passes through it), up to max. ki_comm is cut to 19
 * characters: SceNKNetworkProcess, SceNKWebProcess, and whatever else the browser runs as SceNK*. */
static int meta_browsers(pid_t *pids, char names[][20], int max) {
  size_t size;
  unsigned char *list = meta_sysctl(KERN_PROC_PROC, 0, &size);
  int count = 0;
  for (int network = 1; network >= 0; network--) {
    for (size_t at = 0; list && at + sizeof(int) <= size && count < max;) {
      struct kinfo_proc entry;
      int length;
      memcpy(&length, list + at, sizeof length);
      if (length < (int)(offsetof(struct kinfo_proc, ki_comm) + sizeof entry.ki_comm) || (size_t)length > size - at) break;
      memset(&entry, 0, sizeof entry);
      memcpy(&entry, list + at, (size_t)length < sizeof entry ? (size_t)length : sizeof entry);
      at += (size_t)length;
      if (meta_debug == 2 && network) say("proc %d %.19s", entry.ki_pid, entry.ki_comm);
      if (entry.ki_pid <= 0 || strncmp(entry.ki_comm, "SceNK", 5)) continue;
      if (!strncmp(entry.ki_comm, "SceNKNetworkProc", 16) != network) continue;
      pids[count] = entry.ki_pid;
      snprintf(names[count], 20, "%.19s", entry.ki_comm);
      count++;
    }
  }
  free(list);
  return count;
}

static int do_meta(void) {
  const char *token;
  if (!link_wanted(&token)) return fail("meta: bad token");
  long seconds = atol(arg("seconds"));
  if (seconds < 1 || seconds > 900) seconds = 600;
  meta_debug = atoi(arg("debug"));
  if (*arg("open")) {   // the Mac's console test: the app opens the page itself (Linking.openURL)
    const int code = sceSystemServiceLaunchWebBrowser(arg("open"), NULL);
    if (code < 0) return fail("meta: the browser didn't open (0x%08x)", (unsigned)code);
  }
  enum { CHUNK = 1 << 20, OVERLAP = META_URL_MAX * 2, MAX_PROCS = 8 };
  unsigned char *chunk = malloc(CHUNK + OVERLAP);
  char *url = malloc(META_URL_MAX);
  if (!chunk || !url) return fail("meta: out of memory");
  const time_t deadline = meta_now() + seconds;
  time_t beat = 0;
  unsigned long long passes = 0, scanned = 0;
  struct meta_seen seen = {0, 0, 0};
  int most = 0;
  char seen_names[160] = "";
  while (meta_now() < deadline) {
    meta_heartbeat(&beat);
    pid_t pids[MAX_PROCS];
    char names[MAX_PROCS][20];
    const int count = meta_browsers(pids, names, MAX_PROCS);
    if (meta_debug == 2) meta_debug = 1;
    if (count > most) {
      most = count;
      seen_names[0] = 0;
      for (int p = 0; p < count; p++)
        snprintf(seen_names + strlen(seen_names), sizeof seen_names - strlen(seen_names), "%s%s", p ? ", " : "", names[p]);
    }
    for (int p = 0; p < count; p++) {
      const pid_t pid = pids[p];
      size_t size = 0;
      unsigned char *map = meta_sysctl(KERN_PROC_VMMAP, pid, &size);
      for (size_t at = 0; map && at + sizeof(int) <= size;) {
        struct kinfo_vmentry entry;
        int length;
        memcpy(&length, map + at, sizeof length);
        if (length < (int)offsetof(struct kinfo_vmentry, kve_path) + 1 || (size_t)length > size - at) break;
        memset(&entry, 0, sizeof entry);
        memcpy(&entry, map + at, (size_t)length < sizeof entry ? (size_t)length : sizeof entry);
        at += (size_t)length;
        const int eligible = (entry.kve_type == KVME_TYPE_DEFAULT || entry.kve_type == KVME_TYPE_SWAP) &&
                             (entry.kve_protection & (KVME_PROT_READ | KVME_PROT_WRITE)) == (KVME_PROT_READ | KVME_PROT_WRITE) &&
                             !(entry.kve_protection & KVME_PROT_EXEC) &&
                             entry.kve_start >= 0x4000 && entry.kve_start < entry.kve_end;
        if (!eligible) continue;
        for (uint64_t from = entry.kve_start; from < entry.kve_end; from += CHUNK) {
          meta_heartbeat(&beat);
          // Each read runs on past the chunk, so an address that starts near its end is read whole.
          const size_t want = entry.kve_end - from < CHUNK + OVERLAP ? (size_t)(entry.kve_end - from) : CHUNK + OVERLAP;
          if (kernel_proc_copyout(pid, (intptr_t)from, chunk, want) < 0) continue;
          scanned += want < CHUNK ? want : CHUNK;
          size_t found_at = 0;
          // Only starts inside the chunk count; the overlap is the next chunk's.
          if (meta_scan(chunk, want, token, url, &seen, &found_at) && found_at < CHUNK) {
            say("meta: found in %s", names[p]);
            const int code = meta_answer(url);
            memset(url, 0, META_URL_MAX);
            free(map);
            return code;
          }
        }
      }
      free(map);
    }
    passes++;
    if (passes == 1) say("scan %llu MiB in %d processes", scanned >> 20, count);
    usleep(300000);
  }
  if (link_nxm)
    return fail("nxm: no download link reached the browser in %ld s (%llu passes, %llu MiB read; browser %s; links %llu, other files' %llu, "
                "out of date %llu)", seconds, passes, scanned >> 20, most ? seen_names : "not found", seen.hits, seen.other_token, seen.no_blob);
  return fail("meta: no sign-in reached the browser in %ld s (%llu passes, %llu MiB read; browser %s; oculus addresses %llu, "
              "another sign-in's %llu, without a blob %llu)", seconds, passes, scanned >> 20,
              most ? seen_names : "not found", seen.hits, seen.other_token, seen.no_blob);
}
#else
/* The Mac: scans a file instead (file=<path>), which is how tests/engine/test_meta_scan.sh checks every form. */
static int do_meta(void) {
  const char *token;
  if (!link_wanted(&token)) return fail("meta: bad token");
  if (!*arg("file")) return fail("meta: needs the console");
  FILE *f = fopen(arg("file"), "rb");
  if (!f) return fail("meta: %s: %s", arg("file"), strerror(errno));
  static unsigned char bytes[8 << 20];
  const size_t length = fread(bytes, 1, sizeof bytes, f);
  fclose(f);
  static char url[META_URL_MAX];
  struct meta_seen seen = {0, 0, 0};
  size_t found_at = 0;
  if (meta_scan(bytes, length, token, url, &seen, &found_at)) return meta_answer(url);
  if (link_nxm) return fail("nxm: links %llu, other files' %llu, out of date %llu", seen.hits, seen.other_token, seen.no_blob);
  return fail("meta: oculus addresses %llu, another sign-in's %llu, without a blob %llu", seen.hits, seen.other_token,
              seen.no_blob);
}
#endif

// --- words: which of some words a file holds ------------------------------------------------------------
/* A Unity mod's loader (data/nexuslayout.js): a .NET library names the libraries it needs as plain text in its metadata, so
 * "BepInEx" or "MelonLoader" in it says which one loads it. path=<file> words=<a|b|c> -> ok {"words":["a"]}. Whole words only:
 * the byte on either side isn't a letter or digit. Files over 64 MB aren't a mod's own library. */
static int word_char(int c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

static int do_words(void) {
  const char *path = arg("path");
  FILE *f = fopen(path, "rb");
  if (!f) return fail("words: %s: %s", path, strerror(errno));
  struct stat st;
  if (fstat(fileno(f), &st) || st.st_size <= 0 || st.st_size > (64 << 20)) { fclose(f); say("ok {\"words\":[]}"); return 0; }
  const size_t size = (size_t)st.st_size;
  unsigned char *bytes = malloc(size);
  const size_t got = bytes ? fread(bytes, 1, size, f) : 0;
  fclose(f);
  if (got != size) { free(bytes); return fail("words: %s can't be read", path); }
  char list[256], found[512] = "";
  snprintf(list, sizeof list, "%s", arg("words"));
  for (char *rest = NULL, *word = strtok_r(list, "|", &rest); word; word = strtok_r(NULL, "|", &rest)) {
    const size_t len = strlen(word);
    int plain = len > 0 && len < 64;
    for (const char *c = word; *c; c++) if (!word_char(*c) && *c != '.' && *c != '_') plain = 0;
    if (!plain) continue;
    for (size_t at = 0; at + len <= size; at++) {
      const unsigned char *hit = memchr(bytes + at, word[0], size - at - len + 1);
      if (!hit) break;
      at = (size_t)(hit - bytes);
      if (memcmp(hit, word, len) || (at && word_char(hit[-1])) || (at + len < size && word_char(hit[len]))) continue;
      snprintf(found + strlen(found), sizeof found - strlen(found), "%s\"%s\"", found[0] ? "," : "", word);
      break;
    }
  }
  free(bytes);
  say("ok {\"words\":[%s]}", found);
  return 0;
}

// --- near: the text around some words in a file ---------------------------------------------------------
/* What a game says about SteamVR or OpenXR is in its own text (Unity's global-metadata.dat holds every sentence of the
 * code): VR Kanojo's message stayed after everything it was thought to look at said SteamVR (389, 440, 539, 636).
 * path=<file> words=<a|b> out=<text file> -> ok {"hits":n}; 60 bytes before and 180 after each hit (upper and lower case
 * the same), hits that overlap in one piece, anything that isn't text as a dot, 24 KB at most. A .dll's UTF-16 text only. */
static int do_near(void) {
  const char *path = arg("path"), *to = arg("out");
  FILE *f = fopen(path, "rb");
  if (!f) return fail("near: %s: %s", path, strerror(errno));
  struct stat st;
  if (fstat(fileno(f), &st) || st.st_size <= 0 || st.st_size > (96 << 20)) { fclose(f); say("ok {\"hits\":0}"); return 0; }
  size_t size = (size_t)st.st_size;
  unsigned char *bytes = malloc(size);
  const size_t got = bytes ? fread(bytes, 1, size, f) : 0;
  fclose(f);
  if (got != size) { free(bytes); return fail("near: %s can't be read", path); }
  // A .NET library (Unity's Mono games) keeps its sentences as UTF-16 and its names as plain text: only the sentences
  const char *dot = strrchr(path, '.');
  if (dot && !strcasecmp(dot, ".dll")) {
    size_t text = 0;
    for (size_t i = 0; i + 1 < size;) {
      if (bytes[i] >= 0x20 && bytes[i] < 0x7f && !bytes[i + 1]) { const unsigned char c = bytes[i]; i += 2; bytes[text++] = c; }
      else { i++; if (text && bytes[text - 1] != '\n') bytes[text++] = '\n'; }
    }
    size = text;
  }
  char list[256], *word[8];
  size_t len[8], words = 0, written = 0;
  snprintf(list, sizeof list, "%s", arg("words"));
  for (char *rest = NULL, *w = strtok_r(list, "|", &rest); w && words < 8; w = strtok_r(NULL, "|", &rest))
    if (strlen(w) > 2) { for (char *c = w; *c; c++) *c = (char)tolower((unsigned char)*c); word[words] = w; len[words++] = strlen(w); }
  FILE *o = fopen(to, "wb");
  if (!o) { free(bytes); return fail("near: %s: %s", to, strerror(errno)); }
  unsigned hits = 0;
  size_t until = 0;   // the piece being written ends here
  for (size_t at = 0; at < size && written < (24 << 10); at++) {
    const int c = tolower(bytes[at]);
    for (size_t w = 0; w < words; w++) {
      if (c != word[w][0] || at + len[w] > size) continue;
      size_t n = 1;
      while (n < len[w] && tolower(bytes[at + n]) == word[w][n]) n++;
      if (n < len[w]) continue;
      hits++;
      const size_t from = at > 60 ? at - 60 : 0, to_ = at + len[w] + 180 < size ? at + len[w] + 180 : size;
      size_t i = from > until ? from : until;
      if (hits > 1 && from > until) { fputc('\n', o); written++; }
      for (; i < to_; i++, written++) fputc(bytes[i] >= 0x20 && bytes[i] != 0x7f ? bytes[i] : '.', o);
      until = to_;
      break;
    }
  }
  fputc('\n', o);
  const int bad = ferror(o) | fclose(o);
  free(bytes);
  if (bad) return fail("near: %s can't be written", to);
  say("ok {\"hits\":%u}", hits);
  return 0;
}

// --- shortcuts ----------------------------------------------------------------------------------
// A Windows shortcut (.lnk, [MS-SHLLINK]) in a game's folder, made on a PC to start the game with arguments (-vr,
// -force-d3d11): read, never run. Players asked to pick one in Add from a folder (Discord suggestion
// 1572174627155873842, impurfect): the app maps its target into the folder (data/launchfile.js).
// ok {"target":..,"relative":..,"workdir":..,"args":..}: LinkInfo's local base path + common path suffix (the
// Unicode ones when the header has them), and the RELATIVE_PATH, WORKING_DIR and COMMAND_LINE_ARGUMENTS strings.

// a NUL-ended string at `at` (ANSI, or UTF-16 when wide) into UTF-8 `out`
static void lnk_cstr(const unsigned char *b, size_t size, size_t at, int wide, char *out, size_t capacity) {
  size_t n = 0;
  out[0] = 0;
  while (at + (wide ? 1u : 0u) < size && n + 4 < capacity) {
    unsigned c = wide ? le16(b + at) : b[at];
    if (!c) break;
    at += wide ? 2 : 1;
    if (c < 0x80) out[n++] = (char)c;
    else if (c < 0x800) { out[n++] = (char)(0xc0 | c >> 6); out[n++] = (char)(0x80 | (c & 0x3f)); }
    else { out[n++] = (char)(0xe0 | c >> 12); out[n++] = (char)(0x80 | ((c >> 6) & 0x3f)); out[n++] = (char)(0x80 | (c & 0x3f)); }
  }
  out[n] = 0;
}

static int do_lnk(void) {
  const char *path = arg("path");
  FILE *f = fopen(path, "rb");
  if (!f) return fail("lnk: %s: %s", path, strerror(errno));
  static unsigned char b[1 << 20];
  const size_t size = fread(b, 1, sizeof b, f);
  fclose(f);
  static const unsigned char clsid[16] = {0x01, 0x14, 0x02, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
  if (size < 0x4c || le32(b) != 0x4c || memcmp(b + 4, clsid, 16)) return fail("lnk: %s isn't a Windows shortcut", path);
  const uint32_t flags = le32(b + 0x14);
  const int wide = (flags & 0x80) != 0;
  size_t at = 0x4c;
  if (flags & 0x1) {   // HasLinkTargetIDList: a shell item list, skipped (LinkInfo says the path in text)
    if (at + 2 > size) return fail("lnk: %s ends in its item list", path);
    at += 2 + le16(b + at);
  }
  char base[1024] = "", suffix[512] = "", target[1600] = "";
  if (flags & 0x2) {   // HasLinkInfo
    if (at + 0x1c > size) return fail("lnk: %s ends in its link info", path);
    const size_t info = at, info_size = le32(b + at), header = le32(b + at + 4), info_flags = le32(b + at + 8);
    if (info_size < 0x1c || info + info_size > size) return fail("lnk: %s has a link info of %zu bytes", path, info_size);
    const size_t base_at = le32(b + at + 0x10), suffix_at = le32(b + at + 0x18);
    const int unicode = header >= 0x24;
    const size_t base_w = unicode ? le32(b + at + 0x1c) : 0, suffix_w = unicode ? le32(b + at + 0x20) : 0;
    if (info_flags & 1) {  // VolumeIDAndLocalBasePath
      if (base_w && base_w < info_size) lnk_cstr(b, info + info_size, info + base_w, 1, base, sizeof base);
      else if (base_at < info_size) lnk_cstr(b, info + info_size, info + base_at, 0, base, sizeof base);
    }
    if (suffix_w && suffix_w < info_size) lnk_cstr(b, info + info_size, info + suffix_w, 1, suffix, sizeof suffix);
    else if (suffix_at && suffix_at < info_size) lnk_cstr(b, info + info_size, info + suffix_at, 0, suffix, sizeof suffix);
    snprintf(target, sizeof target, "%s%s", base, suffix);
    at = info + info_size;
  }
  // StringData, in this order, each a count of characters and the characters (no NUL)
  static const uint32_t order[] = {0x4, 0x8, 0x10, 0x20, 0x40};
  char text[5][2048] = {"", "", "", "", ""};
  for (int k = 0; k < 5; k++) {
    if (!(flags & order[k])) continue;
    if (at + 2 > size) return fail("lnk: %s ends in its strings", path);
    const size_t count = le16(b + at), bytes = count * (wide ? 2 : 1);
    at += 2;
    if (at + bytes > size) return fail("lnk: %s ends in a string", path);
    static unsigned char one[1 << 16];
    memcpy(one, b + at, bytes);
    one[bytes] = 0;
    if (wide) one[bytes + 1] = 0;
    lnk_cstr(one, bytes + 2, 0, wide, text[k], sizeof text[k]);
    at += bytes;
  }
  char j_target[3300], j_rel[4200], j_dir[4200], j_args[4200];
  json_text(j_target, sizeof j_target, target);
  json_text(j_rel, sizeof j_rel, text[1]);
  json_text(j_dir, sizeof j_dir, text[2]);
  json_text(j_args, sizeof j_args, text[3]);
  // longer than say()'s line can be: written whole
  static char answer[16400];
  const int n = snprintf(answer, sizeof answer, "ok {\"target\":\"%s\",\"relative\":\"%s\",\"workdir\":\"%s\",\"args\":\"%s\"}\n",
                         j_target, j_rel, j_dir, j_args);
  if (n <= 0 || n >= (int)sizeof answer || write(STDOUT_FILENO, answer, (size_t)n) != n) return 1;
  return 0;
}

int main(void) {
  signal(SIGPIPE, SIG_IGN);
  char line[PATH_MAX * 2 + 64], verb[32];
  if (!read_line(line, sizeof line) || strcmp(line, "GVT1") || !read_line(verb, sizeof verb)) return fail("bad request");
  while (read_line(line, sizeof line) && line[0]) {
    char *equals = strchr(line, '=');
    if (!equals || key_count == MAX_KEYS) return fail("bad request line");
    *equals = 0;
    snprintf(keys[key_count].key, sizeof keys[0].key, "%s", line);
    snprintf(keys[key_count].value, sizeof keys[0].value, "%s", equals + 1);
    key_count++;
  }
  static const struct { const char *name; int (*run)(void); } verbs[] = {
    {"art", do_art}, {"copy", do_copy}, {"unpack7z", do_unpack7z}, {"vpkpatch", do_vpkpatch}, {"open", do_open}, {"allow", do_allow}, {"remove", do_remove}, {"rmtree", do_rmtree}, {"launch", do_launch},
    {"api", do_api}, {"exports", do_exports}, {"clips", do_clips}, {"shots", do_shots}, {"shot", do_shot}, {"crashes", do_crashes}, {"titles", do_titles},
    {"apk", do_apk}, {"meta", do_meta}, {"nxm", do_meta}, {"words", do_words}, {"near", do_near}, {"unbind", do_unbind}, {"ownmem", do_ownmem}, {"ownwrite", do_ownwrite}, {"unixcall", do_unixcall}, {"gles32", do_gles32}, {"lnk", do_lnk},
    {"modinfo", do_modinfo}, {"modput", do_modput}, {"modout", do_modout}, {"modmark", do_modmark},
  };
  for (size_t i = 0; i < sizeof verbs / sizeof verbs[0]; i++)
    if (!strcmp(verb, verbs[i].name)) return verbs[i].run();
  return fail("unknown request %s", verb);
}
