#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# G3's second process on the Mac (research/13 Phase 4, memory mac-first-console-final): Ghost VR's real steam.exe
# (engine/steam-host) under Wine 11 against a stand-in steamclient64.dll (test/stub_client.c) that answers the slots
# the host calls by position. What the console's title does around it is played here: the app's handoff file in
# C:\ghostvr, the client folder with its marker, then the wait for C:\ghostvr\steam-host.ready. Proves the host's own
# part of the start: session read and deleted (or kept), Valve's DLL checked by SHA-256, the token and SteamID passed
# to the client, the ownership wait, the status message, the ready file's "ok" / "failed <reason>", and no token in
# its log. Valve's servers and the console's second process (prospero-win 1011-1015) are what's left for the console.
#   engine/steam-host/test/run_host_sim.sh
# Needs LLVM 18 and Wine (GVR_WINE: Wine's Resources/wine folder, default ~/.local/opt/wine-11.0_1/...).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
llvm=${LLVM18:-/opt/homebrew/opt/llvm@18/bin}
wine_root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
export WINEPREFIX=${GVR_STEAMHOST_PREFIX:-$HOME/.local/opt/wine-11.0_1/prefix-steamhost}
export WINEDEBUG=-all
out=${TMPDIR:-/tmp}/gvr-steamhost-sim
[ -x "$wine_root/bin/wine" ] || { echo "skip: no Wine at $wine_root"; exit 0; }
mkdir -p "$out"

sh "$here/../build.sh" "$out/host" > /dev/null
"$llvm/llvm-dlltool" -m i386:x86-64 -k -d "$here/../kernel32.def" -l "$out/kernel32.lib"
"$llvm/clang" --target=x86_64-pc-windows-msvc -O2 -ffreestanding -fno-builtin -fno-stack-protector -mno-stack-arg-probe \
    -Wall -Wextra -Werror -c "$here/stub_client.c" -o "$out/stub_client.o"
"$llvm/lld-link" /dll /nodefaultlib /entry:DllMain /out:"$out/steamclient64.dll" "$out/stub_client.o" "$out/kernel32.lib" > /dev/null

[ -d "$WINEPREFIX/drive_c" ] || "$wine_root/bin/wineboot" -i > /dev/null 2>&1
client=$WINEPREFIX/drive_c/client
gv=$WINEPREFIX/drive_c/ghostvr
rm -rf "$client" "$gv"
mkdir -p "$client" "$gv"
cp "$out/host/steam.exe" "$out/steamclient64.dll" "$client/"
host_sha=$(shasum -a 256 "$client/steam.exe" | cut -d' ' -f1)
dll_sha=$(shasum -a 256 "$client/steamclient64.dll" | cut -d' ' -f1)
printf '1792618285 %s\n' "$host_sha" > "$client/.ghostvr-steam-client"
token='eyJhbGciOiJFZERTQSJ9.sim-refresh-token.signature'

# The handoff as gv_steam.cpp writes it (runtime/online_session.cpp RenderOnlineSession).
session() {  # persona, extra lines, client sha
    printf 'app_id=620\nsteam_id=76561197960287930\naccount_name=throwaway_account\nrefresh_token=%s\nmachine_name=Ghost VR\nmachine_id=00\nlogin_id=1234\ncell_id=0\npersona=%s\nadapters=off\n%bclient_sha256=%s\n' \
        "$token" "$1" "$2" "${3:-$dll_sha}" > "$gv/online-session.txt"
}

# One start: the host until it writes the ready file (or 40 s), then the "title" ends it.
run() {
    rm -f "$gv/steam-host.ready" "$gv/steam-host.log" "$gv/stub-client.log"
    "$wine_root/bin/wine" 'C:\client\steam.exe' > /dev/null 2>&1 &
    for _ in $(seq 400); do [ -s "$gv/steam-host.ready" ] && break; sleep 0.1; done
    sleep 0.5
    "$wine_root/bin/wineserver" -k > /dev/null 2>&1 || true
    wait 2> /dev/null || true
    ready=$(cat "$gv/steam-host.ready" 2> /dev/null || echo none)
    echo "  ready: $ready"
}

