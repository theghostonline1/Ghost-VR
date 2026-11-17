// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#include "gv_steam.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <mbedtls/sha1.h>

#include "qrcodegen.h"
#include "steam/backend/app_info.h"
#include "steam/backend/auth_client.h"
#include "steam/backend/cdn_client.h"
#include "steam/backend/cm_client.h"
#include "steam/backend/depot_installer.h"
#include "steam/backend/json.h"
#include "steam/backend/native_network.h"
#include "steam/backend/steam_install_runner.h"
#include "steam/local_session_repository.h"
#include "steam/service.h"
#include "steam/session_vault.h"

namespace gv_steam {
namespace {

namespace steam = playden::steam;

std::string root_dir = "/data/ghostvr/steam";
std::string ca_file = "/app0/data/kit/cacert.pem";

// steam.log: the steps and Steam's result codes. Never a token, an account or the QR link.
std::mutex log_guard;
void log(const std::string &line) {
  std::lock_guard<std::mutex> lock(log_guard);
  const std::string path = root_dir + "/steam.log";
  struct stat info {};
  // A run's lines stay readable; a year of them doesn't pile up on the console.
  if (::stat(path.c_str(), &info) == 0 && info.st_size > 4 * 1024 * 1024) ::remove(path.c_str());
  FILE *file = std::fopen(path.c_str(), "a");
  if (!file) return;
  std::time_t now = std::time(nullptr);
  char stamp[32] = "";
  std::strftime(stamp, sizeof stamp, "%m-%d %H:%M:%S", std::localtime(&now));
  std::fprintf(file, "%s %s\n", stamp, line.c_str());
  std::fclose(file);
}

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

const char *auth_text(steam::AuthError error) {
  switch (error) {
    case steam::AuthError::kExpired: return "The sign-in code ran out. Go back and try again.";
    case steam::AuthError::kRejected: return "Steam refused the sign-in.";
    case steam::AuthError::kNetwork: return "Can't reach Steam. Check the console's connection.";
    case steam::AuthError::kCredentialsRevoked: return "Steam ended this sign-in. Sign in again.";
    case steam::AuthError::kPersistence: return "Couldn't save the Steam sign-in on the console.";
    default: return "The Steam sign-in failed.";
  }
}

// Every Playden object has this life: the app's. They are made at the first call and never freed.
struct Client {
  playden::Storage storage{root_dir};
  std::shared_ptr<steam::CmSharedSession> connection = steam::MakeCmSharedSession();
  playden::SessionVault vault{true};
  steam::CmClient auth_cm{ca_file, storage};
  steam::AuthClient auth{ca_file};
  playden::LocalSessionRepository auth_sessions{root_dir, {}, &vault};
  steam::SteamService service{auth, auth_sessions, [](const std::string &line) { log("auth " + line); }};
  steam::CmClient install_cm{ca_file, storage};
  steam::CdnClient install_cdn{ca_file};
  playden::LocalSessionRepository install_sessions{root_dir, {}, &vault};
  steam::SteamInstallRunner runner{install_sessions, install_cm, install_cdn};

