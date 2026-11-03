// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// globalThis.__ghostvr on the console, in the bridge form Ghost Play uses:
//   start(verb, requestText) -> id     sends gv-tool.elf with the request to the payload loader
//   poll(id) -> json | null            {lines: [...], done: bool}, the answer lines since last time
//   call(name, jsonArgs) -> json       Steam and the showcase upload, in this process (gv_steam.hpp, gv_showcase.hpp)
//   tail(path, maxBytes) -> text|null  the end of a file, for a problem report's logs (readFile stops at 8 MiB)
// Linked into PS5 React's own host with --wrap on its host API install (engine/build_app.py), so the
// rest of the eboot is PS5 React's, unchanged. The tool is in the app's resources, data/kit.
#include <algorithm>
#include <cstdio>
#include <deque>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "gv_showcase.hpp"
#include "gv_steam.hpp"
#include "host_api.hpp"
#include "payload_loader.hpp"
extern "C" {
#include "quickjs.h"
}

// The linker's --wrap of PS5 React's C++ function, by its mangled name.
#define REAL_INSTALL __real__Z26ps5_react_install_host_apiP9JSContext
#define WRAP_INSTALL __wrap__Z26ps5_react_install_host_apiP9JSContext
extern "C" void REAL_INSTALL(JSContext *ctx);
extern "C" void WRAP_INSTALL(JSContext *ctx);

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
  const std::string reply = !name ? "{\"error\":\"No call named\"}"
      : std::string(name).rfind("showcase.", 0) == 0 ? gv_showcase::call(name, args ? args : "{}")
      : gv_steam::call(name, args ? args : "{}");
  if (args) JS_FreeCString(ctx, args);
  if (name) JS_FreeCString(ctx, name);
  return JS_NewStringLen(ctx, reply.data(), reply.size());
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
  // The title leaves its sandbox at start, so /app0 is a name only PS5 React's resolver knows.
  char ca[1024];
  if (host::resolve_path("/app0/data/kit/cacert.pem", ca, sizeof ca)) {
    gv_steam::configure("/data/ghostvr/steam", ca);
    gv_showcase::configure(ca);
  }
  JSValue ghost = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, ghost, "start", JS_NewCFunction(ctx, js_start, "start", 1));
  JS_SetPropertyStr(ctx, ghost, "poll", JS_NewCFunction(ctx, js_poll, "poll", 1));
  JS_SetPropertyStr(ctx, ghost, "call", JS_NewCFunction(ctx, js_call, "call", 2));
  JS_SetPropertyStr(ctx, ghost, "tail", JS_NewCFunction(ctx, js_tail, "tail", 2));
  JSValue global = JS_GetGlobalObject(ctx);
  JS_SetPropertyStr(ctx, global, "__ghostvr", ghost);
  JS_FreeValue(ctx, global);
}
