// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// G3 (research/13-steam-host-g3.md) on the Mac, the app's half end to end: a stored Steam sign-in, Valve's client
// package put in place from downloads/ (Valve's "bin\shaders/" names, the crash reporter left out, Ghost VR's
// steam.exe beside it), the handoff written into a game's bottle through the bridge, and read back by the Steam
// host's own parser (engine/steam-host/core/shc.c), so what the app writes is what steam.exe will take.
//   gv_steam_online_test <steam.exe built by engine/steam-host/build.sh>
#include <sys/stat.h>
#include <unistd.h>

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>

#include "../../engine/playden/tests/stored_zip.h"
#include "../../engine/steam-host/core/shc.h"
#include "gv_steam.hpp"
#include "runtime/artifact_hash.h"
#include "steam/local_session_repository.h"

namespace fs = std::filesystem;

static std::string read(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}

static void write(const fs::path &path, const std::string &bytes) {
  fs::create_directories(path.parent_path());
  std::ofstream(path, std::ios::binary) << bytes;
}

static bool has(const std::string &reply, const char *text) { return reply.find(text) != std::string::npos; }

static std::string call(const char *name, const std::string &args = "{}") {
  const auto reply = gv_steam::call(name, args);
  std::printf("  %s -> %.160s\n", name, reply.c_str());
  return reply;
}

