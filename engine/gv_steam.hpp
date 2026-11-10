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
// No call waits on the network: the work runs on Playden's workers and these read its state. The
// sign-in token stays in <root>; the interface sees the account name and the QR code's modules.
#pragma once
#include <string>

namespace gv_steam {

// Where the session and steam.log live, and the CA bundle's real path. Before the first call.
// note: how the CA bundle was found when the first place failed; configure writes the path taken to steam.log.
void configure(const std::string &root, const std::string &ca_bundle, const std::string &note = "");

std::string call(const std::string &name, const std::string &args);

}  // namespace gv_steam
