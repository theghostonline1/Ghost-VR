#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# The microphone end to end on a Linux Wine (/gvr 330): the real wineps5 source, built with our patch against a
# stand-in for the console (fake_console.c), loaded by Wine's own mmdevapi; a Windows program records through WASAPI
# and winmm and must get the stand-in's 440 Hz tone. Then each way the console can refuse: the device stays, silence.
#
#   HOST_WINE=<install/usr> WINE_BUILD=<host build tree> WINE_TREE=<patched Wine source> PW=<prospero-win> tests/wineps5/run.sh
set -u
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pc=$(cd -- "$here/../../pc" && pwd)
: "${HOST_WINE:?}" "${WINE_BUILD:?}" "${WINE_TREE:?}" "${PW:?}"
out=${OUT:-$(mktemp -d)}
mkdir -p "$out/src/wine/wineps5"
cp "$PW/wine/wineps5/unix.c" "$out/src/wine/wineps5/unix.c"
( cd "$out/src" && patch -s -p1 < "$pc/wineps5/patches/0001-microphone.patch" ) || { echo "patch failed"; exit 2; }
make -s -C "$WINE_BUILD" include/audioclient.h include/mmdeviceapi.h include/devicetopology.h include/propsys.h \
    include/propidl.h include/objidl.h include/objidlbase.h include/unknwn.h include/wtypes.h include/oaidl.h || exit 2
# The stand-in console goes in as a preload: on the console ntdll.prx and the system libraries hold these names,
# found through the global scope (dlsym RTLD_DEFAULT), which a library Wine dlopens isn't part of.
gcc -std=gnu11 -O2 -Wall -fPIC -shared -o "$out/libfakeconsole.so" "$here/fake_console.c" -lm || exit 2
gcc -std=gnu11 -O2 -Wall -Wno-unused-parameter -fPIC -shared -D__WINESRC__ -DWINE_UNIX_LIB -D_REENTRANT \
    -I"$WINE_BUILD/include" -I"$WINE_TREE/include" -I"$WINE_TREE/dlls/mmdevapi" -I"$PW/wine/ps5" -I"$PW/src" -I"$PW/include" \
    -o "$out/wineps5.so" "$out/src/wine/wineps5/unix.c" "$PW/src/pw_audio_mix.c" "$WINE_BUILD/dlls/ntdll/ntdll.so" -lm -lpthread || exit 2
# where a Wine run from its build tree looks for mmdevapi's driver "ps5" (wineps5.drv's Unix side)
mkdir -p "$WINE_BUILD/dlls/wineps5.drv"
cp "$out/wineps5.so" "$WINE_BUILD/dlls/wineps5.drv/wineps5.so"
x86_64-w64-mingw32-gcc -O1 -Wall -o "$out/mic_client.exe" "$here/mic_client.c" -lole32 -luuid -lwinmm -lm || exit 2

export WINEPREFIX="$out/prefix" WINEDEBUG=-all,err+all WINEDLLOVERRIDES="mscoree,mshtml=;winemenubuilder.exe=d"
"$HOST_WINE/bin/wineboot" -i > /dev/null 2>&1
"$HOST_WINE/bin/wineserver" -w
timeout 60 "$HOST_WINE/bin/wine" reg add 'HKCU\Software\Wine\Drivers' /v Audio /d ps5 /f > /dev/null 2>&1
# A Wine run from a partial build tree registers only what wineboot reached: the device enumerator by hand,
# as wine.inf's registration of mmdevapi does in a full prefix
clsid='HKLM\Software\Classes\CLSID\{BCDE0395-E52F-467C-8E3D-C4579291692E}\InprocServer32'
timeout 60 "$HOST_WINE/bin/wine" reg add "$clsid" /ve /d mmdevapi.dll /f < /dev/null > /dev/null 2>&1
timeout 60 "$HOST_WINE/bin/wine" reg add "$clsid" /v ThreadingModel /d Both /f < /dev/null > /dev/null 2>&1
"$HOST_WINE/bin/wineserver" -w

fail=0
run() {   # run <name> <FAKE_MIC value> [client argument]
    local name=$1 mode=$2 arg=${3:-} log="$out/$1.events"
    rm -f "$log"
    LD_PRELOAD="$out/libfakeconsole.so" FAKE_MIC=$mode FAKE_MIC_LOG=$log timeout 60 "$HOST_WINE/bin/wine" "$out/mic_client.exe" $arg > "$out/$name.txt" 2> "$out/$name.err"
    local rc=$?
    "$HOST_WINE/bin/wineserver" -k 2> /dev/null; "$HOST_WINE/bin/wineserver" -w 2> /dev/null
    echo "== $name (exit $rc)"
    grep -E "capture device|speakers|: [0-9]+ frames|told by|waveIn devices|RESULT" "$out/$name.txt" | cut -c1-110
    grep -h "microphone" "$out/$name.err" | sed 's/^[0-9a-f]*:[0-9a-f]*://' | sort -u | cut -c1-110 | head -4
    [ "$rc" = 0 ] || fail=1
}
run working ""
grep -q "sceAudioInOpen user=0x11eadf7e type=1 index=0 grain=256 rate=16000 param=0" "$out/working.events" \
    && echo "opened as a title does: user, type 1, 256 samples, 16 kHz" || { echo "open call differs"; fail=1; }
grep -q "sceAudioInClose" "$out/working.events" && echo "closed when nothing records" || { echo "never closed"; fail=1; }
run no-library nomodule expect-silence
run open-refused noopen expect-silence
run input-fails badinput expect-silence
run no-user nouser expect-silence
[ "$fail" = 0 ] && echo "MICROPHONE TEST PASS" || echo "MICROPHONE TEST FAIL"
exit "$fail"
