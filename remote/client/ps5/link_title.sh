#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
#
# Links and packages the Stream from PC title: PS5XR's native-title link
# (~/Developer/NuvioPS5/ps5xr/toolchain/link-title.sh, which is PS5_Vulkan's
# tools/radv-link.sh recipe) with this title's own import stubs (system
# modules the SDK has no stub for), so nothing is added to the shared kit.
#
#   link_title.sh <work dir> <title dir> <sce_sys dir> <stub dir> <object or archive>...
# <stub dir>: one <library>.c per module (soname <library>.prx).
set -euo pipefail
export LC_ALL=C
work=$1 app=$2 sce_sys=$3 stubsrc=$4
shift 4
objects=("$@")
kit=${PS5XR_KIT:?}
unset PS5_PAYLOAD_SDK
# shellcheck source=/dev/null
. "$kit/toolchain/env.sh"
vulkan=$PS5_VULKAN_DIR
sdk=$PS5_PAYLOAD_SDK
native="$vulkan/tooling/native"
# PS5_Vulkan's module converter and signer, the macOS build (theirs in build/host is Linux).
tool=${GV_NATIVE_TOOL:-$HOME/Developer/PS5VR-repo/app/tools/native-mac/ps5-native-tool}
[[ -x $tool ]] || { echo "link_title.sh: no $tool (ps5-native-tool for macOS; GV_NATIVE_TOOL)" >&2; exit 2; }
rm -rf "$work/link"
mkdir -p "$work/link/obj" "$work/link/stubs"

fakeclang="$work/link/clang-resource"
cat > "$fakeclang" <<EOF
#!/bin/sh
if [ "\$1" = "--print-resource-dir" ]; then echo "$kit/toolchain/builtins"; exit 0; fi
exec "$PS5_CLANG" "\$@"
EOF
chmod +x "$fakeclang"

"$PS5XR_CXX" -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$native/app_crt.cpp" -o "$work/link/obj/app_crt.o"
stub() {
    local library=$1 source=$2
    "$PS5XR_CC" -std=c11 -O2 -fPIC -c "$source" -o "$work/link/obj/${library}_stub.o"
    "$sdk/bin/prospero-lld" --shared -soname "${library}.prx" -o "$work/link/stubs/${library}.so" "$work/link/obj/${library}_stub.o"
}
stub libSceAgc "$vulkan/vendor/ps5/sdk/stubs/agc_canary_link_stub.c"
stub libSceAgcDriver "$vulkan/vendor/ps5/sdk/stubs/agc_driver_canary_link_stub.c"
for extra in "$stubsrc"/*.c; do
    [[ -e $extra ]] || continue
    stub "$(basename "$extra" .c)" "$extra"
done

# shellcheck source=/dev/null
PS5_CLANG="$fakeclang" source "$vulkan/tools/radv-link.sh"
PS5_CLANG="$fakeclang" radv_link_recipe "$vulkan" "$sdk" "$RADV_ARCHIVE" || exit 2
# The recipe binds getaddrinfo/freeaddrinfo to the SDK's ps5_getaddrinfo, a stub that always fails: the
# lobby couldn't resolve even server.uri's "192.168.1.20" (console 11-14). net_resolve_ps5.c has the real ones.
kept=()
for flag in "${radv_link_flags[@]}"; do
    case $flag in --defsym=getaddrinfo=* | --defsym=freeaddrinfo=*) ;; *) kept+=("$flag") ;; esac
done
radv_link_flags=("${kept[@]}")

"$sdk/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
    --version-script "$native/app-symbols.map" --version-script "$kit/toolchain/title-local.map" --exclude-libs=ALL --strip-debug \
    --gc-sections --error-limit=0 -e _start -o "$work/link/llvm-pie.elf" \
    "$work/link/obj/app_crt.o" --start-group "${objects[@]}" --end-group \
    "$work/link/stubs/"*.so \
    "${radv_link_inputs[@]}" \
    --as-needed "$sdk"/target/lib/*.so

# The title heap must run on the platform's own dlmalloc (src/dlmalloc/mspace.c), which
# maps every segment through ps5p_heap_map inside the heap's reserved range. When another
# archive in the link brings a dlmalloc (Boost.Container's alloc_lib does), lld can give
# heap.o's create_mspace/mspace_* to that one: its arenas come from plain mmap, outside
# the range, ps5_heap_owns() refuses their blocks and the first free reaches the
# console's libc, which aborts. ps5p_heap_map survives --gc-sections only when the
# platform's dlmalloc is the one linked.
if ! "$PS5XR_NM" "$work/link/llvm-pie.elf" | awk '$NF == "ps5p_heap_map" { found = 1 } END { exit !found }'; then
    echo "link_title.sh: the title heap is not on the platform's dlmalloc (another archive defines create_mspace/mspace_*; see 'lld -y create_mspace')" >&2
    exit 1
fi

# getaddrinfo must be the title's resolver (net_resolve_ps5.c), not the SDK's always-failing stub.
if "$PS5XR_NM" "$work/link/llvm-pie.elf" | awk '$NF == "ps5_getaddrinfo" { a = $1 } $NF == "getaddrinfo" { b = $1 } END { exit !(a != "" && a == b) }'; then
    echo "link_title.sh: getaddrinfo is the SDK's stub (ps5_getaddrinfo); net_resolve_ps5.c must define it" >&2
    exit 1
fi

# Imports no module exports are null at run time: refuse them here.
null_imports=$(comm -23 \
    <("$PS5XR_NM" -D --undefined-only "$work/link/llvm-pie.elf" | awk '$1 == "U" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
    <(for library in "$sdk"/target/lib/*.so "$work/link/stubs/"*.so; do
        case ${library##*/} in libkernel_sys.so | libScePosixForWebKit.so) continue ;; esac
        "$PS5XR_NM" -D --defined-only "$library" 2>/dev/null | awk '{ print $NF }'
    done | sort -u))
if [[ -n $null_imports ]]; then
    echo "link_title.sh: imports nothing exports (null at run time): ${null_imports//$'\n'/ }" >&2
    exit 1
fi

stubs=()
for s in "$work/link/stubs/"*.so; do stubs+=(--stub "$s"); done
"$tool" link --in "$work/link/llvm-pie.elf" --out "$work/eboot.elf" --stub-dir "$sdk/target/lib" "${stubs[@]}" \
    --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
mkdir -p "$app/sce_sys" "$app/sce_module"
"$tool" self --sign --in "$work/eboot.elf" --out "$app/eboot.bin" --magic 0x1D3D154F
"$tool" self --inspect --file "$app/eboot.bin" > /dev/null
cp "$sce_sys"/* "$app/sce_sys/"
(cd "$vulkan/runtime" && shasum -a 256 -c --status libc.prx.sha256)
cp "$vulkan/runtime/libc.prx" "$app/sce_module/libc.prx"
printf '==> %s: eboot.bin %s bytes\n' "$app" "$(stat -f %z "$app/eboot.bin")"
