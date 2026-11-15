#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
#
# Builds the Stream from PC title (WiVRn v26.9's client on the PS5, PS VR2 as a
# WiVRn headset for a PC running the stock WiVRn server):
#   1. WiVRn's client (tools/wivrn_src.sh client tree: stock protocol, patches
#      wivrn-client/*) for the PS5 with CMake (client/ps5/toolchain.cmake), the
#      dependency sources reused from the Mac client build (no download),
#   2. PS5XR (pc/ps5xr, the OpenXR runtime) linked into the title, RADV and all,
#   3. the title linked and packaged as PS5XR's native titles are
#      (~/Developer/NuvioPS5/ps5xr/toolchain/link-title.sh), plus its assets.
#
#   remote/client/build_ps5.sh             configure if needed, build, link
#   remote/client/build_ps5.sh reconfigure
# GV_SFPC_SRC=<tree>: build another WiVRn tree (the patch edit workspace).
# Output: remote/build/ps5-client/<TITLE_ID> (eboot.bin, sce_sys, sce_module, assets).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$HERE/.." && pwd)
GV=$(cd "$R/.." && pwd)
PS5XR_KIT=${PS5XR_KIT:-$GV/../ps5xr}
REFS=${GHOSTVR_REFS:-$GV/../ghostvr/refs}
TITLE_ID=${GV_SFPC_TITLE:-PPSA99492}
TITLE_NAME="Ghost VR Stream from PC"
# The SDK PS5XR's titles link with (PS5_Vulkan's fork: libps5platform, the libc++ RADV
# links): compile against the same one, whatever the shell has in PS5_PAYLOAD_SDK.
unset PS5_PAYLOAD_SDK
. "$PS5XR_KIT/toolchain/env.sh"
export GV_PS5_HB=${GV_PS5_HB:-$HOME/ps5sdk/opt/ps5-payload-sdk/target/user/homebrew}
B=$R/build/ps5-client
MACDEPS=$R/build/mac/_deps
SRC=${GV_SFPC_SRC:-$(GV_WIVRN_PATCHES=client "$R/tools/wivrn_src.sh")}
mkdir -p "$B/_deps" "$B/obj"
# Textures and shaders the release compresses: the official APK's (tools/apk-assets stand-ins).
export GV_WIVRN_APK_ASSETS=${GV_WIVRN_APK_ASSETS:-$REFS/wivrn-deps/apk-v26.9/assets}

