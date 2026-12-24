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
#include <filesystem>
#include <ctime>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <mbedtls/sha1.h>

#include "qrcodegen.h"
#include "installs/install_record.h"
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
#include "runtime/artifact_hash.h"
#include "runtime/online_session.h"
#include "runtime/steam_client_install.h"
#include "runtime/steam_host.h"

namespace gv_steam {
namespace {

namespace steam = playden::steam;

std::string root_dir = "/data/ghostvr/steam";
std::string ca_file = "/app0/data/kit/cacert.pem";
// G3 (research/13): the games' bottles, Valve's client folder and Ghost VR's steam.exe in the kit.
std::string prefixes_dir = "/data/prospero-win/prefixes";
std::string client_dir = playden::runtime::kSteamClientFolder;
std::string host_exe = "/app0/data/kit/steam-host.exe";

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

// Named so std::quoted (ADL through <filesystem>) never takes its place.
std::string json_text(const std::string &in) {
  std::string out = "\"";
  for (const unsigned char ch : in) {
    if (ch == '"' || ch == '\\') { out += '\\'; out += static_cast<char>(ch); }
    else if (ch < 0x20) { char code[8]; std::snprintf(code, sizeof code, "\\u%04x", ch); out += code; }
    else out += static_cast<char>(ch);
  }
  return out + "\"";
}

std::string error_reply(const std::string &text) { return "{\"error\":" + json_text(text) + "}"; }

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
  // Why a sign-in couldn't be kept: the step and its errno, never the session (steam.log "storage ...").
  playden::LocalSessionRepository auth_sessions{root_dir, [](const std::string &line) { log("storage " + line); }, &vault};
  steam::SteamService service{auth, auth_sessions, [](const std::string &line) { log("auth " + line); }};
  steam::CmClient install_cm{ca_file, storage};
  steam::CdnClient install_cdn{ca_file};
  playden::LocalSessionRepository install_sessions{root_dir, [](const std::string &line) { log("storage " + line); }, &vault};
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
// Signing out deletes the saved session on the service's own thread; until somebody signs in again it counts as gone.
std::atomic<bool> signed_out{false};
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
  // The Steam branch (Steam's Properties > Betas) to install, or to switch a finished install in `path` to:
  // empty = the public one. HL:A's newest public build never left its loading screen (reports 496 525 534 538)
  // where its previous_release branch runs, and desktop Steam was the only way to get that one.
  std::string branch;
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
        signed_out = false;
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
         (account.empty() ? "null" : json_text(account)) + ",\"restoring\":" + (restoring ? "true" : "false") +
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
    return "{\"done\":true,\"account\":" + json_text(account) + "}";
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
  signed_out = true;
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

// Steam names branches with letters, digits, _ . - (public, previous_release, beta): anything else isn't one.
bool safe_branch(const std::string &name) {
  if (name.size() > 64) return false;
  for (char c : name)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
      return false;
  return true;
}

std::string lower_text(std::string text) {
  for (auto &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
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
  // "type" also tells the app this file was written with the VR entry in mind (0.9.4). "branches": the
  // versions Steam lists for the game that need no password (its Properties > Betas), "branch": the one
  // the folder holds, from its install record.
  std::string branches;
  for (const auto &branch : app->branches) {
    if (branch.pwd_required || branch.name.empty()) continue;
    branches += std::string(branches.empty() ? "" : ",") + "{\"name\":" + json_text(branch.name) +
                ",\"description\":" + json_text(branch.description) + ",\"build\":" + std::to_string(branch.build_id) +
                ",\"updated\":" + std::to_string(branch.time_updated) + "}";
  }
  const auto record = playden::installs::ReadInstallRecord(install.path + "/" + playden::installs::kInstallRecordName);
  std::fprintf(file, "{\"exe\":%s,\"args\":%s,\"cwd\":%s,\"type\":%s,\"branch\":%s,\"branches\":[%s]}\n",
               json_text(*exe).c_str(), json_text(launch.arguments).c_str(), json_text(cwd.value_or("")).c_str(),
               json_text(launch.type).c_str(), json_text(record ? record->branch : std::string("public")).c_str(),
               branches.c_str());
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
  playden::installs::InstallOptions options;
  options.branch = install.branch;
  // A finished install of this game on another branch moves to the asked one as an update: only the files
  // that differ are downloaded, files the other version doesn't have go (Playden's FinishUpdate).
  const auto record = playden::installs::ReadInstallRecord(install.path + "/" + playden::installs::kInstallRecordName);
  const bool switching = record && record->app_id == install.app && !install.branch.empty() &&
                         lower_text(record->branch) != lower_text(install.branch);
  log("install app=" + std::to_string(install.app) + " branch=" + (install.branch.empty() ? "public" : install.branch) +
      (switching ? " switch from=" + record->branch : ""));
  for (int attempt = 0; attempt < kAttempts; attempt++) {
    const auto progress = [](std::uint64_t done, std::uint64_t total, std::uint64_t) { set_step("download", done, total); };
    result = switching
        ? steam_client.runner.Update(playden::GameId::Steam(install.app), install.path, options, install.cancel, progress,
              [](playden::installs::InstallStep) {}, [] { return true; })
        : steam_client.runner.Install(playden::GameId::Steam(install.app), install.path, options, install.cancel,
              progress, nullptr);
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
  const auto *branch = parsed ? parsed->Find("branch") : nullptr;
  const std::string branch_name = branch && branch->is_string() ? branch->text() : std::string();
  if (!safe_branch(branch_name)) return error_reply("That isn't a Steam version name.");
  const auto id = app ? app->AsUint64() : std::nullopt;
  if (!id || !*id || *id > 0xffffffffu || !path || !path->is_string() || path->text().empty())
    return error_reply("That isn't a Steam game.");
  std::lock_guard<std::mutex> lock(guard);
  if (install.running) return error_reply("A Steam download is already running.");
  install.app = static_cast<std::uint32_t>(*id);
  install.path = path->text();
  install.launch_only = launch_only && launch_only->is_bool() && launch_only->boolean();
  install.branch = branch_name;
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
  return "{\"done\":false,\"step\":" + json_text(install.step) + ",\"bytes\":" + std::to_string(install.bytes) +
         ",\"total\":" + std::to_string(install.total) + "}";
}

// ---- G3: Valve's Steam client beside a game (research/13-steam-host-g3.md) ----
// Ghost VR's own record of the client it installed: version and steamclient64.dll's SHA-256, in <root>, not in the
// client folder (that one is open to everyone). The host loads the DLL only with this hash (the handoff carries it).
std::string client_record_path() { return root_dir + "/steam-client.txt"; }

bool safe_profile(const std::string &name) {
  if (name.empty() || name.size() > 64) return false;
  for (char c : name)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  return true;
}

bool hex64(const std::string &text) {
  if (text.size() != 64) return false;
  for (char c : text)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

// "<version> <sha256>\n"; false when there is none or it is malformed.
bool read_client_record(std::string *version, std::string *sha256) {
  FILE *file = std::fopen(client_record_path().c_str(), "r");
  if (!file) return false;
  char line[160] = {};
  const bool got = std::fgets(line, sizeof line, file) != nullptr;
  std::fclose(file);
  if (!got) return false;
  std::string text(line);
  while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
  const auto space = text.find(' ');
  if (space == std::string::npos || space == 0) return false;
  *version = text.substr(0, space);
  *sha256 = text.substr(space + 1);
  for (char c : *version)
    if (c < '0' || c > '9') return false;
  return hex64(*sha256);
}

bool write_client_record(const std::string &version, const std::string &sha256) {
  const auto path = client_record_path();
  const auto temporary = path + ".tmp";
  const int fd = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
  if (fd < 0) return false;
  const std::string text = version + " " + sha256 + "\n";
  const bool wrote = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size()) && ::fchmod(fd, 0600) == 0;
  ::close(fd);
  return wrote && ::rename(temporary.c_str(), path.c_str()) == 0;
}

std::string uint_field(const steam::json::Value *parsed, const char *name, std::uint64_t *out) {
  const auto *field = parsed ? parsed->Find(name) : nullptr;
  const auto value = field ? field->AsUint64() : std::nullopt;
  if (!value) return std::string(name) + " is missing";
  *out = *value;
  return "";
}

bool bool_field(const steam::json::Value *parsed, const char *name) {
  const auto *field = parsed ? parsed->Find(name) : nullptr;
  return field && field->is_bool() && field->boolean();
}

std::string text_field(const steam::json::Value *parsed, const char *name) {
  const auto *field = parsed ? parsed->Find(name) : nullptr;
  return field && field->is_string() ? field->text() : std::string();
}

// steam.client.manifest {text}: Valve's steam_client_win64 manifest (fetched by the app) -> the package to download.
std::string client_manifest(const std::string &args) {
  const auto parsed = steam::json::Parse(args);
  const auto manifest = playden::runtime::ParseSteamClientManifest(text_field(parsed ? &*parsed : nullptr, "text"));
  if (!manifest) return error_reply("Valve's Steam client list couldn't be read.");
  return "{\"version\":" + json_text(manifest->version) + ",\"file\":" + json_text(manifest->package.file) +
         ",\"sha256\":" + json_text(manifest->package.sha256) + ",\"bytes\":" + std::to_string(manifest->package.bytes) +
         ",\"url\":" + json_text(std::string(playden::runtime::kSteamClientCdn) + manifest->package.file) +
         ",\"downloads\":" + json_text(std::filesystem::path(client_dir).parent_path().string() + "/downloads") + "}";
}

// steam.client.state: the version in the client folder with this kit's steam.exe (null when none is whole) and
// Ghost VR's own record (what the handoff names).
std::string client_state() {
  const auto installed = playden::runtime::SteamClientInstalled(client_dir);
  std::string version, sha256;
  const bool recorded = read_client_record(&version, &sha256);
  const auto host_hash = playden::runtime::HashArtifactFile(host_exe);
  const bool hosted = host_hash.value_or("") == playden::runtime::kSteamHostSha256;
  if (!hosted)
    log("client state: steam-host.exe " + host_exe + (host_hash ? " is " + host_hash->substr(0, 16) + ", not the pinned host" : " unreadable"));
  return "{\"installed\":" + (installed ? json_text(*installed) : std::string("null")) +
         ",\"recorded\":" + (recorded ? json_text(version) : std::string("null")) +
         ",\"ready\":" + (installed && recorded && *installed == version ? "true" : "false") +
         ",\"host\":" + (hosted ? "true" : "false") + ",\"folder\":" + json_text(client_dir) + "}";
}

struct ClientUnpack {
  bool running = false, done = false;
  playden::runtime::SteamClientManifest manifest;
  playden::runtime::SteamClientInstallResult result;
} unpack;

void *unpack_worker(void *) {
  playden::runtime::SteamClientManifest manifest;
  {
    std::lock_guard<std::mutex> lock(guard);
    manifest = unpack.manifest;
  }
  // No fetch: the app's downloader put the package in <client>/../downloads, SHA-256 checked; Playden's installer
  // checks it again, unpacks it beside the folder, leaves out Valve's crash reporter and renames it into place.
  auto result = playden::runtime::InstallSteamClient(client_dir, host_exe, {}, manifest);
  if (result.result == "installed" && !write_client_record(result.version, result.client_dll_sha256)) {
    result.result = "failed";
    result.detail = "couldn't keep the client's record";
  }
  if (result.result == "already") {
    std::string version, sha256;
    if (!read_client_record(&version, &sha256) || version != result.version) {
      // A whole folder without our record (another Ghost VR, a restore): put it in again so the record is ours.
      result = playden::runtime::InstallSteamClient(client_dir, host_exe, {}, manifest, true);
      if (result.result == "installed" && !write_client_record(result.version, result.client_dll_sha256)) {
        result.result = "failed";
        result.detail = "couldn't keep the client's record";
      }
    }
  }
  log("client unpack version=" + manifest.version + " result=" + result.result + " files=" + std::to_string(result.files) +
      (result.detail.empty() ? "" : " detail=" + result.detail));
  std::lock_guard<std::mutex> lock(guard);
  unpack.result = result;
  unpack.running = false;
  unpack.done = true;
  return nullptr;
}

// steam.client.unpack.start {version, file, sha256, bytes}
std::string client_unpack_start(const std::string &args) {
  const auto parsed = steam::json::Parse(args);
  const auto *root = parsed ? &*parsed : nullptr;
  playden::runtime::SteamClientManifest manifest;
  manifest.version = text_field(root, "version");
  manifest.package.file = text_field(root, "file");
  manifest.package.sha256 = text_field(root, "sha256");
  std::uint64_t bytes = 0;
  if (!uint_field(root, "bytes", &bytes).empty() || manifest.version.empty() || !hex64(manifest.package.sha256) ||
      manifest.package.file.empty() || manifest.package.file.find_first_of("/\\") != std::string::npos ||
      manifest.package.file.find("..") != std::string::npos)
    return error_reply("That isn't Valve's Steam client package.");
  manifest.package.bytes = bytes;
  std::lock_guard<std::mutex> lock(guard);
  if (unpack.running) return error_reply("Valve's Steam client is already being put in place.");
  unpack = ClientUnpack{};
  unpack.manifest = manifest;
  unpack.running = true;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t thread;
  const int started = pthread_create(&thread, &attr, unpack_worker, nullptr);
  pthread_attr_destroy(&attr);
  if (started != 0) {
    unpack.running = false;
    return error_reply("No thread for the Steam client.");
  }
  return "{}";
}

std::string client_unpack_poll() {
  std::lock_guard<std::mutex> lock(guard);
  if (!unpack.done) return "{\"done\":false}";
  if (unpack.result.result == "failed") return error_reply("Valve's Steam client couldn't be put in place: " + unpack.result.detail);
  return "{\"done\":true,\"version\":" + json_text(unpack.result.version) + ",\"files\":" +
         std::to_string(unpack.result.files) + "}";
}

// steam.online.write {profile, appid, keep, notice, invisible, adaptersOff, verbose}: the signed-in account's session
// for the Steam host, into the game's bottle (<prefixes>/<profile>/drive_c/ghostvr/online-session.txt, 0600). Its token
// never reaches JavaScript, a log or the game's folder.
std::string online_write(const std::string &args) {
  const auto parsed = steam::json::Parse(args);
  const auto *root = parsed ? &*parsed : nullptr;
  const auto profile = text_field(root, "profile");
  std::uint64_t app = 0;
  if (!safe_profile(profile) || !uint_field(root, "appid", &app).empty() || !app || app > 0xffffffffu)
    return error_reply("That game can't use Steam online.");
  std::string version, sha256;
  if (!read_client_record(&version, &sha256) || playden::runtime::SteamClientInstalled(client_dir) != version)
    return error_reply("Valve's Steam client isn't on the console yet.");
  auto loaded = get().install_sessions.Load();
  // The stored session's copy of the token is wiped on every way out, as Playden's handoff does.
  struct Wipe {
    decltype(loaded) &held;
    ~Wipe() {
      if (held.ok() && held.value()) {
        steam::ZeroizeSecret(held.value()->refresh_token);
        steam::ZeroizeSecret(held.value()->access_token);
      }
    }
  } wipe{loaded};
  if (signed_out || !loaded.ok() || !loaded.value() || loaded.value()->refresh_token.empty() || !loaded.value()->steam_id)
    return error_reply("Sign in to Steam first.");
  const auto prefix = std::filesystem::path(prefixes_dir) / profile;
  struct stat drive {};
  if (::stat((prefix / "drive_c").c_str(), &drive) != 0 || !S_ISDIR(drive.st_mode))
    return error_reply("Start the game once first: its Windows folder isn't made yet.");
  playden::runtime::OnlineSession session;
  session.app_id = static_cast<std::uint32_t>(app);
  session.steam_id = loaded.value()->steam_id;
  session.account_name = loaded.value()->account_name;
  session.refresh_token = loaded.value()->refresh_token;
  session.cell_id = loaded.value()->cell_id.value_or(0);
  // As Playden fills it (homebrew/ps5.cpp): the host doesn't use these, Valve's client has its own; a login ID that
  // isn't the app's own, so neither CM logon replaces the other.
  const auto device = steam::MakeDeviceIdentity(steam::LoadOrCreateDeviceSeed(get().storage));
  session.machine_name = device.machine_name;
  session.machine_id = device.machine_id;
  session.login_id = playden::runtime::BridgeLoginId(device.login_id);
  session.keep = bool_field(root, "keep");
  // Not kept for the Home screen: the sign-in Valve's client saved at an earlier start goes first (its token in the
  // bottle, its account list in the client folder), as Playden does for "At each Play": the host then signs in only
  // with this handoff, and nothing that can sign the account in stays behind once the game ends but the client's own
  // copy from this run (removed at the app's next start, steamonline.js sweepOnline).
  bool saved_removed = false;
  if (!session.keep) {
    (void)playden::runtime::RemoveSteamClientBottleSignIn(prefix, &saved_removed);
    (void)playden::runtime::RemoveSteamClientSignIn(client_dir);
  }
  session.client_sha256 = sha256;
  session.invisible = bool_field(root, "invisible");
  session.adapters_off = bool_field(root, "adaptersOff");
  session.notice = bool_field(root, "notice");
  const bool wrote = playden::runtime::WriteOnlineSession(prefix, session);
  std::fill(session.refresh_token.begin(), session.refresh_token.end(), '\0');
  const bool notify = playden::runtime::SetHostNotify(prefix, bool_field(root, "verbose"));
  log("online write profile=" + profile + " app=" + std::to_string(app) + " keep=" + (session.keep ? "1" : "0") +
      " client=" + version + " result=" + (wrote ? "ok" : "failed") + (notify ? "" : " notify=failed") +
      (saved_removed ? " saved=removed" : ""));
  if (!wrote) return error_reply("Couldn't hand Steam's sign-in to the game.");
  return "{\"written\":true,\"client\":" + json_text(version) + "}";
}

// steam.online.clear {profile}: the handoff, the one-launch file and the token Valve's client saved in the bottle.
std::string online_clear(const std::string &args) {
  const auto parsed = steam::json::Parse(args);
  const auto profile = text_field(parsed ? &*parsed : nullptr, "profile");
  if (!safe_profile(profile)) return error_reply("That game can't use Steam online.");
  const auto prefix = std::filesystem::path(prefixes_dir) / profile;
  bool removed = false;
  const bool clean = playden::runtime::RemoveOnlineSignIn(prefix, &removed);
  (void)playden::runtime::SetHostNotify(prefix, false);
  if (removed || !clean) log("online clear profile=" + profile + " removed=" + (removed ? "1" : "0") + (clean ? "" : " left=1"));
  return std::string("{\"removed\":") + (removed ? "true" : "false") + ",\"clean\":" + (clean ? "true" : "false") + "}";
}

// steam.client.signout: the account list Valve's client keeps in its folder (config.vdf, loginusers.vdf), shared by every
// game; at a Steam sign-out and whenever no game keeps its sign-in for the Home screen.
std::string client_signout() {
  const bool clean = playden::runtime::RemoveSteamClientSignIn(client_dir);
  if (!clean) log("client signout left=1");
  return std::string("{\"clean\":") + (clean ? "true" : "false") + "}";
}

}  // namespace

void configure_online(const std::string &prefixes, const std::string &client_folder, const std::string &host) {
  if (!prefixes.empty()) prefixes_dir = prefixes;
  if (!client_folder.empty()) client_dir = client_folder;
  if (!host.empty()) host_exe = host;
}

void configure(const std::string &root, const std::string &ca_bundle, const std::string &note) {
  root_dir = root;
  if (!ca_bundle.empty()) ca_file = ca_bundle;
  log("ca " + (ca_bundle.empty() ? std::string("none found, ") + ca_file : ca_bundle) + (note.empty() ? "" : " (" + note + ")"));
  {
    // Who the app is, and who it sees owning its own folder (Playden's private files and installs check owners).
    struct stat folder {};
    const bool seen = ::stat(root_dir.c_str(), &folder) == 0;
    log("ids uid=" + std::to_string(::getuid()) + " euid=" + std::to_string(::geteuid()) + " folder_owner=" +
        (seen ? std::to_string(folder.st_uid) : std::string("?")));
  }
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
  if (name == "steam.client.manifest") return client_manifest(args);
  if (name == "steam.client.state") return client_state();
  if (name == "steam.client.unpack.start") return client_unpack_start(args);
  if (name == "steam.client.unpack.poll") return client_unpack_poll();
  if (name == "steam.online.write") return online_write(args);
  if (name == "steam.online.clear") return online_clear(args);
  if (name == "steam.client.signout") return client_signout();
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
