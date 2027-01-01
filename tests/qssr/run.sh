#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
#
# QSSR on the Mac: Sony's own library (libScePsmlMfsr2b.prx, from a game of the player's: never in this repository) through
# pc/upscale/qssr, and its pictures on a simulated GPU made from its shaders. Everything made of it goes into a folder that
# is emptied at the end, but for the compiled shaders: those stay in this user's cache (30 s less the next time).
#     QSSR_LIB=<the library> tests/qssr/run.sh [keep]
# 77: skipped, no library.
set -eu
cd "$(dirname "$0")/../.."
[ -z "${QSSR_LIB:-}" ] && [ -f tests/local.env ] && . tests/local.env
if [ ! -f "${QSSR_LIB:-/nonexistent}" ]; then echo "qssr: skipped (QSSR_LIB is no libScePsmlMfsr2b.prx)"; exit 77; fi
out=$(mktemp -d "${TMPDIR:-/tmp}/gvr-qssr.XXXXXX")
[ "${1:-}" = keep ] || trap 'rm -rf "$out"' EXIT
clang -arch x86_64 -std=gnu11 -O1 -g -Wall -Wextra -Werror -Icore -Ipc/upscale/qssr -Itests/qssr -o "$out/test_qssr" tests/qssr/test_qssr.c
"$out/test_qssr" "$QSSR_LIB"
tool=pc/refs/boilerplate-3059751/build/host/ps5-native-tool # and as many dumps have it, in a fake-signed file
if [ -x "$tool" ]; then
    "$tool" self --sign --in "$QSSR_LIB" --out "$out/signed.prx" >/dev/null && "$out/test_qssr" "$out/signed.prx" | tail -1 | sed 's/^qssr:/qssr signed:/'
    [ "${PIPESTATUS[0]}" = 0 ] || { echo "qssr: FAIL, the signed file"; exit 1; }
fi
mc=${LLVM_MC:-/opt/homebrew/opt/llvm@18/bin/llvm-mc}
if [ ! -x "$mc" ] || [ "$(uname -m)" != arm64 ]; then echo "qssr pictures: skipped (no llvm-mc at $mc, or not an Apple silicon Mac)"; exit 0; fi
# how: x as it is, a auto exposure, s sharpened, r with i near is 1, h 16 times as bright, w three quarters of a side's work,
# k no more than the game's size, f no room at the address it asks for, p a thing whose motion is wrong and marked so, o two pictures in one list of its own (xr_qssr.c's way); the last number is how many dB better than plain scaling the eighth picture
# must be
hows="x:5:1 a:5:1 s:5:1 ri:5:1 h:5:16 w:3:1 k:1.5:1 p:5:1 o:5:1 fo:5:1"
# c: what a real PS5 was given: its picture is known
{ for h in $hows; do echo "${h%%:*} 512 288 1024 576 8"; done; echo "c 1920 1080 1920 1080 2"; } |
    xargs -P 3 -L 1 bash -c 'mkdir "$1/$3" && "$1/test_qssr" "$2" "$1/$3" "${@:4}" "$3" >"$1/$3.log" || { cat "$1/$3.log"; exit 255; }' _ "$out" "$QSSR_LIB"
LLVM_MC=$mc python3 -I tests/qssr/gpu.py "$out/gpu" "$out"/{x,a,s,ri,h,w,k,p,o,fo,c}
cache=$HOME/Library/Caches/ghostvr-suite/qssr
mkdir -p "$cache"
shader() { # <a shader in C> <the cache>: compiled once
    local have
    have=$2/$(cat "$1" tests/qssr/gpu_run.h tests/qssr/gpu_main.h | md5 -q).o
    [ -f "$have" ] || { clang -O1 -w -Itests/qssr -c "$1" -o "$1.new" && mv "$1.new" "$have"; } || exit 255
    touch "$have" && cp "$have" "$1.o"
}
export -f shader
ls "$out"/gpu/*.c | xargs -P 6 -I{} bash -c 'shader "$1" "$2"' _ {} "$cache"
find "$cache" -name '*.o' -mtime +30 -delete
clang -o "$out/gpu/gpu" "$out"/gpu/*.o
clang -O3 -ffast-math -Wall -Wextra -Werror -Itests/qssr -o "$out/look" tests/qssr/look.c
for h in $hows; do
    IFS=: read -r k least bright <<<"$h"
    "$out/gpu/gpu" "$out/$k"
    "$out/look" "$out/$k" 512 288 1024 576 "$least" "$bright" | tail -1 | sed "s/^qssr:/qssr $k:/"
    [ "${PIPESTATUS[0]}" = 0 ] || { echo "qssr: FAIL, $k"; exit 1; }
done
clang -O2 -Wall -Wextra -Werror -o "$out/console" tests/qssr/console.c
"$out/gpu/gpu" "$out/c"
"$out/console" "$out/c" | tail -1
[ "${PIPESTATUS[0]}" = 0 ] || { echo "qssr: FAIL, not the console's picture"; exit 1; }
echo "qssr: ok, its pictures are right"
[ "${1:-}" != keep ] || echo "$out"
