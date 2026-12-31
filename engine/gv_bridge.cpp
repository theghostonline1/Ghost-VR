// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// globalThis.__ghostvr on the console, in the bridge form Ghost Play uses:
//   start(verb, requestText) -> id     sends gv-tool.elf with the request to the payload loader
//   poll(id) -> json | null            {lines: [...], done: bool}, the answer lines since last time
//   call(name, jsonArgs) -> json       Steam, the showcase upload and the Nexus Mods sign-in, in this process
//                                      (gv_steam.hpp, gv_showcase.hpp, gv_nexus.hpp)
//   tail(path, maxBytes) -> text|null  the end of a file, for a problem report's logs (readFile stops at 8 MiB)
// Sense controllers steer the app too: --wrap=scePadRead lays them over the DualSense samples PS5 React
// reads (sense_* below).
// Linked into PS5 React's own host with --wrap on its host API install (engine/build_app.py), so the
// rest of the eboot is PS5 React's, unchanged. The tool is in the app's resources, data/kit.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "psvr2/fonts.h"
#include "psvr2/loft.h"
#include "psvr2/mode.h"
#include "gv_nexus.hpp"
#include "gv_showcase.hpp"
#include "gv_steam.hpp"
#include "host_api.hpp"
#include "damage_tracker.hpp"
#include "payload_loader.hpp"
extern "C" {
#include "quickjs.h"
#include "er_scene.h"
#include "software_backend.h"

#define GV_TITLE_ID "PPSA99480"  // app/ghost-vr/app.json
}

// The linker's --wrap of PS5 React's C++ function, by its mangled name.
#define REAL_INSTALL __real__Z26ps5_react_install_host_apiP9JSContext
#define WRAP_INSTALL __wrap__Z26ps5_react_install_host_apiP9JSContext
extern "C" void REAL_INSTALL(JSContext *ctx);
extern "C" void WRAP_INSTALL(JSContext *ctx);

// On a start for the loft, load the VR libraries while the normal app module
// paths are available. No headset, tracker or camera session is started here.
// A missing VR library must not block opening Ghost VR's TV interface. Every
// other start (psvr2/mode.h) goes straight on: nothing of the loft is loaded.
extern "C" int __real_main(void);
extern "C" int __wrap_main(void) {
  if (gv_loft_started()) {
    gv_loft_begin();
    gv_loft_preload();
  }
  return __real_main();
}

// Updated by React's layout effect and consumed after the same frame's
// commit. The presenter never retains a pointer into React's storage.
static int bands[4] = {};
extern "C" const ERLayer *__real_er_get_layers(int *count);
extern "C" const ERLayer *__wrap_er_get_layers(int *count) {
  const ERLayer *layers = __real_er_get_layers(count);
  // The loft uses one marker layer, rendered into a window texture by the
  // headset worker. Ordinary TV layers must never reach the loft.
  if (gv_home_wants_picture() && count) {
    const ERLayer *art = layers && *count && gv_window_layer(*count, layers[0].dst.w, layers[0].dst.h) ? layers : nullptr;
    if (*count == 0 || art) {
      static std::string image;
      static uint64_t id;
      const char *name = art && art->image ? art->image : "";
      if (image != name) { image = name; ++id; }
      gv_home_publish(er_software_framebuffer(), er_software_fb_width(), er_software_fb_height(),
                      bands[0], bands[1], bands[2], bands[3], damage_tracker_area() != 0,
                      art ? art->pixels : nullptr, art ? art->image_w : 0, art ? art->image_h : 0, id);
      *count = 0;
    }
  }
  return layers;
}

extern "C" void __real_er_runtime_shutdown(void);
extern "C" void __wrap_er_runtime_shutdown(void) {
  gv_home_shutdown();
  __real_er_runtime_shutdown();
}

