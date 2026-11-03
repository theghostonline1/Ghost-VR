#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# Builds version.dll (x86_64) with MinGW-w64: Homebrew mingw-w64 on the Mac.
set -e
cd "$(dirname "$0")"
mkdir -p out
x86_64-w64-mingw32-gcc -O2 -s -shared -Wall -Wextra -municode -static-libgcc \
    -o out/version.dll uevr_loader.c version.def -Wl,--enable-stdcall-fixup
n=$(x86_64-w64-mingw32-objdump -p out/version.dll | grep -cE '^\s+\[ *[0-9]+\] \+base\[ *[0-9]+\] +[0-9a-f]+ (GetFileVersion|Ver)')
[ "$n" = 17 ] || { echo "version.dll exports $n of 17 functions" >&2; exit 1; }
echo "built out/version.dll"
