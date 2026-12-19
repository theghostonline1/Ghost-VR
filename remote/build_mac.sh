#!/bin/sh
# Builds the PS5 WiVRn server pieces on the Mac against the pinned WiVRn
# source with our patches (tools/wivrn_src.sh: refs/WiVRn + patches/wivrn) and
# runs the tests.
#   remote/build_mac.sh            build + run all tests
#   remote/build_mac.sh build      build only
#   remote/build_mac.sh stock      the stand-in for a PC running the stock WiVRn server
#                                  (Stream from PC tests): xr_pattern on the client tree
#                                  (stock protocol, GV_WIVRN_STOCK: per-eye streams) in build/mac-stock
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
GV=$(cd "$HERE/.." && pwd)
REFS=${GHOSTVR_REFS:-$GV/../ghostvr/refs}
STOCK=0
if [ "${1:-}" = stock ]; then
	STOCK=1
	set -- build
fi
if [ $STOCK = 1 ]; then W=$(GV_WIVRN_PATCHES=client "$HERE/tools/wivrn_src.sh"); else W=$("$HERE/tools/wivrn_src.sh"); fi
D=$REFS/wivrn-deps
O=/opt/homebrew/opt/openssl@3
MON=$D/monado-f037264d23e2472a444a157370647fcd601ed81b # WiVRn v26.9's monado-rev
EIGEN=$D/eigen-3.4.0
B=$HERE/build/mac
[ $STOCK = 1 ] && B=$HERE/build/mac-stock
mkdir -p "$B/common" "$B/server" "$B/session" "$B/tests"

CXX=${CXX:-clang++}
# -Wno-c++11-narrowing: WiVRn fills msg_iovlen (int on BSD/macOS, size_t on Linux) from a size_t.
CXXFLAGS="-std=c++23 -O2 -g0 -Wno-c++11-narrowing -DGV_WIVRN_V4_SOCKETS=1 -include $HERE/compat/gv_wivrn_compat.h \
  -I$HERE/compat -I$HERE/server -isystem $W/common -isystem $W/external -isystem $D/pfr-boost-1.89.0/include \
  -isystem $D/OpenXR-SDK-release-1.1.58/include -isystem $O/include"
[ $STOCK = 1 ] && CXXFLAGS="$CXXFLAGS -DGV_WIVRN_STOCK=1"

# WiVRn's server session pieces, built unchanged: the shim directory (Monado's
# u_logging, WiVRn's wivrn_connection and wivrn_config) comes before server/.
SESSFLAGS="-I$HERE/compat/wivrn-shim -I$W/server -isystem $MON/src/xrt/include -isystem $MON/src/xrt/auxiliary -isystem $EIGEN"

# Our headers (server, tests, compat, shims): any change rebuilds everything that
# could include them (11-11: a stale server_mac.o kept gv_video.h's old layout).
NEWEST_H=$(ls -t "$W"/common/*.h "$HERE"/server/*.h "$HERE"/tests/*.h "$HERE"/backend/*.h "$HERE"/compat/*.h "$HERE"/compat/wivrn-shim/*.h \
	"$HERE"/compat/wivrn-shim/*/*.h 2>/dev/null | head -1)

compile() { # src obj [extra warnings off]
	if [ ! -f "$2" ] || [ "$1" -nt "$2" ] || [ "$NEWEST_H" -nt "$2" ]; then
		echo "  CXX $(basename "$1")"
		# shellcheck disable=SC2086
		$CXX $CXXFLAGS ${3:-} -c "$1" -o "$2"
	fi
}

for f in wivrn_sockets crypto smp secrets; do
	compile "$W/common/$f.cpp" "$B/common/$f.o" -w
done
for f in gv_keys gv_connection gv_mdns gv_bitstream; do
	compile "$HERE/server/$f.cpp" "$B/server/$f.o" "-Wall -Wextra -Wno-missing-field-initializers"