// PS VR2 Sense controllers drive the app like a DualSense, for players in the headset. PS5 React reads the
// DualSense with scePadRead (ps5-homebrew-ui Pad::read, once a frame); each sample gets both Sense
// controllers laid over it. Their buttons are the DualSense's own bits (scePadVrControllerReadState +0x00,
// read the way Horizon Call of the Mountain reads it, pc/ps5xr psvr2.c), the triggers +0x08/+0x09, the
// stick +0x04/+0x05 and connected +0x40 bit 0. Navigation reads only the left stick and the d-pad, which a
// Sense controller lacks, so the stick pushed furthest, either hand's, becomes the left stick.
struct RawPadSample {
  uint32_t buttons;
  uint8_t left_x, left_y, right_x, right_y, l2, r2;
  uint8_t reserved0[66];
  int32_t connected;
  uint64_t timestamp_us;
  uint8_t extension[16];
  uint8_t connected_count;
  uint8_t reserved1[15];
};
static_assert(sizeof(RawPadSample) == 120, "scePadRead sample");
extern "C" {
int __real_scePadRead(int handle, RawPadSample *samples, int count);
int __wrap_scePadRead(int handle, RawPadSample *samples, int count);
int scePadOpen(int user, int type, int index, const void *param);
int scePadGetHandle(int user, int type, int index);
int scePadVrControllerReadState(int handle, void *state);
int sceUserServiceGetInitialUser(int *user);
}