fails=0
expect() {
    local name=$1 ok
    shift
    if eval "$1" > /dev/null 2>&1; then ok=1; else ok=0; fi
    if ((ok)); then echo "ok   $name"; else echo "FAIL $name"; fails=$((fails + 1)); fi
}
log=$gv/steam-host.log
stub=$gv/stub-client.log

echo "start, signed in and owned:"
session online 'notice=1\n'
run
expect 'ready says ok'                       '[ "$ready" = ok ]'
expect 'the handoff is gone (read once)'     '[ ! -e "$gv/online-session.txt" ]'
expect 'the token reached the client'        "grep -qF 'SetLoginToken token=$token' '$stub'"
expect 'the account reached the client'      "grep -qF 'SetLoginToken account=throwaway_account' '$stub'"
expect 'logged on as the session SteamID'    "grep -qF 'LogOn steam_id=76561197960287930' '$stub'"
expect 'ownership asked for app 620'         "grep -qF 'IsSubscribedApp owned app=620' '$stub'"
expect "the host's pipe is the game's app"   "grep -qF 'SetAppIDForCurrentPipe app=620' '$stub'"
expect 'online status sent (persona 1)'      "grep -qE 'shared: SendMessage bytes=.*0801\$' '$stub'"
expect 'log: started from the client folder' "grep -qi 'start: ghostvr-steam-host pid=.*folder=C:.client' '$log'"
expect 'log: game owned'                     "grep -qF 'ownership: the client knows the app is owned' '$log'"
expect 'log: never the token'                "! grep -qF 'sim-refresh-token' '$log'"
expect 'log: never the account'              "! grep -qF 'throwaway_account' '$log'"
expect 'registry: ActiveProcess written'     "'$wine_root/bin/wine' reg query 'HKCU\\Software\\Valve\\Steam\\ActiveProcess' /v SteamClientDll64 | grep -qi 'steamclient64.dll'"

echo "invisible to friends:"
session invisible ''
run
expect 'ready says ok'                       '[ "$ready" = ok ]'
expect 'status sent as invisible (7)'        "grep -qE 'shared: SendMessage bytes=.*0807\$' '$stub'"

echo "kept for the Home screen:"
session online 'keep=1\n'
run
expect 'ready says ok'                       '[ "$ready" = ok ]'
expect 'the handoff stays'                   '[ -s "$gv/online-session.txt" ]'

echo "the no-sign-in switch:"
: > "$gv/steam-host.no-sign-in"
session online ''
run
rm -f "$gv/steam-host.no-sign-in"
expect 'ready says ok no sign-in'            '[ "$ready" = "ok no sign-in" ]'
expect 'the token never reached the client'  "! grep -q 'SetLoginToken' '$stub'"

echo "a client DLL that isn't the one Ghost VR installed:"
session online '' "$(printf '%064d' 0)"
run
expect 'ready says failed (changed files)'   "case \"\$ready\" in failed*changed*) true;; *) false;; esac"
expect 'the client was never loaded'         '[ ! -e "$stub" ]'
expect 'the handoff is gone anyway'          '[ ! -e "$gv/online-session.txt" ]'

echo "no session from the app:"
rm -f "$gv/online-session.txt"
run
expect 'ready says failed (no session)'      "case \"\$ready\" in failed*session*) true;; *) false;; esac"

echo "an account that doesn't own the game:"
: > "$gv/STUB_NEVER_OWNED"
session online ''
run
rm -f "$gv/STUB_NEVER_OWNED"
expect 'ready still says ok (the game starts)' '[ "$ready" = ok ]'
expect 'log: not reported as owned'          "grep -qF 'did not report the app as owned' '$log'"

rm -rf "$client" "$gv"
if ((fails)); then echo "steam host sim: $fails failed"; exit 1; fi
echo "steam host sim: all passed"
