#!/usr/bin/env bash
# Host tests for core/: builds each tests/test_*.c with every core/*.c and runs it.
# no pipefail: each test is "test | tail -1; [ PIPESTATUS ] || fail=1", and with pipefail set -e ended
# the whole run at the first failing test, hiding every test after it (11-07)
set -eu
cd "$(dirname "$0")/.."
out=${TMPDIR:-/tmp}/ghostvr-tests
mkdir -p "$out"
. tests/compiler.sh
# For tests that keep a game's time: started from a launchd job of ProcessType Background (tools/gvrauto) the Mac stretches
# every short sleep, 4 ms to 170 (12-28), and they fail or crawl. taskpolicy -a gives them an app's timers.
timed() { if [ "$(uname)" = Darwin ] && taskpolicy -a true 2>/dev/null; then taskpolicy -a "$@"; else "$@"; fi; }
fail=0
for t in tests/test_*.c; do
    bin=$out/$(basename "$t" .c)
    cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$bin" "$t" core/*.c
    "$bin" || fail=1
done
# A game's own VR settings (vr.ini: core/vrset.h, vrset_file.h) as both tracks read them, and the bad-launch guard
# with real files in an empty folder
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_vrset" tests/core/test_vrset.c -lm &&
    "$out/test_vrset" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
rm -rf "$out/vrset_dir" && mkdir -p "$out/vrset_dir"
# a game that draws one eye at a time, told by when its pictures come
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_eye_turns" tests/core/test_eye_turns.c -lm &&
    "$out/test_eye_turns" || fail=1
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_vrset_file" tests/core/test_vrset_file.c -lm &&
    "$out/test_vrset_file" "$out/vrset_dir" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the settings menu in the headset (core/vrmenu.h, both tracks): the shortcut, every line, keep, undo, its place in the room
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_vrmenu" tests/core/test_vrmenu.c -lm &&
    "$out/test_vrmenu" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the game's window in the headset (core/winview.h, REFramework's menu, w27): the part shown, its pixels, the hand as the mouse
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_winview" tests/core/test_winview.c -lm &&
    "$out/test_winview" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The player's button map, stay-on buttons, swapped hands, dead zone and crouching (core/buttons.h)
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_buttons" tests/core/test_buttons.c -lm &&
    "$out/test_buttons" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# what Sony's tracker says about a Sense controller: never seen is no hand on the floor, lost ones are logged (sense_seen.h)
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_sense_seen" tests/core/test_sense_seen.c -lm &&
    "$out/test_sense_seen" || fail=1
# the calibration's state in Blood & Truth, found by the instructions that read it (calib_watch.h); BT_EBOOT=<a real one> too
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_calib_watch" tests/core/test_calib_watch.c &&
    "$out/test_calib_watch" || fail=1
mkdir -p "$out/calib" && cp ps4/agent/calib.c "$out/calib/agent_calib.c" &&
touch "$out/calib/vr2.h" "$out/calib/hooks_decl.h" &&
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out/calib" -Icore -o "$out/test_calib" tests/ps4/test_calib.c &&
    "$out/test_calib" && "$out/test_calib" other && "$out/test_calib" front || fail=1
# who gets the headset's cameras, the controllers or bare hands (sense_use.h; PlayStation VR WORLDS on 11.40, 676)
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_sense_use" tests/core/test_sense_use.c &&
    "$out/test_sense_use" || fail=1
# the Sense pair as the gamepad of a game that only knows one (Devil May Cry 5 in REFramework, 571 589 628 643)
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_sense_pad" tests/core/test_sense_pad.c &&
    "$out/test_sense_pad" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Turning, looking further, blinders and the comfort presets (core/comfort.h), on a simulated clock
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_comfort" tests/core/test_comfort.c -lm &&
    "$out/test_comfort" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The performance view's numbers and its picture (core/perf.h, both tracks), on a simulated clock
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_perf" tests/core/test_perf.c -lm &&
    "$out/test_perf" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Headset rumble, adaptive triggers and the watchdog from the game's own rumble (core/haptics.h), on a simulated clock
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_haptics" tests/core/test_haptics.c &&
    "$out/test_haptics" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# what follows the eyes (core/gaze.h): smoothing, saccades, blinks, the tracker lost, the cone around them
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_gaze" tests/core/test_gaze.c -lm &&
    "$out/test_gaze" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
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
    tests/ps4/test_widenear.c $a/made.c && "$out/test_widenear" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's multilayer frames (Robinson: The Journey's, 754/755): hmd.c's multilayer, vr2.c's eye window, compose.c and
# gpu/compose.c's shader on the CPU. A type 1 layer's inner pictures are drawn: no dark circle in the middle.
{ awk '/^static void set_layer\(/,/^}/' $a/hmd.c
  awk '/^struct hmd_ml_layer \{/{p=1} /^static s32 multilayer\(/{p=2} p==1{print} p==2{print; if ($0 ~ /^}/) exit}' $a/hmd.c
  awk '/^static float clampf/' $a/vr2.c; awk '/^void vr_eye_window\(/,/^}/' $a/vr2.c; } > "$out/multilayer_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_multilayer" \
    tests/ps4/test_multilayer.c ps4/gpu/compose.c $a/made.c && "$out/test_multilayer" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The field of view PS4 games are told (hmd.c vr_title_fov): PS VR's, PS VR2's for Astro Bot's extras once their
# view changes are in at the entry point (758), and with PROFILE_PSVR2_FOV.
{ awk '/^static const struct hmd_fov k_psvr2_fov/' $a/hmd.c; awk '/^int vr_title_fov_psvr2\(/' $a/hmd.c
  awk '/^const struct hmd_fov \*vr_title_fov\(/' $a/hmd.c; } > "$out/title_fov_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_title_fov" \
    tests/ps4/test_title_fov.c && "$out/test_title_fov" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's flips on the game's main port (system.c): Squadrons' blank flip as it leaves the headset
{ sed -n '/^#define VBL_USER_ID/,/^#define EVFILT_VIDEO_OUT_/p' $a/system.c
  awk '/^s32 h_sceKernelWaitEqueue\(/,/^}/' $a/system.c; awk '/^s32 h_sceVideoOutGetFlipStatus\(/,/^}/' $a/system.c
  awk '/^#define BUS_MAIN/,/^} g_social/' $a/system.c; awk '/^s32 h_sceVideoOutSubmitFlip\(/,/^}/' $a/system.c; } > "$out/flip_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fno-omit-frame-pointer -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_flip" \
    tests/ps4/test_flip.c && "$out/test_flip" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's ResetVrPosition: re-seats close together owe the game one event (Rick and Morty #128)
sed -n '/^static volatile u32 g_reset_owed/,/^\/\* ---- the controller ---- \*\//p' $a/vr.c | sed '$d' > "$out/reset_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_reset_event" \
    tests/ps4/test_reset_event.c && "$out/test_reset_event" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Where the game had the head when it set its origin: the console's own events, the head after a reset or a load,
# render pose gaps in place (SUPERHOT VR 710 711)
{ awk '/^\/\* Where the game had the head and the hands/,/^\/\* each head read the game makes/' $a/vr.c | sed '$d'
  awk '/^static void head_watch\(/,/^}/' $a/vr.c; echo '#define HAVE_WATCH 1'; } > "$out/origin_watch_src.inc"
{ grep -m1 '^#define SYSTEM_EVENT_RESET_VR_POSITION' $a/system.c; awk '/^s32 h_sceSystemServiceReceiveEvent\(/,/^}/' $a/system.c; } > "$out/origin_event_src.inc"
sed -n '/^  static u64 last_handed;/,/^  last_handed = f->handed_us;/p' $a/hmd.c > "$out/origin_gap_src.inc"
{ awk '/^static struct \{$/{s=""; c=1} c{s=s $0 "\n"} /^\} g_pose_err;/{printf "%s", s; c=0} /^}/{c=0}' $a/vr2.c
  awk '/^static void pose_err_add\(/,/^}/' $a/vr2.c; echo '#define HAVE_POSE_GAP 1'; } > "$out/origin_pose_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_origin_watch" \
    tests/ps4/test_origin_watch.c && "$out/test_origin_watch" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The hand angle on a Move's pose (Beat Saber 338): vr.c's own quaternion code and constant
{ sed -n '/^static void qmul/,/^static void qconj/p' $a/vr.c | sed '$d'; sed -n '/^static void qnorm/,/^}/p' $a/vr.c
  sed -n '/^static void qrot/,/^}/p' $a/vr.c; grep -m1 'static const float up\[4\]' $a/vr.c; } > "$out/move_angle_src.inc"
# a Sense trigger as a Move's T: the analog value, the light-pull bit only without one (Iron Man 273/413)
awk '/^static u32 move_trigger\(/,/^}/' $a/move.c > "$out/move_trigger_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_move_trigger" tests/ps4/test_move_trigger.c && \
    "$out/test_move_trigger" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_move_angle" tests/ps4/test_move_angle.c -lm && \
    "$out/test_move_angle" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's sysmodule hooks: a module the game unloads and loads again gets the re-patch (Unity's setup dialog)
sed -n '/^static u8 g_mod_in/,/^\/\* A game PRX loaded later/p' $a/system.c | sed '$d' > "$out/sysmodule_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_sysmodule" \
    tests/ps4/test_sysmodule.c && "$out/test_sysmodule" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's Sense rumble (sense.c) against libScePad's 13.60 handle rule: the 0.9.17 code reproduces
# reports 235/244's 0x80920003, the VR setters rumble
awk '/^void sense_vibrate\(/,/^}/' $a/sense.c > "$out/sense_new.inc"
git show 2379bb1:ps4/agent/sense.c | awk '/^void sense_vibrate\(/,/^}/' > "$out/sense_old.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -Icore -o "$out/test_sense_rumble" \
    tests/ps4/test_sense_rumble.c && "$out/test_sense_rumble" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the compositor's upscale steps down when its passes crowd a game that misses frames (DRIVECLUB VR 191/275)
awk '/^static u32 compose_filter_next\(/,/^}/' $a/compose.c > "$out/compose_filter_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_compose_filter" tests/ps4/test_compose_filter.c && \
    "$out/test_compose_filter" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# flip events for the main and the social port on one queue: the stand-in stays the main port's (Touhou 327)
awk '/^s32 h_sceVideoOutAddFlipEvent\(/,/^}/' $a/system.c > "$out/flip_event_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_flip_event_port" tests/ps4/test_flip_event_port.c && \
    "$out/test_flip_event_port" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# VideoOut's addresses, from the payload's header to the agent: every firmware, and one that's only found on the console
awk '/^struct a_header \{/,/^};/' ps4/payload/main.c > "$out/vo_payload_header.inc"
awk '/^struct agent_header \{/,/^};/' $a/agent.h > "$out/vo_agent_header.inc"
awk '/^  hdr->firmware = g_fw->version;/,/hdr->vo_flags\[i\] = /' ps4/payload/main.c > "$out/vo_payload_fill.inc"
awk '/^void ps5compat_allow_vr_layout\(/,/^}/; /^static void enhance_port\(/,/^}/; /^static int register_buffers2\(/,/^}/' \
    $a/ps5compat.c > "$out/vo_agent_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -Icore -o "$out/test_vo_addresses" \
    tests/ps4/test_vo_addresses.c && "$out/test_vo_addresses" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# GetFlipStatus after the blank flip kept off the TV: none of the game's flips pending (Squadrons 163/209/210/274)
awk '/^s32 h_sceVideoOutGetFlipStatus\(/,/^}/' $a/system.c > "$out/flip_status_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_flip_status" tests/ps4/test_flip_status.c && \
    "$out/test_flip_status" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# a vblank event moved to the VR refresh before the late imports are in (EVEREST VR 266 jumped to 0)
{ awk '/^static int vbl_calls_ready\(/,/^}/' $a/system.c; awk '/^static void vbl_follow_vr\(/,/^}/' $a/system.c; } > "$out/vbl_follow_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_vbl_follow" tests/ps4/test_vbl_follow.c && \
    "$out/test_vbl_follow" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# leaving VR mode for an HDR TV mode is back to 2D (GT Sport 427 ran its 2D game at 2x on the VR refresh)
{ grep '^static int is_vr_refresh' $a/system.c; awk '/^s32 h_sceVideoOutConfigureOutputMode_\(/,/^}/' $a/system.c; } > "$out/output_mode_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_output_mode" tests/ps4/test_output_mode.c && \
    "$out/test_output_mode" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the reprojection's end event after its start, as Sony's (Blood & Truth 171/193/212/287 at 30 fps)
grep '^#define END_AFTER_START_US' $a/system.c > "$out/reproj_events_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_reproj_events" tests/ps4/test_reproj_events.c && \
    "$out/test_reproj_events" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# "Game frames" and "Less delay" for PS4 games: core/game_rate.h against simulated games; the agent's event thread and
# engine.c between a headset and games that wait on it; the engines' own switches in dumped games (kept outside git)
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-missing-field-initializers -fsanitize=address,undefined -Icore \
    -o "$out/test_game_rate" tests/core/test_game_rate.c -lm && "$out/test_game_rate" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
{ awk '/^#define VBL_N/,/^static u32 g_vbl_status_reads/' $a/system.c; sed -n '/^#define VBL_USER_ID/,/^#define FLIP_USER_ID/p' $a/system.c
  grep '^static volatile u32 g_mirror_flips_dropped' $a/system.c; echo 'static volatile u32 g_flips_raised;'
  awk '/^static void nap_until\(/,/^}/' $a/system.c; awk '/^static void vr_events\(/,/^}/' $a/system.c
  awk '/^static void \*vblank_thread\(void \*arg\) \{/,/^}/' $a/system.c; } > "$out/rate_clock_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_rate_clock" \
    tests/ps4/test_rate_clock.c && "$out/test_rate_clock" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
dumps=dumps/games; [ -d "$dumps" ] || dumps=../ghostvr/dumps/games
cc -arch x86_64 -std=gnu11 -O1 -g -Wall -Wno-unused-function -Icore -Itests/ps4 -o "$out/test_engine_rate" tests/ps4/test_engine_rate.c && \
    "$out/test_engine_rate" "$dumps" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the Graphics settings: the agent's graphics.c and engine.c on stand-in engines, then on the engines of dumped games, and
# the payload's part before a game runs
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -fno-sanitize=function -I$a -I"$out" -Icore -o "$out/test_graphics" \
    tests/ps4/test_graphics.c && "$out/test_graphics" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