namespace {

constexpr uint32_t kIntercepted = 0x80000000u;   // the system has the controller (its own menus)

struct SenseState {
  bool active = false;   // a connected Sense controller the app may read
  uint32_t buttons = 0;
  uint8_t stick_x = 128, stick_y = 128, l2 = 0, r2 = 0;
};

struct Sense {
  int handle[2] = {-1, -1};   // type 3 left, 4 right
  bool connected[2] = {};
  uint64_t next_try = 0;
  int user = -1;
} sense;
RawPadSample last_pad{};   // the newest DualSense sample, for a frame where only a Sense controller moved

uint64_t now_us() {
  timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return uint64_t(t.tv_sec) * 1000000u + uint64_t(t.tv_nsec) / 1000u;
}

// app.log beside the JS lines (state.js note), so a problem report carries them.
void sense_log(const char *line) {
  const int fd = ::open("/data/ghostvr/app.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
  if (fd < 0) return;
  char text[160];
  const int n = std::snprintf(text, sizeof text, "sense: %s\n", line);
  if (n > 0) (void)!::write(fd, text, size_t(n) < sizeof text ? size_t(n) : sizeof text - 1);
  ::close(fd);
}

int deflection(uint8_t x, uint8_t y) { return std::max(std::abs(int(x) - 128), std::abs(int(y) - 128)); }

SenseState sense_read() {
  SenseState out;
  const uint64_t now = now_us();
  // Controllers switched on later are picked up: try the closed sides every 2 s.
  if ((sense.handle[0] < 0 || sense.handle[1] < 0) && now >= sense.next_try) {
    sense.next_try = now + 2000000;
    if (sense.user < 0 && sceUserServiceGetInitialUser(&sense.user) != 0) {
      sense.user = -1;
      static bool said;
      if (!said) sense_log("no initial user yet");
      said = true;
    }
    for (int side = 0; side < 2 && sense.user >= 0; side++) {
      if (sense.handle[side] >= 0) continue;
      const int opened = scePadOpen(sense.user, 3 + side, 0, nullptr);
      const int h = opened >= 0 ? opened : scePadGetHandle(sense.user, 3 + side, 0);
      if (h < 0) {
        // 0.9.9 logged nothing here, so testers' "Sense does nothing in the app" left no trace: each
        // side's refusal, once per distinct answer.
        static int last[2] = {1, 1};
        if (h != last[side]) {
          last[side] = h;
          char line[96];
          std::snprintf(line, sizeof line, "%s Sense controller refused: open 0x%x, handle 0x%x (user %d)",
                        side ? "right" : "left", unsigned(opened), unsigned(h), sense.user);
          sense_log(line);
        }
        continue;
      }
      sense.handle[side] = h;
      char line[64];
      std::snprintf(line, sizeof line, "%s Sense controller pad 0x%x", side ? "right" : "left", unsigned(h));
      sense_log(line);
    }
  }
  int best = -1;
  for (int side = 0; side < 2; side++) {
    if (sense.handle[side] < 0) continue;
    uint8_t raw[0x68] = {};
    const bool on = scePadVrControllerReadState(sense.handle[side], raw) == 0 && (raw[0x40] & 1);
    if (on != sense.connected[side]) {
      sense.connected[side] = on;
      sense_log(side ? (on ? "right connected" : "right gone") : (on ? "left connected" : "left gone"));
    }
    uint32_t buttons;
    std::memcpy(&buttons, raw, 4);
    if (!on || (buttons & kIntercepted)) continue;
    out.active = true;
    out.buttons |= buttons;
    out.l2 = std::max(out.l2, raw[8]);
    out.r2 = std::max(out.r2, raw[9]);
    const int d = deflection(raw[4], raw[5]);
    if (d > best) {
      best = d;
      out.stick_x = raw[4];
      out.stick_y = raw[5];
    }
  }
  return out;
}

void sense_merge(RawPadSample &pad, const SenseState &s) {
  if ((pad.buttons & kIntercepted) && pad.connected) return;   // the system's menus have the input
  if (!pad.connected) {   // a player with only the Sense controllers on
    std::memset(&pad, 0, sizeof pad);
    pad.left_x = pad.left_y = pad.right_x = pad.right_y = 128;
    pad.connected = 1;
    pad.connected_count = 1;
  }
  pad.buttons |= s.buttons;
  pad.l2 = std::max(pad.l2, s.l2);
  pad.r2 = std::max(pad.r2, s.r2);
  if (deflection(s.stick_x, s.stick_y) > deflection(pad.left_x, pad.left_y)) {
    pad.left_x = s.stick_x;
    pad.left_y = s.stick_y;
  }
}

}  // namespace

extern "C" int __wrap_scePadRead(int handle, RawPadSample *samples, int count) {
  int got = __real_scePadRead(handle, samples, count);
  static bool first = true;
  if (first) {   // whether the wrap runs at all (no sense: line in any 0.9.9 report)
    first = false;
    char line[80];
    std::snprintf(line, sizeof line, "the app's pad reads come through (pad 0x%x, %d samples)", unsigned(handle), got);
    sense_log(line);
  }
  if (got > 0) last_pad = samples[got - 1];
  static bool was_headset = false, release = false;
  const bool headset = gv_home_wants_picture();
  if (was_headset != headset) {
    was_headset = headset;
    release = true;
    if (got <= 0) last_pad = {};
  }
  SenseState s;
  if (headset) s.active = gv_home_controls(&s.buttons, &s.stick_x, &s.stick_y) != 0;
  else s = sense_read();
  if (release) {
    if (s.active) release = s.buttons || s.l2 > 32 || s.r2 > 32 || deflection(s.stick_x, s.stick_y) > 30;
    return got;
  }
  if (!s.active || count < 1) return got;
  if (got <= 0) {   // no new DualSense sample this frame: the last one, with the Sense controllers on it
    samples[0] = last_pad;
    got = 1;
  }
  for (int i = 0; i < got; i++) sense_merge(samples[i], s);
  return got;
}

namespace {

struct Job {
  std::string request;
  std::vector<std::string> lines;
  bool done = false;
};
std::mutex guard;
std::map<int, Job *> jobs;
int next_id = 1;

void finish(Job *job, const std::string &last) {
  std::lock_guard<std::mutex> lock(guard);
  if (!last.empty()) job->lines.push_back(last);
  job->done = true;
}

// The tool reports at least once a minute; silence after that means it died.
void *run(void *context) {
  Job *job = static_cast<Job *>(context);
  std::string error;
  const int socket = payload_loader::send("data/kit/gv-tool.elf", job->request, 60'000'000, "Ghost VR", error);
  if (socket < 0) { finish(job, "fail " + error); return nullptr; }
  std::string line;
  char buffer[1024];
  bool ended = false;
  for (int count; !ended && (count = payload_loader::receive(socket, buffer, sizeof buffer)) > 0;) {
    for (int i = 0; i < count; i++) {
      if (buffer[i] != '\n') { if (line.size() < 2048) line.push_back(buffer[i]); continue; }
      ended = line.rfind("ok", 0) == 0 || line.rfind("fail", 0) == 0;
      std::lock_guard<std::mutex> lock(guard);
      job->lines.push_back(line);
      line.clear();
    }
  }
  payload_loader::close(socket);
  finish(job, ended ? "" : "fail Ghost VR's tool stopped answering");
  return nullptr;
}

JSValue js_start(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
  const char *request = argc > 0 ? JS_ToCString(ctx, argv[0]) : nullptr;
  if (!request) return JS_NewInt32(ctx, 0);
  Job *job = new Job;
  job->request = request;
  JS_FreeCString(ctx, request);
  int id;
  {
    std::lock_guard<std::mutex> lock(guard);
    id = next_id++;
    jobs[id] = job;
  }
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 512 * 1024);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t thread;
  if (pthread_create(&thread, &attr, run, job) != 0) finish(job, "fail no thread for Ghost VR's tool");
  pthread_attr_destroy(&attr);
  return JS_NewInt32(ctx, id);
}

std::string quoted(const std::string &in) {
  std::string out = "\"";
  for (unsigned char ch : in) {
    if (ch == '"' || ch == '\\') { out += '\\'; out += static_cast<char>(ch); }
    else if (ch < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", ch); out += b; }
    else out += static_cast<char>(ch);
  }
  return out + "\"";
}

JSValue js_poll(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
  int32_t id = 0;
  if (argc > 0) JS_ToInt32(ctx, &id, argv[0]);
  std::lock_guard<std::mutex> lock(guard);
  auto found = jobs.find(id);
  if (found == jobs.end()) return JS_NULL;
  Job *job = found->second;
  std::string out = "{\"done\":";
  out += job->done ? "true" : "false";
  out += ",\"lines\":[";
  for (std::size_t i = 0; i < job->lines.size(); i++) out += (i ? "," : "") + quoted(job->lines[i]);
  out += "]}";
  job->lines.clear();
  if (job->done) { jobs.erase(found); delete job; }
  return JS_NewStringLen(ctx, out.data(), out.size());
}

JSValue js_call(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
  const char *name = argc > 0 ? JS_ToCString(ctx, argv[0]) : nullptr;
  const char *args = argc > 1 ? JS_ToCString(ctx, argv[1]) : nullptr;
  // The eboot upload lives beside the showcase's (gv_showcase.cpp); 0.9.10 and 0.9.11 sent it to Steam's
  // calls, which answered "Unknown call eboot.upload.start", so no report's eboot.bin ever arrived.
  const bool showcase = name && (std::string(name).rfind("showcase.", 0) == 0 || std::string(name).rfind("eboot.", 0) == 0);
  const std::string reply = !name ? "{\"error\":\"No call named\"}"
      : showcase ? gv_showcase::call(name, args ? args : "{}")
      : std::string(name).rfind("nexus.", 0) == 0 ? gv_nexus::call(name, args ? args : "{}")
      : gv_steam::call(name, args ? args : "{}");
  if (args) JS_FreeCString(ctx, args);
  if (name) JS_FreeCString(ctx, name);
  return JS_NewStringLen(ctx, reply.data(), reply.size());
}

bool readable(const char *path) {
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return false;
  char byte;
  const bool ok = read(fd, &byte, 1) == 1;
  close(fd);
  return ok;
}

/** A file of the loft's in the app's own folder. */
bool loft_file(const char *name, char *path, size_t size) {
  char logical[128];
  snprintf(logical, sizeof logical, "/app0/data/loft/%s", name);
  if (host::resolve_path(logical, path, size) && readable(path)) return true;
  snprintf(path, size, "/mnt/sandbox/%s_000%s", GV_TITLE_ID, logical);
  return readable(path);
}

gv_fonts loft_fonts;

/** The letters at the loft's sizes. They stay for as long as the app runs: the engine draws straight from them. */
void load_loft_fonts() {
  char path[1024];
  FILE *file = loft_file("fonts.bin", path, sizeof path) ? fopen(path, "rb") : nullptr;
  if (!file) return sense_log("loft: no fonts.bin, using the TV's letters");
  fseek(file, 0, SEEK_END);
  const long bytes = ftell(file);
  rewind(file);
  uint8_t *data = bytes > 0 && bytes < 64 * 1024 * 1024 ? static_cast<uint8_t *>(malloc(bytes)) : nullptr;
  if (!data || fread(data, 1, bytes, file) != static_cast<size_t>(bytes) || !gv_fonts_read(&loft_fonts, data, bytes)) {
    free(data);
    sense_log("loft: fonts.bin is damaged, using the TV's letters");
  }
  fclose(file);
}

// loftMode() says how many starts for a room in a row never got as far as the menu, -1 while Ghost VR starts for the TV.
// loftMode('twilight') makes the next start one for that room and loftMode(false) one for the TV; false when that
// couldn't be kept. The file is asked for by its place in the sandbox at the start, so it is written there too.
JSValue js_loft_mode(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
  char path[1024];
  const bool placed = host::resolve_path(GV_LOFT_FILE, path, sizeof path);
  if (argc < 1) return JS_NewInt32(ctx, placed ? gv_loft_count(path) : -1);
  if (!JS_IsString(argv[0])) return JS_NewBool(ctx, placed && gv_loft_set(path, -1, nullptr) == 0);
  const char *room = JS_ToCString(ctx, argv[0]);
  const bool kept = placed && room && gv_loft_set(path, 0, room) == 0;
  if (room) JS_FreeCString(ctx, room);
  return JS_NewBool(ctx, kept);
}

JSValue js_pointer(JSContext *ctx, JSValueConst, int, JSValueConst *) {
  float u, v;
  int hand, press;
  if (!gv_home_pointer(&u, &v, &hand, &press)) return JS_NULL;
  JSValue hit = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, hit, "u", JS_NewFloat64(ctx, u));
  JS_SetPropertyStr(ctx, hit, "v", JS_NewFloat64(ctx, v));
  JS_SetPropertyStr(ctx, hit, "hand", JS_NewInt32(ctx, hand));
  JS_SetPropertyStr(ctx, hit, "press", JS_NewBool(ctx, press));
  return hit;
}

// No arguments polls the display handoff. A boolean chooses auto/TV.
// Four integers describe the visible screen in framebuffer pixels.
JSValue js_loft(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
  if (argc == 1 && JS_IsBool(argv[0])) gv_home_select(JS_ToBool(ctx, argv[0]) == 1);
  if (argc == 2 && JS_IsBool(argv[1])) gv_loft_tracking(JS_ToBool(ctx, argv[1]) == 1);
  if (argc == 4) {
    int32_t next[4];
    for (int i = 0; i < 4; ++i)
      if (JS_ToInt32(ctx, next+i, argv[i]) < 0) return JS_EXCEPTION;
    std::memcpy(bands, next, sizeof bands);
  }
  return JS_NewBool(ctx, gv_home_wants_picture());
}

JSValue js_tail(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
  const char *path = argc > 0 ? JS_ToCString(ctx, argv[0]) : nullptr;
  int32_t limit = 1024 * 1024;
  if (argc > 1) JS_ToInt32(ctx, &limit, argv[1]);
  const int file = path ? ::open(path, O_RDONLY) : -1;
  if (path) JS_FreeCString(ctx, path);
  struct stat info {};
  if (file < 0 || ::fstat(file, &info) != 0 || !S_ISREG(info.st_mode)) {
    if (file >= 0) ::close(file);
    return JS_NULL;
  }
  const off_t size = std::min<off_t>(info.st_size, std::max(0, std::min(limit, 4 * 1024 * 1024)));
  std::string text(static_cast<std::size_t>(size), '\0');
  const ssize_t got = ::pread(file, text.data(), text.size(), info.st_size - size);
  ::close(file);
  if (got < 0) return JS_NULL;
  text.resize(static_cast<std::size_t>(got));
  // Logs hold the odd NUL or partial character; the report wants readable text.
  for (char &ch : text) if (ch == '\0') ch = ' ';
  return JS_NewStringLen(ctx, text.data(), text.size());
}

}  // namespace

