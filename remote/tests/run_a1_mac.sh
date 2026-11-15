#!/bin/sh
# A1: the real WiVRn v26.9 client (Quest 3 stand-in) against our server
# connection code (tests/server_mac), end to end on the Mac:
# mDNS discovery -> autoconnect -> handshake -> headset_info -> stream packets.
#   remote/tests/run_a1_mac.sh [paired|noenc|pin|session] [seconds]
# paired (default): the stand-in's key is pre-trusted, real crypto, no PIN UI.
# session (A2): paired, then the session loop (timesync, tracking control,
# head prediction scored against the client's samples; GV_AHEAD_MS, default 40).
# GV_CLIENT_REFRESH=120 GV_CLIENT_FPS_DIVIDER=2: the Quest 3 profile (60 fps at 120 Hz).
# stream (A3): session + video (GV_HEVC=1 for HEVC, GV_KEYINT=N periodic IDR,
# GV_AVCAP2=1 encoder behaves like Avcap2, GV_DROP=N drops N per mille of shards,
# GV_REPLAY=FILE.h264|.h265 sends recorded Avcap2 access units instead, enc_replay,
# GV_SBS=1 Path B: both eyes side by side in stream 0, patch 0001):
# the client must reach "Stream scene ready", every sent byte must decode
# cleanly (ffmpeg -xerror), and the stand-in keeps a few shown frames
# (build/mac/a1/shown/*.ppm) to look at.
# pattern (A5): no server_mac; tests/xr_pattern, a game stand-in on PS5XR with the
# WiVRn remote backend, is the server. The shown frames must carry each eye's
# own half and the pattern's colour patches exactly (range and matrix right).
# GV_A1_STOCK=1 (pattern): the stock protocol both ways, the Stream from PC
# direction: the server is xr_pattern built on the client tree (build_mac.sh stock:
# per-eye streams, full range) as a PC running the stock WiVRn server, and the
# client is the client tree's build (GV_WIVRN_PATCHES=client).
# noenc: the server answers encryption_disabled.
# pin: unknown headset, the server waits for the PIN (needs typing; manual).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
GV=$(cd "$HERE/../.." && pwd)
B=$GV/remote/build/mac
MODE=${1:-paired}
SECS=${2:-25}
OUT=$B/a1
mkdir -p "$OUT"
SB=$B
if [ "${GV_A1_STOCK:-0}" = 1 ]; then
	"$GV/remote/build_mac.sh" stock 2>&1 | grep -v "ld: warning" | grep -v "^built" || true
	SB=$GV/remote/build/mac-stock
	export GV_WIVRN_PATCHES=client
else
	"$GV/remote/build_mac.sh" build 2>&1 | grep -v "ld: warning" | grep -v "^built" || true
fi

CHOME=${GV_CLIENT_HOME:-$B/client-home}
CFG=$CHOME/.config/wivrn
mkdir -p "$CFG"
# No first-run microphone prompt; the rest of the client's defaults stay.
# Written compact like the client writes it: the Mac build's simdjson crashes
# (bad free in ~dom_parser_implementation) on the same file with spaces.
python3 - "$CFG/client.json" <<'EOF'
import json, os, sys
p = sys.argv[1]
c = json.load(open(p)) if os.path.exists(p) else {}
c["first_run"] = False
# GV_CLIENT_REFRESH / GV_CLIENT_FPS_DIVIDER: the headset's choice (Quest 3 profile: 120 and 2)
if os.environ.get("GV_CLIENT_REFRESH"):
    c["preferred_refresh_rate"] = float(os.environ["GV_CLIENT_REFRESH"])
if os.environ.get("GV_CLIENT_FPS_DIVIDER"):
    c["fps_divider"] = int(os.environ["GV_CLIENT_FPS_DIVIDER"])
open(p, "w").write(json.dumps(c, separators=(",", ":")))
EOF

