#!/bin/sh
# Cross-compiles the WiVRn remote server for the PS5 (A8): WiVRn's common and
# session pieces (patched tree, tools/wivrn_src.sh), our server and the PS5XR
# remote backend, into build/ps5/libgv_remote.a for wineopenxr.prx
# (pc/wineopenxr/build_unix.sh links it with the SDK's libc++ and the PS5
# OpenSSL libcrypto). Same SDK, clang 18 and target as wineopenxr.prx.
#   remote/build_ps5.sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
GV=$(cd "$HERE/.." && pwd)
REFS=${GHOSTVR_REFS:-$GV/../ghostvr/refs}
PCREFS=${GHOSTVR_PC_REFS:-$GV/../ghostvr/pc/refs}
W=$("$HERE/tools/wivrn_src.sh")
D=$REFS/wivrn-deps
MON=$D/monado-f037264d23e2472a444a157370647fcd601ed81b
EIGEN=$D/eigen-3.4.0
export PS5_PAYLOAD_SDK=${PS5_PAYLOAD_SDK:-$PCREFS/sdk/ps5-payload-sdk}
export LLVM_CONFIG=${LLVM_CONFIG:-/opt/homebrew/opt/llvm@18/bin/llvm-config}
export PS5_CLANG=${PS5_CLANG:-/opt/homebrew/opt/llvm@18/bin/clang}
SSL=${GV_PS5_OPENSSL:-$HOME/ps5sdk/opt/ps5-payload-sdk/target/user/homebrew}
CC="sh $PCREFS/boilerplate-3059751/tooling/prospero-clang18"
B=$HERE/build/ps5
RT=$GV/pc/ps5xr/runtime/src
mkdir -p "$B/obj"
# psvr2_remote.cpp's psvr2_* names become remote_psvr2_* (wineopenxr.prx's dispatch, GV_REMOTE=1)
python3 "$HERE/tools/gen_psvr2_dispatch.py" "$RT/psvr2.h" "$B/dispatch" >/dev/null

# no build paths in the binary (assert strings): the tree, the refs and the SDK show as relative
MAPS="-ffile-prefix-map=$GV/= -ffile-prefix-map=$REFS/=refs/ -ffile-prefix-map=$PCREFS/=pc/refs/ -ffile-prefix-map=$HOME/=~/"
CXXFLAGS="$MAPS -x c++ -std=c++23 -fexperimental-library -fexceptions -fcxx-exceptions -O2 -fPIC -ffunction-sections -fdata-sections -DGV_WIVRN_PS5=1 \
  -Wno-c++11-narrowing -include $HERE/compat/gv_wivrn_compat.h -I$HERE/compat/ps5-shim -I$HERE/compat -I$HERE/server -I$HERE/backend -I$RT \
  -I$HERE/compat/wivrn-shim -I$W/server -isystem $W/common -isystem $W/external -isystem $D/pfr-boost-1.89.0/include \
  -isystem $D/OpenXR-SDK-release-1.1.58/include -isystem $SSL/include -isystem $MON/src/xrt/include \
  -isystem $MON/src/xrt/auxiliary -isystem $EIGEN"

srcs="$W/common/wivrn_sockets.cpp $W/common/crypto.cpp $W/common/smp.cpp $W/common/secrets.cpp
$HERE/server/gv_keys.cpp $HERE/server/gv_connection.cpp $HERE/server/gv_mdns.cpp $HERE/server/gv_bitstream.cpp
$HERE/server/gv_log.cpp $HERE/server/gv_session.cpp $HERE/server/gv_video.cpp
$W/server/driver/clock_offset.cpp $W/server/driver/tracking_control.cpp $W/server/driver/pose_list.cpp
$W/server/driver/view_list.cpp $W/server/driver/xrt_cast.cpp $W/server/encoder/idr_handler.cpp
$MON/src/xrt/auxiliary/math/m_base.cpp $MON/src/xrt/auxiliary/math/m_space.cpp $MON/src/xrt/auxiliary/math/m_quatexpmap.cpp
$HERE/backend/psvr2_remote.cpp ${GV_PS5_ENCODER:-$HERE/backend/frame_encoder_helper.cpp}"
fail=0
# Rebuild on a header change (compat/, server/, backend/, WiVRn's common/) or a
# flag change, not only on the .cpp (11-13: the compat header's socket fix and
# the prefix maps both needed a clean build by hand).
NEWEST_H=$(ls -t "$W"/common/*.h "$HERE"/server/*.h "$HERE"/backend/*.h "$HERE"/compat/*.h "$HERE"/compat/wivrn-shim/*.h \
	"$HERE"/compat/wivrn-shim/*/*.h "$B/dispatch"/*.h 2>/dev/null | head -1)
if [ "$(cat "$B/obj/.flags" 2>/dev/null)" != "$CXXFLAGS" ]; then
	rm -f "$B"/obj/*.o
	printf '%s' "$CXXFLAGS" >"$B/obj/.flags"
fi
for s in $srcs; do
	o=$B/obj/$(basename "${s%.cpp}").o
	[ -f "$o" ] && [ "$o" -nt "$s" ] && [ "$o" -nt "$NEWEST_H" ] && continue
	extra=
	case $s in */psvr2_remote.cpp) extra="-include $B/dispatch/remote_rename.h" ;; esac
	# shellcheck disable=SC2086
	$CC $CXXFLAGS $extra -w -c "$s" -o "$o" 2>"$o.err" || { echo "PS5 CXX $(basename "$s"): FAILED"; head -${GV_ERR_LINES:-12} "$o.err"; fail=1; rm -f "$o"; }
done
# Avcap2 can't run in a title (A9 11-13): it runs in the capture helper payload (capture/build_ps5.sh);
# objects of the old in-title path must not end up in the archive
case "${GV_PS5_ENCODER:-helper}" in *avcap2*) ;; *) rm -f "$B/obj/gv_avcap.o" "$B/obj/frame_encoder_avcap2.o" ;; esac
# C: the libc pieces no SDK module exports to a title (and the Avcap2 wrapper for the old path)
cs=gv_libc_shims
case "${GV_PS5_ENCODER:-helper}" in *avcap2*) cs="gv_avcap gv_libc_shims" ;; esac
for c in $cs; do
	o=$B/obj/$c.o
	if [ ! -f "$o" ] || [ "$HERE/ps5/$c.c" -nt "$o" ] || [ "$HERE/ps5/gv_avcap.h" -nt "$o" ]; then
		$CC -std=gnu11 -O2 -fPIC -ffunction-sections -fdata-sections -c "$HERE/ps5/$c.c" -o "$o" 2>"$o.err" ||
			{ echo "PS5 CC $c.c: FAILED"; head -12 "$o.err"; fail=1; rm -f "$o"; }
	fi
done
# __emutls_get_address: the SDK's own emutls object, as prospero-win links it
[ -f "$B/obj/emutls.o" ] || (cd "$B/obj" && "$PS5_PAYLOAD_SDK/bin/llvm-ar" x "$PS5_PAYLOAD_SDK/target/lib/libc.a" emutls.o)
[ $fail = 0 ] || exit 1
rm -f "$B/libgv_remote.a"
"$PS5_PAYLOAD_SDK/bin/llvm-ar" rcs "$B/libgv_remote.a" "$B"/obj/*.o
echo "built $B/libgv_remote.a ($(ls "$B"/obj/*.o | wc -l | tr -d ' ') objects)"
