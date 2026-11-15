#!/bin/sh
# Builds the real WiVRn v26.9 client for macOS (the Quest 3 stand-in) from the
# pinned refs/WiVRn plus our patches (tools/wivrn_src.sh, the same tree the
# server and the APK build from) into remote/build/mac/wivrn-client. Every WiVRn
# file gets remote/compat/gv_wivrn_compat.h force-included; the textures and
# shaders the release build compresses come from the official APK's assets
# (remote/tools/apk-assets stand-ins for rsvg-convert and ktx).
#   remote/tests/build_client_mac.sh           configure if needed, build
#   remote/tests/build_client_mac.sh reconfigure
# GV_WIVRN_PATCHES=client: the PS5 client's tree (Stream from PC, stock protocol) into
# remote/build/mac/wivrn-client-sfpc, the Mac stand-in for the PS5 title's client.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
GV=$(cd "$HERE/../.." && pwd)
REFS=${GHOSTVR_REFS:-$GV/../ghostvr/refs}
B=$GV/remote/build/mac
C=$B/wivrn-client
[ "${GV_WIVRN_PATCHES:-server}" = client ] && C=$B/wivrn-client-sfpc
export GV_WIVRN_APK_ASSETS=${GV_WIVRN_APK_ASSETS:-$REFS/wivrn-deps/apk-v26.9/assets}
[ -d "$GV_WIVRN_APK_ASSETS" ] || { echo "no APK assets at $GV_WIVRN_APK_ASSETS" >&2; exit 2; }
[ -d "$REFS/WiVRn/client" ] || { echo "no WiVRn source at $REFS/WiVRn" >&2; exit 2; }
tag=$(git -C "$REFS/WiVRn" describe --tags --exact-match 2>/dev/null || echo "?")
[ "$tag" = v26.9 ] || { echo "refs/WiVRn is at $tag, expected v26.9" >&2; exit 2; }
SRC=$("$GV/remote/tools/wivrn_src.sh")
EXTRA=
if [ "${GV_WIVRN_PATCHES:-server}" = client ]; then
	EXTRA="-DGV_WIVRN_SFPC=ON -DGV_REMOTE_DIR=$GV/remote"
fi
# A build directory configured from another source tree (before 11-11: refs/WiVRn) can't be reused.
if [ -f "$C/CMakeCache.txt" ] && ! grep -q "^CMAKE_HOME_DIRECTORY:INTERNAL=$SRC\$" "$C/CMakeCache.txt"; then
	echo "client: build dir was configured from another source, starting it again"
	rm -rf "$C"
fi

if [ "${1:-}" = reconfigure ] || [ ! -f "$C/build.ninja" ]; then
	avail=$(df -k "$GV" | awk 'NR==2 {print int($4 / 1048576)}')
	[ "$avail" -ge 3 ] || { echo "only ${avail} GB free; the deps need about 2 GB" >&2; exit 2; }
	cmake -S "$SRC" -B "$C" -G Ninja -DCMAKE_BUILD_TYPE=Release \
		-DWIVRN_BUILD_CLIENT=ON -DWIVRN_BUILD_SERVER=OFF -DWIVRN_BUILD_SERVER_LIBRARY=OFF -DWIVRN_BUILD_WIVRNCTL=OFF \
		-DWIVRN_BUILD_DASHBOARD=OFF -DWIVRN_USE_SYSTEM_BOOST=OFF -DWIVRN_USE_SYSTEM_OPENXR=OFF \
		-DWIVRN_USE_SYSTEM_LIBKTX=OFF -DWIVRN_USE_PIPEWIRE=OFF -DGIT_TAG=v26.9 \
		-DRSVG_CONVERT="$GV/remote/tools/apk-assets/rsvg-convert" -DKTX="$GV/remote/tools/apk-assets/ktx" \
		-DFETCHCONTENT_BASE_DIR="$B/_deps" -DOPENSSL_ROOT_DIR=/opt/homebrew/opt/openssl@3 \
		-DCMAKE_CXX_FLAGS="-include $GV/remote/compat/gv_wivrn_compat.h -isystem $GV/remote/compat/macos-include -Wno-c++11-narrowing" $EXTRA
fi
ninja -C "$C" -j"${GV_JOBS:-4}" wivrn
echo "client: $C/bin/wivrn"
