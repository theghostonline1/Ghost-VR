#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# ghostvr_jitmap.dll's parts for Quest games (quest/jitmap: workingset.c, obbview.c, stall.c) under the Mac's Wine 11:
# run.sh <out dir>. With the Windows JDK of a Venture package (GVR_VENTURE_JDK, default ~/Developer/NuvioPS5/venture-mac/v/
# java/jdk) the real java.dll, nio.dll and a JVM are in it too. Skipped without Wine or mingw.
set -uo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
out=${1:-/tmp/gvr-quest-test}
wine=${WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine/bin/wine}
jdk=${GVR_VENTURE_JDK:-$HOME/Developer/NuvioPS5/venture-mac/v/java/jdk}
javac=${JAVAC:-/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home/bin/javac}
jinc=$(dirname "$(dirname "$javac")")/include
if [ ! -x "$wine" ] || ! command -v x86_64-w64-mingw32-gcc > /dev/null || [ ! -d "$jinc" ]; then
    echo "quest: skipped (no Wine, mingw or JDK headers)"; exit 0
fi
win() { printf 'Z:%s' "${1//\//\\}"; }
rm -rf "$out" && mkdir -p "$out/fake" "$out/classes" "$out/game/com.test.game/.obb/local" \
    "$out/data/users/local/com.test.game/external/Android/obb"
cflags=(-O2 -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type)
x86_64-w64-mingw32-gcc "${cflags[@]}" -shared -o "$out/fake/java.dll" "$here/fake_java.c" || { echo "quest: build FAILED"; exit 1; }
x86_64-w64-mingw32-gcc "${cflags[@]}" -I"$root/quest/jitmap/include" -I"$jinc" -o "$out/test_quest.exe" "$here/test_quest.c" \
    "$root/quest/jitmap/workingset.c" "$root/quest/jitmap/obbview.c" "$root/quest/jitmap/stall.c" -lpsapi ||
    { echo "quest: build FAILED"; exit 1; }
# the DLL as quest/build_venture.sh builds it, and an exe that imports it as venture-runtime.exe does
x86_64-w64-mingw32-gcc "${cflags[@]}" -I"$root/quest/jitmap/include" -I"$jinc" -s -shared -o "$out/ghostvr_jitmap.dll" \
    "$root"/quest/jitmap/{jitmap,convert,workingset,obbview,stall}.c &&
    x86_64-w64-mingw32-gcc "${cflags[@]}" -o "$out/standin.exe" "$here/standin.c" "$out/ghostvr_jitmap.dll" ||
    { echo "quest: build FAILED"; exit 1; }
# the install's expansion file as Venture publishes it: <install>/.obb/<account>/<name>
{ printf 'OBB7'; head -c 4215 /dev/zero; } > "$out/game/com.test.game/.obb/local/main.7.com.test.game.obb"
jvm=()
if [ -f "$jdk/bin/server/jvm.dll" ] && [ -x "$javac" ]; then
    "$javac" --release 21 -nowarn -d "$out/classes" "$here"/java/*.java || { echo "quest: javac FAILED"; exit 1; }
    jvm=(--jdk "$(win "$jdk")" --classes "$(win "$out/classes")")
else
    echo "quest: no Venture JDK at $jdk, the real java.dll part is skipped"
fi
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix} WINEDEBUG=${WINEDEBUG:--all}
"$wine" "$out/test_quest.exe" --game "$(win "$out/game/com.test.game")" --log "$(win "$out/venture.log")" \
    --data "$(win "$out/data/users/local/com.test.game")" --fake "$(win "$out/fake")" "${jvm[@]}" > "$out/result.txt" 2>&1
status=$?
# the stand-in Venture: its log gets the DLL's lines after Venture's own
(cd "$out" && "$wine" "$out/standin.exe" --game "$(win "$out/game/com.test.game")" --log "$(win "$out/standin.log")" \
    --data "$(win "$out/data/users/local/com.test.game")" > "$out/standin.txt" 2>&1)
check() { if eval "$2"; then echo "PASS $1" >> "$out/result.txt"; else echo "FAIL $1" >> "$out/result.txt"; status=1; fi; }
check "in the DLL: Venture's --log is found and its obb line answered there" \
    "grep -q '^ghostvr_jitmap: Java.s Android/obb/<package> follows .*\\\\.obb\\\\local' '$out/standin.log'"
check "in the DLL: the stall dump starts from the No first frame line" \
    "grep -q '^ghostvr_jitmap: Java at the stall: no Java VM yet' '$out/standin.log'"
gxt='users\<account>\com.test.game\external\Android\data\com.test.game\files\gamedata\TEXT\american.gxt'
check "in the DLL: at the stall, the game's open file with its size and pointer (718)" \
    "grep -F 'ghostvr_jitmap: open at the stall (no first frame): ' '$out/standin.log' | grep -qF '$gxt, 5000 bytes, pointer at 1000'"
check "in the DLL: the account's folder left out, the log and modules too" \
    "! grep 'open at the stall' '$out/standin.log' | grep -qiE 'users.local|\\.log,|\\.dll,|\\.exe,'"
check "in the DLL: 10 s on, the pointer that moved" \
    "grep -F 'open at the stall (no first frame), 10 s later: ' '$out/standin.log' | grep -qF '$gxt, 5000 bytes, pointer at 2000 (was 1000)'"
check "in the DLL: 10 s on, how many moved" \
    "grep -qE 'open at the stall \\(no first frame\\), 10 s later: 1 of the [0-9]+ files. pointers moved' '$out/standin.log'"
check "in the DLL: K32QueryWorkingSet imported by the exe answers" "grep -q 'through the exe.s import: answered' '$out/standin.txt'"
check "in the DLL: the hook is among the imports patched" "grep -q 'Wine has no working-set query' '$out/jitmap.log'"
grep -E '^(FAIL|SKIP)' "$out/result.txt"
last=$(grep -E '^[0-9]+ failed$' "$out/result.txt" | tail -1)
if [ "$status" != 0 ] || [ "$last" != "0 failed" ] || grep -q '^FAIL' "$out/result.txt"; then
    echo "quest: FAILED (${last:-no result}, exit $status; $out/result.txt)"; exit 1
fi
echo "quest: $(grep -c '^PASS' "$out/result.txt") checks passed"