  Client() {
    auth_cm.SetOwner("auth");
    auth_cm.SetSharedSession(connection);
    install_cm.SetOwner("install");
    install_cm.SetSharedSession(connection);
    // A sign-in names the machine the CM logons come from: saved sign-ins die without it (Playden).
    auth.SetMachineId([this] { return steam::MakeDeviceIdentity(steam::LoadOrCreateDeviceSeed(storage)).machine_id; });
    auth.SetCmRenewal([this](const playden::StoredSession &stored, const std::atomic<bool> &cancel) {
      return steam::RenewThroughCm(auth_cm, stored, cancel);
    });
    auth.SetFailureReport([](const char *method, long http_status, int eresult) {
      log(std::string("auth failure method=") + method + " http=" + std::to_string(http_status) +
          " eresult=" + std::to_string(eresult));
    });
    runner.SetLog([](std::uint32_t app, const char *step, const char *category, const char *detail) {
      log("install app=" + std::to_string(app) + " step=" + step + " result=" + category + " detail=" + detail);
    });
  }
};

Client *client = nullptr;
std::mutex guard;
// The account's games (its active licences), for one question: is a copy the player added from a
// folder theirs? Steam's DRM is unwrapped only on a copy of an app this list holds (install.js
// unwrapSteamStub, legit-copy path). Fetched once per sign-in; the app polls steam.owned.poll.
struct OwnedState {
  bool running = false, done = false;
  std::string error;
  std::vector<std::uint32_t> apps;
} owned;

// The sign-in's state, read and written only on JavaScript's thread: pump() brings it up to date.
std::atomic<bool> restored{false};
bool restoring = false;
bool signed_in = false;
bool offline = false;
std::string account;
bool qr_running = false;
bool qr_finished = false;
steam::RequestId qr_request = 0;
std::string qr_error;
std::string qr_modules;
int qr_size = 0;
int qr_version = 0;

// The one install; its worker reports through this, under `guard`.
struct Install {
  std::uint32_t app = 0;
  std::string path;
  bool launch_only = false;
  std::atomic<bool> cancel{false};
  bool running = false;
  bool done = false;
  std::string step = "download";
  std::uint64_t bytes = 0;
  std::uint64_t total = 0;
  std::string error;
} install;

// With a file named `probe` in the Steam folder, the app's first status call also asks Steam's
// public directory for its servers on a worker and logs each step: a check of the console's way to
// Steam that needs nobody at the controller.
void *probe(void *) {
  log("probe start");
  steam::HttpClient http(ca_file);
  steam::HttpRequest request;
  request.url = "https://api.steampowered.com/ISteamDirectory/GetCMListForConnect/v1/?cellid=0";
  request.headers = {{"User-Agent", "Playden/1.0"}};
  request.timeout_ms = 20'000;
  std::atomic<bool> cancel{false};
  const auto response = http.Perform(request, cancel);
  log("probe http=" + std::to_string(response.status_code) + " result=" + steam::HttpFailureName(response) +
      " bytes=" + std::to_string(response.body.size()) + " total_ms=" + std::to_string(response.timing.total_ms));
  return nullptr;
}

Client &get() {
  if (!client) {
    ::mkdir(root_dir.c_str(), 0700);
    steam::SetCmLog([](const std::string &line) { log("cm " + line); });
    steam::internal::SetNetworkLog([](const std::string &line) { log(line); });
    client = new Client;
    if (::access((root_dir + "/probe").c_str(), F_OK) == 0) {
      pthread_attr_t attr;
      pthread_attr_init(&attr);
      pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);
      pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
      pthread_t thread;
      pthread_create(&thread, &attr, probe, nullptr);
      pthread_attr_destroy(&attr);
    }
  }
  return *client;
}

void draw_code(const std::string &link) {
  std::vector<std::uint8_t> code(qrcodegen_BUFFER_LEN_MAX), work(qrcodegen_BUFFER_LEN_MAX);
  if (!qrcodegen_encodeText(link.c_str(), work.data(), code.data(), qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN,
                            qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true)) {
    qr_error = "That sign-in code doesn't fit a QR code.";
    return;
  }
  qr_size = qrcodegen_getSize(code.data());
  qr_modules.assign(static_cast<std::size_t>(qr_size) * qr_size, '0');
  for (int y = 0; y < qr_size; y++)
    for (int x = 0; x < qr_size; x++)
      if (qrcodegen_getModule(code.data(), x, y)) qr_modules[static_cast<std::size_t>(y) * qr_size + x] = '1';
  qr_version++;
}

void pump() {
  for (const auto &event : get().service.Pump(16)) {
    switch (event.kind) {
      case steam::SteamEventKind::kChallenge:
        draw_code(event.challenge_url);
        break;
      case steam::SteamEventKind::kAuthenticated:
      case steam::SteamEventKind::kOfflineSession:
        signed_in = true;
        offline = event.kind == steam::SteamEventKind::kOfflineSession;
        account = event.account_name;
        restoring = false;
        if (qr_running) { qr_running = false; qr_finished = true; }
        qr_modules.clear();
        break;
      case steam::SteamEventKind::kSignedOut:
        signed_in = false;
        offline = false;
        account.clear();
        break;
      case steam::SteamEventKind::kCanceled:
        qr_running = false;
        break;
      case steam::SteamEventKind::kFailure:
        restoring = false;
        if (qr_running) { qr_running = false; qr_error = auth_text(event.error); }
        break;
      default:
        break;
    }
  }
}

std::string status_reply() {
  return std::string("{\"signedIn\":") + (signed_in ? "true" : "false") + ",\"account\":" +
         (account.empty() ? "null" : quoted(account)) + ",\"restoring\":" + (restoring ? "true" : "false") +
         ",\"offline\":" + (offline ? "true" : "false") + "}";
}

std::string status() {
  get();
  if (!restored.exchange(true)) {
    restoring = true;
    client->service.RestoreSession();
  }
  pump();
  return status_reply();
}

std::string qr_start() {
  auto &steam_client = get();
  if (qr_running) return "{}";
  qr_error.clear();
  qr_modules.clear();
  qr_finished = false;
  qr_running = true;
  restoring = false;
  restored = true;
  qr_request = steam_client.service.BeginQrSignIn();
  return "{}";
}

std::string qr_stop() {
  if (qr_running) get().service.Cancel(qr_request);
  qr_running = false;
  qr_modules.clear();
  return "{}";
}

std::string qr_poll() {
  pump();
  if (qr_finished) {
    qr_finished = false;
    return "{\"done\":true,\"account\":" + quoted(account) + "}";
  }
  if (!qr_error.empty()) return error_reply(qr_error);
  if (qr_modules.empty()) return "{\"done\":false}";
  return "{\"done\":false,\"version\":" + std::to_string(qr_version) + ",\"size\":" + std::to_string(qr_size) +
         ",\"modules\":\"" + qr_modules + "\"}";
}

std::string sign_out() {
  {
    std::lock_guard<std::mutex> lock(guard);
    if (!owned.running) owned = OwnedState{};   // another account's games never count
  }
  get().service.SignOut();
  signed_in = false;
  offline = false;
  account.clear();
  return "{}";
}

// --- an install -----------------------------------------------------------------------------

constexpr const char *kLaunchFile = ".ghostvr-launch.json";

void set_step(const char *step, std::uint64_t bytes, std::uint64_t total) {
  std::lock_guard<std::mutex> lock(guard);
  install.step = step;
  install.bytes = bytes;
  install.total = total;
}

void finish(const std::string &error) {
  std::lock_guard<std::mutex> lock(guard);
  install.error = error;
  install.done = true;
  install.running = false;
}

// Reads every file the finished install lists in its tree against Steam's own hashes. Chunks were
// checked as they came; this catches what the drive holds now.
bool verify(const std::string &root, std::string *error) {
  FILE *tree = std::fopen((root + "/" + steam::DepotInstaller::kFileTree).c_str(), "r");
  if (!tree) { *error = "The download finished without its file list."; return false; }
  struct Entry { std::string sha; std::uint64_t size; std::string path; };
  std::vector<Entry> entries;
  std::uint64_t total = 0;
  char line[4200];
  bool header = true;
  while (std::fgets(line, sizeof line, tree)) {
    std::string text(line);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    if (header) { header = false; if (text == "v1") continue; }
    const auto first = text.find('\t');
    const auto second = first == std::string::npos ? first : text.find('\t', first + 1);
    if (second == std::string::npos) continue;
    Entry entry{text.substr(0, first), std::strtoull(text.c_str() + first + 1, nullptr, 10), text.substr(second + 1)};
    total += entry.size;
    entries.push_back(std::move(entry));
  }
  std::fclose(tree);
  std::vector<unsigned char> buffer(1024 * 1024);
  std::uint64_t checked = 0;
  std::size_t bad = 0;
  for (const auto &entry : entries) {
    if (install.cancel.load()) return false;
    const int file = ::open((root + "/" + entry.path).c_str(), O_RDONLY);
    bool same = file >= 0;
    std::uint64_t seen = 0;
    if (same) {
      mbedtls_sha1_context context;
      mbedtls_sha1_init(&context);
      same = mbedtls_sha1_starts(&context) == 0;
      for (ssize_t count; same && (count = ::read(file, buffer.data(), buffer.size())) > 0;) {
        seen += static_cast<std::uint64_t>(count);
        same = mbedtls_sha1_update(&context, buffer.data(), static_cast<std::size_t>(count)) == 0;
        set_step("verify", checked + seen, total);
        if (install.cancel.load()) break;
      }
      unsigned char digest[20];
      same = same && mbedtls_sha1_finish(&context, digest) == 0;
      mbedtls_sha1_free(&context);
      ::close(file);
      char hex[41];
      for (int i = 0; i < 20; i++) std::snprintf(hex + i * 2, 3, "%02x", digest[i]);
      same = same && seen == entry.size && (entry.size == 0 || entry.sha == hex);
    }
    checked += entry.size;
    if (!same) {
      if (bad++ < 8) log("verify bad file: " + entry.path);
    }
  }
  log("verify files=" + std::to_string(entries.size()) + " bytes=" + std::to_string(total) + " bad=" + std::to_string(bad));
  if (bad) { *error = std::to_string(bad) + " files didn't match Steam's. Get it again to repair them."; return false; }
  return true;
}

// A title reads and writes these files under its own user: Archives leaves 0666 for the same reason
// the other install paths chmod (LESSONS "App and tiles").
void open_up(const std::string &path) {
  ::chmod(path.c_str(), 0777);
  DIR *folder = ::opendir(path.c_str());
  if (!folder) return;
  while (const dirent *entry = ::readdir(folder)) {
    const std::string name = entry->d_name;
    if (name == "." || name == "..") continue;
    const std::string inner = path + "/" + name;
    struct stat info {};
    if (::lstat(inner.c_str(), &info) != 0) continue;
    if (S_ISDIR(info.st_mode)) open_up(inner);
    else if (S_ISREG(info.st_mode)) ::chmod(inner.c_str(), 0777);
  }
  ::closedir(folder);
}

// A free game goes on the account the way the Store's button does it, so The Lab needs no trip there.
bool ensure_licence(playden::StoredSession &session, std::string *error) {
  auto &steam_client = get();
  const auto owned = steam_client.install_cm.FetchAcquisitionDates(session, install.cancel);
  if (!owned.ok()) {
    log(std::string("licences error=") + steam::CmErrorName(owned.error));
    *error = "Couldn't read this account's games. Try again.";
    return false;
  }
  log("licences apps=" + std::to_string(owned.owned_apps.size()) + " has_app=" + (owned.owned_apps.count(install.app) ? "1" : "0"));
  if (owned.owned_apps.count(install.app)) return true;
  const auto claim = steam_client.install_cm.RequestFreeLicenses(session, {install.app}, steam::kFreeDlcLicenseWaitMs, install.cancel);
  log(std::string("free licence error=") + steam::CmErrorName(claim.error) + " eresult=" + std::to_string(claim.eresult) +
      " apps=" + std::to_string(claim.granted_apps.size()) + " packages=" + std::to_string(claim.granted_packages.size()));
  if (claim.ok() && (!claim.granted_apps.empty() || !claim.granted_packages.empty())) return true;
  *error = "This game isn't in your Steam library, and it isn't free.";
  return false;
}

// The entry SteamVR starts: Steam lists a game's VR mode as its own launch entry, typed "vr" or
// "openxr", often beside a flat default (The Forest's TheForestVR.exe, PAYDAY 2's -vr, Demeo's first
// entry is -nonvr). "othervr" is the Oculus runtime's, which isn't here.
std::size_t vr_launch(const std::vector<steam::AppLaunch> &launches) {
  for (const char *type : {"vr", "openxr"})
    for (std::size_t i = 0; i < launches.size(); i++) {
      std::string lower = launches[i].type;
      for (char &c : lower) c = (char)std::tolower((unsigned char)c);
      if (lower == type) return i;
    }
  return 0;
}

// Steam's own choice of program, its VR entry or else the first Windows launch entry for the public
// branch (Playden's EligibleLaunches), written beside the game as .ghostvr-launch.json: the app builds
// the tile from it instead of guessing from the files.
bool write_launch(const playden::StoredSession &session, std::string *error) {
  const auto info = get().install_cm.FetchAppInfo(session, {install.app}, install.cancel);
  const auto buffer = info.ok() ? info.buffers.find(install.app) : info.buffers.end();
  const auto app = buffer == info.buffers.end() ? std::nullopt : steam::ParseAppInfo(install.app, buffer->second);
  std::vector<steam::AppLaunch> launches;
  std::string reason;
  if (!app || !steam::EligibleLaunches(*app, {install.app}, "", &launches, &reason) || launches.empty()) {
    log(std::string("launch none error=") + steam::CmErrorName(info.error) + " reason=" + reason);
    *error = "Steam has no Windows program for this game.";
    return false;
  }
  const auto &launch = launches[vr_launch(launches)];
  const auto exe = steam::RelativeGamePath(launch.executable);
  const auto cwd = steam::RelativeGamePath(launch.working_directory, true);
  if (!exe) { *error = "Steam's program for this game has a path that can't be used."; return false; }
  log("launch exe=" + *exe + " cwd=" + cwd.value_or("") + " args=" + launch.arguments + " type=" + launch.type +
      " entries=" + std::to_string(launches.size()));
  FILE *file = std::fopen((install.path + "/" + kLaunchFile).c_str(), "w");
  if (!file) { *error = "Couldn't write the game's launch details."; return false; }
  // "type" also tells the app this file was written with the VR entry in mind (0.9.4).
  std::fprintf(file, "{\"exe\":%s,\"args\":%s,\"cwd\":%s,\"type\":%s}\n", quoted(*exe).c_str(),
               quoted(launch.arguments).c_str(), quoted(cwd.value_or("")).c_str(), quoted(launch.type).c_str());
  std::fclose(file);
  ::chmod((install.path + "/" + kLaunchFile).c_str(), 0666);
  return true;
}

// The CM connection is shared: a download and the owned-games fetch take turns on it.
std::mutex cm_use;


void *owned_worker(void *) {
  auto &steam_client = get();
  std::string error;
  std::vector<std::uint32_t> apps;
  {
    std::lock_guard<std::mutex> turn(cm_use);
    const auto loaded = steam_client.install_sessions.Load();
    if (!loaded.ok() || !loaded.value()) {
      error = "Sign in to Steam first.";
    } else {
      playden::StoredSession session = *loaded.value();
      std::atomic<bool> cancel{false};
      const auto result = steam_client.install_cm.FetchAcquisitionDates(session, cancel);
      if (!result.ok()) {
        log(std::string("owned error=") + steam::CmErrorName(result.error));
        error = "Couldn't read this account's games.";
      } else {
        apps.assign(result.owned_apps.begin(), result.owned_apps.end());
        log("owned apps=" + std::to_string(apps.size()));
      }
    }
  }
  std::lock_guard<std::mutex> lock(guard);
  owned.running = false;
  owned.done = true;
  owned.error = error;
  owned.apps = std::move(apps);
  return nullptr;
}

std::string owned_start() {
  std::lock_guard<std::mutex> lock(guard);
  if (owned.running || (owned.done && owned.error.empty())) return "{}";   // running, or already here
  owned.running = true;
  owned.done = false;
  owned.error.clear();
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t thread;
  const int started = pthread_create(&thread, &attr, owned_worker, nullptr);
  pthread_attr_destroy(&attr);
  if (started != 0) {
    owned.running = false;
    return error_reply("No thread for the owned-games list.");
  }
  return "{}";
}

std::string owned_poll() {
  std::lock_guard<std::mutex> lock(guard);
  if (!owned.done) return "{\"done\":false}";
  if (!owned.error.empty()) return error_reply(owned.error);
  std::string out = "{\"done\":true,\"apps\":[";
  for (std::size_t i = 0; i < owned.apps.size(); i++) out += (i ? "," : "") + std::to_string(owned.apps[i]);
  return out + "]}";
}

void *install_worker(void *) {
  auto &steam_client = get();
  std::lock_guard<std::mutex> turn(cm_use);
  const auto loaded = steam_client.install_sessions.Load();
  if (!loaded.ok() || !loaded.value()) { finish("Sign in to Steam first."); return nullptr; }
  playden::StoredSession session = *loaded.value();
  std::string error;
  if (install.launch_only) {
    const bool written = write_launch(session, &error);
    finish(install.cancel.load() ? "Cancelled" : written ? "" : error);
    return nullptr;
  }
  if (!ensure_licence(session, &error)) { finish(install.cancel.load() ? "Cancelled" : error); return nullptr; }
  // Network trouble keeps what was fetched, so the same call picks up where it stopped.
  constexpr int kAttempts = 6;
  playden::installs::InstallRunner::Result result;
  for (int attempt = 0; attempt < kAttempts; attempt++) {
    result = steam_client.runner.Install(playden::GameId::Steam(install.app), install.path, {}, install.cancel,
        [](std::uint64_t done, std::uint64_t total, std::uint64_t) { set_step("download", done, total); }, nullptr);
    if (!result.retry_later || install.cancel.load()) break;
    log("install retry " + std::to_string(attempt + 1) + ": " + result.failure);
    for (int wait = 0; wait < 100 && !install.cancel.load(); wait++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  if (install.cancel.load() || result.canceled) { finish("Cancelled"); return nullptr; }
  if (!result.ok) { finish(result.failure.empty() ? "The Steam download failed." : result.failure); return nullptr; }
  set_step("verify", 0, 0);
  if (!verify(install.path, &error)) { finish(install.cancel.load() ? "Cancelled" : error); return nullptr; }
  if (!write_launch(session, &error)) { finish(install.cancel.load() ? "Cancelled" : error); return nullptr; }
  open_up(install.path);
  finish("");
  return nullptr;
}

std::string install_start(const std::string &args) {
  const auto parsed = steam::json::Parse(args);
  const auto *app = parsed ? parsed->Find("appid") : nullptr;
  const auto *path = parsed ? parsed->Find("path") : nullptr;
  const auto *launch_only = parsed ? parsed->Find("launchOnly") : nullptr;
  const auto id = app ? app->AsUint64() : std::nullopt;
  if (!id || !*id || *id > 0xffffffffu || !path || !path->is_string() || path->text().empty())
    return error_reply("That isn't a Steam game.");
  std::lock_guard<std::mutex> lock(guard);
  if (install.running) return error_reply("A Steam download is already running.");
  install.app = static_cast<std::uint32_t>(*id);
  install.path = path->text();
  install.launch_only = launch_only && launch_only->is_bool() && launch_only->boolean();
  install.cancel = false;
  install.running = true;
  install.done = false;
  install.step = "download";
  install.bytes = install.total = 0;
  install.error.clear();
  ::mkdir(install.path.c_str(), 0777);
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t thread;
  const int started = pthread_create(&thread, &attr, install_worker, nullptr);
  pthread_attr_destroy(&attr);
  if (started != 0) {
    install.running = false;
    return error_reply("No thread for the Steam download.");
  }
  return "{}";
}

std::string install_poll() {
  std::lock_guard<std::mutex> lock(guard);
  if (install.done) {
    if (!install.error.empty()) return error_reply(install.error);
    return "{\"done\":true}";
  }
  return "{\"done\":false,\"step\":" + quoted(install.step) + ",\"bytes\":" + std::to_string(install.bytes) +
         ",\"total\":" + std::to_string(install.total) + "}";
}

}  // namespace

void configure(const std::string &root, const std::string &ca_bundle, const std::string &note) {
  root_dir = root;
  if (!ca_bundle.empty()) ca_file = ca_bundle;
  log("ca " + (ca_bundle.empty() ? std::string("none found, ") + ca_file : ca_bundle) + (note.empty() ? "" : " (" + note + ")"));
}

std::string call(const std::string &name, const std::string &args) {
  if (name == "steam.status") return status();
  if (name == "steam.qr.start") return qr_start();
  if (name == "steam.qr.poll") return qr_poll();
  if (name == "steam.qr.stop") return qr_stop();
  if (name == "steam.signout") return sign_out();
  if (name == "steam.install.start") return install_start(args);
  if (name == "steam.install.poll") return install_poll();
  if (name == "steam.install.stop") { install.cancel = true; return "{}"; }
  if (name == "steam.owned.start") return owned_start();
  if (name == "steam.owned.poll") return owned_poll();
  return error_reply("Unknown call " + name);
}

}  // namespace gv_steam

// std::thread takes no stack size and the console's default is small (PS5 React's worker_thread.hpp),
// while Playden's workers run curl and OpenSSL. Every thread that asks for the default gets 1 MB.
#ifdef PROSPERO
extern "C" int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
extern "C" int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*body)(void *), void *context) {
  if (attr) return __real_pthread_create(thread, attr, body, context);
  pthread_attr_t sized;
  pthread_attr_init(&sized);
  pthread_attr_setstacksize(&sized, 1024 * 1024);
  const int result = __real_pthread_create(thread, &sized, body, context);
  pthread_attr_destroy(&sized);
  return result;
}
#endif