cc -arch x86_64 -std=gnu11 -O1 -g -w -I$a -I"$out" -Icore -Itests/ps4 -o "$out/test_graphics_real" tests/ps4/test_graphics_real.c && \
    "$out/test_graphics_real" "$dumps" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
{ sed -n '/^\/\* what engine_patch found in this game/,/^} g_engine;/p' ps4/payload/main.c
  grep -E '^static (struct uc_call g_uc|int g_uc_n)' ps4/payload/main.c
  for f in engine_note unity_calls_find engine_find engine_patch; do awk "/^static void $f\\(/,/^}/" ps4/payload/main.c; done; } > "$out/graphics_start_src.inc"
mkdir -p "$out/graphics_dir"
cc -arch x86_64 -std=gnu11 -O1 -g -w -I"$out" -Icore -Itests/ps4 -o "$out/test_graphics_start" tests/ps4/test_graphics_start.c && \
    "$out/test_graphics_start" "$dumps" "$out/graphics_dir" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the PS VR setup dialog's status as a CommonDialog's (Hatsune Miku 309/319 waited for INITIALIZED)
sed -n '/^static volatile u32 g_setup_status/,/^\/\* -* VR service dialog/p' $a/hmd.c | sed '$d' > "$out/setup_dialog_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_setup_dialog" tests/ps4/test_setup_dialog.c && \
    "$out/test_setup_dialog" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the play-area answer as Sony's camera geometry (Hatsune Miku 447 rated "no data" with all zeros)
{ sed -n '/^#define PA_TAN_V/,/^#define PA_TAN_H/p' $a/vrtracker.c; awk '/^struct play_area \{/,/^};/' $a/vrtracker.c
  awk '/^static void play_area_at\(/,/^}/' $a/vrtracker.c; } > "$out/play_area_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_play_area" tests/ps4/test_play_area.c && \
    "$out/test_play_area" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# GetResolutionStatus in VR mode: PS VR's 1920x1080 at the VR rate, not the TV's 4K (Space Junkies 177)
awk '/^s32 h_sceVideoOutGetResolutionStatus\(/,/^}/' $a/system.c > "$out/resolution_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_resolution_status" tests/ps4/test_resolution_status.c && \
    "$out/test_resolution_status" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the payload's way in before the entry point, with a game that signs its crash handler in from its own malloc: that call
# never returns while the game is traced (Densha de GO 175 310 586, Wraith 522, Kill It With Fire 509). OLD = 1.4.1
git show fbd6f9b:ps4/payload/main.c > "$out/main_141.c"
for v in OLD NEW; do
    m=ps4/payload/main.c; [ $v = NEW ] || m=$out/main_141.c
    mkdir -p "$out/entry_$v"
    { sed -n '/^static const char \*const k_mem_nids/,/^static void move_off_mem_traps/p' $m | sed '$d'
      awk '/^static void move_off_mem_traps\(/,/^}/' $m; awk '/^static void say_wait_end\(/,/^}/' $m; echo '#define BUSY_START_MS 60000'
      awk '/^#define BIG_POOL/,/^}/' $m; awk '/^static int inject_at_entry\(/,/^}/' $m; } > "$out/entry_$v/entry_handler_src.inc"
    cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -D$v -I"$out/entry_$v" -o "$out/test_entry_handler_$v" tests/ps4/test_entry_handler.c && \
        "$out/test_entry_handler_$v" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# the payload's call into the stopped game: another thread's stop at the moment it returns (DRIVECLUB 12-28). OLD = 1.4.1
for v in OLD NEW; do
    m=ps4/payload/main.c; [ $v = NEW ] || m=$out/main_141.c
    mkdir -p "$out/call_$v"
    awk '/^static long call_in_game4\(/{on=0; buf=$0; while ((getline l) > 0) { buf=buf "\n" l; if (l ~ /\{$/) {on=1; break}; if (l ~ /;$/) break }; if (on) {print buf; while ((getline l) > 0) { print l; if (l ~ /^}/) break }}}' $m > "$out/call_$v/call_in_game_src.inc"
    cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -D$v -I"$out/call_$v" -o "$out/test_call_in_game_$v" tests/ps4/test_call_in_game.c && \
        "$out/test_call_in_game_$v" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# where the payload looks for a game: 0x400000 up to 13.60, another place at every start on 14.x (14.23, Blood & Truth 12-26).
# OLD = the main.c that run had
git show 8eb5c88:ps4/payload/main.c > "$out/main_8eb5c88.c"
for v in OLD NEW; do
    m=ps4/payload/main.c; [ $v = NEW ] || m=$out/main_8eb5c88.c
    mkdir -p "$out/address_$v"
    { grep '^#define EBOOT_BASE' $m; sed -n '/^struct import_slot {/,/^static uint64_t slot_of/p' $m | sed '$d'
      for f in 'uint64_t slot_of' 'int slots_bound' 'uint64_t eboot_entry' 'int game_code_at'; do awk "/^static $f\\(/,/^}/" $m; done; } \
        > "$out/address_$v/game_address_src.inc"
    cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -D$v -I"$out/address_$v" -o "$out/test_game_address_$v" tests/ps4/test_game_address.c
done
if "$out/test_game_address_OLD" "$out/address_OLD" >"$out/address_OLD.txt"; then echo "FAIL test_game_address: the old code passes"; fail=1; fi
"$out/test_game_address_NEW" "$out/address_NEW" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# AstroBotVR2 and TGOVR on one console: one of them leaves (report 635: both went into Astro Bot). OLD = 1.4.1
for v in OLD NEW; do
    m=ps4/payload/main.c; [ $v = NEW ] || m=$out/main_141.c
    mkdir -p "$out/two_$v"
    awk '/^#define CTL_PORT/,/^int sceKernelGetAppInfo/' $m | sed '$d; s/9087/19087/' > "$out/two_$v/ctl_src.inc"
    awk '/^#define ASTRO_MAGIC/,/^}/' $m > "$out/two_$v/other_agent_src.inc"
    cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -D$v -I"$out/two_$v" -o "$out/test_two_payloads_$v" tests/ps4/test_two_payloads.c && \
        "$out/test_two_payloads_$v" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# the payload's entry wait: how long a traced start takes, and that a big pool ends the tracing
awk '/^#define BIG_POOL/,/^}/' ps4/payload/main.c > "$out/entry_wait_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_entry_wait" tests/ps4/test_entry_wait.c && \
    "$out/test_entry_wait" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the payload's capped Unity render-scale stub executed (reports 401/145: 1.8 x 1.5 = 2.7 died in graphics memory)
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -Icore -o "$out/test_unity_cap" \
    tests/ps4/test_unity_cap.c && "$out/test_unity_cap" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# a Unity game that crashed right after its first VR frame with its scale raised keeps its own next time
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_unity_learn" \
    tests/ps4/test_unity_learn.c && "$out/test_unity_learn" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# what TGOVR knows of at the address a game's libc refuses to free (Shadow Legend VR 748), and the frames after every VR
# start before PS VR2 is up (No Heroes Allowed! VR 772: closed 9.4 s into its second start with nothing logged)
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_heap_where" \
    tests/ps4/test_heap_where.c && "$out/test_heap_where" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# which of Unity's VR functions a game's scripts have used, read from outside (DickWilde 2 490)
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -o "$out/test_unity_calls" \
    tests/ps4/test_unity_calls.c && "$out/test_unity_calls" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# One runtime, two headsets (PS VR2, Stream to headset): what the release build makes from psvr2.h compiles, and each of
# its functions is in both backends (the PS5 link only warns about a missing one)
mkdir -p "$out/dispatch"
python3 remote/tools/gen_psvr2_dispatch.py pc/ps5xr/runtime/src/psvr2.h "$out/dispatch" >"$out/dispatch.txt" &&
    cc -std=gnu11 -fsyntax-only -Wall -Werror -Ipc/ps5xr/runtime/src "$out/dispatch/psvr2_dispatch.c" || fail=1
for name in $(sed -n 's/^#define \(psvr2_[a-z0-9_]*\) .*/\1/p' "$out/dispatch/remote_rename.h"); do
    for backend in pc/ps5xr/runtime/src/psvr2.c remote/backend/psvr2_remote.cpp; do
        grep -qE "^[a-z].*\b$name\(" "$backend" || { echo "$backend has no $name"; fail=1; }
    done
done
echo "$(cat "$out/dispatch.txt"), in both backends"
# PS5XR's Sense trigger effect lookup (psvr2.c) against stand-in libScePads: 12.40 by milpugeda's offset
# (HLA-PSVR2 pull request 5), 13.60 by its own, other firmware by gv-tool's exports file; the code
# before took nothing on 12.40 without the exports file
pad_bind_src() {
    { sed -n '/^static int loaded_module(/,/^}/p; /^static uintptr_t module_base(/,/^}/p; /^static int anchor_matches(/,/^}/p; /^static int in_code(/,/^}/p' "$1"
      awk '/^static uintptr_t exports_file_offset\(/,/^}/' "$1"
      awk '/^\/\* libScePad.s trigger effect for the Sense controllers/{f=1} f{print} f&&/^}/&&b{exit} /^static int bind_trigger_effects/{b=1}' "$1"; }
}
pad_bind_src pc/ps5xr/runtime/src/psvr2.c > "$out/pad_bind_src.inc"
printf 'fw 1100\nlibScePad.sprx scePadVrControllerSetTriggerEffects 9a10\n' > "$out/pad_bind_exports.txt"
cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -I"$out" -o "$out/test_pad_bind" \
    tests/pc/test_pad_bind.c && PAD_BIND_EXPORTS="$out/pad_bind_exports.txt" "$out/test_pad_bind" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# PS5XR's rumble strength from Ghost VR's setting (psvr2.c rumble_scale, core/rumble.h; report 405)
awk '/^static float rumble_scale\(/,/^}/' pc/ps5xr/runtime/src/psvr2.c > "$out/rumble_scale_src.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -Icore -DRUMBLE_FILE="\"$out/rumble.txt\"" -o "$out/test_rumble_scale" \
    tests/pc/test_rumble_scale.c && "$out/test_rumble_scale" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The Sense trigger's value and click from the analog channel, not the pad's light-pull bit (Beat Saber 403)
sed -n '/^static float sense_trigger(/,/^}/p' pc/ps5xr/runtime/src/psvr2.c > "$out/sense_trigger.inc"
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_sense_trigger" \
    tests/pc/test_sense_trigger.c && "$out/test_sense_trigger" || fail=1
# the OpenXR runtime's name a game reads: SteamVR's (VR Kanojo 389/440), PS5XR's for Ghost VR's own layers
{ grep '^#define STEAMVR_RUNTIME_NAME\|^#define VALVE' pc/ps5xr/runtime/src/xr_instance.c
  awk '/^static const char \*(runtime|system)_name_for\(/,/^}/' pc/ps5xr/runtime/src/xr_instance.c; } > "$out/runtime_name_src.inc"
cc -std=gnu11 -O1 -g -Wall -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_runtime_name" tests/pc/test_runtime_name.c && \
    "$out/test_runtime_name" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# PS5XR's PS VR2 start-up (psvr2.c, built for the Mac) on a simulated console failing at each step: the