rm -f "$OUT/known_keys" "$OUT"/client-$MODE-*.log
set -- --secs $((SECS + 5)) --keys "$OUT/known_keys"
case $MODE in
pattern)
	[ -f "$CFG/private_key.pem" ] || "$HERE/run_client_mac.sh" 8 >/dev/null
	rm -rf "$OUT/shown" && mkdir -p "$OUT/shown"
	export GV_Q3_DUMP_DIR="$OUT/shown" GV_Q3_DUMP_EVERY=${GV_Q3_DUMP_EVERY:-300}
	export GV_AUDIO_PROBE=1 # the stand-in reports a speaker and logs what it gets
	export GV_REMOTE_TRUST_PEM="$CFG/private_key.pem" GV_REMOTE_KEYS="$OUT/remote-keys.json" GV_REMOTE_WAIT_MS=30000
	# the game outlives the client, so every frame it shows is a streamed one
	# GV_A1_SESSIONS=N: N headset sessions in a row against the same game (Earth crashed after its
	# second one on the console, 11-13); the game must outlive them all
	export GV_PATTERN_SECS=$(( (SECS + 13) * ${GV_A1_SESSIONS:-1} ))
	export GV_CAPSIM_BARCODE=1 # GV_REMOTE_CAPSIM=1: check every capture's pairing by its barcode
	# as Ghost VR's PC tiles do (src/data/entry.js): the game's window gets headless swapchains.
	# On the console Mesa then makes every swapchain on the game's device headless, so PS5XR's TV
	# output must not use that device (xr_tv.c); the Mac TV simulation applies the same rule.
	export MESA_VK_WSI_HEADLESS_SWAPCHAIN=${MESA_VK_WSI_HEADLESS_SWAPCHAIN:-true}
	# the pattern draws at the stand-in Quest 3's render size (foveation: the middle of the
	# stream is 1:1 with it), or 1:1 at the stream's size with foveation off and a simulated TV
	if [ "${GV_REMOTE_FOVEATION:-1}" != 0 ] && [ "${GV_A1_STOCK:-0}" = 1 ]; then export GV_PATTERN_EYE=2400x2448 # PS VR2: 2000 x 1.2
	elif [ "${GV_REMOTE_FOVEATION:-1}" != 0 ]; then export GV_PATTERN_EYE=2476x2649
	else case ${PS5XR_TV_MODE:-} in 3840x2160) export GV_PATTERN_EYE=1920x2160 ;; 2560x1440) export GV_PATTERN_EYE=1280x1440 ;;
	1920x1080) export GV_PATTERN_EYE=960x1080 ;; esac; fi
	GV_SBS=1 ;;
paired | session | stream)
	if [ ! -f "$CFG/private_key.pem" ]; then
		echo "a1: no client key yet, running the client once to make it"
		"$HERE/run_client_mac.sh" 8 >/dev/null
	fi
	set -- "$@" --trust-pem "$CFG/private_key.pem" --no-pairing
	[ "$MODE" != paired ] && set -- "$@" --session --ahead "${GV_AHEAD_MS:-40}"
	if [ "$MODE" = stream ]; then
		rm -rf "$OUT/video" "$OUT/shown" && mkdir -p "$OUT/video" "$OUT/shown"
		set -- "$@" --stream --dump "$OUT/video/sent" --keyint "${GV_KEYINT:-0}"
		[ "${GV_HEVC:-0}" = 1 ] && set -- "$@" --hevc
		[ "${GV_AVCAP2:-0}" = 1 ] && set -- "$@" --avcap2
		[ -n "${GV_DROP:-}" ] && set -- "$@" --drop "$GV_DROP"
		[ "${GV_SBS:-0}" = 1 ] && set -- "$@" --sbs
		if [ -n "${GV_REPLAY:-}" ]; then
			size=$(ffprobe -v error -select_streams v -show_entries stream=width,height -of csv=s=x:p=0 "$GV_REPLAY")
			set -- "$@" --replay "$GV_REPLAY" --replay-size "$size"
		fi
		export GV_Q3_DUMP_DIR="$OUT/shown" GV_Q3_DUMP_EVERY=${GV_Q3_DUMP_EVERY:-600}
	fi ;;
noenc) set -- "$@" --no-encryption ;;
pin) ;;
*) echo "mode: paired | noenc | pin" >&2; exit 2 ;;
esac

if [ "$MODE" = pattern ]; then
	# the dispatch build picks the remote backend the way a tile does (PW_GV_REMOTE from entry.ini)
	[ "${GV_PATTERN_BIN:-xr_pattern}" = xr_pattern ] || export PW_GV_REMOTE=${PW_GV_REMOTE:-1}
	# xr_pattern_unload loads the runtime image from here, as Wine does from the ntdll directory
	export WINE_PS5_NTDLL_DIR=${WINE_PS5_NTDLL_DIR:-$B/tests/x86_64-unix}
	if [ "${GV_A1_RESTART:-0}" = 1 ]; then
		# the server goes away mid-session and comes back: the first game runs a third of the
		# client's time, a second one starts right after it; the client must stream from both
		(
			GV_PATTERN_SECS=$((SECS / 3)) "$SB/tests/${GV_PATTERN_BIN:-xr_pattern}" >"$OUT/server-$MODE-first.log" 2>&1
			GV_PATTERN_SECS=$((SECS * 2 / 3 + 8)) "$SB/tests/${GV_PATTERN_BIN:-xr_pattern}" >"$OUT/server-$MODE.log" 2>&1
		) &
	else
		"$SB/tests/${GV_PATTERN_BIN:-xr_pattern}" >"$OUT/server-$MODE.log" 2>&1 &
	fi
