#!/bin/sh
# Builds PS5XR (this checkout's pc/ps5xr/runtime) with the Quest 3 stand-in
# headset into an OpenXR runtime library the loader can load on the Mac, and
# writes its manifest. Use it for one process with
#   XR_RUNTIME_JSON=remote/build/mac/runtime/ps5xr_$HMD.json <app>
# (nothing system-wide changes).
# GV_RT_SANITIZE=address builds an instrumented copy into runtime-asan/ (run the
# app with DYLD_INSERT_LIBRARIES=<clang's libclang_rt.asan_osx_dynamic.dylib>).
# GV_RT_HMD=psvr2: the PS VR2 stand-in (hmd_psvr2.c) instead, ps5xr_psvr2.json, for
# the Stream from PC client.
set -eu
HMD=${GV_RT_HMD:-quest3}
HERE=$(cd "$(dirname "$0")" && pwd)
GV=$(cd "$HERE/../../.." && pwd)
RT=$GV/pc/ps5xr/runtime/src
VK=${VULKAN_PREFIX:-/opt/homebrew}
OUT=$GV/remote/build/mac/runtime
SAN=
if [ -n "${GV_RT_SANITIZE:-}" ]; then
	SAN="-fsanitize=$GV_RT_SANITIZE -fno-omit-frame-pointer"
	OUT=$OUT-asan
fi
mkdir -p "$OUT"

# shellcheck disable=SC2086
cc -dynamiclib -std=gnu11 -O1 -g $SAN -Wall -Wno-unused-parameter -Wno-missing-field-initializers \
	-DPS5XR_HOSTED=1 -I"$RT" -I"$GV/core" -I"$GV/pc/ps5xr/third_party/openxr/include" -I"$VK/include" \
	"$RT/xr_instance.c" "$RT/xr_session.c" "$RT/xr_input.c" "$RT/xr_vulkan.c" "$RT/xr_exports.c" "$RT/xr_set.c" "$RT/xr_menu.c" "$RT/xr_feel.c" "$RT/xr_comfort.c" "$RT/xr_buttons.c" "$RT/xr_perf.c" "$RT/xr_frames.c" "$RT/xr_made.c" "$RT/xr_log.c" "$RT/xr_tv.c" \
	"$GV"/core/*.c "$HERE/hmd_$HMD.c" "$HERE/loader_shim.c" \
	-L"$VK/lib" -lvulkan -Wl,-rpath,"$VK/lib" -install_name @rpath/libps5xr_$HMD.dylib \
	-o "$OUT/libps5xr_$HMD.dylib" 2>&1 | grep -v 'ld: warning' || true
[ -f "$OUT/libps5xr_$HMD.dylib" ]

cat >"$OUT/ps5xr_$HMD.json" <<EOF
{
	"file_format_version": "1.0.0",
	"runtime": {
		"name": "PS5XR ($HMD stand-in)",
		"library_path": "$OUT/libps5xr_$HMD.dylib"
	}
}
EOF
nm -gU "$OUT/libps5xr_$HMD.dylib" | grep -c " _xr" | sed 's/^/exported xr functions: /'
nm -gU "$OUT/libps5xr_$HMD.dylib" | grep -q _xrNegotiateLoaderRuntimeInterface && echo "loader entry: ok"
echo "runtime: $OUT/ps5xr_$HMD.json"
