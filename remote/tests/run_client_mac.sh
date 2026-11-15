#!/bin/sh
# Runs the real WiVRn v26.9 client (Mac build, remote/build/mac/wivrn-client)
# as the Quest 3 stand-in, on PS5XR with the Quest 3 headset
# (remote/tests/mac_runtime). Its asset folder gets the official release's
# own files first (textures in the GLBs are compressed in the release build).
#   remote/tests/run_client_mac.sh [seconds]       (default 20; 0 = until killed)
# Env passed through: GV_Q3_HZ, GV_Q3_SCRIPT, GV_Q3_DUMP_DIR, GV_Q3_DUMP_EVERY, GV_CLIENT_QUEST1=1
# (the Quest 1 driver: no timeline semaphores, tests/vk_quest1_layer.c),
# WIVRN_AUTOCONNECT, WIVRN_LOGLEVEL. HOME is pointed at a scratch folder so
# the client's config (client.json, keys) never touches the user's own.
# GV_CLIENT_ALLOC=asan (default) runs the client on ASan's allocator: with the
# system allocator (macOS 27 xzone) the Mac build aborts in most starts once a
# client.json exists ("not an allocated block" freeing simdjson's
# open_containers in configuration's constructor). Not PS5XR (an ASan build of
# the runtime is clean through startup and the lobby) and not simdjson alone
# (same library and flags parse the file fine); some Mac-only code in the
# process corrupts the heap first. GV_CLIENT_ALLOC=system to reproduce.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
GV=$(cd "$HERE/../.." && pwd)
REFS=${GHOSTVR_REFS:-$GV/../ghostvr/refs}
C=$GV/remote/build/mac/wivrn-client
# GV_WIVRN_PATCHES=client: the Stream from PC client (tests/build_client_mac.sh)
[ "${GV_WIVRN_PATCHES:-server}" = client ] && C=$GV/remote/build/mac/wivrn-client-sfpc
APK_ASSETS=$REFS/wivrn-deps/apk-v26.9/assets
# the headset: the Quest 3 stand-in, or for the Stream from PC client (GV_WIVRN_PATCHES=client)
# the PS VR2 stand-in (GV_CLIENT_HMD=quest3 to run that client on the Quest 3 one)
HMD=${GV_CLIENT_HMD:-quest3}
[ "${GV_WIVRN_PATCHES:-server}" = client ] && HMD=${GV_CLIENT_HMD:-psvr2}
RT=$GV/remote/build/mac/runtime/ps5xr_$HMD.json
[ -x "$C/bin/wivrn" ] || { echo "client not built: $C/bin/wivrn" >&2; exit 2; }
[ -f "$RT" ] || GV_RT_HMD=$HMD "$HERE/mac_runtime/build.sh" >/dev/null
if [ "$HMD" = psvr2 ]; then
	# the tests name the Quest 3 stand-in's switches; the PS VR2 one takes the same
	[ -n "${GV_Q3_DUMP_DIR:-}" ] && export GV_PSVR2_DUMP_DIR=$GV_Q3_DUMP_DIR
	[ -n "${GV_Q3_DUMP_EVERY:-}" ] && export GV_PSVR2_DUMP_EVERY=$GV_Q3_DUMP_EVERY
	[ -n "${GV_Q3_SCRIPT:-}" ] && export GV_PSVR2_SCRIPT=$GV_Q3_SCRIPT
fi

ln -sfn client/share "$C/share"
cp -R "$APK_ASSETS/." "$C/client/share/wivrn/assets/"

SECS=${1:-20}
export XR_RUNTIME_JSON=$RT
export HOME=${GV_CLIENT_HOME:-$GV/remote/build/mac/client-home}
mkdir -p "$HOME"
# validation off; the null headset composes on this Mac's GPU through MoltenVK
export PW_PS5XR_WARP=${PW_PS5XR_WARP:-0}
export PW_PS5XR_OUTPUT_SCALE=${PW_PS5XR_OUTPUT_SCALE:-1.0}
export WIVRN_LOGLEVEL=${WIVRN_LOGLEVEL:-info}
# The client finds its assets from /proc/self/exe (Linux only); WiVRn's own overrides:
export WIVRN_ASSET_ROOT=$C/client/share/wivrn/assets
export WIVRN_LOCALE_ROOT=$C/client/share/wivrn/assets/locale
LOG=${GV_CLIENT_LOG:-$GV/remote/build/mac/client.log}
if [ "${GV_CLIENT_ALLOC:-asan}" = asan ]; then
	# exported here, not inherited: SIP-protected launchers strip DYLD_* on the way in
	export DYLD_INSERT_LIBRARIES="$(clang -print-file-name=libclang_rt.asan_osx_dynamic.dylib)"
	export ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=0:halt_on_error=0}
fi
if [ "${GV_CLIENT_QUEST1:-0}" = 1 ]; then
	# the Quest 1's driver: timeline semaphores refused (tests/vk_quest1_layer.c, adam's log 11-14)
	QL=$GV/remote/build/mac/quest1-layer
	mkdir -p "$QL"
	if [ ! -f "$QL/libVkLayer_gv_quest1.dylib" ] || [ "$HERE/vk_quest1_layer.c" -nt "$QL/libVkLayer_gv_quest1.dylib" ]; then
		cc -Wall -O1 -dynamiclib -I/opt/homebrew/include -o "$QL/libVkLayer_gv_quest1.dylib" "$HERE/vk_quest1_layer.c"
	fi
	cat >"$QL/VkLayer_gv_quest1.json" <<EOF
{"file_format_version": "1.2.0", "layer": {"name": "VK_LAYER_GV_quest1", "type": "GLOBAL",
 "library_path": "./libVkLayer_gv_quest1.dylib", "api_version": "1.3.0", "implementation_version": "1",
 "description": "Quest 1 driver stand-in: no timeline semaphores",
 "functions": {"vkNegotiateLoaderLayerInterfaceVersion": "q1_NegotiateLoaderLayerInterfaceVersion"}}}
EOF
	export VK_ADD_LAYER_PATH=$QL${VK_ADD_LAYER_PATH:+:$VK_ADD_LAYER_PATH}
	export VK_INSTANCE_LAYERS=VK_LAYER_GV_quest1${VK_INSTANCE_LAYERS:+:$VK_INSTANCE_LAYERS}
	echo "client: Quest 1 driver stand-in (no timeline semaphores)"
fi
echo "client: log $LOG"
if [ "$SECS" = 0 ]; then
	exec "$C/bin/wivrn" >"$LOG" 2>&1
fi
"$C/bin/wivrn" >"$LOG" 2>&1 &
pid=$!
i=0
while kill -0 $pid 2>/dev/null && [ $i -lt "$SECS" ]; do sleep 1; i=$((i + 1)); done
if kill -0 $pid 2>/dev/null; then kill $pid; wait $pid 2>/dev/null || true; echo "client: stopped after ${SECS}s"; else
	wait $pid; echo "client: exited with $?"; fi
