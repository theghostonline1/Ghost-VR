#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's ownmem (engine/gv_ownmem.h): kernelbase.dll lets a program read and write its own memory through a handle
# it opened on itself (GizmoVR 537), and ownwrite (engine/gv_ownwrite.h): it writes its own memory at all. A copy of the Mac's Wine 11 (a clone, no space on APFS) runs the same programs
# before and after, 64- and 32-bit; kernelbase.dll files named in GVR_KERNELBASES (the kits' own) are patched and read
# back too. Needs MinGW-w64 and Wine.
set -uo pipefail
cd "$(dirname "$0")/../.."
wine=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
[ -x "$wine/bin/wine" ] && command -v x86_64-w64-mingw32-gcc >/dev/null && command -v i686-w64-mingw32-gcc >/dev/null ||
    { echo "tool ownmem: skipped (no Wine or no MinGW-w64)"; exit 0; }
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-ownmem.XXXXXX")
trap 'WINEPREFIX="$work/prefix" "$work/wine/bin/wineserver" -k 2>/dev/null; rm -rf "$work"' EXIT
fail=0
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; fail=1; fi; }
if [ -n "${GV_TOOL:-}" ]; then cp "$GV_TOOL" "$work/gv-tool"; else GV_TOOL_OUT="$work/gv-tool" engine/build_tool.sh mac >/dev/null 2>&1 || { echo "FAIL gv-tool builds"; exit 1; }; fi
run() { printf 'GVT1\n%s\npath=%s\n\n' "${2:-ownmem}" "$1" | "$work/gv-tool"; }

cp -Rc "$wine" "$work/wine" 2>/dev/null || cp -R "$wine" "$work/wine"
x86_64-w64-mingw32-gcc -O1 -o "$work/ownmem64.exe" tests/app/ownmem_client.c -lpsapi || fail=1
i686-w64-mingw32-gcc -O1 -o "$work/ownmem32.exe" tests/app/ownmem_client.c -lpsapi || fail=1
# the prefix is cloned as well: a new one is 300 MB
[ -d "${GVR_WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}" ] && cp -Rc "${GVR_WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}" "$work/prefix" 2>/dev/null
export WINEPREFIX="$work/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml="
[ -f "$work/prefix/system.reg" ] || "$work/wine/bin/wineboot" -i >/dev/null 2>&1
for bits in 64 32; do
    "$work/wine/bin/wine" "$work/ownmem$bits.exe" >"$work/before$bits.txt" 2>/dev/null
    grep -q 'FAIL reads its own memory' "$work/before$bits.txt" && grep -q 'FAIL lists its modules' "$work/before$bits.txt" &&
        grep -q 'FAIL writes its own memory' "$work/before$bits.txt" && grep -q 'FAIL changes its own code' "$work/before$bits.txt" &&
        grep -q "ok   writes another program's memory" "$work/before$bits.txt"
    ok $? "$bits-bit: Wine as it is refuses it"
done
"$work/wine/bin/wineserver" -k; sleep 1
for arch in x86_64 i386; do
    dll="$work/wine/lib/wine/$arch-windows/kernelbase.dll"
    run "$dll" | grep -q '"patched":true'; ok $? "$arch: patched"
    run "$dll" ownwrite | grep -q '"patched":true'; ok $? "$arch: writing patched"
    run "$dll" ownwrite | grep -q 'already patched'; ok $? "$arch: writing, a second time leaves it"
    size=$(stat -f %z "$dll" 2>/dev/null || stat -c %s "$dll"); sum=$(cksum <"$dll")
    [ "$size" = "$(wc -c <"$wine/lib/wine/$arch-windows/kernelbase.dll" | tr -d ' ')" ]; ok $? "$arch: the same size"
    run "$dll" | grep -q 'already patched' && [ "$(cksum <"$dll")" = "$sum" ]; ok $? "$arch: a second time leaves it"
    [ ! -e "$dll.ghostvr-new" ]; ok $? "$arch: nothing left beside it"
done
for bits in 64 32; do
    "$work/wine/bin/wine" "$work/ownmem$bits.exe" >"$work/after$bits.txt" 2>/dev/null; code=$?
    sed "s/^/     /" "$work/after$bits.txt"
    [ $code = 0 ] && grep -q '^0 failed' "$work/after$bits.txt"; ok $? "$bits-bit: a program reads, writes and lists itself"
done
run "$work/ownmem64.exe" | grep -q '"patched":false,"code":3'; ok $? "another file is left alone"
printf 'MZ' >"$work/short.dll"; run "$work/short.dll" | grep -q '"code":2'; ok $? "a cut off file is left alone"
{ run "$work/none.dll" || true; } | grep -q '^fail'; ok $? "no file: an error"
n=0
IFS=: read -r -a kits <<<"${GVR_KERNELBASES:-}"
for kit in ${kits[@]+"${kits[@]}"}; do
    n=$((n + 1)); cp "$kit" "$work/kit$n.dll"
    run "$work/kit$n.dll" | grep -q '"patched":true' && run "$work/kit$n.dll" | grep -q 'already patched'; ok $? "kit file $n: patched"
    said=$(run "$work/kit$n.dll" ownwrite)   # pw020's 64-bit one is full to the last 14 bytes: it keeps the reads only
    case $said in *'"patched":true'*) run "$work/kit$n.dll" ownwrite | grep -q 'already patched'; ok $? "kit file $n: writing patched" ;;
    *'no room'*) ok 0 "kit file $n: no room for writing, left as it was" ;; *) ok 1 "kit file $n: $said" ;; esac
done
[ $fail = 0 ] && echo "tool ownmem: all passed" || echo "tool ownmem: FAILED"
exit $fail