static std::string wait_unpack() {
  for (int i = 0; i < 600; i++) {
    const auto reply = gv_steam::call("steam.client.unpack.poll", "{}");
    if (!has(reply, "\"done\":false")) {
      std::printf("  steam.client.unpack.poll -> %s\n", reply.c_str());
      return reply;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return "timeout";
}

int main(int argc, char **argv) {
  if (argc != 2) return 2;
  const fs::path host = fs::canonical(argv[1]);  // HashArtifactFile follows no link (macOS /var is one)
  char pattern[] = "/private/tmp/ghostvr-g3-XXXXXX";
  const fs::path root = ::mkdtemp(pattern);
  const auto steam_root = root / "steam";
  const auto prefixes = root / "prefixes";
  const auto client = root / "steam-client/client";
  fs::create_directories(steam_root);

  // The sign-in the app keeps (as a QR sign-in saves it).
  {
    playden::LocalSessionRepository repository(steam_root.string());
    playden::StoredSession session;
    session.steam_id = 76561197960287930ull;
    session.account_name = "throwaway_account";
    session.refresh_token = "eyJhbGciOiJFZERTQSJ9.test-refresh-token.signature";
    assert(repository.Save(session).ok());
  }
  gv_steam::configure(steam_root.string(), "/etc/ssl/cert.pem");
  gv_steam::configure_online(prefixes.string(), client.string(), host.string());

  // A Steam version (branch) for an install: Steam's names only (letters, digits, _ . -), nothing that reaches a
  // path or a manifest request in another form (1.0.19: HL:A's previous_release, reports 496 525 534 538).
  {
    const auto game = (root / "game").string();
    auto bad = call("steam.install.start", R"({"appid":546560,"path":")" + game + R"(","branch":"../public"})");
    assert(has(bad, "That isn't a Steam version name."));
    bad = call("steam.install.start", R"({"appid":546560,"path":")" + game + R"(","branch":"a b"})");
    assert(has(bad, "That isn't a Steam version name."));
    bad = call("steam.install.start", R"({"appid":546560,"path":")" + game + R"(","branch":")" + std::string(65, 'a') + R"("})");
    assert(has(bad, "That isn't a Steam version name."));
    // a real name starts the worker, which stops at the sign-in check without a network in this test
    auto ok = call("steam.install.start", R"({"appid":546560,"path":")" + game + R"(","branch":"previous_release"})");
    assert(!has(ok, "\"error\""));
    for (int i = 0; i < 200; i++) {
      ok = call("steam.install.poll");
      if (has(ok, "\"done\":true") || has(ok, "\"error\"")) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    assert(has(ok, "\"error\""));   // the session is a test one: Steam can't be reached with it
    std::printf("ok   branch names: Steam's only; previous_release starts the worker\n");
  }

  // Nothing in place yet: the state says so and the handoff is refused.
  auto reply = call("steam.client.state");
  assert(has(reply, "\"installed\":null") && has(reply, "\"ready\":false") && has(reply, "\"host\":true"));
  reply = call("steam.online.write", R"({"profile":"fake79500","appid":620})");
  assert(has(reply, "isn't on the console yet"));

  // Valve's manifest as served 2026-11-10 gives the package and where the app downloads it.
  reply = call("steam.client.manifest", std::string("{\"text\":") + [&] {
    std::string text = read(fs::path(__FILE__).parent_path() / "../../engine/playden/tests/fixtures/steam_client_win64-1792618285.vdf");
    std::string quoted = "\"";
    for (char c : text) {
      if (c == '"' || c == '\\') quoted += '\\';
      if (c == '\n') { quoted += "\\n"; continue; }
      if (c == '\r' || c == '\t') { quoted += ' '; continue; }
      quoted += c;
    }
    return quoted + "\"";
  }() + "}");
  assert(has(reply, "\"version\":\"1792618285\"") && has(reply, "bins_win64.zip.1f91da2609327de9658146b01307e89a13cc1ef8") &&
         has(reply, "\"bytes\":64309479") && has(reply, "https://client-update.akamai.steamstatic.com/bins_win64.zip.") &&
         has(reply, (client.parent_path() / "downloads").c_str()));
  assert(has(call("steam.client.manifest", R"({"text":"<html>not found</html>"})"), "\"error\""));

  // A package like Valve's: its 64- and 32-bit client, a folder named with a backslash, the crash reporter.
  const std::string dll64 = "MZ steamclient64 for the test";
  const auto zip = playden::test::StoredZip({{"steamclient64.dll", dll64},
                                             {"steamclient.dll", "MZ steamclient for the test"},
                                             {"bin\\shaders/fossilize.txt", "shader cache list"},
                                             {"crashhandler64.dll", "MZ crash reporter"},
                                             {"steamerrorreporter64.exe", "MZ error reporter"}});
  const std::string file = "bins_win64.zip.g3test";
  write(client.parent_path() / "downloads" / file, zip);
  const auto zip_sha = *playden::runtime::HashArtifactBytes(zip);
  const std::string package = "{\"version\":\"1792618285\",\"file\":\"" + file + "\",\"sha256\":\"" + zip_sha +
                              "\",\"bytes\":" + std::to_string(zip.size()) + "}";
  // A package that isn't the one the manifest names stays out.
  std::string wrong = package;
  wrong.replace(wrong.find(zip_sha), 64, std::string(64, 'a'));
  assert(!has(call("steam.client.unpack.start", wrong), "\"error\""));
  assert(has(wait_unpack(), "\"error\""));
  assert(!fs::exists(client / "steam.exe"));
  // A path in the file name is refused before anything runs.
  assert(has(call("steam.client.unpack.start", R"({"version":"1","file":"../x","sha256":")" + zip_sha + R"(","bytes":1})"), "\"error\""));

  write(client.parent_path() / "downloads" / file, zip);
  assert(!has(call("steam.client.unpack.start", package), "\"error\""));
  reply = wait_unpack();
  assert(has(reply, "\"done\":true") && has(reply, "\"version\":\"1792618285\""));
  assert(read(client / "steamclient64.dll") == dll64 && fs::exists(client / "steamclient.dll"));
  assert(read(client / "bin/shaders/fossilize.txt") == "shader cache list");
  assert(!fs::exists(client / "crashhandler64.dll") && !fs::exists(client / "steamerrorreporter64.exe"));
  assert(read(client / "steam.exe") == read(host));
  assert(!fs::exists(client.parent_path() / "downloads" / file));  // removed once unpacked
  struct stat mode {};
  assert(::stat(client.c_str(), &mode) == 0 && (mode.st_mode & 0777) == 0777);
  assert(::stat((steam_root / "steam-client.txt").c_str(), &mode) == 0 && (mode.st_mode & 0777) == 0600);
  reply = call("steam.client.state");
  assert(has(reply, "\"installed\":\"1792618285\"") && has(reply, "\"recorded\":\"1792618285\"") && has(reply, "\"ready\":true"));
  // The same version again is left as it is.
  assert(!has(call("steam.client.unpack.start", package), "\"error\""));
  assert(has(wait_unpack(), "\"done\":true"));

  // The handoff: refused for a name that leaves the prefixes, and for a bottle that was never made.
  assert(has(call("steam.online.write", R"({"profile":"../etc","appid":620})"), "\"error\""));
  assert(has(call("steam.online.write", R"({"profile":"fake79500","appid":0})"), "\"error\""));
  assert(has(call("steam.online.write", R"({"profile":"fake79500","appid":620})"), "Start the game once first"));
  fs::create_directories(prefixes / "fake79500/drive_c");
  // What Valve's client saved at an earlier start: its token in the bottle, its account list in its folder. A Play not
  // kept for the Home screen removes both before the handoff (Playden's "At each Play").
  const auto saved = prefixes / "fake79500/drive_c/users/prospero/AppData/Local/Steam/local.vdf";
  write(saved, "client's saved token");
  write(client / "config/loginusers.vdf", "\"users\" {}");
  write(client / "config/config.vdf", "\"InstallConfigStore\" {}");
  reply = call("steam.online.write", R"({"profile":"fake79500","appid":620,"notice":true,"verbose":true,"invisible":true})");
  assert(!fs::exists(saved) && !fs::exists(client / "config/loginusers.vdf") && !fs::exists(client / "config/config.vdf"));
  assert(has(reply, "\"written\":true") && !has(reply, "test-refresh-token"));
  const auto handoff = prefixes / "fake79500/drive_c/ghostvr/online-session.txt";
  assert(::stat(handoff.c_str(), &mode) == 0 && (mode.st_mode & 0777) == 0600);
  assert(::stat(handoff.parent_path().c_str(), &mode) == 0 && (mode.st_mode & 0777) == 0700);
  assert(fs::exists(handoff.parent_path() / "steam-host.ready.notify"));

  // What steam.exe reads from it, by its own parser.
  const auto text = read(handoff);
  ShcSession session;
  std::memset(&session, 0, sizeof session);
  assert(ShcParseSession(text.data(), text.size(), &session) == 1);
  assert(session.app_id == 620 && session.steam_id == 76561197960287930ull);
  assert(!std::strcmp(session.account, "throwaway_account"));
  assert(!std::strcmp(session.token, "eyJhbGciOiJFZERTQSJ9.test-refresh-token.signature"));
  assert(session.keep == 0 && session.notice == 1 && session.persona == SHC_PERSONA_INVISIBLE && !session.adapters_off);
  assert(!std::strcmp(session.client_sha256, playden::runtime::HashArtifactBytes(dll64)->c_str()));
  ShcWipeSession(&session);

  // Kept for the Home screen, then cleared: the handoff, the notify file and the client's own saved token go.
  // Kept: the client's own saved sign-in stays (the host signs in from it first at a Home start).
  write(saved, "client's saved token");
  write(client / "config/loginusers.vdf", "\"users\" {}");
  reply = call("steam.online.write", R"({"profile":"fake79500","appid":620,"keep":true})");
  assert(fs::exists(saved) && fs::exists(client / "config/loginusers.vdf"));
  assert(has(call("steam.client.signout"), "\"clean\":true") && !fs::exists(client / "config/loginusers.vdf"));
  assert(has(read(handoff), "keep=1") && !fs::exists(handoff.parent_path() / "steam-host.ready.notify"));
  write(prefixes / "fake79500/drive_c/users/prospero/AppData/Local/Steam/local.vdf", "client's saved token");
  reply = call("steam.online.clear", R"({"profile":"fake79500"})");
  assert(has(reply, "\"removed\":true") && has(reply, "\"clean\":true"));
  assert(!fs::exists(handoff) && !fs::exists(prefixes / "fake79500/drive_c/users/prospero/AppData/Local/Steam/local.vdf"));
  assert(has(call("steam.online.clear", R"({"profile":"fake79500"})"), "\"removed\":false"));

  // Signed out: no handoff.
  call("steam.signout");
  assert(has(call("steam.online.write", R"({"profile":"fake79500","appid":620})"), "Sign in to Steam first"));

  // steam.log names the steps, never the token or the account.
  const auto log = read(steam_root / "steam.log");
  assert(has(log, "online write profile=fake79500 app=620") && has(log, "saved=removed") &&
         has(log, "client unpack version=1792618285 result=installed"));
  assert(!has(log, "test-refresh-token") && !has(log, "throwaway_account"));
  fs::remove_all(root);
  std::printf("gv_steam online tests passed\n");
  return 0;
}
