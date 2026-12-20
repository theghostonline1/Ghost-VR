#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# uevr_loader (pc/uevr_loader) under Wine with a stand-in game and UEVR backend: the loader still loads the
# backend after the window, and its watch names the module that owns the game window's procedure when a module
# loaded after UEVR replaces UEVR's hook, counts the modules loaded after UEVR, and says when UEVR's log stops
# growing (Returnal 374). With watch_s=0 there is no watch line. Needs Wine 11 (tests/oc/run.sh) and MinGW-w64.
set -e
cd "$(dirname "$0")/../.."
wine_dir=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
out=${UEVR_LOADER_TEST_OUT:-/tmp/gvr-uevr-loader-test}
rm -rf "$out"; mkdir -p "$out/game/uevr"
sh pc/uevr_loader/build.sh >/dev/null
cc=x86_64-w64-mingw32-gcc
$cc -O1 -municode -mwindows -o "$out/game/game.exe" tests/uevr_loader/game.c -lversion
$cc -O1 -shared -o "$out/game/uevr/UEVRBackend.dll" tests/uevr_loader/backend.c
$cc -O1 -shared -o "$out/game/late.dll" tests/uevr_loader/late.c
cp pc/uevr_loader/out/version.dll "$out/game/version.dll"
export WINEPREFIX="$out/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="version=n,b;mscoree,mshtml="
"$wine_dir/bin/wineboot" -i >/dev/null 2>&1 || true
fail=0
check() { if grep -qE "$2" "$out/game/uevr_loader.log"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }
nocheck() { if grep -qE "$2" "$out/game/uevr_loader.log"; then echo "FAIL $1"; fail=1; else echo "ok   $1"; fi; }

printf '[uevr_loader]\ndelay_ms=300\nwatch_s=13\nruntime=\n' >"$out/game/uevr_loader.ini"
(cd "$out/game" && "$wine_dir/bin/wine" game.exe 2500 >/dev/null 2>&1) || true
"$wine_dir/bin/wineserver" -w || true
cat "$out/game/uevr_loader.log" >"$out/watch.log"
check 'backend loaded after the window' 'LoadLibrary\(.*UEVRBackend.dll\) -> [0-9A-F]*[1-9A-F][0-9A-F]* \(error 0\)'
check 'module count before UEVR' '^[0-9:.]+ [0-9]+ modules loaded before UEVR'
check "UEVR's hook named" 'procedure [0-9A-Fa-fx]+ in UEVRBackend.dll\+0x'
check 'the later module that replaced it named' 'procedure [0-9A-Fa-fx]+ in late.dll\+0x'
check 'modules loaded after UEVR counted' 'modules loaded since the last line \([0-9]+ since UEVR\): .*late.dll'
check "UEVR's log going quiet" "UEVR's log has not grown for 10 s"
awk '/UEVRBackend.dll\+0x/{a=NR} /late.dll\+0x/{b=NR} END{exit !(a && b && a<b)}' "$out/game/uevr_loader.log" &&
    echo "ok   order: UEVR's hook, then late.dll's" || { echo "FAIL order"; fail=1; }

printf '[uevr_loader]\ndelay_ms=300\nwatch_s=0\nruntime=\n' >"$out/game/uevr_loader.ini"
rm -f "$out/prefix/drive_c/users/"*/AppData/Roaming/UnrealVRMod/game/log.txt
(cd "$out/game" && "$wine_dir/bin/wine" game.exe 0 >/dev/null 2>&1) || true
"$wine_dir/bin/wineserver" -w || true
check 'watch off: backend still loaded' 'LoadLibrary\(.*UEVRBackend.dll\) -> [0-9A-F]*[1-9A-F][0-9A-F]* \(error 0\)'
nocheck 'watch off: no watch line' 'watch [0-9]+ ms'

# A game with VR of its own (EXD 660): UEVR stays out while the game has an OpenXR session, and goes in when it hasn't
$cc -O1 -shared -o "$out/game/wineopenxr.dll" tests/uevr_loader/ownvr.c
(cd "$out/game" && GVR_OWN_VR=1 "$wine_dir/bin/wine" game.exe 0 >/dev/null 2>&1) || true
"$wine_dir/bin/wineserver" -w || true
check 'a game with VR of its own: UEVR stays out' 'the game already draws VR of its own: UEVR stays out'
nocheck 'a game with VR of its own: no backend' 'LoadLibrary'
(cd "$out/game" && GVR_OWN_VR=0 "$wine_dir/bin/wine" game.exe 0 >/dev/null 2>&1) || true
"$wine_dir/bin/wineserver" -w || true
check 'OpenXR there, no session: UEVR goes in' 'LoadLibrary\(.*UEVRBackend.dll\) -> [0-9A-F]*[1-9A-F][0-9A-F]* \(error 0\)'
# UEVR's setters ask before they read (State of Decay 2 645, 646), on a copy of Wine whose kernel32 is patched as the
# PS5's is. GVR_UEVR_SETTERS="<UEVRBackend.dll> <int set rva> <float set rva>" asks the same of UEVR's own code.
cp -Rc "$wine_dir" "$out/wine" 2>/dev/null || cp -R "$wine_dir" "$out/wine"
python3 pc/vrtitle/patch_kernel32.py "$out/wine/lib/wine/x86_64-windows/kernel32.dll" >/dev/null
$cc -O1 -mconsole -o "$out/setters.exe" tests/uevr_loader/setters.c
"$out/wine/bin/wine" "$out/setters.exe" >"$out/setters.txt" 2>/dev/null || true
tr -d '\r' <"$out/setters.txt" | grep -v ' failed$' || true
grep -q '^0 failed' "$out/setters.txt" || { echo "FAIL setters"; fail=1; }
if [ -n "${GVR_UEVR_SETTERS:-}" ]; then
    "$out/wine/bin/wine" "$out/setters.exe" $GVR_UEVR_SETTERS >"$out/real.txt" 2>/dev/null || true
    tr -d '\r' <"$out/real.txt" | grep -v ' failed$' || true
    grep -q '^0 failed' "$out/real.txt" || { echo "FAIL UEVR's own setters"; fail=1; }
fi
"$out/wine/bin/wineserver" -k 2>/dev/null || true
[ $fail = 0 ] && echo "uevr_loader: watch names who replaced UEVR's window hook; off = no watch" || exit 1
