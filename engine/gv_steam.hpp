// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Steam in the app's process, on Playden's Steam client (engine/playden). JavaScript reaches it with
// globalThis.__ghostvr.call(name, jsonArgs), which returns a JSON string, or {"error": text}:
//   steam.status                  {signedIn, account, restoring}
//   steam.qr.start / steam.qr.stop
//   steam.qr.poll                 {done, account} or {version, size, modules}, the code to draw
//   steam.signout
//   steam.install.start           {appid, path, launchOnly}, one at a time; launchOnly writes only
//                                 Steam's program for the game (.ghostvr-launch.json) into path
//   steam.install.poll            {step, bytes, total} or {done: true}
//   steam.install.stop
//   G3 (research/13-steam-host-g3.md), Valve's own Steam client beside a game:
//   steam.client.manifest         {text} Valve's steam_client_win64 -> {version, file, sha256, bytes, url, downloads}
//   steam.client.state            {installed, recorded, ready, host, folder}
//   steam.client.unpack.start     {version, file, sha256, bytes}: the package the app downloaded into downloads
//   steam.client.unpack.poll      {done} or {done: true, version, files}
//   steam.online.write            {profile, appid, keep, notice, invisible, adaptersOff, verbose}: the session for
//                                 the Steam host, into the game's bottle (the token never reaches JavaScript)
//   steam.online.clear            {profile}
//   steam.client.signout          the account list Valve's client saved in its folder
// No call waits on the network: the work runs on Playden's workers and these read its state. The
// sign-in token stays in <root>; the interface sees the account name and the QR code's modules.
#pragma once
#include <string>

namespace gv_steam {

// Where the session and steam.log live, and the CA bundle's real path. Before the first call.
// note: how the CA bundle was found when the first place failed; configure writes the path taken to steam.log.
void configure(const std::string &root, const std::string &ca_bundle, const std::string &note = "");

// Where G3 reads and writes, for host tests (empty keeps the console's).
void configure_online(const std::string &prefixes, const std::string &client_folder, const std::string &host_exe);
std::string call(const std::string &name, const std::string &args);

}  // namespace gv_steam
