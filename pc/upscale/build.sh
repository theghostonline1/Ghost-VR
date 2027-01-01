#!/usr/bin/env bash
# Builds the upscaler DLL, its QSSR back end, qssr/gvr_qssr.dll, and QSSR for DirectX 11 games, qssr/gvr_xess.dll (Homebrew
# mingw-w64): build.sh <out dir>. The same source
# gives the same file wherever it is built (a named image base: ld would take one from the output's path), so upscale.txt
# changes only with the code. VULKAN_DLL: another vulkan-1.dll for the back end (the tests).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
out=$1
mkdir -p "$out/qssr"
# one <source> <image base> <out> [more]
one() {
    local source=$1 base=$2 to=$3; shift 3
    x86_64-w64-mingw32-gcc -O2 -s -shared -std=gnu2x -Wall -Wextra -Wno-unused-function -Wno-missing-field-initializers \
        -I"$here" -I"$here/../../core" "$@" -o "$to" "$here/$source" \
        -static-libgcc -Wl,--enable-stdcall-fixup -Wl,--no-insert-timestamp -Wl,--image-base,"$base" -luuid
}
one gvr_upscale.c 0x2d1c00000 "$out/amd_fidelityfx_upscaler_dx12.dll"
vulkan=(-I"${RADV_INCLUDE:-$here/../refs/Vulkan-Headers/include}" ${VULKAN_DLL:+-DVULKAN_DLL="L\"$VULKAN_DLL\""})
one gvr_qssr.c 0x2d2c00000 "$out/qssr/gvr_qssr.dll" "${vulkan[@]}"
one gvr_xess.c 0x2d3c00000 "$out/qssr/gvr_xess.dll" "${vulkan[@]}"