# Dependency sources: the Mac client's, linked in (FetchContent fully disconnected).
for d in "$MACDEPS"/*-src "$MACDEPS"/@webxr*; do
	[ -e "$d" ] || { echo "no Mac client deps at $MACDEPS (run tests/build_client_mac.sh first)" >&2; exit 2; }
	[ -e "$B/_deps/$(basename "$d")" ] || ln -s "$d" "$B/_deps/$(basename "$d")"
done

# Vulkan-Hpp (RADV's include has only the C headers): Homebrew's Vulkan headers on their own,
# never the rest of /opt/homebrew/include. The client loads every Vulkan function at run time.
VKINC=$B/vkinc
if [ ! -f "$VKINC/vulkan/vulkan_raii.hpp" ]; then
	rm -rf "$VKINC"; mkdir -p "$VKINC" && cp -RL /opt/homebrew/include/vulkan /opt/homebrew/include/vk_video "$VKINC/"
fi
C=$B/cmake
if [ -f "$C/CMakeCache.txt" ] && ! grep -q "^CMAKE_HOME_DIRECTORY:INTERNAL=$SRC\$" "$C/CMakeCache.txt"; then
	rm -rf "$C"
fi
# Extra flags reach CMake through the toolchain (a CMAKE_CXX_FLAGS here would replace its own).
export GV_SFPC_CXXFLAGS="-include $R/compat/gv_wivrn_compat.h -isystem $R/compat/ps5-shim -Wno-c++11-narrowing -Wno-everything"
export GV_SFPC_CFLAGS="-Wno-everything"
if [ "${1:-}" = reconfigure ] || [ ! -f "$C/build.ninja" ]; then
	cmake -S "$SRC" -B "$C" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$HERE/ps5/toolchain.cmake" \
		-DGV_WIVRN_PS5=ON -DGV_WIVRN_SFPC=ON -DGV_REMOTE_DIR="$R" \
		-DWIVRN_BUILD_CLIENT=ON -DWIVRN_BUILD_SERVER=OFF -DWIVRN_BUILD_SERVER_LIBRARY=OFF -DWIVRN_BUILD_WIVRNCTL=OFF \
		-DWIVRN_BUILD_DASHBOARD=OFF -DWIVRN_USE_SYSTEM_BOOST=OFF -DWIVRN_USE_SYSTEM_OPENXR=OFF \
		-DWIVRN_USE_SYSTEM_LIBKTX=OFF -DBASISU_SUPPORT_SSE=OFF -DWIVRN_USE_PIPEWIRE=OFF -DGIT_TAG=v26.9 \
		-DRSVG_CONVERT="$R/tools/apk-assets/rsvg-convert" -DKTX="$R/tools/apk-assets/ktx" \
		-DFETCHCONTENT_BASE_DIR="$B/_deps" -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
		-DOPENSSL_ROOT_DIR="$GV_PS5_HB" -DOPENSSL_USE_STATIC_LIBS=ON \
		-DVulkan_INCLUDE_DIR="$VKINC" -DVulkan_LIBRARY="$RADV_ARCHIVE"
fi
ninja -C "$C" -j"${GV_JOBS:-3}" wivrn

[ "${GV_SFPC_NOLINK:-0}" = 1 ] && exit 0

# PS5XR, linked in (not hosted: RADV is the title's own driver).
RT=$GV/pc/ps5xr/runtime/src
O=$B/obj
mkdir -p "$O/ps5xr"
RTF="-std=gnu11 -O2 -g0 -fPIC -DNDEBUG -w -I$RT -I$GV/core -I$GV/pc/ps5xr/third_party/openxr/include -I$RADV_INCLUDE"
NEWEST_RT_H=$(ls -t "$RT"/*.h "$GV"/core/*.h | head -1)
for c in "$RT"/*.c "$GV"/core/*.c; do
	o=$O/ps5xr/$(basename "${c%.c}").o
	[ -f "$o" ] && [ "$o" -nt "$c" ] && [ "$o" -nt "$NEWEST_RT_H" ] && continue
	$PS5XR_CC $RTF -c "$c" -o "$o"
done
python3 "$HERE/ps5/gen_vk_exports.py" "$RADV_INCLUDE/vulkan/vulkan_core.h" "$O/vk_exports_ps5.c" >/dev/null
for c in "$HERE/ps5/vk_loader_ps5.c" "$O/vk_exports_ps5.c" "$HERE/ps5/libc_gaps_ps5.c" "$HERE/ps5/net_resolve_ps5.c" \
	"$HERE/ps5/title_ps5.c" "$PS5XR_KIT/port/platform.c"; do
	$PS5XR_CC -std=gnu11 -O2 -g0 -fPIC -w -I"$RADV_INCLUDE" -I"$PS5XR_KIT/port" -c "$c" -o "$O/$(basename "${c%.c}").o"
done

# WiVRn's archives (the client and every dependency CMake built), then the sysroot's.
# Not Boost.Container's: nothing in the title uses it, and its alloc_lib bundles a
# dlmalloc of its own (create_mspace, mspace_malloc, ... on plain mmap) that took the
# title heap's references away from the platform's. Its arenas then lay outside the
# heap's range, ps5_heap_owns() refused their blocks and the first delete went to the
# console's libc free, which aborts (every start on 11-14, from application.cpp's
# static interaction_profiles). link_title.sh now refuses such a link.
LIBS=$(find "$C" "$B/_deps" -name '*.a' ! -name 'libboost_container.a' | sort)
HBL=$GV_PS5_HB/lib
SYS="$HBL/libcurl.a $HBL/libpsl.a $HBL/libssl.a $HBL/libcrypto.a $HBL/libharfbuzz.a $HBL/libfreetype.a $HBL/libpng16.a \
$HBL/libbz2.a $HBL/libzstd.a $HBL/libiconv.a"

# The title: sce_sys (PS VR2 game identity), the link, then WiVRn's assets and the font.
APP=$B/$TITLE_ID
mkdir -p "$B/sce_sys"
python3 "$GV/pc/ps5xr/tools/make_title.py" "$B/sce_sys" "$TITLE_ID" "$TITLE_NAME" "STREAM|FROM PC" >/dev/null
# shellcheck disable=SC2086
PS5XR_KIT=$PS5XR_KIT bash "$HERE/ps5/link_title.sh" "$B/work" "$APP" "$B/sce_sys" "$HERE/ps5/stubs" \
	"$O"/ps5xr/*.o "$O/vk_loader_ps5.o" "$O/vk_exports_ps5.o" "$O/libc_gaps_ps5.o" "$O/net_resolve_ps5.o" "$O/title_ps5.o" "$O/platform.o" $LIBS $SYS
rm -rf "$APP/share"
mkdir -p "$APP/share/wivrn" "$APP/share/fonts"
cp -R "$C/client/share/wivrn/assets" "$APP/share/wivrn/"
[ -d "$C/client/share/locale" ] && cp -R "$C/client/share/locale" "$APP/share/"
cp "$HERE/ps5/fonts/Inter-Regular.ttf" "$HERE/ps5/fonts/OFL.txt" "$APP/share/fonts/"

# The hand-tracking helper payload (gv_sfpc_helper.c): a loader ELF the title sends to
# the ELF loader to raise its own credentials for the headset cameras. Built with the
# payload SDK's prospero-clang (Homebrew LLVM drives it, LLVM_CONFIG), carried in /app0.
HELPER=$B/gv-sfpc-helper.elf
if [ ! -f "$HELPER" ] || [ "$HERE/ps5/gv_sfpc_helper.c" -nt "$HELPER" ]; then
	PSDK=${GV_PAYLOAD_SDK:-$HOME/ps5sdk/opt/ps5-payload-sdk}
	LLVM_CONFIG=${LLVM_CONFIG:-/opt/homebrew/opt/llvm/bin/llvm-config} \
		"$PSDK/bin/prospero-clang" -O2 -o "$HELPER" "$HERE/ps5/gv_sfpc_helper.c" -lkernel_sys ||
		{ echo "helper build failed" >&2; exit 1; }
fi
cp "$HELPER" "$APP/gv-sfpc-helper.elf"
echo "title: $APP ($(du -sh "$APP" | cut -f1))"
