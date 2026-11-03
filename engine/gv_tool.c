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
//   art     out, color, [cover], [hero]         icon0.png, pic0.png, pic1.png in out
//   copy    from, to                            the folder, each file written whole, all 777
//   allow   list, titles                        the helper's allow-list, owned by root
//   remove  title                               takes a title out of the console's inventory
//   rmtree  path                                deletes a folder; links are removed, not followed
//   launch  title, [wait]                       starts a title (a tile or a PS5 game) once `wait` has closed
//   exports out                                 PS VR2 library exports by NID from the kernel, for PS5XR
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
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

#define MAX_KEYS 16

static struct { char key[32]; char value[PATH_MAX * 2]; } keys[MAX_KEYS];
static int key_count;

static const char *arg(const char *key) {
  for (int i = 0; i < key_count; i++)
    if (!strcmp(keys[i].key, key)) return keys[i].value;
  return "";
}

static void say(const char *format, ...) {
  char line[1024];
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

// Written beside its name and renamed in, open to every user: the console's services read it.
static int save_png(const char *folder, const char *name, const Picture *picture) {
  char path[PATH_MAX], part[PATH_MAX];
  snprintf(path, sizeof path, "%s/%s", folder, name);
  snprintf(part, sizeof part, "%s.part", path);
  int fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0777);
  if (fd < 0) return -1;
  const int file = fd;
  const int ok = stbi_write_png_to_func(png_bytes, &fd, picture->w, picture->h, 3, picture->rgb, picture->w * 3);
  close(file);
  if (!ok || fd < 0 || chmod(part, 0777) != 0 || rename(part, path) != 0) { unlink(part); return -1; }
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
  say("p 0 3");
  if (cover.rgb) fill(&icon, &cover);
  else plate(&icon, color);
  if (save_png(out, "icon0.png", &icon)) return fail("art: can't write icon0.png in %s: %s", out, strerror(errno));
  say("p 1 3");
  if (hero.rgb) fill(&wide, &hero);
  else if (cover.rgb) { fill(&wide, &cover); darken(&wide, 0.45); }
  else plate(&wide, color);
  if (save_png(out, "pic0.png", &wide)) return fail("art: can't write pic0.png in %s: %s", out, strerror(errno));
  say("p 2 3");
  if (save_png(out, "pic1.png", &wide)) return fail("art: can't write pic1.png in %s: %s", out, strerror(errno));
  say("ok {\"cover\":%s,\"hero\":%s}", cover.rgb ? "true" : "false", hero.rgb ? "true" : "false");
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
  int in = open(from, O_RDONLY), out = in < 0 ? -1 : open(part, O_WRONLY | O_CREAT | O_TRUNC, 0777);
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
  if (mkdir(to, 0777) != 0 && errno != EEXIST) { closedir(dir); return -1; }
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
  if (copy_tree(arg("from"), arg("to")) != 0) return fail("copy: %s to %s: %s", arg("from"), arg("to"), strerror(errno));
  say("ok {\"files\":%lu}", done_count);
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
  int opengl = 0, direct3d = 0;
  if (table + count * 40 <= (uint32_t)got) {
    const off_t start = pe_offset(head + table, count, imports);
    for (int i = 0; start >= 0 && i < 512; i++) {
      uint8_t descriptor[20];
      char name[64] = "";
      if (pread(file, descriptor, sizeof descriptor, start + i * 20) != sizeof descriptor || !read_u32(descriptor + 12)) break;
      const off_t at = pe_offset(head + table, count, read_u32(descriptor + 12));
      if (at < 0 || pread(file, name, sizeof name - 1, at) <= 0) continue;
      opengl |= !strcasecmp(name, "opengl32.dll");
      direct3d |= !strncasecmp(name, "d3d", 3) && strcasecmp(name, "d3dcompiler_47.dll") && strncasecmp(name, "d3dx", 4);
      direct3d |= !strcasecmp(name, "dxgi.dll");
    }
  }
  close(file);
  say("ok {\"opengl\":%s,\"direct3d\":%s,\"machine\":%u}", opengl ? "true" : "false", direct3d ? "true" : "false",
      read_u16(head + pe + 4));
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
  if (!S_ISDIR(info.st_mode)) { tick(); return unlink(path); }
  DIR *dir = opendir(path);
  if (!dir) return -1;
  int status = 0;
  for (struct dirent *entry; status == 0 && (entry = readdir(dir));) {
    if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
    char inner[PATH_MAX];
    snprintf(inner, sizeof inner, "%s/%s", path, entry->d_name);
    status = remove_tree(inner);
  }
  closedir(dir);
  return status == 0 ? rmdir(path) : status;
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

static int do_remove(void) {
  const char *title = arg("title");
  if (!valid_title(title) || strncmp(title, "FAKE79", 6)) return fail("remove: only Ghost VR's own titles");
  // In this order: the library first, then the installer's id.
  int code = sceAppInstUtilInitialize();
  if (code) return fail("remove: the install service refused to start (0x%08x)", (unsigned)code);
  kernel_set_ucred_authid(-1, INSTALLER_AUTHID);
  code = sceAppInstUtilAppUnInstall(title);
  if (code) return fail("remove: the console refused (0x%08x)", (unsigned)code);
  say("ok {}");
  return 0;
}

static int do_launch(void) {
  const char *title = arg("title"), *wait = arg("wait");
  if (!valid_title(title)) return fail("launch: bad title id");
  // The app that asked closes after this line; it can't start a big app from behind itself.
  say("ready");
  if (valid_title(wait)) {
    for (int waited = 0; sceLncUtilGetAppId(wait) >= 0; waited += POLL_MS) {
      if (waited >= CLOSE_TIMEOUT_MS) return fail("launch: %s did not close", wait);
      usleep(POLL_MS * 1000);
    }
    usleep(SETTLE_MS * 1000);
  }
  // A tile added just now isn't installed: ShadowMount doesn't scan while a title runs, so it only
  // starts when the app has closed, and it installs the tile twice in a row (LESSONS). Only Ghost
  // VR's own tiles wait; a PS5 game is installed already, often with no mount.lnk or on the M.2.
  char mount_link[PATH_MAX];
  struct stat info;
  snprintf(mount_link, sizeof mount_link, "/user/app/%s/mount.lnk", title);
  if (strncmp(title, "FAKE79", 6) == 0 && lstat(mount_link, &info) != 0) {
    for (int waited = 0; lstat(mount_link, &info) != 0; waited += POLL_MS) {
      if (waited >= INSTALL_TIMEOUT_MS) return fail("launch: %s isn't installed yet", title);
      usleep(POLL_MS * 1000);
    }
    usleep(INSTALL_SETTLE_MS * 1000);
  }
  sceUserServiceInitialize(NULL);
  LncAppParam param = {sizeof param, 0, 0, 0, 0};
  sceUserServiceGetForegroundUser((int *)&param.user_id);
  const int code = sceLncUtilLaunchApp(title, NULL, &param);
  if (code < 0) return fail("launch: the console refused (0x%08x)", (unsigned)code);
  say("ok {}");
  return 0;
}
#else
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
    {"art", do_art}, {"copy", do_copy}, {"allow", do_allow}, {"remove", do_remove}, {"rmtree", do_rmtree}, {"launch", do_launch},
    {"api", do_api}, {"exports", do_exports},
  };
  for (size_t i = 0; i < sizeof verbs / sizeof verbs[0]; i++)
    if (!strcmp(verb, verbs[i].name)) return verbs[i].run();
  return fail("unknown request %s", verb);
}
