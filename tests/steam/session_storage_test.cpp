// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Ghost VR keeps a Steam sign-in as gv_steam.cpp does: the session store's private write, the reload,
// and the Steam device seed. On a 14.23 console none of them was ever written (steam.log: every restore
// and the first QR sign-in "error=persistence": the console reports owner 0 for the app's own new file).
// Run plain, and under tests/steam/console_1423_sim.c (run.sh) with the console's answers: "ok" where the
// file is the app's, "fail" where it must be refused, and then the storage line must say why.
//   session_storage_test <ok|fail> <directory>
#include "platform/storage.h"
#include "steam/backend/cm_client.h"
#include "steam/local_session_repository.h"
#include "steam/session_vault.h"

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <vector>

int main(int argc, char** argv) {
  if (argc != 3) return 2;
  const bool expect_ok = std::string(argv[1]) == "ok";
  const std::string root = argv[2];
  std::vector<std::string> lines;
  playden::SessionVault vault{true};
  playden::LocalSessionRepository sessions{root, [&](const std::string& line) { lines.push_back(line); }, &vault};
  playden::StoredSession session;
  session.steam_id = 76561197960287930ull;
  session.account_name = "player";
  session.refresh_token = "refresh.token.value";
  session.access_token = "access.token.value";
  session.cell_id = 7;

  const bool saved = sessions.Save(session).ok();
  bool loaded = false;
  if (saved) {
    // The repository's vault has dropped the session once it was saved: this reads session.v1.
    playden::LocalSessionRepository fresh{root, {}, nullptr};
    const auto back = fresh.Load();
    loaded = back.ok() && back.value() && back.value()->steam_id == session.steam_id &&
             back.value()->refresh_token == session.refresh_token && back.value()->cell_id == session.cell_id;
  }
  const playden::Storage storage{root};
  const std::string seed = playden::steam::LoadOrCreateDeviceSeed(storage);
  struct stat info {};
  const bool seed_kept = ::stat((root + "/steam-device-id").c_str(), &info) == 0 && (info.st_mode & 0777) == 0600;
  const bool session_private = ::stat((root + "/session.v1").c_str(), &info) == 0 && (info.st_mode & 0777) == 0600;

  for (const auto& line : lines) std::printf("  storage %s\n", line.c_str());
  std::printf("  saved=%d loaded=%d session_0600=%d seed=%zu seed_kept=%d\n", saved, loaded, session_private,
              seed.size(), seed_kept);
  if (expect_ok) return saved && loaded && session_private && seed_kept && lines.empty() ? 0 : 1;
  // The console's refusal alone: nothing is kept, and steam.log's storage line names the errno.
  bool said = false;
  for (const auto& line : lines) said = said || line.find("errno") != std::string::npos;
  return !saved && !seed_kept && said ? 0 : 1;
}