void WRAP_INSTALL(JSContext *ctx) {
  REAL_INSTALL(ctx);
  // The title leaves its sandbox at start, so /app0 is a name only PS5 React's resolver knows. When that
  // answer can't be read (a 10.01 console logged curl 77, the CA file unreadable, on every Steam call), the
  // app's sandbox folder and the copy kept from an earlier start are tried; the one taken goes in steam.log.
  static const char *const kCopy = "/data/ghostvr/steam/cacert.pem";
  char ca[1024] = "";
  std::string tried;
  if (host::resolve_path("/app0/data/kit/cacert.pem", ca, sizeof ca) && readable(ca)) {
    // Kept for a start whose resolver gives an unreadable answer.
    const int in = open(ca, O_RDONLY);
    mkdir("/data/ghostvr", 0777);
    mkdir("/data/ghostvr/steam", 0777);
    const int out = in >= 0 ? open(kCopy, O_WRONLY | O_CREAT | O_TRUNC, 0644) : -1;
    char buffer[16384];
    for (ssize_t got; in >= 0 && out >= 0 && (got = read(in, buffer, sizeof buffer)) > 0;)
      if (write(out, buffer, (size_t)got) != got) break;
    if (out >= 0) close(out);
    if (in >= 0) close(in);
  } else {
    tried = std::string(ca[0] ? ca : "/app0 (no answer)") + " unreadable";
    char sandbox[256];
    snprintf(sandbox, sizeof sandbox, "/mnt/sandbox/%s_000/app0/data/kit/cacert.pem", GV_TITLE_ID);
    if (readable(sandbox)) snprintf(ca, sizeof ca, "%s", sandbox);
    else if (readable(kCopy)) snprintf(ca, sizeof ca, "%s", kCopy);
    else ca[0] = 0;
  }
  mkdir("/data/ghostvr", 0777);
  mkdir("/data/ghostvr/steam", 0777);
  gv_steam::configure("/data/ghostvr/steam", ca, tried);
  // Steam online (G3): the kit's steam-host.exe, which steam.client.unpack copies beside Valve's client. /app0 is only
  // a logical path here, as for the CA file: an unresolved one read as "This Ghost VR has no Steam host" on the
  // console (11-17), the game then started offline.
  {
    char host_exe[512] = {};
    char sandbox[256];
    snprintf(sandbox, sizeof sandbox, "/mnt/sandbox/%s_000/app0/data/kit/steam-host.exe", GV_TITLE_ID);
    if (!(host::resolve_path("/app0/data/kit/steam-host.exe", host_exe, sizeof host_exe) && readable(host_exe)))
      snprintf(host_exe, sizeof host_exe, "%s", readable(sandbox) ? sandbox : "");
    if (host_exe[0]) gv_steam::configure_online("", "", host_exe);
  }
  if (ca[0]) gv_showcase::configure(ca);
  if (ca[0]) gv_nexus::configure(ca);
  JSValue ghost = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, ghost, "loftMode", JS_NewCFunction(ctx, js_loft_mode, "loftMode", 1));
  if (gv_loft_wanted()) {
    char room[1024], name[GV_ROOM_NAME + 4];
    snprintf(name, sizeof name, "%s.bin", gv_loft_room());
    if (*gv_loft_room() && loft_file(name, room, sizeof room) && !gv_home_start(room)) {
      JS_SetPropertyStr(ctx, ghost, "loftRoom", JS_NewString(ctx, gv_loft_room()));
      JS_SetPropertyStr(ctx, ghost, "loft", JS_NewCFunction(ctx, js_loft, "loft", 0));
      JS_SetPropertyStr(ctx, ghost, "pointer", JS_NewCFunction(ctx, js_pointer, "pointer", 0));
    } else sense_log((std::string("VR view: no room \"") + gv_loft_room() + "\", using the TV").c_str());
  }
  JS_SetPropertyStr(ctx, ghost, "start", JS_NewCFunction(ctx, js_start, "start", 1));
  JS_SetPropertyStr(ctx, ghost, "poll", JS_NewCFunction(ctx, js_poll, "poll", 1));
  JS_SetPropertyStr(ctx, ghost, "call", JS_NewCFunction(ctx, js_call, "call", 2));
  JS_SetPropertyStr(ctx, ghost, "tail", JS_NewCFunction(ctx, js_tail, "tail", 2));
  JSValue global = JS_GetGlobalObject(ctx);
  JS_SetPropertyStr(ctx, global, "__ghostvr", ghost);
  JS_FreeValue(ctx, global);
}

// The engine keeps 16 sizes a family. On a start for the loft the ones baked for the TV make room for the loft's.
extern "C" void __real_er_font_register(const char *family, const BitmapFont *font);
extern "C" void __wrap_er_font_register(const char *family, const BitmapFont *font) {
  for (int i = 0; family && i < loft_fonts.count; ++i)
    if (!strcmp(loft_fonts.family[i], family)) return;
  __real_er_font_register(family, font);
}
extern "C" void __real_er_register_assets(void);
extern "C" void __wrap_er_register_assets(void) {
  if (gv_loft_wanted()) load_loft_fonts();
  __real_er_register_assets();
  for (int i = 0; i < loft_fonts.count; ++i) __real_er_font_register(loft_fonts.family[i], &loft_fonts.font[i]);
}
