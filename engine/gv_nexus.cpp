// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#include "gv_nexus.hpp"
#include <arpa/inet.h>
#include <curl/curl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include "platform/random_id.h"
#include "steam/backend/json.h"
#if PLAYDEN_PLATFORM_PS5
#include "steam/backend/native_network.h"
#endif

namespace gv_nexus {
namespace {
namespace json = playden::steam::json;
using Clock = std::chrono::steady_clock;

constexpr const char *kServer = "wss://sso.nexusmods.com";
constexpr const char *kPage = "https://www.nexusmods.com/sso?id=";
constexpr int kMinutes = 10;        // how long the page may take
constexpr int kPingSeconds = 20;    // the server drops a quiet socket
constexpr int kConnectMs = 10000;
constexpr int kTries = 8;           // connections in a row that failed

std::string ca_file = "/app0/data/kit/cacert.pem";
std::string server = kServer;

// One sign-in. The worker holds its own number: a newer start or a stop makes an older worker end and say nothing.
struct SignIn {
  std::string id, slug, state = "idle", key, error;
} now;
std::atomic<unsigned> serial{0};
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

bool slug_ok(const std::string &slug) {
  if (slug.empty() || slug.size() > 64) return false;
  for (const char c : slug) if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
  return true;
}

bool current(unsigned mine) { return serial.load() == mine; }

void say(unsigned mine, const std::string &state, const std::string &error = "", const std::string &key = "") {
  std::lock_guard<std::mutex> lock(guard);
  if (!current(mine)) return;
  now.state = state;
  now.error = error;
  if (!key.empty()) now.key = key;
}

int progress(void *mine, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
  return current(*static_cast<unsigned *>(mine)) ? 0 : 1;
}

struct Socket {
  CURL *easy = nullptr;
  curl_slist *resolved = nullptr;
  ~Socket() {
    if (easy) curl_easy_cleanup(easy);
    curl_slist_free_all(resolved);
  }
};

// The handshake. Returns "" or what went wrong, in the player's words.
std::string open_socket(Socket &s, unsigned &mine) {
#if PLAYDEN_PLATFORM_PS5
  if (!playden::steam::internal::InitializeNativeNetwork()) return "The console’s network isn’t ready";
#endif
  static const bool ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
  s.easy = ready ? curl_easy_init() : nullptr;
  if (!s.easy) return "The console’s network isn’t ready";
  curl_easy_setopt(s.easy, CURLOPT_URL, server.c_str());
  curl_easy_setopt(s.easy, CURLOPT_CAINFO, ca_file.c_str());
  curl_easy_setopt(s.easy, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(s.easy, CURLOPT_SSL_VERIFYHOST, 2L);
  curl_easy_setopt(s.easy, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
  curl_easy_setopt(s.easy, CURLOPT_PROXY, "");
  curl_easy_setopt(s.easy, CURLOPT_FOLLOWLOCATION, 0L);
  curl_easy_setopt(s.easy, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(s.easy, CURLOPT_CONNECT_ONLY, 2L);   // the WebSocket handshake, then the socket is ours
  curl_easy_setopt(s.easy, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(kConnectMs));
  curl_easy_setopt(s.easy, CURLOPT_TIMEOUT_MS, static_cast<long>(kConnectMs));
  curl_easy_setopt(s.easy, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(s.easy, CURLOPT_XFERINFOFUNCTION, progress);
  curl_easy_setopt(s.easy, CURLOPT_XFERINFODATA, &mine);
#if PLAYDEN_PLATFORM_PS5
  const std::atomic<bool> never{false};
  if (!playden::steam::internal::PrepareNativeSocket(s.easy)) return "The console’s network isn’t ready";
  if (playden::steam::internal::AttachNativeResolution(s.easy, server, kConnectMs, never, &s.resolved) !=
      playden::steam::internal::NativeResolveError::kNone) return "sso.nexusmods.com wasn’t found. Check the console’s internet and DNS";
#endif
  const CURLcode code = curl_easy_perform(s.easy);
  curl_easy_setopt(s.easy, CURLOPT_NOPROGRESS, 1L);
  if (code == CURLE_OK) return "";
  return std::string("Nexus Mods’ sign-in server didn’t answer (") + curl_easy_strerror(code) + ")";
}

bool send_all(CURL *easy, const std::string &text, unsigned kind) {
  std::size_t at = 0;
  for (int tries = 0; tries < 200; tries++) {
    std::size_t sent = 0;
    const CURLcode code = curl_ws_send(easy, text.data() + at, text.size() - at, &sent, 0, kind);
    at += sent;
    if (code == CURLE_OK && at >= text.size()) return true;
    if (code != CURLE_OK && code != CURLE_AGAIN) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }
  return false;
}

// What one message says: the token to come back with, the key, or an error.
struct Word { std::string token, key, error; };
Word read_word(const std::string &text) {
  Word out;
  const auto parsed = json::Parse(text);
  if (!parsed || !parsed->is_object()) { out.error = "Nexus Mods sent something Ghost VR can’t read"; return out; }
  if (const auto *ok = parsed->Find("success"); ok && ok->is_bool() && !ok->boolean()) {
    const auto *why = parsed->Find("error");
    out.error = why && why->is_string() && !why->text().empty() ? "Nexus Mods: " + why->text().substr(0, 160) : "Nexus Mods refused the sign-in";
    return out;
  }
  const auto *data = parsed->Find("data");
  if (!data || !data->is_object()) return out;
  if (const auto *token = data->Find("connection_token"); token && token->is_string()) out.token = token->text();
  if (const auto *key = data->Find("api_key"); key && key->is_string()) out.key = key->text();
  return out;
}

void *worker(void *given) {
  unsigned mine = static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(given));
  std::string id;
  { std::lock_guard<std::mutex> lock(guard); id = now.id; }
  const auto end = Clock::now() + std::chrono::minutes(kMinutes);
  std::string token;   // Nexus's, which lets a dropped socket take up the same sign-in
  int failed = 0;
  while (current(mine)) {
    Socket s;
    const std::string trouble = open_socket(s, mine);
    if (!current(mine)) break;
    bool live = trouble.empty() && send_all(s.easy, "{\"id\":" + quoted(id) + ",\"token\":" + (token.empty() ? "null" : quoted(token)) + ",\"protocol\":2}", CURLWS_TEXT);
    if (live) { failed = 0; say(mine, "waiting"); }
    auto ping = Clock::now() + std::chrono::seconds(kPingSeconds);
    std::string message;
    while (live && current(mine)) {
      if (Clock::now() >= end) { say(mine, "failed", "Nobody pressed Authorise on Nexus Mods’ page in time. Start again"); return nullptr; }
      if (Clock::now() >= ping) {
        if (!send_all(s.easy, "", CURLWS_PING)) break;
        ping = Clock::now() + std::chrono::seconds(kPingSeconds);
      }
      char bytes[4096];
      std::size_t got = 0;
      const curl_ws_frame *frame = nullptr;
      const CURLcode code = curl_ws_recv(s.easy, bytes, sizeof bytes, &got, &frame);
      if (code == CURLE_AGAIN) { std::this_thread::sleep_for(std::chrono::milliseconds(150)); continue; }
      if (code != CURLE_OK || !frame || (frame->flags & CURLWS_CLOSE)) break;   // dropped: connect again
      if (!(frame->flags & (CURLWS_TEXT | CURLWS_CONT | CURLWS_BINARY))) continue;
      message.append(bytes, got);
      if (message.size() > 64 * 1024) { say(mine, "failed", "Nexus Mods sent something Ghost VR can’t read"); return nullptr; }
      if (frame->bytesleft || (frame->flags & CURLWS_CONT)) continue;
      const Word word = read_word(message);
      message.clear();
      if (!word.error.empty()) { say(mine, "failed", word.error); return nullptr; }
      if (!word.key.empty()) { say(mine, "done", "", word.key); return nullptr; }
      if (!word.token.empty()) token = word.token;
    }
    if (!current(mine)) break;
    if (++failed >= kTries || Clock::now() >= end) {
      say(mine, "failed", trouble.empty() ? "Nexus Mods’ sign-in server keeps closing the line. Try again later" : trouble);
      return nullptr;
    }
    for (int i = 0; i < 20 && current(mine); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  return nullptr;
}

std::string start(const std::string &args) {
  const auto parsed = json::Parse(args);
  const auto *slug = parsed ? parsed->Find("slug") : nullptr;
  if (!slug || !slug->is_string() || !slug_ok(slug->text())) return error_reply("Signing in to Nexus Mods isn’t switched on yet");
  const std::string id = playden::RandomUuid().value_or("");
  if (id.empty()) return error_reply("The sign-in couldn’t start");
  unsigned mine;
  {
    std::lock_guard<std::mutex> lock(guard);
    mine = ++serial;
    now = SignIn{};
    now.id = id;
    now.slug = slug->text();
    now.state = "connecting";
  }
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);   // TLS needs more than a title's default
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t thread;
  const int started = pthread_create(&thread, &attr, worker, reinterpret_cast<void *>(static_cast<std::uintptr_t>(mine)));
  pthread_attr_destroy(&attr);
  if (started != 0) { say(mine, "failed", "No thread for the sign-in"); return error_reply("No thread for the sign-in"); }
  return "{\"id\":" + quoted(id) + ",\"url\":" + quoted(kPage + id + "&application=" + slug->text()) + "}";
}

std::string poll_now() {
  std::lock_guard<std::mutex> lock(guard);
  std::string out = "{\"state\":" + quoted(now.state);
  if (!now.error.empty()) out += ",\"error\":" + quoted(now.error);
  if (!now.key.empty()) {
    out += ",\"key\":" + quoted(now.key);
    now.key.assign(now.key.size(), '\0');   // given once, and not kept here
    now.key.clear();
    now.state = "idle";
  }
  return out + "}";
}

std::string stop() {
  std::lock_guard<std::mutex> lock(guard);
  ++serial;
  now = SignIn{};
  return "{}";
}

// --- the player's own key, sent from their phone ----------------------------------------------------------------------
// While the panel shows its code, a page on the home network at http://<console>:<port>/<token>. The phone opens it, the
// player opens their API keys page on Nexus from it, copies their Personal API Key and sends it here. The token is random,
// and the page goes once a key works, the panel closes or ten minutes pass. JavaScript takes the key once, checks it
// with Nexus and says how that went (nexus.keypage.result), which the phone then shows.

constexpr const char *kKeysPage = "https://next.nexusmods.com/settings/api-keys";
constexpr int kPageMinutes = 10;
constexpr int kVerdictSeconds = 25;   // how long the phone waits for the check
constexpr std::size_t kRequestMax = 8 * 1024;

std::string lan;   // the address the page is shown at, for the tests; else the console's own on the home network

struct KeyPage {
  std::string token, state = "idle", key, error, said;   // said: why the last key didn't work, for the phone
  bool handed = false;
} page;
// How the key went, for the page's own number. Kept apart from `page`, which a stop clears: the panel closes as soon as
// the key works, and the phone still has to hear it did.
struct Told {
  unsigned serial = 0;
  int verdict = 0;   // 1 it works, -1 it doesn't, 0 nothing to tell
  std::string name, said;
} told;
std::atomic<unsigned> page_serial{0};
bool page_current(unsigned mine) { return page_serial.load() == mine; }

void page_say(unsigned mine, const std::string &state, const std::string &error = "") {
  std::lock_guard<std::mutex> lock(guard);
  if (!page_current(mine)) return;
  page.state = state;
  page.error = error;
}

// The console's address on the home network: connecting a UDP socket only picks the route, nothing is sent.
std::string home_address() {
  if (!lan.empty()) return lan;
  const int probe = ::socket(AF_INET, SOCK_DGRAM, 0);
  if (probe < 0) return "";
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = htons(53);
  to.sin_addr.s_addr = htonl(0x01010101);
  sockaddr_in me{};
  socklen_t size = sizeof me;
  std::string out;
  if (::connect(probe, reinterpret_cast<sockaddr *>(&to), sizeof to) == 0 &&
      ::getsockname(probe, reinterpret_cast<sockaddr *>(&me), &size) == 0) {
    const std::uint32_t ip = ntohl(me.sin_addr.s_addr);
    if (ip && (ip >> 24) != 127)
      out = std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 255) + "." + std::to_string((ip >> 8) & 255) + "." + std::to_string(ip & 255);
  }
  ::close(probe);
  return out;
}

std::string escaped(const std::string &in) {
  std::string out;
  for (const char c : in) {
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else if (c == '\'') out += "&#39;";
    else out += c;
  }
  return out;
}

std::string html(const std::string &body) {
  return "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
         "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Ghost VR: Nexus Mods</title><style>"
         "body{margin:0;font:17px/1.5 -apple-system,system-ui,sans-serif;background:#0d0f14;color:#eef0f5}"
         "main{max-width:520px;margin:0 auto;padding:28px 20px}h1{font-size:24px;margin:0 0 6px}p,li{color:#b8bdc9}"
         "ol{padding-left:22px}li{margin:6px 0}.mark{color:#d98f40;font-weight:600;letter-spacing:1px;font-size:13px}"
         "a.go,button{display:block;width:100%;box-sizing:border-box;text-align:center;padding:14px;border-radius:12px;border:0;"
         "font:600 17px -apple-system,system-ui,sans-serif;margin:16px 0;text-decoration:none}"
         "a.go{background:#262a33;color:#eef0f5}button{background:#d98f40;color:#14161b}"
         "textarea{width:100%;box-sizing:border-box;height:110px;border-radius:12px;border:1px solid #3a3f4b;background:#161920;"
         "color:#eef0f5;padding:12px;font:15px ui-monospace,Menlo,monospace}.bad{color:#ff8a80}.good{color:#7ee08a}"
         "</style></head><body><main><div class=\"mark\">GHOST VR</div>" + body + "</main></body></html>";
}

std::string form_page(const std::string &token, const std::string &trouble) {
  return html("<h1>Sign in to Nexus Mods</h1>" +
              (trouble.empty() ? std::string() : "<p class=\"bad\">" + escaped(trouble) + "</p>") +
              "<ol><li>Open your API keys page on Nexus Mods. Sign in there if it asks.</li>"
              "<li>Copy your <b>Personal API Key</b>, at the bottom of that page.</li>"
              "<li>Paste it here and press Send.</li></ol>"
              "<a class=\"go\" href=\"" + std::string(kKeysPage) + "\" target=\"_blank\" rel=\"noreferrer noopener\">Open my API keys page</a>"
              "<form method=\"post\" action=\"/" + token + "\"><textarea name=\"key\" required autocomplete=\"off\" "
              "autocapitalize=\"off\" autocorrect=\"off\" spellcheck=\"false\" placeholder=\"Paste the key here\"></textarea>"
              "<button type=\"submit\">Send to my PS5</button></form>"
              "<p>The key goes to your PS5 only, over your home network. If the button doesn't open the page: nexusmods.com, "
              "your account's Site preferences, API Keys.</p>");
}

void send_reply(int client, const char *status, const std::string &body) {
  const std::string reply = std::string("HTTP/1.1 ") + status +
      "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + std::to_string(body.size()) +
      "\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n"
      "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; form-action 'self'\r\nConnection: close\r\n\r\n" + body;
#ifdef MSG_NOSIGNAL
  const int flags = MSG_NOSIGNAL;
#else
  const int flags = 0;
#endif
  for (std::size_t sent = 0; sent < reply.size();) {
    const ssize_t n = ::send(client, reply.data() + sent, reply.size() - sent, flags);
    if (n <= 0) break;
    sent += static_cast<std::size_t>(n);
  }
}

// key=... from a form: '+' is a space and %XX a byte. Then every space goes (a key has none, a paste may).
std::string form_key(const std::string &body) {
  std::string raw;
  for (std::size_t at = 0; at < body.size();) {
    std::size_t end = body.find('&', at);
    if (end == std::string::npos) end = body.size();
    if (body.compare(at, 4, "key=") == 0) { raw = body.substr(at + 4, end - at - 4); break; }
    at = end + 1;
  }
  std::string key;
  auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
  for (std::size_t i = 0; i < raw.size(); i++) {
    char c = raw[i];
    if (c == '+') c = ' ';
    else if (c == '%' && i + 2 < raw.size() && hex(raw[i + 1]) >= 0 && hex(raw[i + 2]) >= 0) {
      c = static_cast<char>(hex(raw[i + 1]) * 16 + hex(raw[i + 2]));
      i += 2;
    }
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n') key += c;
  }
  return key;
}

bool key_ok(const std::string &key) {
  if (key.size() < 16 || key.size() > 1024) return false;
  for (const char c : key)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '+' || c == '/' || c == '=' || c == '-' || c == '_' || c == '.'))
      return false;
  return true;
}

// One request. Returns true once a key worked and the page can go.
bool serve_page(int client, const std::string &token, unsigned mine) {
  timeval wait{5, 0};
  ::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
  ::setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
#ifdef SO_NOSIGPIPE
  const int one = 1;
  ::setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
  std::string request;
  std::size_t head_end = std::string::npos;
  char bytes[2048];
  while ((head_end = request.find("\r\n\r\n")) == std::string::npos && request.size() < kRequestMax) {
    const ssize_t got = ::recv(client, bytes, sizeof bytes, 0);
    if (got <= 0) return false;
    request.append(bytes, static_cast<std::size_t>(got));
  }
  if (head_end == std::string::npos) return false;
  const std::string line = request.substr(0, request.find("\r\n"));
  const std::size_t gap = line.find(' '), gap2 = gap == std::string::npos ? gap : line.find(' ', gap + 1);
  const std::string method = line.substr(0, gap), path = gap2 == std::string::npos ? "" : line.substr(gap + 1, gap2 - gap - 1);
  if (path != "/" + token) { send_reply(client, "404 Not Found", html("<h1>Nothing here</h1><p>Scan the code on your PS5 again.</p>")); return false; }
  if (method == "GET") {
    std::string said;
    { std::lock_guard<std::mutex> lock(guard); if (page_current(mine)) said = page.said; }
    send_reply(client, "200 OK", form_page(token, said));
    return false;
  }
  if (method != "POST") { send_reply(client, "405 Method Not Allowed", html("<h1>Not like that</h1>")); return false; }
  std::size_t length = 0;
  std::string head = request.substr(0, head_end);
  for (char &c : head) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  if (const std::size_t at = head.find("\r\ncontent-length:"); at != std::string::npos) length = std::strtoul(head.c_str() + at + 17, nullptr, 10);
  if (length > kRequestMax) { send_reply(client, "413 Payload Too Large", form_page(token, "That's too long for a key.")); return false; }
  std::string body = request.substr(head_end + 4);
  while (body.size() < length) {
    const ssize_t got = ::recv(client, bytes, sizeof bytes, 0);
    if (got <= 0) return false;
    body.append(bytes, static_cast<std::size_t>(got));
  }
  body.resize(std::min(body.size(), length));
  std::string key = form_key(body);
  body.assign(body.size(), '\0');
  if (!key_ok(key)) {
    send_reply(client, "200 OK", form_page(token, "That doesn't look like a Nexus Mods API key. Copy the whole key and paste it again."));
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(guard);
    if (!page_current(mine)) return false;
    page.key = key;
    page.handed = false;
    page.state = "checking";
    told = Told{};
  }
  key.assign(key.size(), '\0');
  const auto end = Clock::now() + std::chrono::seconds(kVerdictSeconds);
  while (Clock::now() < end) {
    int verdict = 0;
    std::string name, said;
    {
      std::lock_guard<std::mutex> lock(guard);
      if (told.serial == mine && told.verdict) {
        verdict = told.verdict;
        name = told.name;
        said = told.said;
        told = Told{};
        if (page_current(mine)) page.state = verdict > 0 ? "done" : "waiting";
      } else if (!page_current(mine)) {
        break;
      }
    }
    if (verdict > 0) {
      send_reply(client, "200 OK", html("<h1>Signed in</h1><p class=\"good\">Ghost VR on your PS5 is signed in to Nexus Mods" +
                                        (name.empty() ? std::string(".") : " as " + escaped(name) + ".") + "</p><p>You can close this page.</p>"));
      return true;
    }
    if (verdict < 0) { send_reply(client, "200 OK", form_page(token, said)); return false; }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  send_reply(client, "200 OK", html("<h1>Sent</h1><p>Look at your PS5.</p>"));
  return false;
}

struct PageJob { unsigned mine; int listener; std::string token; };

// One request at a time; the listener is this worker's own and closes when it ends (a newer start or a stop ends it).
void *page_worker(void *given) {
  const PageJob job = *static_cast<PageJob *>(given);
  delete static_cast<PageJob *>(given);
  const auto end = Clock::now() + std::chrono::minutes(kPageMinutes);
  while (page_current(job.mine)) {
    if (Clock::now() >= end) { page_say(job.mine, "failed", "Nothing came from the phone in time. Start again"); break; }
    pollfd ready{job.listener, POLLIN, 0};
    if (::poll(&ready, 1, 200) <= 0) continue;
    const int client = ::accept(job.listener, nullptr, nullptr);
    if (client < 0) continue;
    const bool finished = serve_page(client, job.token, job.mine);
    ::close(client);
    if (finished) break;
  }
  ::close(job.listener);
  return nullptr;
}

std::string page_start() {
  const std::string address = home_address();
  if (address.empty()) return error_reply("The console isn’t on a home network");
  const std::string token = playden::RandomUuid().value_or("");
  if (token.empty()) return error_reply("The page for your phone couldn’t start");
  const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in at{};
  at.sin_family = AF_INET;
  at.sin_addr.s_addr = htonl(INADDR_ANY);
  socklen_t size = sizeof at;
  if (listener < 0 || ::bind(listener, reinterpret_cast<sockaddr *>(&at), sizeof at) != 0 || ::listen(listener, 8) != 0 ||
      ::getsockname(listener, reinterpret_cast<sockaddr *>(&at), &size) != 0) {
    if (listener >= 0) ::close(listener);
    return error_reply("The page for your phone couldn’t start");
  }
  unsigned mine;
  {
    std::lock_guard<std::mutex> lock(guard);
    mine = ++page_serial;
    page = KeyPage{};
    page.token = token;
    page.state = "waiting";
  }
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 512 * 1024);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t thread;
  auto *job = new PageJob{mine, listener, token};
  const int started = pthread_create(&thread, &attr, page_worker, job);
  pthread_attr_destroy(&attr);
  if (started != 0) {
    delete job;
    ::close(listener);
    page_say(mine, "failed", "No thread for the page");
    return error_reply("The page for your phone couldn’t start");
  }
  return "{\"url\":" + quoted("http://" + address + ":" + std::to_string(ntohs(at.sin_port)) + "/" + token) + "}";
}

std::string page_poll() {
  std::lock_guard<std::mutex> lock(guard);
  std::string out = "{\"state\":" + quoted(page.state);
  if (!page.error.empty()) out += ",\"error\":" + quoted(page.error);
  if (page.state == "checking" && !page.handed && !page.key.empty()) {
    out += ",\"key\":" + quoted(page.key);
    page.key.assign(page.key.size(), '\0');   // given once, and not kept here
    page.key.clear();
    page.handed = true;
  }
  return out + "}";
}

// {ok, name} once JavaScript has checked the key with Nexus, or {ok: false, error}: what the phone shows.
std::string page_result(const std::string &args) {
  const auto parsed = json::Parse(args);
  const auto *ok = parsed ? parsed->Find("ok") : nullptr;
  const auto *name = parsed ? parsed->Find("name") : nullptr;
  const auto *error = parsed ? parsed->Find("error") : nullptr;
  std::lock_guard<std::mutex> lock(guard);
  if (page.state != "checking") return "{}";
  const bool works = ok && ok->is_bool() && ok->boolean();
  told.serial = page_serial.load();
  told.verdict = works ? 1 : -1;
  told.name = works && name && name->is_string() ? name->text().substr(0, 60) : "";
  told.said = works ? "" : error && error->is_string() && !error->text().empty() ? error->text().substr(0, 200)
                                                                                : "Nexus Mods didn’t take that key. Copy it again.";
  page.said = told.said;
  return "{}";
}

std::string page_stop() {
  std::lock_guard<std::mutex> lock(guard);
  ++page_serial;
  page = KeyPage{};
  return "{}";
}

}  // namespace

void configure(const std::string &ca_bundle, const std::string &at, const std::string &address) {
  if (!ca_bundle.empty()) ca_file = ca_bundle;
  if (!at.empty()) server = at;
  if (!address.empty()) lan = address;
}

std::string call(const std::string &name, const std::string &args) {
  if (name == "nexus.sso.start") return start(args);
  if (name == "nexus.sso.poll") return poll_now();
  if (name == "nexus.sso.stop") return stop();
  if (name == "nexus.keypage.start") return page_start();
  if (name == "nexus.keypage.poll") return page_poll();
  if (name == "nexus.keypage.result") return page_result(args);
  if (name == "nexus.keypage.stop") return page_stop();
  return error_reply("Unknown call " + name);
}

}  // namespace gv_nexus
