#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# Ace Combat 7's first-person script (pc/uevr/ac7) in the simulated game (sim.lua), also together with the real
# scripts of strayer's ac7-uevr-fixes as uevrpacks.json pins them: fetched once, checked, kept in the cache.
# Needs Lua 5.4, which UEVR runs (brew install lua@5.4).
set -uo pipefail
cd "$(dirname "$0")/../.."
lua=$(command -v lua5.4 || ls /opt/homebrew/opt/lua@5.4/bin/lua /usr/local/opt/lua@5.4/bin/lua 2>/dev/null | head -1)
[[ -n "$lua" ]] || { echo "uevr_ac7: skipped (no Lua 5.4)"; exit 0; }
cache=${XDG_CACHE_HOME:-$HOME/.cache}/ghostvr-tests
zip=$cache/ac7-uevr-fixes-0.1.0-rc.1.zip
sum=a99915e75b6dd185831a998128573f444712f8ba7673965395314804400b099d
good() { [[ -f "$zip" && $(shasum -a 256 "$zip" | cut -d' ' -f1) == "$sum" ]]; }
if ! good; then
  mkdir -p "$cache"
  curl -fsSL --max-time 60 -o "$zip" https://github.com/strayer/ac7-uevr-fixes/releases/download/v0.1.0-rc.1/ac7-uevr-fixes-0.1.0-rc.1.zip
fi
scripts=()
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
if good; then
  unzip -q "$zip" 'scripts/*' -d "$work" && scripts=("$work/scripts")
else
  echo "(strayer's scripts not here: our own only)"
fi
"$lua" tests/uevr_ac7/sim.lua pc/uevr/ac7/GhostVR_AC7.lua ${scripts[@]+"${scripts[@]}"}
