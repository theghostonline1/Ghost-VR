#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# Mapped files against a small descriptor limit (Koikatsu, /gvr 354), on a Linux Wine built from the kit's patch
# series with -DPS5_PARK_DIRECTORIES -DPS5_PARK_FILES (prospero-win's tools/build_host_wine.sh):
#   the kit's wineserver must fail the way the game did, ours must pass, and prospero-win's own file handle test
#   must still pass with ours.
#
#   HOST_WINE=<install/usr> KIT_SERVER=<wineserver> OUR_SERVER=<wineserver> PW=<prospero-win> tests/wineserver/run.sh
#   SERVER_SLOT=<file>: the server Wine starts. Wine run from its build tree always starts <build>/server/wineserver,
#   whatever WINESERVER says, so each server is copied there first (without it the second run tested the first's).
set -u
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
: "${HOST_WINE:?}" "${KIT_SERVER:?}" "${OUR_SERVER:?}" "${PW:?}"
out=${OUT:-$(mktemp -d)}
limit=${LIMIT:-256}
mapped=${MAPPED:-600}
plain=${PLAIN:-300}
mkdir -p "$out"
x86_64-w64-mingw32-gcc -O1 -Wall -o "$out/wine_mapped_files.exe" "$here/wine_mapped_files.c" || exit 2
printf '__declspec(dllexport) int module_value(void) { return 4242; }\n' > "$out/module.c"
x86_64-w64-mingw32-gcc -O1 -shared -o "$out/module.dll" "$out/module.c" || exit 2

run() {   # run <name> <server>
    local name=$1 server=$2 dir="$out/$1"
    rm -rf "$dir"; mkdir -p "$dir/files"
    if [ -n "${SERVER_SLOT:-}" ]; then cp "$server" "$SERVER_SLOT" || exit 2; fi
    export WINEPREFIX="$dir/prefix" WINESERVER="$server" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winemenubuilder.exe=d"
    "$HOST_WINE/bin/wineboot" -i > /dev/null 2>&1
    "$server" -k 2> /dev/null; "$server" -w 2> /dev/null   # a server left from wineboot would keep its own limit
    ( ulimit -n "$limit"; timeout 300 "$HOST_WINE/bin/wine" "$out/wine_mapped_files.exe" "Z:${dir//\//\\}\\files" "$mapped" "$plain" \
        "Z:${out//\//\\}\\module.dll" ) > "$dir/result.txt" 2>&1
    echo "$?" > "$dir/rc"
    "$server" -k 2> /dev/null; "$server" -w 2> /dev/null
    echo "== $name (limit $limit, exit $(cat "$dir/rc"))"
    grep -E "^(mapped|opened|views|second|mapped again|view after|new view|deleting|write through|modules|FAIL|RESULT)" "$dir/result.txt" | head -14
}

run kit "$KIT_SERVER"
run ours "$OUR_SERVER"

fail=0
[ "$(cat "$out/kit/rc")" != 0 ] || { echo "the kit's server passed: this test no longer shows the failure"; fail=1; }
[ "$(cat "$out/ours/rc")" = 0 ] || { echo "our server failed"; fail=1; }

echo "== prospero-win's file handle test, our server (limit 512)"
[ -z "${SERVER_SLOT:-}" ] || cp "$OUR_SERVER" "$SERVER_SLOT"
export WINEPREFIX="$out/pw-prefix" WINESERVER="$OUR_SERVER" WINEDEBUG=-all
PROSPERO_HOST_WINE="$HOST_WINE/bin/wine" PROSPERO_TEST_NOFILE=512 timeout 600 python3 "$PW/tests/test_wine_file_handles.py" 2>&1 | tail -4
[ "${PIPESTATUS[0]}" = 0 ] || { echo "prospero-win's test failed"; fail=1; }
"$OUR_SERVER" -k 2> /dev/null

[ "$fail" = 0 ] && echo "WINESERVER TEST PASS" || echo "WINESERVER TEST FAIL"
exit "$fail"
