#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Ghost VR's Steam host (Playden's tools/steam-host, see win/host.c's head) from core/shc.c and win/host.c with clang
# and lld-link (no Windows SDK or C runtime: the kernel32 and advapi32 import libraries come from the .def files here):
#   engine/out/steam-host/steam.exe (64-bit). Reproducible: update STEAM_HOST_SHA256 in app/ghost-vr/src/data/steamonline.js
#   and kSteamHostSha256 in engine/playden/src/runtime/steam_host.h after a change.
# Needs LLVM 18 (Homebrew llvm@18).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
PATH="${LLVM18:-/opt/homebrew/opt/llvm@18/bin}:$PATH"
dist="${1:-$here/../out/steam-host}"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$dist"
llvm-dlltool -m i386:x86-64 -k -d "$here/kernel32.def" -l "$work/kernel32.lib"
llvm-dlltool -m i386:x86-64 -k -d "$here/advapi32.def" -l "$work/advapi32.lib"
flags="--target=x86_64-pc-windows-msvc -O2 -ffreestanding -fno-builtin -fno-stack-protector -mno-stack-arg-probe -Wall -Wextra -Werror"
objects=""
for source in "$here/core/shc.c" "$here/win/host.c"; do
  object="$work/$(basename "$source" .c).o"
  # shellcheck disable=SC2086
  clang $flags -I"$here/core" -c "$source" -o "$object"
  objects="$objects $object"
done
# shellcheck disable=SC2086
lld-link /nodefaultlib /entry:Entry /subsystem:windows /brepro /opt:ref /debug:none \
  /out:"$dist/steam.exe" $objects "$work/kernel32.lib" "$work/advapi32.lib"
shasum -a 256 "$dist/steam.exe" | cut -d' ' -f1
