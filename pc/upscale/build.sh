#!/usr/bin/env bash
# Builds the upscaler DLL (Homebrew mingw-w64): build.sh <out dir>. The same source gives the same file wherever it is
# built (a named image base: ld would take one from the output's path), so upscale.txt changes only with the code.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
out=$1
mkdir -p "$out"
x86_64-w64-mingw32-gcc -O2 -s -shared -std=gnu2x -Wall -Wextra -Wno-unused-function -Wno-missing-field-initializers \
    -I"$here" -I"$here/../../core" -o "$out/amd_fidelityfx_upscaler_dx12.dll" "$here/gvr_upscale.c" \
    -static-libgcc -Wl,--enable-stdcall-fixup -Wl,--no-insert-timestamp -Wl,--image-base,0x2d1c00000 -luuid
