#!/bin/sh
# Pairing through the real client (the Quest 3 stand-in) against the real
# backend (tests/xr_pattern: a game on PS5XR with the remote backend), with the
# files the Ghost VR app shares with it as on the console (remote_settings.h):
# remote.ini (PIN, pairing window), known_keys, status.json. Each headset is its
# own client home, so its own key.
#   remote/tests/run_pairing_mac.sh [case ...]     (default: all, in order)
# first      nothing paired: headset A pairs with the PIN and streams
#            (wivrn://:PIN@host, the path a link takes on Android; patch 0004)
# reconnect  headset A again, found by mDNS, no PIN asked
# closed     headset B finds the PS5 by mDNS while pairing is closed
#            (one headset paired, no window): refused, nothing added
# wrong      "Pair another headset" open, headset C types a wrong PIN: refused,
#            counted, nothing added
# window     the window still open, headset C with the right PIN: paired, and
#            the window closes (remote.ini pair_until = 0)
# lockout    window open, headset D types 5 wrong PINs in one game run: pairing
#            closes, a 6th try with the right PIN is refused too
# GV_A1_STOCK=1: the Stream from PC direction, the PS5 client (client tree, PS VR2
# stand-in) against the stock-protocol server (build_mac.sh stock).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
GV=$(cd "$HERE/../.." && pwd)
B=$GV/remote/build/mac
D=$B/pairing
PIN=318604
CASES=${*:-first reconnect closed wrong window lockout}
SB=$B
if [ "${GV_A1_STOCK:-0}" = 1 ]; then
	"$GV/remote/build_mac.sh" stock 2>&1 | grep -v "ld: warning" | grep -v "^built" || true
	SB=$GV/remote/build/mac-stock
	D=$B/pairing-stock
	export GV_WIVRN_PATCHES=client
else
	"$GV/remote/build_mac.sh" build 2>&1 | grep -v "ld: warning" | grep -v "^built" || true
fi

case " $CASES " in *" first "*)
	rm -rf "$D" ;;
esac
mkdir -p "$D"
[ -f "$D/remote.ini" ] || printf '# Ghost VR: Stream to headset (test)\npin = %s\npair_until = 0\n' "$PIN" >"$D/remote.ini"
export GV_REMOTE_CONF=$D/remote.ini GV_REMOTE_STATUS=$D/status.json GV_REMOTE_KEYS=$D/known_keys

headset() { # name: a client home with no first-run prompt
	h=$D/headset-$1
	mkdir -p "$h/.config/wivrn"
	[ -f "$h/.config/wivrn/client.json" ] || printf '{"first_run":false}' >"$h/.config/wivrn/client.json"
	echo "$h"
}

window() { # open "Pair another headset" for 10 minutes, as the app does
	python3 -I - "$D/remote.ini" <<'EOF'
import re, sys, time
p = sys.argv[1]
t = open(p).read()
t = re.sub(r'^pair_until\s*=.*$', f'pair_until = {int(time.time()) + 600}', t, flags=re.M)
open(p, 'w').write(t)
EOF
}

server() { # name seconds: the game stand-in, waiting up to that long for a headset
	export GV_PATTERN_SECS=$2 GV_REMOTE_WAIT_MS=$(($2 * 1000))
	"$SB/tests/xr_pattern" >"$D/server-$1.log" 2>&1 &
	spid=$!
	sleep 1
}

client() { # name headset seconds [uri]
	if [ -n "${4:-}" ]; then
		WIVRN_SERVER_URI=$4 GV_CLIENT_HOME=$(headset "$2") GV_CLIENT_LOG=$D/client-$1.log "$HERE/run_client_mac.sh" "$3" >/dev/null
	else
		WIVRN_AUTOCONNECT=1 GV_CLIENT_HOME=$(headset "$2") GV_CLIENT_LOG=$D/client-$1.log "$HERE/run_client_mac.sh" "$3" >/dev/null
	fi
}

finish() { wait "$spid" 2>/dev/null || true; }