else
	"$B/tests/server_mac" "$@" >"$OUT/server-$MODE.log" 2>&1 &
fi
spid=$!
sleep 1
WIVRN_AUTOCONNECT=1 GV_CLIENT_LOG="$OUT/client-$MODE.log" "$HERE/run_client_mac.sh" "$SECS"
sessions_ok=1
n=1
while [ "$n" -lt "${GV_A1_SESSIONS:-1}" ]; do
	n=$((n + 1))
	sleep 5
	echo "a1: headset session $n"
	WIVRN_AUTOCONNECT=1 GV_CLIENT_LOG="$OUT/client-$MODE-$n.log" GV_Q3_DUMP_DIR= "$HERE/run_client_mac.sh" "$SECS" >/dev/null 2>&1 || true
	if grep -q "Stream scene ready" "$OUT/client-$MODE-$n.log"; then echo "client session $n: stream scene ready"; else
		echo "client session $n: never reached the stream scene"; sessions_ok=0; fi
	kill -0 $spid 2>/dev/null || { echo "a1: the game died after headset session $((n - 1))"; sessions_ok=0; break; }
done
set +e
wait $spid
rc=$?
set -e
cat "$OUT/server-$MODE.log"
echo "--- client"
grep -iE "connect|handshake|encryption|pin|error|stream|server" "$OUT/client-$MODE.log" | grep -v "^\s*$" | head -30
extra_ok=$sessions_ok
if [ "${GV_A1_SESSIONS:-1}" -gt 1 ]; then
	left=$(grep -c "remote: headset left" "$OUT/server-$MODE.log" || true)
	echo "headset sessions that ended cleanly: $left of ${GV_A1_SESSIONS}"
	[ "$left" -ge "$GV_A1_SESSIONS" ] || extra_ok=0