# player is told once, with the step and its code (ivmreg's idea, HLA-PSVR2 pull request 12)
rt=pc/ps5xr/runtime/src
sed -n '/^#define HMD2_FUNCS/,/sceVrTracker2Finalize/p' $rt/psvr2.c > "$out/psvr2_funcs.inc"
cc -std=gnu11 -O1 -g -w -fsanitize=address -DPS5XR_HOSTED=1 -I$rt -Icore -I"$out" -Ipc/ps5xr/third_party/openxr/include \
    -o "$out/test_psvr2_tell" tests/pc/test_psvr2_tell.c $rt/psvr2.c $rt/xr_log.c core/*.c 2>&1 | grep -v 'ld: warning' || true
"$out/test_psvr2_tell" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# A console run's stand-in headset in PS5XR (core/standin.h): worn as told, the eye tracker by the sensor, the run's head
cc -std=gnu11 -O1 -g -w -fsanitize=address -DPS5XR_HOSTED=1 -DSTANDIN_FILE="\"$out/standin_pc\"" -I$rt -Icore -I"$out" \
    -Ipc/ps5xr/third_party/openxr/include -include math.h -o "$out/test_psvr2_standin" tests/pc/test_psvr2_standin.c \
    $rt/psvr2.c $rt/xr_log.c core/*.c 2>&1 | grep -v 'ld: warning' || true
"$out/test_psvr2_standin" 2>/dev/null | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# ... and its head and hands on their way from place to place (pc/ps5xr/runtime/src/xr_glide.h)
cc -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I$rt -o "$out/test_glide" tests/pc/test_glide.c -lm 2>&1 | grep -v 'ld: warning' || true
"$out/test_glide" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the room games are told of, from the outline the player drew (pc/ps5xr/runtime/src/xr_room.h; The Thrill of the Fight)
cc -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I$rt -o "$out/test_room" tests/pc/test_room.c -lm 2>&1 | grep -v 'ld: warning' || true
"$out/test_room" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# PS5XR's hand tracking binding against every libSceVrHand build in GVR_FW_DUMPS (real bytes mapped as the
# loader would, tests/pc/hand_sim.c): a table matches, the exports are the build's own, the model import is
# taken over only when it points into VrTracker2, the work memory covers what Initialize checks (80 MB on 9.x)
cc -std=gnu11 -O1 -g -w -fsanitize=address -DPS5XR_HOSTED=1 -I$rt -Icore -I"$out" -Ipc/ps5xr/third_party/openxr/include \
    -o "$out/test_hand_builds" tests/pc/test_hand_builds.c tests/pc/hand_sim.c $rt/xr_log.c core/*.c 2>&1 | grep -v 'ld: warning' || true
hand_builds=()
IFS=: read -ra fw_dirs <<< "${GVR_FW_DUMPS:-}"
for d in "${fw_dirs[@]}"; do
    [ -d "$d" ] || continue
    while IFS= read -r f; do hand_builds+=("$f"); done < <(find "$d" -maxdepth 2 -name 'libSceVrHand*.sprx' -size +1000k)
done
"$out/test_hand_builds" ${hand_builds[@]+"${hand_builds[@]}"} | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's web request log (netlog.c): every call passed on unchanged, host + path + status said, no query string
sed -n '/^#define NET_N/,$p' $a/netlog.c > "$out/netlog_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -o "$out/test_netlog" \
    tests/ps4/test_netlog.c && "$out/test_netlog" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's Aim (aim.c) on a console whose special port has a racing wheel: the game gets the wheel's
# port while it is in, the Aim from the Sense controllers when the port is empty (0.9.20 hid wheels)
# (a game that doesn't import every pad call the Aim needs, Everybody's Golf VR: 604)
sed -n '/^#define PAD_PORT_SPECIAL/,$p' $a/aim.c > "$out/aim_src.inc"
sed -n '/^#define REAL_FN/,$p' $a/hooks_decl.h > "$out/real_calls.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I"$out" -Icore -o "$out/test_aim_special" \
    tests/ps4/test_aim_special.c && "$out/test_aim_special" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the Sense pair as two Moves and an Aim at once in a game that adds its controllers up (Borderlands 2 VR 668): 1.4.1's
# code gives every press twice, now the Aim is silent while the game tracks Moves and not the Aim
{ sed -n '/^#define MAX_DEVICES/,/^s32 h_sceVrTrackerQueryMemory/p' $a/vrtracker.c | sed '$d'; awk '/^s32 h_sceVrTrackerInit\(/,/^}/' $a/vrtracker.c
  awk '/^s32 h_sceVrTrackerRegisterDeviceInternal\(/,/^}/' $a/vrtracker.c; awk '/^s32 h_sceVrTrackerRegisterDevice\(/,/^}/' $a/vrtracker.c
  awk '/^s32 h_sceVrTrackerUnregisterDevice\(/,/^}/' $a/vrtracker.c; } > "$out/vrt_src.inc"
for v in OLD NEW; do
    mkdir -p "$out/aim_$v"
    for f in aim move; do if [ $v = OLD ]; then git show fbd6f9b:ps4/agent/$f.c; else cat $a/$f.c; fi > "$out/aim_$v/${f}_src.inc"; done
    cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -D$v -I"$out/aim_$v" -I$a -I"$out" -Icore -o "$out/test_aim_moves_$v" \
        tests/ps4/test_aim_moves.c && "$out/test_aim_moves_$v" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# TGOVR's direct memory hooks (vr2.c) on Skyrim VR's start (report 265): 0.9.17 answered a fixed slot from the
# extra segment (reproduced), now a slot stays in its range and the log names the holder
awk '/^#define RESERVE_SIZE/,/^\/\* A7, Tetris Effect/' $a/vr2.c | sed '$d' > "$out/dmem_new.inc"
git show 2379bb1:ps4/agent/vr2.c | awk '/^#define RESERVE_SIZE/,/^\/\* A7, Tetris Effect/' | sed '$d' > "$out/dmem_old.inc"
# 1.0.15's (7383377): RE7 484 (hands on) fails its last block, 485/460 take the PS VR2 hold (reproduced as PREV)
git show 7383377:ps4/agent/vr2.c | awk '/^#define RESERVE_SIZE/,/^\/\* A7, Tetris Effect/' | sed '$d' > "$out/dmem_prev.inc"
# 1.0.18's (adc83e1): RE7 526's last block fails beside the PS VR2 hold (reproduced as R1018)
git show adc83e1:ps4/agent/vr2.c | awk '/^#define RESERVE_SIZE/,/^\/\* A7, Tetris Effect/' | sed '$d' > "$out/dmem_1018.inc"
for m in OLD PREV R1018 NEW; do
  cc -arch x86_64 -std=gnu11 -O1 -g -w -D$m -fsanitize=address,undefined -I"$out" -o "$out/test_dmem_slot_$m" \
      tests/ps4/test_dmem_slot.c && "$out/test_dmem_slot_$m" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# Blood & Truth's own code (GVR_BT_110, GVR_BT_111: decrypted eboots) and Sony's libSceAgcDriver 10.40 (GVR_AGCDRIVER_1040)
# against TGOVR's hooks; skipped without the files. PREV = 1.2.0 (d2c79e8), both failures reproduced.
# Memory: AgcDriver's 2 MB landed in the game's next pages, the game wrote over its GPU packets (317/335/342/479/491/530)
bt_memory_src() {
  awk '/^#define RESERVE_SIZE/,/^\/\* A7, Tetris Effect/' "$1" | sed '$d'
  awk '/^int h_sceKernelAvailableDirectMemorySize\(/,/^}/' "$1"
  awk '/^static void \*dalloc_where\(/,/^}/; /^void \*vr2_dalloc_(type|own)\(.*}$/' "$1" # one function in 1.4.1:
  awk '/^void \*vr2_dalloc_type\(.*{$/{f=1} f{print} /^}/{f=0}' "$1"
  awk '/^int vr2_hand_memory\(/,/^}/' "$1"
}
# VR mode: 1.11 and 1.12 pick 90 Hz on a PS5 and need its capability bit (90/596 stayed a flat picture)
bt_vrmode_src() {
  grep '^#define VO_CAP_VR' "$1" || true # not in 1.2.0
  awk '/^s32 h_sceVideoOutGetDeviceCapabilityInfo_\(/,/^}/' "$1"
  grep '^static int is_vr_refresh' "$1"
  awk '/^s32 h_sceVideoOutConfigureOutputMode_\(/,/^}/' "$1"
}
# LATE = 1.4.1 (fbd6f9b): hand tracking that starts later than VR took its memory out of the game's range (VR WORLDS 663/665)
for m in PREV LATE NEW; do
  mkdir -p "$out/bt_$m"; v=$a/vr2.c s=$a/system.c rev=
  case $m in PREV) rev=d2c79e8;; LATE) rev=fbd6f9b;; esac
  if [ -n "$rev" ]; then
    v="$out/bt_$m/vr2.c" s="$out/bt_$m/system.c"
    git show $rev:ps4/agent/vr2.c > "$v"; git show $rev:ps4/agent/system.c > "$s"
  fi
  bt_memory_src "$v" > "$out/bt_$m/bt_memory.inc"
  awk '/^  if \(g_res.keep\) \{/,/^  \}/; /^  if \(g_res.hand_keep && !g_hand_wanted\) \{/,/^  \}/' "$v" > "$out/bt_$m/bt_start.inc"
  awk '/^  for \(int i = 0; i < NLIBS && ok/,/^  \}/' "$v" > "$out/bt_$m/bt_load.inc"
  bt_vrmode_src "$s" > "$out/bt_$m/vrmode_src.inc"
  for t in test_bt_memory test_bt_vrmode; do
    [ "$m $t" != "LATE test_bt_vrmode" ] || continue
    cc -arch x86_64 -std=gnu11 -O1 -g -w -D$m -I"$out/bt_$m" -Itests/ps4 -o "$out/bt_$m/$t" tests/ps4/$t.c && \
        "$out/bt_$m/$t" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
  done
done
# Blood & Truth's calibration screen (695 698 701 702): it goes on at the game's "Calibrate was pressed", fired only from a
# ResetVrPosition, which a PS4 sent when START was held on a Move. The real vr.c and move.c (OLD = 1.4.8's, fe22672: the
# hold sends nothing, reproduced), TGOVR's two system hooks and the game's own event poll and GameInterface (GVR_BT_110/111)
for m in OLD NEW; do
  d="$out/bt_reset_$m"; mkdir -p "$d"
  if [ $m = OLD ]; then git show fe22672:ps4/agent/vr.c > "$d/vr.c"; git show fe22672:ps4/agent/move.c > "$d/move.c"; else cp $a/vr.c $a/move.c "$d/"; fi
  { awk '/^s32 h_sceSystemServiceGetStatus\(/,/^}/' $a/system.c; awk '/^#define SYSTEM_EVENT_RESET_VR_POSITION/,/^}/' $a/system.c; } > "$d/bt_reset_src.inc"
  cc -arch x86_64 -std=gnu11 -O1 -g -w -D$m -I"$d" -I$a -Icore -Itests/ps4 -o "$d/test_bt_reset" tests/ps4/test_bt_reset.c && \
      "$d/test_bt_reset" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# Blood & Truth's "look at the square" screen (212 335 695 698 701 702): its HeadsetPositionInCameraCalibration says the
# head is in the square only from the headset's lights in the PS Camera's picture, which 1.4.8's sceVrTrackerGetResult
# never gave (OLD = fe22672's vrtracker.c: never in, reproduced). The real vrtracker.c and the game's own result copy and
# square check (GVR_BT_110/111)
for m in OLD NEW; do
  d="$out/bt_camera_$m"; mkdir -p "$d"
  if [ $m = OLD ]; then git show fe22672:ps4/agent/vrtracker.c > "$d/vrtracker.c"; else cp $a/vrtracker.c "$d/"; fi
  cc -arch x86_64 -std=gnu11 -O1 -g -w -D$m -I"$d" -I$a -Icore -Itests/ps4 -o "$d/test_bt_camera" tests/ps4/test_bt_camera.c && \
      "$d/test_bt_camera" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# How fast a Move turns, as a PS VR game reads it from its tracker (Blood & Truth's lock picks, 706 708 715 717): PS VR2's
# tracker reads zero for a Sense controller's turn and 1.4.10 passed that on (OLD = 7ddfa6b's vr.c and vrtracker.c: a
# wrist at 115 deg/s reached the game as 0, reproduced). The real vr.c, move.c, vrtracker.c and the game's own copy of
# the result into its Move record (GVR_BT_110/111)
for m in OLD NEW; do
  d="$out/move_turn_$m"; mkdir -p "$d"
  if [ $m = OLD ]; then git show 7ddfa6b:ps4/agent/vr.c > "$d/vr.c"; git show 7ddfa6b:ps4/agent/vrtracker.c > "$d/vrtracker.c"; else cp $a/vr.c $a/vrtracker.c "$d/"; fi
  cc -arch x86_64 -std=gnu11 -O1 -g -w -D$m -I"$d" -I$a -Icore -Itests/ps4 -o "$d/test_move_turn" tests/ps4/test_move_turn.c && \
      "$d/test_move_turn" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# TGOVR's decoder queues (video.c) when the game loads Videodec2 after VR started (222/280): 0.9.17 called
# the unresolved agent import (address 0, reproduced), now the game's own function or an error
awk '/^typedef int \(\*vq_alloc_fn\)/,/^\/\* vr2.c, before the PS5 libraries load/' $a/video.c | sed '$d' > "$out/video_new.inc"
git show 2379bb1:ps4/agent/video.c | awk '/^static int vq_alloc\(/,/^\/\* vr2.c, before the PS5 libraries load/' | sed '$d' > "$out/video_old.inc"
for m in OLD NEW; do
  cc -arch x86_64 -std=gnu11 -O1 -g -w -D$m -fsanitize=address,undefined -I"$out" -o "$out/test_video_queue_$m" \
      tests/ps4/test_video_queue.c && "$out/test_video_queue_$m" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# TGOVR's compute queue moves (system.c): Moss maps pipe 5 queue 0, VrHand's queue with hand tracking on
# (205); 1.0 left it there (reproduced), now it moves to another queue of pipe 5
cq_extract() { sed -n '/^#define CQ_PIPES/,/^static u8 g_cq_used/p'; }
cq_fn() { awk '/^static int cq_psvr2\(/{f=1} f{print; if (/}$/) exit}' "$1"; }   # one line in 1.0, three now
cq_new() { cq_extract < "$1"; cq_fn "$1"; awk '/^static s32 cq_map_at\(/,/^}/' "$1"; awk '/^static s32 cq_map\(/,/^}/' "$1"
  awk '/^static void cq_unmapped\(u32 vqid\) {/,/^}/' "$1"
  awk '/^s32 h_sceGnmMapComputeQueue\(/,/^}/' "$1"; awk '/^s32 h_sceGnmMapComputeQueueWithPriority\(/,/^}/' "$1"
  awk '/^s32 h_sceGnmUnmapComputeQueue\(/,/^}/' "$1"; }
cq_new $a/system.c > "$out/cq_new.inc"
# 1.0.15's (released from 7383377): Dreams 480's pipe-5 queue went to another pipe (reproduced as PREV)
git show 7383377:ps4/agent/system.c > "$out/system_1015.c"
{ cq_extract < "$out/system_1015.c"; cq_fn "$out/system_1015.c"; awk '/^static s32 cq_map\(/,/^}/' "$out/system_1015.c"
  awk '/^s32 h_sceGnmMapComputeQueue\(/,/^}/' "$out/system_1015.c"; awk '/^s32 h_sceGnmMapComputeQueueWithPriority\(/,/^}/' "$out/system_1015.c"
  echo 'static volatile int g_cq_hands_off;'; } > "$out/cq_prev.inc"
git show ghostvr-1.0.0:ps4/agent/system.c > "$out/system_1.0.c"
{ cq_extract < "$out/system_1.0.c"; cq_fn "$out/system_1.0.c"; awk '/^static s32 cq_map\(/,/^}/' "$out/system_1.0.c"
  awk '/^s32 h_sceGnmMapComputeQueue\(/,/^}/' "$out/system_1.0.c"; } > "$out/cq_old.inc"
for m in OLD PREV NEW; do
  cc -arch x86_64 -std=gnu11 -O1 -g -w -D$m -fsanitize=address,undefined -I"$out" -o "$out/test_compute_queue_$m" \
      tests/ps4/test_compute_queue.c && "$out/test_compute_queue_$m" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# TGOVR's VrTracker2 calls on the agent's own stack (vr2.c): L.A. Noire's SubmitThread ran out (227/228);
# a 64 KB thread runs a 240 KB call through it (no ASan: it can't follow a stack switch)
awk '/^__attribute__\(\(noinline\)\) int vr2_on_agent_stack\(/,/^}/' $a/vr2.c > "$out/agent_stack.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -I"$out" -o "$out/test_agent_stack" tests/ps4/test_agent_stack.c && \
    "$out/test_agent_stack" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's PS Camera pictures (camera.c) read back with Dreams' MmTracker maths (research/07)
{ sed -n '/^#define CAM_HANDLE/,/^s32 h_sceCameraIsAttached/p' $a/camera.c | sed '$d'
  awk '/^s32 h_sceCameraGetCalibrationData\(/,/^}/' $a/camera.c; } > "$out/camera_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_camera" \
    tests/ps4/test_camera.c -lm && "$out/test_camera" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# its frame pacing on a simulated clock: DiRT Rally's once-a-frame mode 0x10 reader is never held
# (yamahadx7's patch, 11-16), Dreams' mode 0 loop still gets each frame once
{ awk '/^static void fill_frame\(/,/^}/' $a/camera.c
  awk '/^static int reader_slot\(/,/^}/' $a/camera.c
  awk '/^s32 h_sceCameraGetFrameData\(/,/^}/' $a/camera.c; } > "$out/camera_pace.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_camera_pace" \
    tests/ps4/test_camera_pace.c -lm && "$out/test_camera_pace" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The eye pictures' filter for every PS VR game (filter.c, AstroBotVR2 pull request 19): the shader on test
# pictures, and filter_frame on TGOVR's frames (off by default, a shared texture once, 2D left alone)
cc -O2 -w -Icore -o "$out/test_filter_gpu" tests/ps4/test_filter_gpu.c ps4/gpu/filter.c -lm && \
    (cd "$out" && ./test_filter_gpu | tail -1); [ "${PIPESTATUS[0]}" = 0 ] || fail=1
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -Icore -o "$out/test_filter_frame" \
    tests/ps4/test_filter_frame.c -lm && "$out/test_filter_frame" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Whether a game draws over an eye picture that is still being read (reuse.c, gpu/spots.c; Blood & Truth 747): how early the
# next frame comes, and which rows of the view changed meanwhile
{ awk '/^u64 tsharp_base\(/,/^static float clampf/' $a/vr2.c; awk '/^void vr_eye_window\(/,/^}/' $a/vr2.c
  awk '/^static void make_tsharp_fmt\(/,/^}/' $a/compose.c; grep '^void compose_rgba_tsharp(' $a/compose.c; } > "$out/eye_reuse_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_eye_reuse" \
    tests/ps4/test_eye_reuse.c -lm && "$out/test_eye_reuse" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Made pictures for PS4 games: made.c's command buffers on a simulated GPU queue that runs ps4/gpu/made.c, against
# pictures whose answer is known; and a game and a headset round the frames' way out (made_out.h, made_plan.h)
cc -std=gnu11 -O2 -D_FORTIFY_SOURCE=0 -Wall -Werror -Wno-unused-function -I$a -Icore -o "$out/test_made_ps4" tests/ps4/test_made.c -lm -lpthread && {
    "$out/test_made_ps4" plays >"$out/made_ps4.txt" || { grep FAIL "$out/made_ps4.txt" | head; fail=1; }; tail -1 "$out/made_ps4.txt"
    "$out/test_made_ps4" paced >"$out/made_ps4.txt" || { grep FAIL "$out/made_ps4.txt" | head; fail=1; }; tail -1 "$out/made_ps4.txt"
    "$out/test_made_ps4" scenes >"$out/made_ps4.txt" || { grep FAIL "$out/made_ps4.txt" | head; fail=1; }; tail -1 "$out/made_ps4.txt"; } || fail=1
# The TV mirror (mirror.c) and a TV port that takes 30 flips a second (Blood & Truth 644, 652 and its showcase clip): 1.4.0's
# drew into buffers still queued or on the TV (reproduced as OLD)
git show dbe9a23:ps4/agent/mirror.c > "$out/mirror_old.inc"
for m in OLD NEW; do
  cc -arch x86_64 -std=gnu11 -O1 -g -w -D_FORTIFY_SOURCE=0 -D$m -I$a -I"$out" -Icore -o "$out/test_mirror_$m" tests/ps4/test_mirror.c && \
      "$out/test_mirror_$m" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# The settings menu in the headset for PS4 games: the agent's menu.c and compose.c with the GPU code they set up, the
# payload writing what the player kept (functions cut out of main.c)
{ grep -E '^(#define SETTINGS_PROVEN_MS|static uint64_t g_set_since_ms|static uint32_t g_set_serial)' ps4/payload/main.c
  awk '/^static void vr_settings_kept\(/,/^}/' ps4/payload/main.c; awk '/^static void vr_settings_tick\(pid_t pid\) \{/,/^}/' ps4/payload/main.c
  awk '/^static uint32_t perf_everywhere\(/,/^}/' ps4/payload/main.c; awk '/^static void perf_tick\(pid_t pid\) \{/,/^}/' ps4/payload/main.c; } > "$out/menu_payload.inc"
mkdir -p "$out/menu_dir"
for n in 1 2 3; do cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -DLAYERS=$n -c -o "$out/strips_x$n.o" ps4/gpu/strips.c || fail=1; done
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_menu" tests/ps4/test_menu.c \
    ps4/gpu/compose.c "$out"/strips_x{1,2,3}.o && "$out/test_menu" "$out/menu_dir" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Headset rumble, triggers, strength and the watchdog for PS4 games (feel.c with the real sense.c; the game's vibration
# calls cut out of move.c and aim.c, the headset's motor out of astro_head.c) on a simulated console
{ awk '/ the motor \*\/$/{on=1} / the test \(headbuzz/{on=0} on' $a/astro_head.c
  awk '/^s32 h_sceMoveSetVibration\(/,/^}/' $a/move.c; awk '/^s32 h_scePadSetVibration\(/,/^}/' $a/aim.c; } > "$out/feel_src.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_feel_ps4" \
    tests/ps4/test_feel.c && "$out/test_feel_ps4" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# A console run's stand-in headset (core/standin.h): the payload's standin_srv.c and the agent's standin.c over a port
rm -rf "$out/standin" && mkdir -p "$out/standin"
cc -arch x86_64 -std=gnu11 -O1 -g -Wall -Wno-unused-function -fsanitize=address,undefined -I$a -I"$out" -Icore \
    -DSTANDIN_FILE="\"$out/standin/standin\"" -DOUT_DIR="\"$out/standin\"" -DSTANDIN_PORT_PS4=19331 \
    -o "$out/test_standin" tests/ps4/test_standin.c -lm -lpthread && "$out/test_standin" "$out/standin" | tail -1
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
# gvr-view (tools/console/gvr_view.py, CONSOLE-RUNS.md) against stand-ins for the console's ports, and against the real
# stand-in server above (Homebrew python3: PIL is in its user site, and ffmpeg makes the TV's stream)
if [ -x /opt/homebrew/bin/python3 ] && command -v ffmpeg >/dev/null; then
    rm -rf "$out/gvr_view" && /opt/homebrew/bin/python3 tests/console/test_gvr_view.py "$out/gvr_view" \
        "$out/test_standin" 19331 2>/dev/null | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
fi
# Turning, height and looking further in PS4 games: the agent's vr.c and comfort.c with a game that hands back the poses
# it drew a few reads ago
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -Icore -o "$out/test_comfort_ps4" \
    tests/ps4/test_comfort.c && "$out/test_comfort_ps4" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The player's buttons in PS4 games (buttons.c): the real sense.c, move.c and aim.c on a simulated console, the pad's
# way through system.c, the map from the payload's side (cut out of main.c)
awk '/^static void player_pad\(/,/^}/' $a/system.c > "$out/buttons_src.inc"
mkdir -p "$out/buttons_dir"
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -I"$out" -Icore -o "$out/test_buttons_ps4" \
    tests/ps4/test_buttons.c && "$out/test_buttons_ps4" "$out/buttons_dir" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Astro Bot 1.00's title module (AstroBotVR2's changes): every place against the real game's memory image
# (GVR_ASTRO_EBOOT, astrovr/research/game/eboot_mem_128m.bin) with the built agent's symbols; its anisotropic
# filtering on x86-64; its DualSense triggers and swipes on a simulated controller
astro_eboot=${GVR_ASTRO_EBOOT:-$HOME/Developer/NuvioPS5/astrovr/research/game/eboot_mem_128m.bin}
cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -DOUT_DIR="\"$out/astro_out\"" -o "$out/test_astro_patch" \
    tests/ps4/test_astro_patch.c && "$out/test_astro_patch" "$astro_eboot" $a/build/agent.elf | tail -1
[ "${PIPESTATUS[0]}" = 0 ] || fail=1
cc -arch x86_64 -O2 -w -I$a -o "$out/test_astro_aniso" tests/ps4/test_astro_aniso.c && \
    "$out/test_astro_aniso" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -Icore -o "$out/test_astro_pads" \
    tests/ps4/test_astro_pads.c -lm && "$out/test_astro_pads" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's compositor (ps4/gpu/compose.c, the GPU code) and warp through Hmd2's tables, simulated:
# geometry always; picture quality with GVR_COMPOSE_REFS=<3840x2160 ppm>[:...] (research/06 5a)
cc -std=gnu11 -O2 -Wall -Wno-unused-function -I$a -Icore -o "$out/test_compose" tests/ps4/test_compose.c -lm &&
    "$out/test_compose" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# its Lanczos-3 in strips (gpu/strips.c) against compose.c's own; where LLVM is there, also the code the PS4's GPU gets, its
# assembly turned back into C (ps4/tools/gcn_run.py), over whole eye pictures, and what a pass of each shader costs
for n in 1 2 3; do cc -std=gnu11 -O2 -w -DLAYERS=$n -c -o "$out/strips_h$n.o" ps4/gpu/strips.c || fail=1; done
gcn=
if [ -x "${LLVM:-/opt/homebrew/opt/llvm/bin}/llc" ]; then
    on_gpu() { # on_gpu <source> <entry> <name> [flags]: "$out/gcn_<name>.o"
        GCN_ASM="$out/gcn_$3.s" GCN_DEFINES="${4:-}" GCN_ENTRY=$2 python3 ps4/tools/gcn_cc.py "$1" "$out/gcn_$3.h" "k_$3" &&
            python3 ps4/tools/gcn_run.py "$out/gcn_$3.s" "$out/gcn_$3.c" "gcn_$3" &&
            cc -O1 -ffp-contract=off -w -c -o "$out/gcn_$3.o" "$out/gcn_$3.c"; }
    rm -f "$out"/gcn_{strips_1,strips_2,strips_3,compose}.o
    for n in 1 2 3; do on_gpu ps4/gpu/strips.c strips_main strips_$n -DLAYERS=$n & done
    on_gpu ps4/gpu/compose.c compose_main compose &
    wait
    if [ -f "$out/gcn_strips_1.o" ] && [ -f "$out/gcn_strips_2.o" ] && [ -f "$out/gcn_strips_3.o" ] && [ -f "$out/gcn_compose.o" ]; then
        gcn="-DGVR_GCN $out/gcn_strips_1.o $out/gcn_strips_2.o $out/gcn_strips_3.o $out/gcn_compose.o"
        # what the agent has in it is this code
        for n in 1 2 3; do sed -n '/^static/,$p' "$out/gcn_strips_$n.h"; done >"$out/strips_now.txt"
        sed -n '/^static/,/^};/p' ps4/agent/strips_gcn.h | cmp -s - "$out/strips_now.txt" ||
            { echo "strips_gcn.h isn't built from gpu/strips.c: make -C ps4/agent"; fail=1; }
    else fail=1; fi
fi
cc -std=gnu11 -O2 -Wall -Wno-unused-function -I$a -Icore -o "$out/test_strips" tests/ps4/test_strips.c "$out"/strips_h{1,2,3}.o $gcn -lm || fail=1
for part in sizes layers cost; do ("$out/test_strips" $part >"$out/strips_$part.txt" || echo FAIL >>"$out/strips_$part.txt") & done; wait
grep -hE 'FAIL|^cost|test_strips' "$out"/strips_{sizes,layers,cost}.txt; ! grep -q FAIL "$out"/strips_{sizes,layers,cost}.txt || fail=1
# DRIVECLUB's self-driven races for checks on the console: the scripts, on a stand-in for the game
python3 tests/ps4/test_dc_race.py "$out/dc_race" || fail=1
# the console's clocks for a PS4 game (core/clocks.h, payload/clocks.c) on a made-up driver
cc -std=gnu11 -O1 -g -Wall -Werror -Wno-unused-function -fsanitize=address,undefined -Icore -Ips4/payload -o "$out/test_clocks" \
    tests/ps4/test_clocks.c && "$out/test_clocks" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# DRIVECLUB started once more as on a PS4 Pro (payload/promode.c), on a made-up list of titles in a real SQLite file
mkdir -p "$out/promode"; cc -O1 -w $(sed -n '/^SQLITE_FLAGS/,/[^\]$/p' ps4/payload/Makefile | tr -d '\\' | tr ' ' '\n' | grep '^-DSQLITE') -c -o "$out/sqlite3.o" ps4/payload/sqlite/sqlite3.c &&
  cc -std=gnu11 -O1 -g -Wall -Werror -Wno-unused-function -fsanitize=address,undefined -Ips4/payload -o "$out/test_promode" \
    tests/ps4/test_promode.c "$out/sqlite3.o" || fail=1
for way in "" deaf stuck closed; do "$out/test_promode" "$out/promode" $way | tail -4; [ "${PIPESTATUS[0]}" = 0 ] || fail=1; done
# TGOVR's list of waits going on (waitprof.c) with real threads
cc -arch x86_64 -std=gnu11 -O1 -g -w -fsanitize=address,undefined -I$a -Icore -o "$out/test_waitprof" \
    tests/ps4/test_waitprof.c $a/waitprof.c && "$out/test_waitprof" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# DRIVECLUB 1.28's module: the payload's part, its jumps into the game's own bytes, the trampolines keeping every register,
# the cameras (x86_64, under Rosetta). DC128_EBOOT=<a plain eboot of 1.28>: on the real program.
perl -ne 'next if /^\s*\.hidden/; s/(?<![_A-Za-z0-9.])(dc_[a-z_]+_(?:tramp|hook)|g_dc)/_$1/g; print' $a/dc128_tramp.s > "$out/dc128_tramp_macho.s"
cc -arch x86_64 -std=gnu11 -O1 -g -w -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fsanitize=undefined -I$a -Icore \
    -o "$out/test_dc128" tests/ps4/test_dc128.c tests/ps4/test_dc128_fake.s "$out/dc128_tramp_macho.s" -lm &&
    "$out/test_dc128" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# and its frames: cut at the HUD, run on a stand-in for the GPU, the other eye against the traced one. Small with the
# sanitizers, then one race as large as the game's
cc -std=gnu11 -O2 -g -w -c -o "$out/dc128_shaders.o" ps4/gpu/dc128.c
for size in "-DDC_W=640u -DDC_H=360u -fsanitize=address,undefined -fno-sanitize=alignment" ""; do
    cc -std=gnu11 -O2 -g -w -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 $size -I$a -Icore -o "$out/test_dc128_frames" \
        tests/ps4/test_dc128_frames.c "$out/dc128_shaders.o" -lm
    if [ -n "$size" ]; then "$out/test_dc128_frames"; else DC128_ONE=1 "$out/test_dc128_frames"; fi | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
    # and as on a PS4 Pro: its display's tiling, no packed depth, 2560x1440
    if [ -n "$size" ]; then DC128_PRO=1 "$out/test_dc128_frames"; else DC128_PRO=1 DC128_ONE=1 "$out/test_dc128_frames"; fi | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
done
# and frames recorded on the console (tools/re/dc128_frame.py), where they are kept: they are the game's, not in the repo
dc_frames=()
for f in refs/driveclub-frames/*.dcf; do [ -f "$f" ] && dc_frames+=("$f"); done
if [ ${#dc_frames[@]} -gt 0 ]; then "$out/test_dc128_frames" "${dc_frames[@]}" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1; fi
# and a racing wheel's forces: the game's own, from the tyres, and over USB where the console refuses them; once with a
# stand-in for the game's logiWheel.prx, once with the game's own where it is kept
awk '/^static void wheel_wait\(/,/^}/' ps4/payload/driveclub.c > "$out/wheel_wait.inc"
cc -arch x86_64 -std=gnu11 -O1 -g -w -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -Itests/ps4/usbfs -I"$out" -I$a -Icore \
    -o "$out/test_dc128_wheel" tests/ps4/test_dc128_wheel.c -lm
"$out/test_dc128_wheel" | tail -4; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
if [ -f refs/driveclub-frames/logiWheel.elf ]; then
    DC128_LOGI=refs/driveclub-frames/logiWheel.elf "$out/test_dc128_wheel" | tail -4; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
fi
# TGOVR's copy of each game's eboot.bin for its reports (ps4/payload/eboot_keep.c)
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DFREE_AFTER=0 -Ips4/payload \
    -o "$out/test_eboot_keep" tests/ps4/test_eboot_keep.c ps4/payload/eboot_keep.c ps4/payload/fself.c &&
    "$out/test_eboot_keep" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The AV control service's file from its running process, when it can't be decrypted (ps4/payload/live_elf.c), also on
# each real one in GVR_FW_DUMPS
av_dumps=()
IFS=: read -ra av_dirs <<< "${GVR_FW_DUMPS:-}"
for d in "${av_dirs[@]}"; do
  [ -d "$d" ] && while IFS= read -r f; do av_dumps+=("$f"); done < <(find "$d" -name 'SceSysAvControl*.elf' -size -64M)
done
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Ips4/payload \
    -o "$out/test_live_elf" tests/ps4/test_live_elf.c ps4/payload/live_elf.c &&
    "$out/test_live_elf" ${av_dumps[@]+"${av_dumps[@]}"} | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's cache of hand tracking's library across a firmware update (ps4/payload/prepare.c prepare_hand, 732: a
# console updated from 10.x kept 10.x's libSceVrHand), the real prepare() over stand-ins, also on each real
# decrypted libSceVrHand in GVR_FW_DUMPS a profile names
hand_dumps=()
for d in "${av_dirs[@]}"; do
  [ -d "$d" ] && while IFS= read -r f; do hand_dumps+=("$f"); done < <(find "$d" -name 'libSceVrHand*.sprx' -size -16M)
done
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations -fsanitize=address,undefined \
    -Itests/ps4/stub -Ips4/payload -Icore -DSYS_LIB_DIR='"sys"' -o "$out/test_prepare_hand" tests/ps4/test_prepare_hand.c \
    ps4/payload/prepare.c ps4/payload/fwfind.c ps4/payload/fself.c ps4/payload/live_elf.c ps4/payload/rdna2gcn.c &&
    "$out/test_prepare_hand" ${hand_dumps[@]+"${hand_dumps[@]}"} | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# A 14.xx firmware without a profile: its addresses found in the console's own files (ps4/payload/fwfind.c), against
# every decrypted Hmd2, VideoOut and AV service in GVR_FW_DUMPS, and the whole first start on 14.42's libraries
find_dumps=()
for d in "${av_dirs[@]}"; do
  [ -d "$d" ] && while IFS= read -r f; do find_dumps+=("$f"); done < <(find "$d" \( -name 'libSce*.sprx' -o -name 'SceSysAvControl*.elf' \) -size -16M)
done
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations -fsanitize=address,undefined \
    -Itests/ps4/stub -Ips4/payload -Icore -DSYS_LIB_DIR='"sys"' -DAV_SERVICE='"./av.self"' -o "$out/test_fwfind" \
    tests/ps4/test_fwfind.c ps4/payload/fwfind.c ps4/payload/prepare.c ps4/payload/fself.c ps4/payload/live_elf.c \
    ps4/payload/rdna2gcn.c &&
    "$out/test_fwfind" ${find_dumps[@]+"${find_dumps[@]}"} | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's read of the kernel log when a game goes (ps4/payload/kernel_end.c), on a real crash block
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Ips4/payload \
    -o "$out/test_kernel_end" tests/ps4/test_kernel_end.c ps4/payload/kernel_end.c &&
    "$out/test_kernel_end" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# TGOVR's look at a crashed game's memory (ps4/payload/crash_look.c), in a game that stops itself as 691 did
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Ips4/payload \
    -o "$out/test_crash_look" tests/ps4/test_crash_look.c ps4/payload/crash_look.c &&
    "$out/test_crash_look" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The tile shell's registry step: keys a prefix lacks are added in Wine's format (pc/vrtitle/patches/0005)
sed -n '/^+static int tile_reg_ensure/,/^+}/p' pc/vrtitle/patches/0005-prefix-registry.patch | sed 's/^+//' > "$out/reg_ensure.inc"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_reg_ensure" tests/pc/test_reg_ensure.c &&
    "$out/test_reg_ensure" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# What the upscaler decides without a GPU: the sharp part's place, the eye, the exposure, the back end
cc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -Werror -Icore -o "$out/test_upscale_plan" tests/pc/test_upscale_plan.c -lm &&
    "$out/test_upscale_plan" || fail=1
# The message boxes a game opens, from Wine's own trace lines (pc/vrtitle 0013, The Talos Principle VR 651)
awk '/^\+\+\+ b\/native\/pw_message_box.h/{p=1;next} /^diff /{p=0} p&&/^\+/{print substr($0,2)}' pc/vrtitle/patches/0013-message-boxes.patch > "$out/pw_message_box.h"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_message_box" tests/pc/test_message_box.c &&
    "$out/test_message_box" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Meta's platform turning a Quest store game down, from Venture's own lines (pc/vrtitle 0025, The Thrill of the Fight 2)
awk '/^\+\+\+ b\/native\/pw_meta_account.h/{p=1;next} /^diff /{p=0} p&&/^\+/{print substr($0,2)}' pc/vrtitle/patches/0025-meta-account.patch > "$out/pw_meta_account.h"
# and the shell's reader of Venture's log (fd 2), the pinned source's own function with the patch's lines in it
git -C pc/prospero-win show "$(python3 -c 'import json; print(json.load(open("pc/upstream.json"))["prospero_win"]["revision"])'):native/wine64_main.c" |
    sed -n '/^typedef struct PwFdForward/,/^}/p' > "$out/forward_fd.inc"
{ echo '--- forward_fd.inc'; echo '+++ forward_fd.inc'; awk '/^@@/{p=/forward_fd/; sub(/-[0-9]+/, "-1"); sub(/\+[0-9]+/, "+1")} /^diff /{p=0} p' pc/vrtitle/patches/0025-meta-account.patch; } | patch -s "$out/forward_fd.inc" || fail=1
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_meta_account" tests/pc/test_meta_account.c &&
    "$out/test_meta_account" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The game's other windows, from Wine's +dialog trace (pc/vrtitle 0021, Silent Hill 3 VR 721's Browse for Folder), with
# what they say and whose they are (+edit, +resource: RoboCop: Rogue City 727's "Dialog")
awk '/^\+\+\+ b\/native\/pw_game_dialog.h/{p=1;next} /^diff /{p=0} p&&/^\+/{print substr($0,2)}' pc/vrtitle/patches/0021-other-dialogs.patch > "$out/pw_game_dialog.h"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_game_dialog" tests/pc/test_game_dialog.c &&
    "$out/test_game_dialog" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the runtime's winegstreamer in a prefix older than it (pc/vrtitle 0010, Fallout 4 VR 587's voices)
{ sed -n '/^+static int tile_reg_merge/,/^+}/p' pc/vrtitle/patches/0010-runtime-media.patch
  sed -n '/^+static void tile_media/,/^+}/p' pc/vrtitle/patches/0010-runtime-media.patch; } | sed 's/^+//' > "$out/tile_media.inc"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_tile_media" tests/pc/test_tile_media.c &&
    "$out/test_tile_media" pc/vrtitle/prefix-registry/winegstreamer.reg | tail -8; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Meta's OVRPlugin 1.103 and the cmd.exe a PS5 title can't start (pc/vrtitle/patches/0014, Paradiddle 625 659)
awk '/^\+\+\+ b\/native\/pw_ovrplugin.h/{p=1;next} /^diff /{p=0} p&&/^\+/{print substr($0,2)}' pc/vrtitle/patches/0014-ovrplugin-cmd.patch > "$out/pw_ovrplugin.h"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_ovrplugin" tests/pc/test_ovrplugin.c &&
    "$out/test_ovrplugin" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Saved shaders that crashed the driver are made new at the next start (pc/vrtitle/patches/0015, Resident Evil 3 648)
awk '/^\+\+\+ b\/native\/pw_shader_cache.h/{p=1;next} /^diff /{p=0} p&&/^\+/{print substr($0,2)}' pc/vrtitle/patches/0015-shader-cache.patch > "$out/pw_shader_cache.h"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_shader_cache" tests/pc/test_shader_cache.c &&
    "$out/test_shader_cache" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
awk '/^\+\+\+ b\/native\/pw_unreal_movies.h/{p=1;next} /^diff /{p=0} p&&/^\+/{print substr($0,2)}' pc/vrtitle/patches/0016-unreal-movies.patch > "$out/pw_unreal_movies.h"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_unreal_movies" tests/pc/test_unreal_movies.c &&
    "$out/test_unreal_movies" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The DLC installed in a game's folder for the Steam emulator, DepotDownloader's depot.config read back (pc/vrtitle 0020, Gal*Gun 2 692)
awk '/^\+\+\+ b\/native\/pw_steam_dlc.h/{p=1;next} /^diff /{p=0} p&&/^\+/{print substr($0,2)}' pc/vrtitle/patches/0020-steam-dlc-installed.patch > "$out/pw_steam_dlc.h"
rm -rf "$out/steam_dlc" && mkdir -p "$out/steam_dlc" && python3 -I tests/pc/steam_dlc_cases.py "$out/steam_dlc" &&
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_steam_dlc" tests/pc/test_steam_dlc.c &&
    "$out/test_steam_dlc" "$out/steam_dlc" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The tile shell's swap of every steam_api64.dll in a game's folder (pc/vrtitle/patches/0006, RoboCop 483)
# the function as patched: added and context lines (1baefb3's refresh of 0006 made its opening brace a context line)
sed -n '/^+static int tile_steam_api_copies(/,/^+}/p' pc/vrtitle/patches/0006-steam-api-every-copy.patch | grep -v '^-' | sed 's/^[+ ]//' > "$out/steam_copies.inc"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_steam_copies" tests/pc/test_steam_copies.c &&
    "$out/test_steam_copies" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Syscall User Dispatch round-trip (Galactic Racer syscall 63 / RE Requiem syscall 196): the shipped kstuff
# decision logic + the ntdll landing's REAL assembled bytes + a Wine dispatcher stand-in. GVR_SUD_SRC can
# point at the live uelf source; else the vendored reference is used. llvm@18 assembles the landing, else
# the committed golden bytes. See tests/pc/sud/README.md.
if [ -d tests/pc/sud ]; then   # not in the public tree (tools/public_tree.py)
    bash tests/pc/sud/build_sud_test.sh "$out/sud" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
fi
# OpenComposite patch 0007: Touch bindings with the other hand's face button letters (Budget Cuts 458)
sed -n '/^+static std::string SameFaceButtonOnThisHand(/,/^+}/p' pc/opencomposite/patches/0007-touch-face-buttons.patch | grep '^+' | sed 's/^+//' > "$out/face_buttons.inc"
c++ -std=c++17 -O1 -g -Wall -Werror -I"$out" -o "$out/test_face_buttons" tests/oc/test_face_buttons.cpp &&
    "$out/test_face_buttons" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The tile shell's OpenXR step: every prefix with SteamVR set as the OpenXR runtime (pc/vrtitle/patches/0007, VR Kanojo 539)
sed -n '/^+#define TILE_STEAMVR_DIR/p;/^+static int tile_openxr_manifest/,/^+}/p;/^+static const char tile_openxr32_key/p;/^+static int tile_openxr_steamvr/,/^+}/p' \
    pc/vrtitle/patches/0007-openxr-steamvr.patch | sed 's/^+//' > "$out/openxr_steamvr.inc"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_openxr_steamvr" tests/pc/test_openxr_steamvr.c &&
    "$out/test_openxr_steamvr" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The tile shell's list of Steam's libraries, for games that find SteamVR through it (pc/vrtitle/patches/0022, VR Kanojo w24)
sed -n '/^+#define TILE_STEAMVR_LIBRARY/,/^ static void tile_registry/p' pc/vrtitle/patches/0022-steam-libraryfolders.patch |
    grep '^+' | sed 's/^+//' > "$out/steam_libraries.inc"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_steam_libraries" tests/pc/test_steam_libraries.c &&
    "$out/test_steam_libraries" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The tile shell's steam_interfaces.txt for gbe_fork from the game's own Steam API (pc/vrtitle/patches/0008, Dreadhalls 549)
sed -n '/^+static const char \*const tile_steam_itfs/,/NULL};$/p;/^+static char tile_steam_itf_unread/p;/^+static int tile_steam_itf_word/,/^+}/p;/^+static int tile_steam_itf_scan/,/^+}/p;/^+static int tile_steam_interfaces/,/^+}/p' \
    pc/vrtitle/patches/0008-steam-interfaces.patch | sed 's/^+//' > "$out/steam_interfaces.inc"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_steam_interfaces" tests/pc/test_steam_interfaces.c &&
    "$out/test_steam_interfaces" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Media Foundation movies on FFmpeg in winedmo.dll (pc/winedmo) under the Mac's Wine 11; skipped without it
GVR_REG_TOOL="$out/test_reg_ensure" bash tests/winedmo/run.sh "$out" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Visual C++'s parallel loops in the DLLs we ship: who waits gives its core up, chores share the threads (Fallout 4 VR)
bash tests/pc/winecrt.sh "" "$out/winecrt" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Wine's video decoders without a Direct3D manager (pc/wine-kit/patch_d3d_manager.py, G-Rebels 686): the kits' own, under Wine
bash tests/pc/winedecoder/run.sh "" "$out/winedecoder" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# OpenGL ES 3.2 from the kits' Mesa (engine/gv_gles32.h, Silent Hill 3 Quest VR 738): its version table, patched by gv-tool, under Wine
bash tests/pc/winegles/run.sh "$out/winegles" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the lock of Wine's direct memory in every kit's ntdll.prx, on a simulated console scheduler (Fallout 4 VR 688)
bash tests/pc/dmemlock/run.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Wine's own stacks stay out of a program's search through its memory (pc/wine-kit/patches/1908, Beyond: Two Souls 770)
bash tests/pc/winescan/run.sh "$out" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# 32-bit games: prefixes a processor ignores, through the kit's translator and ours (Alien: Isolation 760)
bash tests/pc/x86prefix/run.sh >"$out/x86prefix.txt" 2>&1 && echo "32-bit prefixes: $(grep "^ours" "$out/x86prefix.txt")" || { grep -E "FAIL|no prospero" "$out/x86prefix.txt" | head; fail=1; }
# TGOVR's check of Hmd2's buffers before the gen1 rewrite (gen1.c buffer_valid): Blood & Truth 479's zero header
awk '/^static int buffer_valid\(/,/^}/' ps4/agent/gen1.c > "$out/convert_valid.inc"
awk '/^static void gen1_dump\(/,/^}/' ps4/agent/gen1.c > "$out/gen1_dump.inc"
cc -std=gnu11 -O1 -g -Wall -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_convert_buffer" tests/ps4/test_convert_buffer.c &&
    "$out/test_convert_buffer" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# How a PC game's tile ended, kept by TGOVR's payload while the kernel remembers it (ps4/payload/tile_ends.c), and the
# settings' guard settled by it (723: closed by the system, not a crash)
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Ips4/payload -Icore \
    -o "$out/test_tile_ends" tests/ps4/test_tile_ends.c ps4/payload/tile_ends.c ps4/payload/kernel_end.c &&
    "$out/test_tile_ends" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# PS5XR's compositor on this Mac's GPU (MoltenVK) with a null headset (tests/pc); skipped without
# Homebrew's vulkan-loader and molten-vk. GVR_VALIDATION=1 adds the Khronos validation layer
# (vulkan-validationlayers; set VK_LAYER_PATH to its explicit_layer.d).
vk=${VULKAN_PREFIX:-/opt/homebrew}
# wineopenxr's DXGI table against PS5XR's swapchain formats, for every colour format OpenComposite asks for
# (tests/pc/test_formats.c; Thumper 385, B8G8R8X8). Headers only: mingw's dxgiformat.h after the system ones.
mgw_inc=$(dirname "$(x86_64-w64-mingw32-gcc -print-file-name=libkernel32.a 2>/dev/null)")/../include
if [ -f "$mgw_inc/dxgiformat.h" ] && [ -f "$vk/include/vulkan/vulkan_core.h" ]; then
    cc -std=gnu11 -Wall -Wextra -Werror -DCOM_NO_WINDOWS_H -I"$vk/include" -idirafter "$mgw_inc" \
        -o "$out/test_formats" tests/pc/test_formats.c && "$out/test_formats" || fail=1
else
    echo "formats: skipped (no mingw dxgiformat.h or Vulkan headers)"
fi
# PS5XR takes the GPU's start off the thread that draws (xr_gpustart.c): the driver's suspend point held a RESIDENT EVIL 7
# frame up for 16 ms; and a look at the controllers before the picture starts leaves the player's VR settings on (xr_set.c)
for san in address,undefined thread; do
    cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=$san -DGPUSTART_TEST -DPS5XR_HOSTED=1 -Ipc/ps5xr/runtime/src -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"${RADV_INCLUDE:-pc/refs/Vulkan-Headers/include}" -o "$out/test_gpustart" \
        tests/pc/test_gpustart.c pc/ps5xr/runtime/src/xr_gpustart.c && "$out/test_gpustart" || fail=1
done
# and asks for the graphics clock a title starts with (xr_clock.c), against a stand-in for its driver
for san in address,undefined thread; do
    cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=$san -DCLOCK_TEST -DPS5XR_HOSTED=1 -Ipc/ps5xr/runtime/src -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"${RADV_INCLUDE:-pc/refs/Vulkan-Headers/include}" -o "$out/test_clock" \
        tests/pc/test_clock.c && "$out/test_clock" || fail=1
done
# the debug port's `prof`: a game's thread is seen where it really is (xr_prof.c)
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Ipc/ps5xr/runtime/src -o "$out/test_prof" \
    tests/pc/test_prof.c pc/ps5xr/runtime/src/xr_prof.c && "$out/test_prof" || fail=1
mkdir -p "$out/vr-early" && find "$out/vr-early" -type f -delete &&
    cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DPS5XR_HOSTED=1 -Ipc/ps5xr/runtime/src -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"${RADV_INCLUDE:-pc/refs/Vulkan-Headers/include}" -o "$out/test_set_early" \
        tests/pc/test_set_early.c pc/ps5xr/runtime/src/xr_set.c && "$out/test_set_early" "$out/vr-early" || fail=1
# Wine's waits look at a shared event before they sleep (pc/wine-kit/patches/1905) and then sleep on its own cell (1906), the
# headers out of the patches: no signal lost or taken twice, the server's word and the caller's timeout kept, nobody forgotten
sync=pc/prospero-win-src/wine/patches/0885-server-ps5-shared-sync-word.patch
if [ -f "$sync" ]; then
    rm -rf "$out/sync" && mkdir -p "$out/sync"
    python3 - "$out/sync" "$sync" pc/wine-kit/patches/1905-*.patch pc/wine-kit/patches/1906-*.patch <<'PY' || fail=1
import re, subprocess, sys
for patch in sys.argv[2:]:
    for part in re.split(r'^(?=diff --git )', open(patch).read(), flags=re.M):
        m = re.search(r'^\+\+\+ b/include/wine/(ps5_sync_\w+\.h)$', part, re.M)
        if m:
            part = part[part.index('\n--- ') + 1:]
            part = re.sub(r'^(---|\+\+\+) (/dev/null|[ab]/include/wine/(.*))$', lambda k: f'{k[1]} {k[2] if k[2] == "/dev/null" else k[3]}', part, flags=re.M)
            subprocess.run(['patch', '-s', '-p0', '-d', sys.argv[1]], input=part, text=True, check=True)
PY
    # a thread's alert sleeps on a word (1910): the two functions as they are in the patch
    sed -n '/^+extern int _umtx_op/,/^+#endif/p' pc/wine-kit/patches/1910-*.patch | sed 's/^+//; /^#endif/d' >"$out/sync/thread_alert.inc"
    for san in address,undefined thread; do
        cc -std=gnu11 -O2 -g -Wall -Wextra -Werror -fsanitize=$san -I"$out/sync" -o "$out/test_thread_alert" tests/pc/test_thread_alert.c &&
            "$out/test_thread_alert" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
        for t in spin sleep; do
            cc -std=gnu11 -O2 -g -Wall -Wextra -Werror -fsanitize=$san -I"$out/sync" -o "$out/test_sync_$t" "tests/pc/test_sync_$t.c" &&
                "$out/test_sync_$t" || fail=1
        done
    done
else
    echo "sync spin and sleep: skipped (no pc/prospero-win-src)"
fi
# PS5XR tells the tracker's relocalising from the head's samples and places LOCAL again (Ghost Town 387, SC5 366)
cc -std=gnu11 -O1 -Wall -Wextra -Werror -Ipc/ps5xr/runtime/src -o "$out/test_relocalise" tests/pc/test_relocalise.c -lm &&
    "$out/test_relocalise" || fail=1
if [ -f "$vk/lib/libvulkan.dylib" ] || [ -f "$vk/lib/libvulkan.so" ]; then
    rt=pc/ps5xr/runtime/src
    rm -f "$out/pc_layers" # a compile error must not leave the last build to pass
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Werror \
        -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/pc_layers" \
        tests/pc/test_layers.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    # XR_PS5XR_reattach_action_sets: OpenComposite's inputs onto the running session, no restart (test_reattach.c)
    rm -f "$out/test_reattach"
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Werror \
        -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_reattach" \
        tests/pc/test_reattach.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    ASAN_OPTIONS=detect_leaks=0 "$out/test_reattach" 2>"$out/test_reattach.log" || { tail -5 "$out/test_reattach.log"; fail=1; }
    # a game that asks for its next frames while it still draws one (Unreal 5.5: Into the Radius 2 765), with psvr2.c itself
    # and an Hmd2 that takes each frame once: every picture reaches the headset, from its own head pose
    rm -f "$out/test_frame_order"
    cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore -I"$out" \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -include math.h -o "$out/test_frame_order" \
        tests/pc/test_frame_order.c $rt/psvr2.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    ASAN_OPTIONS=detect_leaks=0 timed "$out/test_frame_order" 2>"$out/test_frame_order.log" || { tail -5 "$out/test_frame_order.log"; fail=1; }
    # where a frame's time goes, in the log (xr_cost.h, test_frame_cost.c): games whose frame rate dips (763, 764)
    rm -f "$out/test_frame_cost"
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function -Werror \
        -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_frame_cost" \
        tests/pc/test_frame_cost.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    PW_PS5XR_OUTPUT_SCALE=0.5 ASAN_OPTIONS=detect_leaks=0 timed "$out/test_frame_cost" 2>"$out/test_frame_cost.log" || { tail -5 "$out/test_frame_cost.log"; fail=1; }
    # a Sense controller's grip and aim poses as a Touch controller has them (test_hand_pose.c; Boxing Underdog 680)
    rm -f "$out/test_hand_pose"
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function -Werror \
        -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_hand_pose" \
        tests/pc/test_hand_pose.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    ASAN_OPTIONS=detect_leaks=0 "$out/test_hand_pose" 2>"$out/test_hand_pose.log" || { tail -5 "$out/test_hand_pose.log"; fail=1; }
    # the game's window on the panel, PS5XR's half (xr_menu.c, test_window_view.c; REFramework's menu, w27)
    rm -f "$out/test_window_view"
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function -Werror \
        -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_window_view" \
        tests/pc/test_window_view.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    ASAN_OPTIONS=detect_leaks=0 "$out/test_window_view" 2>"$out/test_window_view.log" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
    # what the game's gamepad got of the DualSense and the Sense pair, and why the pair isn't it (test_pad_tell.c; DMC5 700 713)
    rm -f "$out/test_pad_tell"
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Werror \
        -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_pad_tell" \
        tests/pc/test_pad_tell.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    ASAN_OPTIONS=detect_leaks=0 "$out/test_pad_tell" 2>"$out/test_pad_tell.log" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || { tail -5 "$out/test_pad_tell.log"; fail=1; }
    # the app's Picture width: the eyes and the picture's size a game gets (test_view_width.c; Borderlands 2 VR 690, 699)
    rm -f "$out/test_view_width"
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function -Werror \
        -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_view_width" \
        tests/pc/test_view_width.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    ASAN_OPTIONS=detect_leaks=0 "$out/test_view_width" 2>"$out/test_view_width.log" || { tail -5 "$out/test_view_width.log"; fail=1; }
    # the room a game is told of, asked as games ask (test_room_xr.c; The Thrill of the Fight)
    rm -f "$out/test_room_xr"
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function -Werror \
        -fsanitize=address,undefined -DPS5XR_HOSTED=1 -DXR_ROOM_WAIT_US=300000u -I$rt -Itests/pc -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_room_xr" \
        tests/pc/test_room_xr.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    ASAN_OPTIONS=detect_leaks=0 "$out/test_room_xr" 2>"$out/test_room_xr.log" || { tail -5 "$out/test_room_xr.log"; fail=1; }
    # the render size when the console's direct memory runs out (test_mem_learn.c: below 2000x2040, counted at once)
    rm -f "$out/test_mem_learn"
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Werror \
        -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_mem_learn" \
        tests/pc/test_mem_learn.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    ASAN_OPTIONS=detect_leaks=0 "$out/test_mem_learn" 2>"$out/test_mem_learn.log" || { tail -5 "$out/test_mem_learn.log"; fail=1; }
    # what holds the direct memory, in the log (test_dmem_holders.c, core/dmem_holders.h; G-Rebels 693)
    rm -f "$out/test_dmem_holders"
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Werror \
        -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_dmem_holders" \
        tests/pc/test_dmem_holders.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c \
        $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 |
        grep -v 'ld: warning' || true
    ASAN_OPTIONS=detect_leaks=0 timed "$out/test_dmem_holders" || fail=1
    # the same haptics inside PS5XR: a game, its controllers and the host's pad played by the test (xr_feel.c)
    cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Werror -fsanitize=address,undefined -DPS5XR_HOSTED=1 -I$rt -Icore \
        -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_feel" tests/pc/test_feel.c $rt/xr_feel.c &&
        "$out/test_feel" | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
    # Made pictures (made.comp, xr_made.c, xr_frames.c; test_made.c, which has xr_frames.c in it): against scenes with an
    # exact answer, the head turning, something flying, a score at the head, a cut, in 8 and 10 bits; and whole sessions on
    # a headset that keeps its beat, where every refresh has to show a moving disc where it is at that moment.
    rm -f "$out/test_made"
    cc -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function -Werror \
        -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_made" \
        tests/pc/test_made.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c $rt/xr_vulkan.c \
        $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c \
        $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 | grep -v 'ld: warning' || true
    mkdir -p "$out/made120" "$out/made90" "$out/turbo90" "$out/held120" "$out/eyes120" "$out/eyes90"
    made() { PW_PS5XR_OUTPUT_SCALE=0.5 timed "$out/test_made" "$@" >"$out/test_made.txt" 2>"$out/test_made.log" &&
        tail -1 "$out/test_made.txt" || { grep FAIL "$out/test_made.txt"; tail -5 "$out/test_made.log"; fail=1; }; }
    made scenes 1000 1024
    made scenes 1000 1024 tenbit
    made live "$out/made120" 120
    made live "$out/made90" 90
    made live "$out/eyes120" 120 turns # a game that draws one eye at a time: both eyes at one moment at every refresh
    made live "$out/eyes90" 90 turns
    made live "$out/held120" 120 heldup # a loading screen holds the headset's thread up once: every refresh is still answered after it
    made live "$out/turbo90" 90 turbo # xrEndFrame doesn't wait for the GPU: a game that took turns with it gets its full rate
    # A game slower than its buffers have refreshes for, on a headset whose times move away as Hmd2's do (739, "fg doesnt
    # sems to do much": 0.0 made a second): every refresh gets a picture and every frame its made ones, with 5 buffers and 7
    mkdir -p "$out/slow5" "$out/slow7"
    made slow "$out/slow5" 5
    made slow "$out/slow7" 7
    # Frame generation asked for with no room for its buffers (707, "fg 2x doing nothing"): the log says which memory, the
    # performance view "off: memory", the game plays on
    rm -rf "$out/madeshort" && mkdir -p "$out/madeshort" && made short "$out/madeshort" -
    # Quad views (core/quads.h, test_quads.c): nothing is offered with the setting off; on, the sharp pictures follow the
    # eyes, lie where they were drawn in the finished picture, with and without the output warp, and a game that dies as
    # it makes its instance isn't offered them again.
    rm -f "$out/test_quads"
    cc -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function -Werror \
        -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_quads" \
        tests/pc/test_quads.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c $rt/xr_vulkan.c \
        $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c \
        -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 | grep -v 'ld: warning' || true
    rm -rf "$out/quads" && mkdir -p "$out/quads"
    # "ask": what the upscaler DLL in a game (pc/upscale) is told of the settings and the eyes; "engine": the Graphics settings on trial
    for how in "off 1" "eyes 1" "middle 1" "eyes 0" "ask 1" "engine 1"; do
        rm -f "$out/quads/vr-trial.txt"
        PW_PS5XR_OUTPUT_SCALE=0.5 PW_PS5XR_RENDER_TARGET=0.5 PW_PS5XR_WARP=${how#* } "$out/test_quads" "$out/quads" ${how% *} >"$out/quads.txt" 2>"$out/quads.log" &&
            echo "$(tail -1 "$out/quads.txt") (warp ${how#* })" || { grep FAIL "$out/quads.txt"; tail -5 "$out/quads.log"; fail=1; }
    done
    rm -f "$out/quads/vr-trial.txt" && printf 'quads = 1\n' >"$out/quads/vr.ini"
    guard="$("$out/test_quads" "$out/quads" die 2>/dev/null || true) $("$out/test_quads" "$out/quads" die 2>/dev/null || true)"
    printf 'quads = 2\n' >"$out/quads/vr.ini"
    guard="$guard $("$out/test_quads" "$out/quads" die 2>/dev/null || true)"
    if [ "$guard" = "on off on" ]; then echo "test_quads (bad-launch guard): ok"; else echo "test_quads (bad-launch guard): FAILED: $guard"; fail=1; fi
    # QSSR for games without an upscaler (xr_qssr.c, qssr.comp; test_qssr_stage.c, which has xr_qssr.c in it and a stand-in
    # for Sony's library): what the library would get, against a room with an exact answer, for a player that stands, walks,
    # turns with the stick; games that draw late, in changing sizes, one eye at a time; a part of the picture, quad views
    rm -f "$out/test_qssr_stage"
    cc -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function -Werror \
        -DPS5XR_HOSTED=1 -I$rt -Itests/pc -Icore -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/test_qssr_stage" \
        tests/pc/test_qssr_stage.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c $rt/xr_vulkan.c \
        $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_log.c $rt/xr_tv.c core/*.c \
        -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 | grep -v 'ld: warning' || true
    qssr_stage() { # each in a folder of its own: two at a time, and a crash's guard doesn't reach the next
        local d="$1/qssr_$2"
        rm -rf "$d" && mkdir -p "$d"
        PW_PS5XR_OUTPUT_SCALE=0.5 PW_PS5XR_RENDER_TARGET=0.6 "$1/test_qssr_stage" "$d" "$2" >"$d/out.txt" 2>"$d/log.txt" && tail -1 "$d/out.txt" ||
            { echo "test_qssr_stage $2: FAILED"; grep FAIL "$d/out.txt" | sort | uniq -c | head -8; tail -3 "$d/log.txt"; return 1; }
    }
    export -f qssr_stage
    printf '%s\n' whole walk turn part quads late once sizes deep refuse turns short off | xargs -P 2 -I{} bash -c 'qssr_stage "$0" {}' "$out" || fail=1
    # rectilinear output (ps5xr.ini warp = 0)
    export PW_PS5XR_OUTPUT_SCALE=1.0 # the 1984x2048 output the references were drawn for
    PW_PS5XR_WARP=0 ASAN_OPTIONS=detect_leaks=0 "$out/pc_layers" 2>"$out/pc_layers.log" || { tail -20 "$out/pc_layers.log"; fail=1; }
    grep -q "vulkan: no memory for swapchain image 1 of 3 (5216x2660, .* MB) -> -2; largest free direct memory" "$out/pc_layers.log" ||
        { echo "FAIL pc_layers: no line for a swapchain with no memory (813)"; fail=1; }
    # the same frames with the output warp (warp.h, the default): every pixel checked at its rectilinear position
    ASAN_OPTIONS=detect_leaks=0 "$out/pc_layers" >"$out/pc_layers_warp.txt" 2>"$out/pc_layers_warp.log" &&
        echo "pc_layers (warp): $(tail -1 "$out/pc_layers_warp.txt")" ||
        { grep -E 'FAIL|wrong' "$out/pc_layers_warp.txt" | head -20; tail -5 "$out/pc_layers_warp.log"; fail=1; }
    # ... and a game that draws 88% of the headset's width (the app's Picture width, view_width): the same places in the world
    PW_PS5XR_VIEW_WIDTH=0.88 PW_PS5XR_OUTPUT_SCALE=0.5 ASAN_OPTIONS=detect_leaks=0 "$out/pc_layers" >"$out/pc_layers_width.txt" 2>"$out/pc_layers_width.log" &&
        echo "pc_layers (88% wide): $(tail -1 "$out/pc_layers_width.txt")" ||
        { grep -E 'FAIL|wrong' "$out/pc_layers_width.txt" | head -20; tail -5 "$out/pc_layers_width.log"; fail=1; }
    # A game's picture settings (xr_set.c, filter.comp, layer.comp; test_picture.c): nothing set is today's picture to
    # the bit, each setting gives what TGOVR's own GPU code (ps4/gpu, built for the Mac) gives, 10-bit output, and the
    # bad-launch guard over real starts: what a game died with right after it came on stays off until it's changed.
    rm -f "$out/pc_picture"
    cc -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Werror -DPS5XR_HOSTED=1 -I$rt \
        -Itests/pc -Icore -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -o "$out/pc_picture" \
        tests/pc/test_picture.c ps4/gpu/filter.c ps4/gpu/compose.c tests/pc/psvr2_null.c $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c \
        $rt/xr_input.c $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c $rt/xr_tv.c core/*.c -L"$vk/lib" -lvulkan \
        -Wl,-rpath,"$vk/lib" 2>&1 | grep -v 'ld: warning' || true
    rm -rf "$out/vr" && mkdir -p "$out/vr/a" "$out/vr/b" "$out/vr/c"
    picture() { PW_PS5XR_WARP=0 "$out/pc_picture" "$@" 2>>"$out/pc_picture.log"; }
    : >"$out/pc_picture.log"
    picture "$out/vr/a" >"$out/pc_picture.txt" && echo "pc_picture: $(tail -1 "$out/pc_picture.txt")" ||
        { grep -E 'FAIL|wrong' "$out/pc_picture.txt" | head -20; tail -5 "$out/pc_picture.log"; fail=1; }
    picture "$out/vr/b" tenbit >"$out/pc_picture10.txt" && echo "pc_picture (10-bit): $(tail -1 "$out/pc_picture10.txt")" ||
        { grep -E 'FAIL|wrong' "$out/pc_picture10.txt" | head -20; fail=1; }
    guard=
    for step in 'saturation = -100:die' ':die' ':die' 'saturation = -100 # again|dither = 1:long' ':die' 'saturation = -100|contrast = 20:die'; do
        if [ -n "${step%:*}" ]; then printf '%s\n' "${step%:*}" | tr '|' '\n' | sed 's/ #.*//' >"$out/vr/c/vr.ini"; fi
        guard="$guard$(picture "$out/vr/c" "${step##*:}"), "
    done
    if [ "$guard" = "t on, b off, b off, o on, o on, t on, " ]; then echo "pc_picture (bad-launch guard): ok"
    else echo "pc_picture (bad-launch guard): FAILED: $guard"; fail=1; fi
    # A game that frees the runtime and loads it again (research/10 4.1, tests/pc/test_reload.c): the
    # runtime as its own image under a stand-in ntdll folder, through prospero-win's pw_wine_dl rules
    # (remote/tests/pw_dl_sim.c), with its real debug server. Pinned (bridge init, as on the console)
    # and not pinned must both pass; 0.9.18's debug server not pinned must fail, or the test is blind.
    rl="$out/reload"
    rm -rf "$rl" && mkdir -p "$rl/now/x86_64-unix" "$rl/old/x86_64-unix"
    reload_image() { # $1 the debug server's source, $2 the image
        cc -std=gnu11 -O1 -g -w -dynamiclib -DPS5XR_HOSTED=1 -DPSVR2_NULL_DEBUG_SERVER -I$rt -Itests/pc -Icore \
            -Iremote/backend -Ipc/ps5xr/third_party/openxr/include -I"$vk/include" -install_name @rpath/wineopenxr.so \
            -o "$2" $rt/xr_instance.c $rt/xr_session.c $rt/xr_gpustart.c $rt/xr_clock.c $rt/xr_prof.c $rt/xr_input.c $rt/xr_vulkan.c $rt/xr_exports.c $rt/xr_set.c $rt/xr_menu.c $rt/xr_feel.c $rt/xr_comfort.c $rt/xr_buttons.c $rt/xr_perf.c $rt/xr_frames.c $rt/xr_made.c $rt/xr_qssr.c $rt/xr_log.c \
            $rt/xr_tv.c "$1" tests/pc/psvr2_null.c tests/pc/reload_bridge.c remote/tests/mac_runtime/bridge_sim.c \
            core/*.c -L"$vk/lib" -lvulkan -Wl,-rpath,"$vk/lib" 2>&1 | grep -v 'ld: warning' || true
    }
    reload_run() { # $1 name, $2 image folder; the rest is the environment
        local name=$1 dir=$2
        shift 2
        env "$@" WINE_PS5_NTDLL_DIR="$dir" PW_PS5XR_DEBUG_PORT=$((19330 + $$ % 400)) "$out/test_reload" >"$rl/$name.log" 2>&1
    }
    cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -Iremote/backend -Ipc/ps5xr/third_party/openxr/include \
        -o "$out/test_reload" tests/pc/test_reload.c remote/tests/pw_dl_sim.c -Wl,-export_dynamic 2>&1 | grep -v 'ld: warning' || true
    reload_image $rt/xr_debug.c "$rl/now/x86_64-unix/wineopenxr.so"
    for m in pinned unpinned; do
        if [ $m = pinned ]; then reload_run $m "$rl/now"; else reload_run $m "$rl/now" GV_SIM_NO_PIN=1; fi &&
            echo "reload ($m): $(grep 'test_reload: PASS' "$rl/$m.log")" || { grep 'test_reload' "$rl/$m.log"; fail=1; }
        rm -f "$rl/now/x86_64-unix/"wineopenxr.so.image*
    done
    if git show aa64454:pc/ps5xr/runtime/src/xr_debug.c >"$rl/xr_debug_0918.c" 2>/dev/null; then
        reload_image "$rl/xr_debug_0918.c" "$rl/old/x86_64-unix/wineopenxr.so"
        if reload_run old "$rl/old" GV_SIM_NO_PIN=1; then
            echo "reload: 0.9.18's debug server passed without the pin: the test can't see the bug"; fail=1
        else
            echo "reload (0.9.18 debug server, not pinned): fails as on the console ($(grep -c 'cannot listen' "$rl/old.log") cannot listen)"
        fi
    fi
else
    echo "pc_layers: skipped (no Vulkan loader under $vk)"
fi
# OpenComposite under Wine (tests/oc): an OpenVR 2.15.6 client (Steam HL:A's shape, MSVC struct returns) against our
# openvr_api.dll and a stand-in OpenXR runtime, D3D11 through DXVK. Skipped without the built DLL
# (pc/opencomposite/build.sh) or Wine + DXVK under ~/.local/opt (tests/oc/run.sh says where they come from).
oc_wine=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
if [ -f pc/opencomposite/out/openvr_api.dll ] && [ -x "$oc_wine/bin/wine" ]; then
    OC_TEST_OUT="$out/oc" tests/oc/run.sh >"$out/oc.txt" 2>&1 && echo "oc: $(tail -1 "$out/oc.txt")" ||
        { grep -E 'FAIL|missing' "$out/oc.txt" | head -20; fail=1; }
else
    echo "oc: skipped (no pc/opencomposite/out/openvr_api.dll or no Wine at $oc_wine)"
fi
# ghostvr_jitmap.dll's parts for Quest games under Wine (tests/quest): the working set Wine lacks, Android/obb for Java
# code where Venture can't link it (Robo Recall: Unplugged 696), the StatFs and stall lines, with a real JVM when the
# Venture package's JDK is on the Mac
bash tests/quest/run.sh "$out/quest" || fail=1
# a Quest game's restart of its own process keeps its intent (quest/android/ColdRestart.java): Virtua Cop 2 VR's panel
# starting its VR activity with the VR categories (773), through the built Venture package's framework jars
bash tests/quest/restart/run.sh "$out/quest-restart" || fail=1
# a Quest game with several DEX files through the package's converter, in one JVM as on the PS5 and Venture's own way
bash tests/quest/convert/run.sh "$out/quest-convert" || fail=1
# The upscaler for DLSS, FSR and XeSS games (pc/upscale) under Wine on the Mac's GPU, with a game, stand-in AI back ends, and
# the real FSR 3.1 and OptiScaler if their packages are here (tests/win/run.sh)
bash tests/win/run.sh "$out/upscale" || fail=1
# Sony's QSSR through our own calls, and its pictures on a simulated GPU (tests/qssr): only where tests/local.env names a
# copy of its library
r=0; bash tests/qssr/run.sh || r=$?; [ $r = 0 ] || [ $r = 77 ] || fail=1
# Serious Engine's AMD GPU Services under the Mac's Wine: the games' own AGS 5.0 fails without AMD's driver, the kit's built-in answers
bash tests/win/ags/run.sh "$out/ags" | tail -3; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The 32-bit wineopenxr.dll's OpenXR conversion (pc/wineopenxr/gen_xr32.py) under Wine's WoW64, against a mock PS5XR
# reading the x86-64 structures (pc/wineopenxr/test/xr32_test.c)
if [ -x "$oc_wine/bin/wine" ] && command -v i686-w64-mingw32-gcc >/dev/null; then
    XR32_TEST_OUT="$out/xr32" pc/wineopenxr/test/run_xr32.sh >"$out/xr32.txt" 2>&1 && echo "xr32: $(tail -1 "$out/xr32.txt")" ||
        { grep -E '^FAIL|error' "$out/xr32.txt" | head -20; fail=1; }
else
    echo "xr32: skipped (no Wine at $oc_wine or no i686 mingw)"
fi
# An OpenGL game on wineopenxr.dll (pc/wineopenxr/pe/gl.h), real OpenGL and DXVK under Wine (pc/wineopenxr/test/gl_test.c)
if [ -x "$oc_wine/bin/wine" ] && [ -f "${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}/d3d11.dll" ]; then
    GL_TEST_OUT="$out/gl" pc/wineopenxr/test/run_gl.sh >"$out/gl.txt" 2>&1 && echo "gl: $(tail -1 "$out/gl.txt")" ||
        { grep -E '^FAIL|error' "$out/gl.txt" | head -20; fail=1; }
else
    echo "gl: skipped (no Wine at $oc_wine or no DXVK)"
fi
# What the game itself has of the gamepad, in REFramework's log (pc/refw/ps5vr_settings.lua, 742), its Lua API played
if command -v lua >/dev/null; then lua tests/refw/test_ps5vr_settings.lua pc/refw/ps5vr_settings.lua || fail=1
else echo "ps5vr_settings: skipped (no lua)"; fi
# What our REFramework script sets in an RE Engine game, and what it must leave to the player (tests/refw/settings_test.lua)
if command -v lua >/dev/null; then
    lua tests/refw/settings_test.lua >"$out/refw-settings.txt" 2>&1 && tail -1 "$out/refw-settings.txt" ||
        { grep -E '^FAIL|lua:' "$out/refw-settings.txt" | head -20; fail=1; }
else
    echo "settings script: skipped (no lua)"
fi
# RE7 VR Reloaded's scripts made cheaper on the console, with the same answers: hooks and hands (reloaded), the small helpers
# (helpers), what is looked up once a frame (frame)
if command -v lua >/dev/null; then
    for t in reloaded helpers frame; do
        lua "tests/refw/${t}_test.lua" >"$out/refw-$t.txt" 2>&1 && tail -1 "$out/refw-$t.txt" ||
            { grep -E '^FAIL|lua:' "$out/refw-$t.txt" | head -20; fail=1; }
    done
fi
# Our REFramework plugin (pc/refw/gvr_window.c, REFramework's menu in the headset, w27) under Wine with Wine's D3D12
if [ -x "$oc_wine/bin/wine" ]; then
    r=0; REFW_TEST_OUT="$out/refw" tests/refw/run.sh >"$out/refw.txt" 2>&1 || r=$?
    if [ $r = 77 ]; then echo "gvr_window: skipped ($(grep SKIP "$out/refw.txt"))"; elif [ $r = 0 ]; then echo "$(tail -1 "$out/refw.txt")"
    else grep -E '^FAIL|error' "$out/refw.txt" | head -20; fail=1; fi
else
    echo "gvr_window: skipped (no Wine at $oc_wine)"
fi
# Large textures a size smaller when memory runs low (pc/wineopenxr/pe/texfit.h), on DXVK under Wine, 64- and 32-bit
if [ -x "$oc_wine/bin/wine" ] && command -v i686-w64-mingw32-gcc >/dev/null &&
    [ -f "${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}/d3d11.dll" ]; then
    TEXFIT_TEST_OUT="$out/texfit" pc/wineopenxr/test/run_texfit.sh >"$out/texfit.txt" 2>&1 && echo "$(tail -1 "$out/texfit.txt")" ||
        { grep -E '^FAIL|error' "$out/texfit.txt" | head -20; fail=1; }
else
    echo "texfit: skipped (no Wine at $oc_wine, no i686 mingw or no DXVK)"
fi
# A game that starts VR, ends it and starts it again: the OpenXR loader frees wineopenxr.dll in between (Duck Season, /gvr 677)
if [ -x "$oc_wine/bin/wine" ] && command -v i686-w64-mingw32-gcc >/dev/null &&
    [ -f "${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}/d3d11.dll" ]; then
    UNLOAD_TEST_OUT="$out/unload" pc/wineopenxr/test/run_unload.sh >"$out/unload.txt" 2>&1 && grep '^unload ' "$out/unload.txt" ||
        { grep -E '^FAIL|error' "$out/unload.txt" | head -20; fail=1; }
else
    echo "unload: skipped (no Wine at $oc_wine, no i686 mingw or no DXVK)"
fi
# A game's Vulkan device the GPU refuses: wineopenxr names the extensions it doesn't offer (Gorilla Tag 704)
if [ -x "$oc_wine/bin/wine" ] && command -v x86_64-w64-mingw32-gcc >/dev/null; then
    DEVEXT_TEST_OUT="$out/devext" pc/wineopenxr/test/run_devext.sh >"$out/devext.txt" 2>&1 && grep '^devext: 0 failed' "$out/devext.txt" ||
        { grep -E '^FAIL|error|devext:' "$out/devext.txt" | head -20; fail=1; }
else
    echo "devext: skipped (no Wine at $oc_wine or no mingw)"
fi
# A fault the game's own handler catches: wineopenxr logs what the address was before any handler of the game's sees it
# (pc/wineopenxr/pe/faultnote.h, G-Rebels 712)
if [ -x "$oc_wine/bin/wine" ] && command -v x86_64-w64-mingw32-gcc >/dev/null; then
    FAULT_TEST_OUT="$out/fault" pc/wineopenxr/test/run_fault.sh >"$out/fault.txt" 2>&1 && grep '^fault: 0 failed' "$out/fault.txt" ||
        { grep -E '^FAIL|error|fault:' "$out/fault.txt" | head -20; fail=1; }
else
    echo "fault: skipped (no Wine at $oc_wine or no mingw)"
fi
# What holds the game process's own memory when the console's runs low (pc/wineopenxr/pe/memnote.h, HL:A 744)
if [ -x "$oc_wine/bin/wine" ] && command -v x86_64-w64-mingw32-gcc >/dev/null && command -v i686-w64-mingw32-gcc >/dev/null; then
    MEMNOTE_TEST_OUT="$out/memnote" pc/wineopenxr/test/run_memnote.sh >"$out/memnote.txt" 2>&1 &&
        [ "$(grep -c '^memnote (.*-bit): [0-9]* checks, 0 failed' "$out/memnote.txt")" = 2 ] && grep '^memnote' "$out/memnote.txt" ||
        { grep -E '^FAIL|error|^memnote' "$out/memnote.txt" | head -20; fail=1; }
else
    echo "memnote: skipped (no Wine at $oc_wine or no mingw)"
fi
# uevr_loader under Wine (tests/uevr_loader): the backend still loads after the window, and the watch names the module
# that owns the game window's procedure, the modules loaded after UEVR and UEVR's log going quiet (Returnal 374).
if [ -x "$oc_wine/bin/wine" ] && command -v x86_64-w64-mingw32-gcc >/dev/null; then
    UEVR_LOADER_TEST_OUT="$out/uevr_loader" tests/uevr_loader/run.sh >"$out/uevr_loader.txt" 2>&1 &&
        echo "uevr_loader: $(tail -1 "$out/uevr_loader.txt")" || { grep -E 'FAIL' "$out/uevr_loader.txt" | head -20; fail=1; }
else
    echo "uevr_loader: skipped (no Wine at $oc_wine or no MinGW-w64)"
fi
# winebus's PS5 bus with the special controllers (tests/winebus): wheels, flight sticks and a guitar on a
# stand-in libScePad, read as Wine's DirectInput reads them. Needs pc/winebus/build_unix.sh's tree.
if [ -f pc/winebus/out/src/dlls/winebus.sys/bus_ps5.c ]; then
    WINEBUS_TEST_OUT="$out/winebus" tests/winebus/run.sh >"$out/winebus.txt" 2>&1 && echo "winebus: $(tail -1 "$out/winebus.txt")" ||
        { grep -E 'FAIL|error' "$out/winebus.txt" | head -20; fail=1; }
else
    echo "winebus: skipped (no pc/winebus/out/src: pc/winebus/build_unix.sh pc/winebus/out)"
fi
# The app: catalog rules, VR method detection over tests/app/samples, the entry and tile data, the
# R.E.A.L. VR, UEVR and community-mod install steps, and the shell title's real start-up code against entry.ini files (needs
# pc/prospero-win, deps.sh).
python3 tests/app/test_catalog.py || fail=1
node --no-warnings tests/app/test_detect.mjs || fail=1
node --no-warnings tests/app/test_tiles.mjs || fail=1
# Twilight Loft: off until it's turned on, and the TV app untouched by it
tests/app/run_loft.sh >"$out/loft.txt" 2>&1 && tail -1 "$out/loft.txt" || { cat "$out/loft.txt"; fail=1; }
node --no-warnings tests/app/test_space.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_picture.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_vrset.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# one eye at a time: UEVR's and REFramework's own switch with the setting (eyes.js)
node --no-warnings tests/app/test_eyes.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# First person: RE2's and RE3's REFramework view, kept in third person when the player turns it off (firstperson.js)
node --no-warnings tests/app/test_firstperson.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# the Graphics settings: one table with core/engine_gfx.h, UEVR's script and an Unreal game's own Engine.ini
node --no-warnings tests/app/test_graphics.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_buttons.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_titlesettings.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_entry.mjs || fail=1
node --no-warnings tests/app/test_steamonline.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_reports.mjs || fail=1
node --no-warnings tests/app/test_report_runs.mjs || fail=1 # runs.txt: the runs before the one sent (720)
node --no-warnings tests/app/test_run_marks.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1 # a run's mark, and what waits for the next run (813)
node --no-warnings tests/app/test_mod_logs.mjs || fail=1 # a VR mod's own logs and settings, a KEX game's, the sizes a run drew at (Turok 2 761)
node --no-warnings tests/app/test_report_search.mjs || fail=1 # a PS4 report with no run found: search.txt (DOOM 3 VR w30)
node --no-warnings tests/app/test_net.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_confirm.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_tgovr.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_titlemods.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_community.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_sharefix.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_jobs.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_steamversions.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_handangle.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# how much of the headset's width a PC game draws: Borderlands 2 VR's crosshair (690, 699)
node --no-warnings tests/app/test_picturewidth.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_textures.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_console.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_fixes.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_update.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_home_tune.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
python3 -I tests/app/test_compat_server.py | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The community mods' feed, download counts and pages (tools/gvr_mods.py)
python3 -I tests/app/test_gvr_mods.py | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# ghostvr.json, what a maker writes: the app's own rules, the release's files, what may never be in a mod (tools/gvr_recipes.py)
python3 -I tests/app/test_gvr_recipes.py | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# PS5 game file mods: the pack (tools/gvmod.py), the console's side (engine/gv_mod.h) and the app's (data/ps5files.js)
python3 -I tests/app/test_gvmod.py | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The kit for mod makers (tools/make_kit.py): builds on its own, its sample draws what the null headset sees
python3 tests/test_kit.py || fail=1
node --no-warnings tests/app/test_ps5files.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# A mod that is an app of its own (MCVR, BotW VR): install, update in place, Remove, its banner (data/apps.js, the real gv-tool)
node --no-warnings tests/app/test_apps.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# What makers send in: checks, review cards, who may tick what, updates, a player's fix (tools/gvr_desk.py)
python3 -I tests/app/test_gvr_desk.py | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The buttons under #rules on Discord: the popups, the role they give, what /gvr says about a game (tools/gvr_rules.py)
python3 -I tests/app/test_gvr_rules.py | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Everyone whose commits are in a release is named by it (tools/contributors.py)
python3 -I tests/app/test_contributors.py | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_realvr.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_uevr.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/uevr_ac7/run.sh >"$out/uevr_ac7.txt" 2>&1 || { grep FAIL "$out/uevr_ac7.txt"; fail=1; }
tail -1 "$out/uevr_ac7.txt"
node --no-warnings tests/app/test_mods.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Nexus Mods: where a download's files go, then the whole way from the sign-in to a mod in each kind of game and out again
node --no-warnings tests/app/test_nexuslayout.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_nexus.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# every helper starts on every firmware we name (engine/helper_sdk.json): the check, the SDK, the kit zips, the app's build
python3 -I tests/engine/test_helper_sdk.py 2>/dev/null | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
bash tests/engine/test_nexus_sso.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
bash tests/engine/test_api_xr.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_refw.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_quest.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# a Quest game's own data folders beside its APK, through kit012's link code (Port0r's Virtua Cop 647)
node --no-warnings tests/app/test_quest_storage.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_custom.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# The interface's own logic, over the real catalog: orders and filters, typing and search, what the pages show, 1.4.16's saved state
node --no-warnings tests/app/test_catalogviews.mjs | grep -E '^ℹ (pass|fail)' | xargs; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_typing.mjs | grep -E '^ℹ (pass|fail)' | xargs; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_pages.mjs | grep -E '^ℹ (pass|fail)' | xargs; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/app/test_tool_copy.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# a 7z the app refuses for memory, unpacked in gv-tool as it is read (engine/gv_unpack7z.c; OptiScaler for the upscaler, 769)
tests/app/test_tool_unpack7z.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_unpack_fallback.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# a PC game added and started on 14.23, where the app, gv-tool and the game are users who can't override one another
# (tests/fw1423/owners.c): fails as the console did 12-24 before the fix; needs a built kit, else skipped (2)
tests/fw1423/run.sh | tail -1; case "${PIPESTATUS[0]}" in 0|2) ;; *) fail=1 ;; esac
# and TGOVR's folder there, written by the app and by TGOVR (issue 20)
tests/fw1423/tgovr.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/app/test_tool_api.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/app/test_tool_unbind.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# a program reads its own memory through a handle on itself (kernelbase.dll, GizmoVR 537), under the Mac's Wine 11
tests/app/test_tool_ownmem.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# ntdll.dll's calls into Wine's Unix half go through a stub code scans don't follow (engine/gv_unixcall.h, RESIDENT EVIL 7 533)
tests/app/test_tool_unixcall.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# a picked shortcut or .bat: its program and launch arguments (Discord suggestion 1572174627155873842)
tests/app/test_tool_lnk.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_launchfile.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/app/test_tool_crashes.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/app/test_tool_titles.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
tests/app/test_tool_shots.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
node --no-warnings tests/app/test_evidence.mjs | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
[ -e pc/prospero-win ] && { tests/app/test_shell_entry.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1; }
# the DLC installed in a game's folder and the player's own configs.app.ini, through every patch build_title.sh applies (Gal*Gun 2 692)
[ -e pc/prospero-win ] && { tests/app/test_shell_dlc.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1; }
# a game Playden signed in to its publisher runs as Playden's user (patch 0026), what a game's store writes in the registry
# (0027), and the files Titanfall 2 VR makes from the player's own archives (gv-tool vpkpatch; Ghost-VR issue 27)
tests/app/test_shell_app_user.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
sed -n '/^+static int tile_reg_text/,/^+}/p;/^+static int tile_reg_set/,/^+}/p' pc/vrtitle/patches/0027-registry-values.patch | sed 's/^+//' > "$out/reg_set.inc"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" -o "$out/test_reg_set" tests/pc/test_reg_set.c && "$out/test_reg_set" || fail=1
tests/app/test_tool_vpkpatch.sh | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# M7: the firmware tables against the decrypted libraries on this Mac (GVR_FW_DUMPS), and gv-tool's NIDs.
python3 -I tests/fw/test_firmware.py | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# Playden's Steam tests on the port (engine/playden). GV_STEAM_LIVE=1 also talks to the real Steam.
tests/steam/run.sh | tail -6; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
[ -e tests/gvrauto ] && { python3 tests/gvrauto/test_run.py | tail -1; [ "${PIPESTATUS[0]}" = 0 ] || fail=1; }
exit $fail
