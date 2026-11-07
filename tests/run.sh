#!/usr/bin/env bash
# Host tests for core/: builds each tests/test_*.c with every core/*.c and runs it.
# no pipefail: each test is "test | tail -1; [ PIPESTATUS ] || fail=1", and with pipefail set -e ended
# the whole run at the first failing test, hiding every test after it (11-07)
set -eu
cd "$(dirname "$0")/.."
out=${TMPDIR:-/tmp}/ghostvr-tests
mkdir -p "$out"
fail=0
for t in tests/test_*.c; do
    bin=$out/$(basename "$t" .c)
    cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$bin" "$t" core/*.c
    "$bin" || fail=1
done
# The PS4 track's shader translator on a real Hmd2 shader (GVR_HMD2_LIB: a decrypted
# libSceHmd2.sprx kept outside the repo; skipped without it).
cc -std=c11 -O1 -w -Ips4/payload -o "$out/hmd2_shader" tests/hmd2_shader.c ps4/payload/rdna2gcn.c
# tests/local.env (not in git) may set GVR_HMD2_LIB and GVR_FW_DUMPS for this machine.
[ -f tests/local.env ] && . tests/local.env
GVR_HMD2_LIB=${GVR_HMD2_LIB:-}
[ -f "$GVR_HMD2_LIB" ] && export GVR_HMD2_LIB || unset GVR_HMD2_LIB
"$out/hmd2_shader" || fail=1
# TGOVR's WideNear frames (Bravo Team's, from a tester's log) through hmd.c's widenear, vr2.c's eye
# window and compose.c: the functions come straight from the sources. x86_64 (compose.c's mfence),
# under Rosetta on an Apple Mac.
a=ps4/agent
{ awk '/^static void set_layer\(/,/^}/' $a/hmd.c; awk '/^struct hmd_widenear_param \{/,/^};/' $a/hmd.c
  awk '/^static s32 widenear\(/,/^}/' $a/hmd.c; awk '/^static float clampf/' $a/vr2.c
  awk '/^void vr_eye_window\(/,/^}/' $a/vr2.c; } > "$out/widenear_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_widenear" \
    tests/ps4/test_widenear.c && "$out/test_widenear" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's flips on the game's main port (system.c): Squadrons' blank flip as it leaves the headset
{ sed -n '/^#define VBL_USER_ID/,/^#define EVFILT_VIDEO_OUT_/p' $a/system.c
  awk '/^s32 h_sceKernelWaitEqueue\(/,/^}/' $a/system.c; awk '/^s32 h_sceVideoOutGetFlipStatus\(/,/^}/' $a/system.c
  awk '/^#define BUS_MAIN/,/^} g_social/' $a/system.c; awk '/^s32 h_sceVideoOutSubmitFlip\(/,/^}/' $a/system.c; } > "$out/flip_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fno-omit-frame-pointer -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_flip" \
    tests/ps4/test_flip.c && "$out/test_flip" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's compositor (ps4/gpu/compose.c, the GPU code) and warp through Hmd2's tables, simulated:
# geometry always; picture quality with GVR_COMPOSE_REFS=<3840x2160 ppm>[:...] (research/06 5a)
cc -std=gnu11 -O2 -Wall -Wno-unused-function -I$a -o "$out/test_compose" tests/ps4/test_compose.c -lm &&
    "$out/test_compose" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's list of waits going on (waitprof.c) with real threads
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -Icore -o "$out/test_waitprof" \
    tests/ps4/test_waitprof.c $a/waitprof.c && "$out/test_waitprof" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# PS5XR's compositor on this Mac's GPU (MoltenVK) with a null headset (tests/pc); skipped without
# Homebrew's vulkan-loader and molten-vk. GVR_VALIDATION=1 adds the Khronos validation layer
# (vulkan-validationlayers; set VK_LAYER_PATH to its explicit_layer.d).
vk=${VULKAN_PREFIX:-/opt/homebrew}
if [ -f "$vk/lib/libvulkan.dylib" ] || [ -f "$vk/lib/libvulkan.so" ]; then
    rt=pc/ps5xr/runtime/src
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Werror \
        -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/pc_layers" \
        tests/pc/test_layers.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_log.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    ASAN_OPTIONS=detect_leaks=0 "$out/pc_layers" 2>"$out/pc_layers.log" || { tail -20 "$out/pc_layers.log"; fail=1; }
else
    echo "pc_layers: skipped (no Vulkan loader under $vk)"
fi
# The app: catalog rules, VR method detection over tests/app/samples, the entry and tile data, the
# R.E.A.L. VR, UEVR and community-mod install steps, and the shell title's real start-up code against entry.ini files (needs
# pc/prospero-win-v020).
python3 tests/app/test_catalog.py || fail=1
node --no-warnings tests/app/test_detect.mjs || fail=1
node --no-warnings tests/app/test_tiles.mjs || fail=1
node --no-warnings tests/app/test_entry.mjs || fail=1
node --no-warnings tests/app/test_reports.mjs || fail=1
node --no-warnings tests/app/test_tgovr.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_jobs.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_console.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_fixes.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_update.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
python3 -I tests/app/test_compat_server.py | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_realvr.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_uevr.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_mods.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/app/test_tool_copy.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/app/test_tool_api.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/app/test_tool_crashes.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/app/test_tool_titles.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
[ -d pc/prospero-win-v020 ] && { tests/app/test_shell_entry.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1; }
# M7: the firmware tables against the decrypted libraries on this Mac (GVR_FW_DUMPS), and gv-tool's NIDs.
python3 -I tests/fw/test_firmware.py | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Playden's Steam tests on the port (engine/playden). GV_STEAM_LIVE=1 also talks to the real Steam.
tests/steam/run.sh | tail -6; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
exit $fail
