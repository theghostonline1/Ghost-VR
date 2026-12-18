#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# out/gv-nexus: the Nexus Mods sign-in for the Mac (gv_nexus_mac.cpp). The console's is in the app's eboot
# (build_app.py). Needs a curl with WebSockets: brew install curl.
set -euo pipefail
cd "$(dirname "$0")"
curl=${CURL_PREFIX:-/opt/homebrew/opt/curl}
mkdir -p out
c++ -std=c++17 -O1 -Wall -Wextra -I. -Iplayden/src -I"$curl/include" gv_nexus.cpp gv_nexus_mac.cpp playden/src/steam/backend/json.cpp playden/src/platform/random_id.cpp \
    -L"$curl/lib" -lcurl -o out/gv-nexus