fi
if [ "$MODE" = pattern ]; then
	if grep -q "Stream scene ready" "$OUT/client-$MODE.log"; then echo "client: stream scene ready"; else
		echo "client: never reached the stream scene"; extra_ok=0; fi
	if [ "${GV_A1_RESTART:-0}" = 1 ]; then
		n=$(grep -c "Stream scene ready" "$OUT/client-$MODE.log" || true)
		echo "server restart: the client reached the stream scene $n times (2 wanted)"
		grep -q 'remote: headset "' "$OUT/server-$MODE-first.log" || { echo "server restart: the first game saw no headset"; extra_ok=0; }
		[ "$n" -ge 2 ] || extra_ok=0
	fi
	if grep -q "PS5 decoder: stream" "$OUT/client-$MODE.log"; then
		# the PS5 client's decoders: what each did, and nothing refused for want of a queue
		grep "PS5 decoder: stream [01] done" "$OUT/client-$MODE.log" | sed 's/.*PS5 decoder: /decoder: /' | tail -4
		if grep -q "no reserved compute queue\|AllocateComputeQueue after" "$OUT/client-$MODE.log"; then
			echo "decoder: a decoder found no compute queue"; extra_ok=0; fi
	fi
	lobby=0
	[ "${GV_A1_RESTART:-0}" = 1 ] && lobby=2
	shown=$(ls "$OUT"/shown/*.ppm 2>/dev/null)
	# GV_PATTERN_PROBE: the headset reaches the stream scene while the game is still in its probe instance
	# (and, with unload, its pause before loading the runtime again), so the first dump is the waiting picture
	[ -n "${GV_PATTERN_PROBE:-}" ] && shown=$(echo "$shown" | tail -n +2)
	# shellcheck disable=SC2086
	python3 -I "$HERE/check_shown_eyes.py" --patches --allow-lobby $lobby $shown || extra_ok=0
	# every trigger press the game saw came back as a haptic pulse on the headset
	pr=$(sed -n 's/.*trigger presses \([0-9]*\) \/ \([0-9]*\).*/\1 \2/p' "$OUT/server-$MODE.log")
	# every session's client log (GV_A1_SESSIONS: the game counts presses over all of them)
	hl=$(cat "$OUT/client-$MODE.log" "$OUT"/client-$MODE-*.log 2>/dev/null | grep -c -E "(quest3|psvr2): haptic left" || true)
	hr=$(cat "$OUT/client-$MODE.log" "$OUT"/client-$MODE-*.log 2>/dev/null | grep -c -E "(quest3|psvr2): haptic right" || true)
	echo "haptics on the headset: left $hl, right $hr (presses seen by the game: $pr)"
	if [ "${GV_REMOTE_CAPSIM:-0}" = 1 ] || [ "${GV_REMOTE_CAPTURE_HELPER:-0}" = 1 ]; then
		# capture encoder: at least 99% of captures paired with the frame they show
		# the counts add up over the headset sessions: the last line holds all of them
		pw=$(sed -n 's/.*paired with the frame they show: \([0-9]*\) right, \([0-9]*\) wrong.*/\1 \2/p' "$OUT/server-$MODE.log" | tail -1)
		echo "capture pairing (right wrong): ${pw:-none}"
		set -- $pw
		[ "${1:-0}" -gt 100 ] && [ $(( ${2:-1} * 100 )) -le "${1:-0}" ] || extra_ok=0
	fi
	# sound: the probe's seconds after the first must carry ~48000 frames of the 440 Hz tone
	grep "audio probe:" "$OUT/client-$MODE.log" | sed 's/.*audio probe: //' | head -40 > "$OUT/audio-probe.txt" || true
	ag=$(awk '/frames\/s/ {n++; if (n > 1 && $1 > 45600 && $1 < 50400 && $6 > 435 && $6 < 445) g++} END {print g + 0 " of " (n > 1 ? n - 1 : 0)}' "$OUT/audio-probe.txt")
	echo "sound on the headset: $ag seconds right ($(sed -n 3p "$OUT/audio-probe.txt"))"
	set -- $ag
	[ "${1:-0}" -ge 5 ] && [ $(( ${1:-0} * 10 )) -ge $(( ${3:-1} * 8 )) ] || extra_ok=0
	# GV_PATTERN_PROBE=unload: the game freed the runtime and the stream server's image had to stay
	if [ "${GV_PATTERN_PROBE:-}" = unload ]; then
		if grep -q "remote: runtime pinned" "$OUT/server-$MODE.log" && grep -q "pattern: the game loaded the runtime again" "$OUT/server-$MODE.log" &&
			! grep -q "pw-sim: unloaded" "$OUT/server-$MODE.log"; then echo "runtime freed by the game: stayed loaded, stream went on"
		else echo "runtime freed by the game: the stream server's code went away"; extra_ok=0; fi
	fi
	# the PS5 client's speaker (sceAudioOut simulation) also says how much of what played was
	# an underrun's silence: at most 5% after the first second
	if grep -q "silent .* ms" "$OUT/audio-probe.txt"; then
		sil=$(awk '/silent/ {n++; if (n > 1) {s += $(NF - 1); t += 1000}} END {printf "%d %d", s, t}' "$OUT/audio-probe.txt")
		set -- $sil
		echo "sound gaps (underruns): ${1} ms of ${2} ms played"
		[ $(( ${1:-0} * 20 )) -le "${2:-0}" ] || extra_ok=0
	fi
	set -- $pr
	{ [ "$hl" -ge 1 ] && [ "$hr" -ge 1 ] && [ "$hl" -ge $(( ${1:-0} - 1 )) ] && [ "$hr" -ge $(( ${2:-0} - 1 )) ]; } || extra_ok=0
fi
if [ "$MODE" = stream ]; then
	if grep -q "Stream scene ready" "$OUT/client-$MODE.log"; then echo "client: stream scene ready"; else
		echo "client: never reached the stream scene"; extra_ok=0; fi
	sent="$OUT/video/sent-0.*"
	[ "${GV_SBS:-0}" = 1 ] || sent="$sent $OUT/video/sent-1.*"
	# shellcheck disable=SC2086
	for f in $sent; do
		[ -s "$f" ] || { echo "decode: $f empty"; extra_ok=0; continue; }
		if errs=$(ffmpeg -hide_banner -v error -xerror -err_detect explode -i "$f" -f null - 2>&1) && [ -z "$errs" ]; then
			n=$(ffprobe -v error -count_frames -select_streams v:0 -show_entries stream=nb_read_frames,width,height,profile -of csv=p=0 "$f")
			echo "decode: $(basename "$f") clean ($n)"
		else
			echo "decode: $(basename "$f") ERRORS: $(echo "$errs" | head -3)"; extra_ok=0
		fi
	done
	if [ "${GV_SBS:-0}" = 1 ] && [ -z "${GV_REPLAY:-}" ]; then
		# Path B: each eye must show its own half of the picture
		python3 -I "$HERE/check_shown_eyes.py" "$OUT"/shown/*.ppm || extra_ok=0
	fi
	grep -iE "decoder|error|exception" "$OUT/client-$MODE.log" | grep -v "DNS-DS" | head -5
	echo "shown frames kept: $(ls "$OUT/shown" | wc -l | tr -d ' ')"
fi
if [ $rc = 0 ] && [ $extra_ok = 1 ] && grep -qE "server: headset_info|remote: headset \"" "$OUT/server-$MODE.log" &&
	{ [ "$MODE" = paired ] || [ "$MODE" = noenc ] || [ "$MODE" = pattern ] || grep -q "server: session PASS" "$OUT/server-$MODE.log"; }; then
	echo "A1 $MODE: PASS"
else
	echo "A1 $MODE: FAIL (server exit $rc)"
	exit 1
fi
