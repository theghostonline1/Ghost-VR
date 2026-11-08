// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#include "gv_showcase.hpp"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "steam/backend/http_client.h"
#include "steam/backend/json.h"

namespace gv_showcase {
namespace {
namespace steam = playden::steam;

std::string ca_file = "/app0/data/kit/cacert.pem";

struct Upload {
  std::string path, url, token, what = "clip";   // what: the file's name in messages (a clip, an eboot.bin)
  std::uint64_t sent = 0, total = 0, chunk = 0;
  std::atomic<bool> cancel{false};
  bool running = false, done = false;
  std::string error;
} upload;
std::mutex guard;

std::string quoted(const std::string &in) {
  std::string out = "\"";
  for (const unsigned char ch : in) {
    if (ch == '"' || ch == '\\') { out += '\\'; out += static_cast<char>(ch); }
    else if (ch < 0x20) { char code[8]; std::snprintf(code, sizeof code, "\\u%04x", ch); out += code; }
    else out += static_cast<char>(ch);
  }
  return out + "\"";
}

std::string error_reply(const std::string &text) { return "{\"error\":" + quoted(text) + "}"; }

bool all_of(const std::string &text, std::size_t from, std::size_t count, bool (*ok)(char)) {
  if (from + count > text.size()) return false;
  for (std::size_t i = from; i < from + count; i++) if (!ok(text[i])) return false;
  return true;
}
bool digit(char c) { return c >= '0' && c <= '9'; }
bool upper(char c) { return c >= 'A' && c <= 'Z'; }
bool hex(char c) { return digit(c) || (c >= 'a' && c <= 'f'); }

// The game check, again, right before anything is read: the clip has to be one the PS5 recorded, filed
// under one of this game's titles: /user/av_contents/video/<NPXS40087|_QkVidEdt>/<TITLE>/<dir>/<name>
bool game_clip(const std::string &path, const std::string &titles) {
  static const char *roots[] = {"/user/av_contents/video/NPXS40087/", "/user/av_contents/video/_QkVidEdt/"};
  std::size_t at = std::string::npos;
  for (const char *root : roots) if (path.rfind(root, 0) == 0) at = std::strlen(root);
  if (at == std::string::npos || !all_of(path, at, 4, upper) || !all_of(path, at + 4, 5, digit) || path[at + 9] != '/') return false;
  const std::string title = path.substr(at, 9);
  if ((" " + titles + " ").find(" " + title + " ") == std::string::npos) return false;
  const std::size_t dir = at + 10, slash = path.find('/', dir);
  if (slash == std::string::npos || slash == dir || slash - dir > 8 || !all_of(path, dir, slash - dir, hex)) return false;
  const std::string name = path.substr(slash + 1);
  const bool webm = name.size() == 29 && name.compare(24, 5, ".webm") == 0, mp4 = name.size() == 28 && name.compare(24, 4, ".mp4") == 0;
  return (webm || mp4) && all_of(name, 0, 8, digit) && name[8] == '_' && all_of(name, 9, 6, digit) && name[15] == '_' &&
         all_of(name, 16, 8, digit);
}

void finish(const std::string &error) {
  std::lock_guard<std::mutex> lock(guard);
  upload.error = error;
  upload.done = true;
  upload.running = false;
}

// The server's "received" from an answer, or -1.
long long received_in(const std::vector<std::uint8_t> &body) {
  const auto parsed = steam::json::Parse(std::string(body.begin(), body.end()));
  const auto *value = parsed ? parsed->Find("received") : nullptr;
  const auto number = value ? value->AsUint64() : std::nullopt;
  return number ? static_cast<long long>(*number) : -1;
}

void wait(int tenths) {
  for (int i = 0; i < tenths && !upload.cancel.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

// Sends the file from `sent` on, a part at a time. A network failure waits and sends the part again
// (the server takes a part it already has as there); after 8 failures in a row it gives up, and the
// app can start it again from what the server says it has.
void *worker(void *) {
  const int file = ::open(upload.path.c_str(), O_RDONLY);
  if (file < 0) { finish("Can't read the " + upload.what + ": " + std::strerror(errno)); return nullptr; }
  steam::HttpClient http(ca_file);
  std::vector<std::uint8_t> part;
  int failures = 0;
  while (!upload.cancel.load()) {
    std::uint64_t at, total, chunk;
    {
      std::lock_guard<std::mutex> lock(guard);
      at = upload.sent; total = upload.total; chunk = upload.chunk;
    }
    if (at >= total) break;
    part.resize(static_cast<std::size_t>(std::min<std::uint64_t>(chunk, total - at)));
    std::size_t have = 0;
    while (have < part.size()) {
      const ssize_t got = ::pread(file, part.data() + have, part.size() - have, static_cast<off_t>(at + have));
      if (got <= 0) break;
      have += static_cast<std::size_t>(got);
    }
    if (have != part.size()) { ::close(file); finish("The " + upload.what + " changed or got shorter while it was sending."); return nullptr; }
    steam::HttpRequest request;
    request.method = steam::HttpMethod::kPut;
    request.url = upload.url + "?offset=" + std::to_string(at);
    request.headers = {{"X-Token", upload.token}, {"Content-Type", "application/octet-stream"}, {"User-Agent", "ghost-vr"}};
    request.body = part;
    request.timeout_ms = 120'000;
    request.max_response_bytes = 64 * 1024;
    const auto response = http.Perform(request, upload.cancel);
    if (upload.cancel.load()) break;
    const long long server_has = response.ok() ? received_in(response.body) : -1;
    if (response.ok() && (response.status_code == 200 || response.status_code == 409) && server_has >= 0) {
      // 200: taken. 409: the server has a different amount (a part lost on the way back): go on from there.
      std::lock_guard<std::mutex> lock(guard);
      upload.sent = static_cast<std::uint64_t>(server_has);
      failures = 0;
      continue;
    }
    if (response.ok() && response.status_code >= 400 && response.status_code < 500 && response.status_code != 429) {
      ::close(file);
      const std::string text(response.body.begin(), response.body.end());
      const auto parsed = steam::json::Parse(text);
      const auto *error = parsed ? parsed->Find("error") : nullptr;
      finish("The server refused the " + upload.what + ": " + (error && error->is_string() ? error->text() : std::to_string(response.status_code)));
      return nullptr;
    }
    if (++failures >= 8) {
      ::close(file);
      finish(response.ok() ? "theghostonline.dev answered " + std::to_string(response.status_code)
                           : std::string("Can't reach theghostonline.dev (") + steam::HttpFailureName(response) + ")");
      return nullptr;
    }
    wait(10 * failures);
  }
  ::close(file);
  finish(upload.cancel.load() ? "Cancelled" : "");
  return nullptr;
}

std::uint64_t number(const steam::json::Value *parsed, const char *key) {
  const auto *value = parsed ? parsed->Find(key) : nullptr;
  const auto got = value ? value->AsUint64() : std::nullopt;
  return got ? *got : 0;
}

std::string text(const steam::json::Value *parsed, const char *key) {
  const auto *value = parsed ? parsed->Find(key) : nullptr;
  return value && value->is_string() ? value->text() : "";
}

std::string begin(const std::string &path, const std::string &url, const std::string &token, std::uint64_t offset,
                  std::uint64_t bytes, std::uint64_t chunk, const std::string &what);

std::string start(const std::string &args) {
  const auto parsed = steam::json::Parse(args);
  const auto *root = parsed ? &*parsed : nullptr;
  const std::string path = text(root, "path"), titles = text(root, "titles"), url = text(root, "url"), token = text(root, "token");
  const std::uint64_t offset = number(root, "offset"), bytes = number(root, "bytes"), chunk = number(root, "chunk");
  if (!game_clip(path, titles)) return error_reply("That clip wasn't recorded in this game.");
  if (url.rfind("https://theghostonline.dev/gvr/v1/showcase/", 0) != 0 || token.empty() || !chunk || chunk > 8 * 1024 * 1024)
    return error_reply("That isn't a showcase upload.");
  return begin(path, url, token, offset, bytes, chunk, "clip");
}

// A PS4 game's eboot.bin as TGOVR kept it for its reports (/data/tgovr/eboot/<TITLEID>.bin), to the
// address the report's answer gave for its SHA-256; nothing else goes this way.
std::string start_eboot(const std::string &args) {
  const auto parsed = steam::json::Parse(args);
  const auto *root = parsed ? &*parsed : nullptr;
  const std::string path = text(root, "path"), url = text(root, "url"), token = text(root, "token");
  const std::uint64_t offset = number(root, "offset"), bytes = number(root, "bytes"), chunk = number(root, "chunk");
  static const std::string dir = "/data/tgovr/eboot/", base = "https://theghostonline.dev/gvr/v1/eboots/";
  const bool kept = path.size() == dir.size() + 13 && path.rfind(dir, 0) == 0 && all_of(path, dir.size(), 4, upper) &&
                    all_of(path, dir.size() + 4, 5, digit) && path.compare(dir.size() + 9, 4, ".bin") == 0;
  const bool to_eboots = url.size() == base.size() + 64 + 5 && url.rfind(base, 0) == 0 && all_of(url, base.size(), 64, hex) &&
                         url.compare(base.size() + 64, 5, "/data") == 0;
  if (!kept || !to_eboots || token.empty() || !chunk || chunk > 8 * 1024 * 1024) return error_reply("That isn't an eboot upload.");
  return begin(path, url, token, offset, bytes, chunk, "eboot.bin");
}

std::string begin(const std::string &path, const std::string &url, const std::string &token, std::uint64_t offset,
                  std::uint64_t bytes, std::uint64_t chunk, const std::string &what) {
  struct stat info {};
  if (::stat(path.c_str(), &info) != 0 || static_cast<std::uint64_t>(info.st_size) != bytes || offset > bytes)
    return error_reply("The " + what + " isn't the size it was when it was picked.");
  std::lock_guard<std::mutex> lock(guard);
  if (upload.running)
    return error_reply(upload.what == "clip" ? "A clip is already sending." : "A report is still sending the game’s eboot.bin. Try again in a minute.");
  upload.what = what;
  upload.path = path;
  upload.url = url;
  upload.token = token;
  upload.sent = offset;
  upload.total = bytes;
  upload.chunk = chunk;
  upload.cancel = false;
  upload.running = true;
  upload.done = false;
  upload.error.clear();
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t thread;
  const int started = pthread_create(&thread, &attr, worker, nullptr);
  pthread_attr_destroy(&attr);
  if (started != 0) {
    upload.running = false;
    return error_reply("No thread for the upload.");
  }
  return "{}";
}

std::string poll() {
  std::lock_guard<std::mutex> lock(guard);
  if (upload.done) return upload.error.empty() ? "{\"done\":true}" : error_reply(upload.error);
  return "{\"done\":false,\"sent\":" + std::to_string(upload.sent) + ",\"total\":" + std::to_string(upload.total) + "}";
}

// --- thumbnails ---------------------------------------------------------------------------------
// PS5 React draws pictures only from http(s) URLs, so the clip thumbnails gv-tool writes are served to
// it from this process, on 127.0.0.1 and a port the system picks: GET /t/<name>.jpg from the thumbnail
// folder, nothing else.
const char *kThumbs = "/data/ghostvr/cache/clips";
int thumbs_port = 0;

bool thumb_name(const std::string &name) {
  if (name.size() < 5 || name.size() > 80 || name.compare(name.size() - 4, 4, ".jpg") != 0) return false;
  for (const char c : name.substr(0, name.size() - 4))
    if (!(digit(c) || upper(c) || c == '_' || c == '-')) return false;
  return true;
}

void answer(int client) {
  char request[1024];
  const ssize_t got = ::recv(client, request, sizeof request - 1, 0);
  if (got <= 0) return;
  request[got] = 0;
  std::string name;
  if (std::strncmp(request, "GET /t/", 7) == 0) {
    const char *end = std::strchr(request + 7, ' ');
    if (end) name.assign(request + 7, static_cast<std::size_t>(end - (request + 7)));
  }
  const int file = thumb_name(name) ? ::open((std::string(kThumbs) + "/" + name).c_str(), O_RDONLY) : -1;
  struct stat info {};
  if (file < 0 || ::fstat(file, &info) != 0 || info.st_size > 4 * 1024 * 1024) {
    const char *missing = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    ::send(client, missing, std::strlen(missing), 0);
    if (file >= 0) ::close(file);
    return;
  }
  std::vector<char> body(static_cast<std::size_t>(info.st_size));
  const bool read_all = ::read(file, body.data(), body.size()) == static_cast<ssize_t>(body.size());
  ::close(file);
  if (!read_all) return;
  const std::string head = "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: " + std::to_string(body.size()) +
                           "\r\nCache-Control: max-age=3600\r\nConnection: close\r\n\r\n";
  ::send(client, head.data(), head.size(), 0);
  for (std::size_t sent = 0; sent < body.size();) {
    const ssize_t n = ::send(client, body.data() + sent, body.size() - sent, 0);
    if (n <= 0) break;
    sent += static_cast<std::size_t>(n);
  }
}

void *serve(void *context) {
  const int listener = static_cast<int>(reinterpret_cast<std::intptr_t>(context));
  for (;;) {
    const int client = ::accept(listener, nullptr, nullptr);
    if (client < 0) { std::this_thread::sleep_for(std::chrono::milliseconds(200)); continue; }
    answer(client);
    ::close(client);
  }
  return nullptr;
}

std::string thumbs() {
  std::lock_guard<std::mutex> lock(guard);
  if (!thumbs_port) {
    const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof address;
    if (listener < 0 || ::bind(listener, reinterpret_cast<sockaddr *>(&address), sizeof address) != 0 ||
        ::listen(listener, 16) != 0 || ::getsockname(listener, reinterpret_cast<sockaddr *>(&address), &size) != 0) {
      if (listener >= 0) ::close(listener);
      return error_reply("No local server for the thumbnails.");
    }
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t thread;
    const int started = pthread_create(&thread, &attr, serve, reinterpret_cast<void *>(static_cast<std::intptr_t>(listener)));
    pthread_attr_destroy(&attr);
    if (started != 0) { ::close(listener); return error_reply("No thread for the thumbnails."); }
    thumbs_port = ntohs(address.sin_port);
  }
  return "{\"base\":\"http://127.0.0.1:" + std::to_string(thumbs_port) + "/t/\"}";
}

}  // namespace

void configure(const std::string &ca_bundle) { ca_file = ca_bundle; }

std::string call(const std::string &name, const std::string &args) {
  if (name == "showcase.upload.start") return start(args);
  if (name == "eboot.upload.start") return start_eboot(args);
  if (name == "eboot.upload.poll") return poll();
  if (name == "eboot.upload.stop") { upload.cancel = true; return "{}"; }
  if (name == "showcase.upload.poll") return poll();
  if (name == "showcase.upload.stop") { upload.cancel = true; return "{}"; }
  if (name == "showcase.thumbs") return thumbs();
  return error_reply("Unknown call " + name);
}

}  // namespace gv_showcase
