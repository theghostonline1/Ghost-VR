// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Nexus Mods' own sign-in for apps (github.com/Nexus-Mods/sso-integration-demo), the part JavaScript can't do: a
// WebSocket to sso.nexusmods.com that waits while the player presses Authorise on Nexus's page, on their phone or in
// the console's browser. The answer is an API key made for Ghost VR alone, which the player can take back on their
// Nexus account page. No password passes through here, and the key goes nowhere but back to JavaScript, once.
//   nexus.sso.start   {slug}  ->  {id, url}: the page to open. One sign-in at a time; a new one ends the last
//   nexus.sso.poll    {}      ->  {state: "connecting" | "waiting" | "done" | "failed" | "idle", key?, error?}
//   nexus.sso.stop    {}
// `slug` is the name Nexus gives an app it has approved (data/nexusapp.json).
//
// The player's own Personal API Key, sent from their phone: a page on the home network while the panel shows its code.
//   nexus.keypage.start   {}  ->  {url}: http://<console>:<port>/<random token>, for the code. A new one ends the last
//   nexus.keypage.poll    {}  ->  {state: "waiting" | "checking" | "done" | "failed" | "idle", key?, error?}; the key once
//   nexus.keypage.result  {ok, name?, error?}: how Nexus took the key, which the phone shows
//   nexus.keypage.stop    {}
#pragma once
#include <string>

namespace gv_nexus {

// The CA bundle's real path, before the first call; `server` and `address` (the key page's, else the console's own on
// the home network) only for the tests.
void configure(const std::string &ca_bundle, const std::string &server = "", const std::string &address = "");

std::string call(const std::string &name, const std::string &args);

}  // namespace gv_nexus