done
compile "$HERE/server/gv_log.cpp" "$B/session/gv_log.o" "$SESSFLAGS -Wall"
compile "$HERE/server/gv_session.cpp" "$B/session/gv_session.o" "$SESSFLAGS -Wall -Wextra -Wno-missing-field-initializers"
compile "$HERE/server/gv_video.cpp" "$B/session/gv_video.o" "$SESSFLAGS -Wall -Wextra -Wno-missing-field-initializers"
compile "$HERE/tests/enc_vt.cpp" "$B/tests/enc_vt.o" "-Wall"
for f in driver/clock_offset driver/tracking_control driver/pose_list driver/view_list driver/xrt_cast encoder/idr_handler; do
	compile "$W/server/$f.cpp" "$B/session/$(basename $f).o" "$SESSFLAGS -w"
done
for f in m_base m_space m_quatexpmap; do # Monado math (BSL-1.0), unchanged
	compile "$MON/src/xrt/auxiliary/math/$f.cpp" "$B/session/$f.o" "$SESSFLAGS -w"
done
if [ $STOCK = 0 ]; then
compile "$HERE/tests/test_connection.cpp" "$B/tests/test_connection.o" "-Wall -Wno-missing-field-initializers"
compile "$HERE/tests/mdns_announce.cpp" "$B/tests/mdns_announce.o" "-Wall"
compile "$HERE/tests/server_mac.cpp" "$B/tests/server_mac.o" "$SESSFLAGS -Wall -Wno-missing-field-initializers"
compile "$HERE/tests/test_bitstream.cpp" "$B/tests/test_bitstream.o" "-Wall"
compile "$HERE/tests/test_settings.cpp" "$B/tests/test_settings.o" "-I$HERE/backend -Wall -Wextra"

$CXX "$B/tests/test_connection.o" "$B/server/"*.o "$B/common/"*.o -L"$O/lib" -lcrypto -o "$B/tests/test_connection"
echo "built $B/tests/test_connection"
$CXX "$B/tests/mdns_announce.o" "$B/server/gv_mdns.o" "$B/common/"*.o -L"$O/lib" -lcrypto -o "$B/tests/mdns_announce"
echo "built $B/tests/mdns_announce"
$CXX "$B/tests/server_mac.o" "$B/tests/enc_vt.o" "$B/session/"*.o "$B/server/"*.o "$B/common/"*.o -L"$O/lib" -lcrypto \
	-framework VideoToolbox -framework CoreMedia -framework CoreVideo -framework CoreFoundation -o "$B/tests/server_mac"
echo "built $B/tests/server_mac"
$CXX "$B/tests/test_bitstream.o" "$B/server/gv_bitstream.o" -o "$B/tests/test_bitstream"
echo "built $B/tests/test_bitstream"
$CXX "$B/tests/test_settings.o" -o "$B/tests/test_settings"
echo "built $B/tests/test_settings"
fi

# A5: PS5XR with the WiVRn remote backend (remote/backend) and a game stand-in
# (tests/xr_pattern.c), PS5XR hosted as in a PC tile, on MoltenVK.
RT=$GV/pc/ps5xr/runtime/src
VK=${VULKAN_PREFIX:-/opt/homebrew}
mkdir -p "$B/remote"
CFLAGS_RT="-std=gnu11 -O1 -g -Wall -Wno-unused-parameter -Wno-missing-field-initializers -DPS5XR_HOSTED=1 \
  -I$RT -I$HERE/backend -I$GV/core -I$GV/pc/ps5xr/third_party/openxr/include -I$VK/include"
