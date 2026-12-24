#!/usr/bin/env bash
# Builds gvr_window.dll, our REFramework plugin (gvr_window.c), with Homebrew mingw-w64: build.sh <out dir>. A named image
# base and no time stamp, so the same source gives the same file wherever it is built.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
out=$1
mkdir -p "$out"
x86_64-w64-mingw32-gcc -O2 -s -shared -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -Wno-missing-field-initializers \
    -I"$here/../../core" -o "$out/gvr_window.dll" "$here/gvr_window.c" \
    -static-libgcc -Wl,--no-insert-timestamp -Wl,--image-base,0x2d2400000 -ldxgi -ldxguid -luuid
