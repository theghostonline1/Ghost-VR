#!/usr/bin/env bash
# xWMA voices (Fallout 4 VR 587): the WMA decoder XAudio2 uses, with winegstreamer.dll in the prefix as the tile
# shell's tile_media puts it there (pc/vrtitle 0010), and without it, which is the report's own error. On the x86-64
# box with the host build of the pinned Wine in ~/gvr/sf/build. Needs ffmpeg here for the tone.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
box=${BOX:-box}
t=$(mktemp -d "${TMPDIR:-/tmp}/gvr-xwma.XXXXXX"); trap 'rm -rf "${t:?}"' EXIT
ffmpeg -v error -f lavfi -i "sine=frequency=440:sample_rate=44100:duration=2" -ac 1 -c:a wmav2 -b:a 48000 -f wav "$t/tone.wav"
for a in x86_64 i686; do $a-w64-mingw32-gcc -O1 -o "$t/wma-$a.exe" "$here/wma.c" -lmfplat -lmfuuid -lole32 -luuid; done
ssh "$box" 'mkdir -p gvr/sf/xwma'; scp -q "$t"/* "$box:gvr/sf/xwma/"
ssh "$box" bash -s <<'BOX'
cd ~/gvr/sf/xwma; export WINEPREFIX=$HOME/gvr/sf/ours/pfx WINEDEBUG=err+all,fixme-all DISPLAY=; fail=0
w=$WINEPREFIX/drive_c/windows
run() { timeout 60 ~/gvr/sf/build/wine wma-$1.exe tone.wav 2>&1 | tr -d '\r'; }
say() { if [ "$1" = 1 ]; then echo "ok   $2"; else echo "FAIL $2"; fail=1; fi; }
for a in x86_64 i686; do say "$(run $a | grep -c 'tone 440 Hz')" "$a: the tone comes out"; done
for s in system32 syswow64; do mv $w/$s/winegstreamer.dll $w/$s/winegstreamer.off; done
for a in x86_64 i686; do say "$(run $a | grep -c 'Library winegstreamer.dll (which is needed by .*wmadmod.dll") not found')" "$a: without the DLL, the report's error"; done
for s in system32 syswow64; do mv $w/$s/winegstreamer.off $w/$s/winegstreamer.dll; done
exit $fail
BOX