NEWEST_RT=$(ls -t "$RT"/*.h "$GV"/core/*.h | head -1)
for f in "$RT"/xr_instance.c "$RT"/xr_session.c "$RT"/xr_input.c "$RT"/xr_vulkan.c "$RT"/xr_exports.c "$RT"/xr_set.c "$RT"/xr_menu.c "$RT"/xr_feel.c "$RT"/xr_comfort.c "$RT"/xr_buttons.c "$RT"/xr_perf.c "$RT"/xr_frames.c "$RT"/xr_made.c "$RT"/xr_log.c "$RT"/xr_tv.c \
	"$GV"/core/*.c "$HERE/tests/mac_runtime/mac_stubs.c" "$HERE/tests/xr_pattern.c"; do
	o="$B/remote/$(basename "${f%.c}").o"
	if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ "$NEWEST_RT" -nt "$o" ]; then
		echo "  CC $(basename "$f")"
		# shellcheck disable=SC2086
		cc $CFLAGS_RT -c "$f" -o "$o"
	fi
done
for o in psvr2_remote frame_encoder_vt frame_encoder_capsim frame_encoder_helper gv_avcap_mac; do # PS5XR's headers are not in NEWEST_H
	[ "$NEWEST_RT" -nt "$B/remote/$o.o" ] && rm -f "$B/remote/$o.o"
done
compile "$HERE/backend/psvr2_remote.cpp" "$B/remote/psvr2_remote.o" "$SESSFLAGS -I$RT -I$HERE/backend -Wall -Wno-missing-field-initializers"
compile "$HERE/backend/frame_encoder_vt.cpp" "$B/remote/frame_encoder_vt.o" "$SESSFLAGS -I$HERE/backend -Wall"
compile "$HERE/backend/frame_encoder_capsim.cpp" "$B/remote/frame_encoder_capsim.o" "$SESSFLAGS -I$HERE/backend -Wall"
# the console's capture path (helper payload over Avcap2), with Avcap2 and Payload Manager simulated
compile "$HERE/backend/frame_encoder_helper.cpp" "$B/remote/frame_encoder_helper.o" "$SESSFLAGS -I$RT -I$HERE/backend -Wall"
compile "$HERE/tests/gv_avcap_mac.cpp" "$B/remote/gv_avcap_mac.o" "$SESSFLAGS -I$HERE/backend -Wall"
compile "$HERE/tests/fake_pm.cpp" "$B/remote/fake_pm.o" "-Wall"
o=$B/remote/gv_capture_server.o
if [ ! -f "$o" ] || [ "$HERE/capture/gv_capture_server.c" -nt "$o" ] || [ "$HERE/capture/gv_capture_proto.h" -nt "$o" ]; then
	echo "  CC gv_capture_server.c"
	cc -std=gnu11 -O1 -g -Wall -DGV_CAPTURE_SIM=1 -c "$HERE/capture/gv_capture_server.c" -o "$o"
fi
# the remote backend's weak hooks into PS5XR's own PS VR2 backend (none in this build: NULL, as in the Mac's dispatch-less
# prx): macOS's linker wants them named
$CXX "$B/remote/"*.o "$B/tests/enc_vt.o" "$B/session/"*.o "$B/server/"*.o "$B/common/"*.o -L"$O/lib" -lcrypto \
	-L"$VK/lib" -lvulkan -Wl,-rpath,"$VK/lib" -Wl,-U,_hmd_psvr2_libc_heap -Wl,-U,_hmd_psvr2_direct_memory \
	-framework VideoToolbox -framework CoreMedia -framework CoreVideo -framework CoreFoundation -o "$B/tests/xr_pattern" 2>&1 |
	grep -v "ld: warning" || true
[ -x "$B/tests/xr_pattern" ]
echo "built $B/tests/xr_pattern"
[ $STOCK = 1 ] && exit 0

# The console's wineopenxr.prx carries both backends behind psvr2_dispatch.c
# (tools/gen_psvr2_dispatch.py): the same here, with the Quest 3 stand-in in PS
# VR2's place. tests/run_a1_mac.sh pattern runs it with GV_PATTERN_BIN=xr_pattern_dispatch.
python3 "$HERE/tools/gen_psvr2_dispatch.py" "$RT/psvr2.h" "$B/dispatch" >/dev/null
D2=$B/remote-dispatch
mkdir -p "$D2"
# shellcheck disable=SC2086
cc $CFLAGS_RT -I"$B/dispatch" -c "$B/dispatch/psvr2_dispatch.c" -o "$D2/psvr2_dispatch.o"
# shellcheck disable=SC2086
cc $CFLAGS_RT -include "$B/dispatch/hmd_rename.h" -c "$HERE/tests/mac_runtime/hmd_quest3.c" -o "$D2/hmd_quest3.o"
# shellcheck disable=SC2086
$CXX $CXXFLAGS $SESSFLAGS -I"$RT" -I"$HERE/backend" -include "$B/dispatch/remote_rename.h" -w -c "$HERE/backend/psvr2_remote.cpp" -o "$D2/psvr2_remote.o"
$CXX $(ls "$B/remote/"*.o | grep -v "/psvr2_remote.o\|/mac_stubs.o") "$D2/"*.o "$B/tests/enc_vt.o" "$B/session/"*.o "$B/server/"*.o \
	"$B/common/"*.o -L"$O/lib" -lcrypto -L"$VK/lib" -lvulkan -Wl,-rpath,"$VK/lib" \
	-framework VideoToolbox -framework CoreMedia -framework CoreVideo -framework CoreFoundation -o "$B/tests/xr_pattern_dispatch" 2>&1 |
	grep -v "ld: warning" || true
[ -x "$B/tests/xr_pattern_dispatch" ]
echo "built $B/tests/xr_pattern_dispatch"

# A game that frees its OpenXR runtime while a headset is connected (Unity games, OpenComposite; Quest
# RC1 11-14): the dispatch runtime as its own image, x86_64-unix/wineopenxr.so (a dylib) under
# WINE_PS5_NTDLL_DIR, which the game stand-in loads and frees through prospero-win's pw_wine_dl rules
# (tests/pw_dl_sim.c: exact paths, references, the code taken away at zero). tests/run_a1_mac.sh
# pattern with GV_PATTERN_BIN=xr_pattern_unload GV_PATTERN_PROBE=unload (GV_SIM_NO_PIN=1: as RC1).
U=$B/remote-unload
mkdir -p "$U" "$B/tests/x86_64-unix"
# shellcheck disable=SC2086
cc $CFLAGS_RT -I"$HERE/backend" -c "$HERE/tests/mac_runtime/bridge_sim.c" -o "$U/bridge_sim.o"
# shellcheck disable=SC2086
cc $CFLAGS_RT -DGV_PATTERN_DYLIB=1 -c "$HERE/tests/xr_pattern.c" -o "$U/xr_pattern_dl.o"
cc -std=gnu11 -O1 -g -Wall -c "$HERE/tests/pw_dl_sim.c" -o "$U/pw_dl_sim.o"
$CXX -dynamiclib -install_name @rpath/wineopenxr.so $(ls "$B/remote/"*.o | grep -v "/psvr2_remote.o\|/mac_stubs.o\|/xr_pattern.o") \
	"$D2/"*.o "$U/bridge_sim.o" "$B/tests/enc_vt.o" "$B/session/"*.o "$B/server/"*.o "$B/common/"*.o -L"$O/lib" -lcrypto \
	-L"$VK/lib" -lvulkan -Wl,-rpath,"$VK/lib" -framework VideoToolbox -framework CoreMedia -framework CoreVideo \
	-framework CoreFoundation -o "$B/tests/x86_64-unix/wineopenxr.so" 2>&1 | grep -v "ld: warning" || true
cc "$U/xr_pattern_dl.o" "$U/pw_dl_sim.o" -L"$VK/lib" -lvulkan -Wl,-rpath,"$VK/lib" -Wl,-export_dynamic \
	-o "$B/tests/xr_pattern_unload" 2>&1 | grep -v "ld: warning" || true
[ -f "$B/tests/x86_64-unix/wineopenxr.so" ] && [ -x "$B/tests/xr_pattern_unload" ]
echo "built $B/tests/xr_pattern_unload + x86_64-unix/wineopenxr.so"

[ "${1:-}" = build ] && exit 0
"$B/tests/test_connection"
"$B/tests/test_settings"