ok=1
check() { # name python-expression over st (status.json), keys (lines), keys0 (count before the case), ini, log
	if KEYS0=$keys0 python3 -I - "$D" "$1" "$2" <<'EOF'
import json, sys
d, name, expr = sys.argv[1:4]
st = json.load(open(f'{d}/status.json'))
keys = [l for l in open(f'{d}/known_keys').read().splitlines() if l.strip()] if __import__('os').path.exists(f'{d}/known_keys') else []
ini = dict((k.strip(), v.strip()) for k, v in (l.split('=', 1) for l in open(f'{d}/remote.ini') if '=' in l and not l.startswith('#')))
log = open(f'{d}/server-{name}.log').read()
keys0 = int(__import__('os').environ['KEYS0'])
ok = eval(expr)
print(f'  {"ok  " if ok else "FAIL"} {expr}')
sys.exit(0 if ok else 1)
EOF
	then :; else ok=0; fi
}

for c in $CASES; do
	echo "--- $c"
	keys0=$(grep -c . "$D/known_keys" 2>/dev/null || true)
	keys0=${keys0:-0}
	case $c in
	first)
		server first 30
		client first a 22 "wivrn://:$PIN@127.0.0.1:9757"
		finish
		grep -E "remote: (\"|headset)" "$D/server-first.log" | head -6
		check first "'paired (first)' in log"
		check first "keys0 == 0 and len(keys) == 1"
		check first "st['paired_now'] is True and st['sessions'] == 1 and st['state'] in ('left', 'stopped')"
		check first "st['fps'] > 0 and st['frames'] > 100 and st['latency_ms'] > 0"
		if grep -q "Stream scene ready" "$D/client-first.log"; then echo "  ok   client: stream scene ready"; else
			echo "  FAIL client never reached the stream scene"; ok=0; fi ;;
	reconnect)
		server reconnect 25
		client reconnect a 16
		finish
		grep -E "remote: (\"|headset)" "$D/server-reconnect.log" | head -4
		check reconnect "'remote: headset \"' in log and 'paired (' not in log"
		check reconnect "len(keys) == keys0 and st['paired_now'] is False and st.get('refused', 0) == 0"
		check reconnect "st['pairing'] == 'paired-only'" ;;
	closed)
		server closed 18
		client closed b 14
		finish
		grep -E "remote: (\"|headset)" "$D/server-closed.log" | head -4
		check closed "\"isn't paired and pairing is closed (paired-only)\" in log"
		check closed "st['refused_reason'] == 'paired-only' and st['refused'] >= 1 and len(keys) == keys0"
		check closed "st['state'] != 'streaming' and 'per eye, stream' not in log" ;;
	wrong)
		window
		server wrong 18
		client wrong c 12 "wivrn://:000001@127.0.0.1:9757"
		finish
		grep -E "remote: (\"|headset)" "$D/server-wrong.log" | head -4
		check wrong "'typed a wrong PIN (1 of 5)' in log"
		check wrong "st['refused_reason'] == 'wrong-pin' and st['wrong_pins'] == 1 and len(keys) == keys0"
		check wrong "int(ini['pair_until']) > 0 and st['pairing'] == 'window'" ;;
	window)
		server window 25
		client window c 18 "wivrn://:$PIN@127.0.0.1:9757"
		finish
		grep -E "remote: (\"|headset)" "$D/server-window.log" | head -4
		check window "'paired (window)' in log"
		check window "len(keys) == keys0 + 1 and st['paired_now'] is True"
		check window "ini['pair_until'] == '0' and st['pairing'] == 'paired-only'" ;;
	lockout)
		window
		server lockout 90
		i=1
		while [ $i -le 5 ]; do client "lockout-$i" d 9 "wivrn://:00000$i@127.0.0.1:9757"; i=$((i + 1)); done
		client lockout-6 d 9 "wivrn://:$PIN@127.0.0.1:9757"
		kill "$spid" 2>/dev/null || true
		finish
		grep -E "remote: (\"|headset)" "$D/server-lockout.log" | head -8
		check lockout "'typed a wrong PIN (5 of 5): pairing closed until the game starts again' in log"
		check lockout "\"pairing is closed (wrong-pins)\" in log"
		check lockout "st['wrong_pins'] == 5 and st['refused_reason'] == 'wrong-pins' and len(keys) == keys0" ;;
	*) echo "unknown case $c" >&2; exit 2 ;;
	esac
done
if [ $ok = 1 ]; then echo "pairing: PASS ($CASES)"; else echo "pairing: FAIL"; exit 1; fi
