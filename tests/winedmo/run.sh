#!/bin/sh
# winedmo.dll (pc/winedmo) on the Mac's Wine 11: a Media Foundation client reads a movie with Wine's own winedmo
# (reference), with winedmo turned off (as on the console, whose kits have no winedmo.so: must fail) and with
# ours beside the program (must pass). Skipped without the Wine or ffmpeg.
#   run.sh <out dir>
set -eu
here=$(cd -- "$(dirname -- "$0")" && pwd)
root=$(cd -- "$here/../.." && pwd)
out=$1
wine=${WINE:-"$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine/bin/wine"}
export WINEPREFIX=${WINEDMO_PREFIX:-$HOME/.local/opt/wine-11.0_1/prefix-media} WINEDEBUG=-all
if [ ! -x "$wine" ] || ! command -v ffmpeg > /dev/null || ! command -v x86_64-w64-mingw32-gcc > /dev/null; then
    echo "winedmo: skipped (no Wine, ffmpeg or mingw)"; exit 0
fi
dir=$out/winedmo-test
rm -rf "$dir"; mkdir -p "$dir/ours"
x86_64-w64-mingw32-gcc -O1 -municode -o "$dir/mf_client.exe" "$here/mf_client.c" -lmfreadwrite -lmfplat -lmfuuid -lole32 -luuid
cp "$dir/mf_client.exe" "$dir/ours/"
"$root/pc/winedmo/build.sh" "$dir/ours" > "$dir/build.log" 2>&1 || { echo "winedmo: build FAILED"; tail -5 "$dir/build.log"; exit 1; }
ffmpeg -v error -y -f lavfi -i testsrc=size=320x240:rate=30 -f lavfi -i sine=frequency=440:sample_rate=48000 -t 3 \
    -c:v libx264 -pix_fmt yuv420p -c:a aac -movflags +faststart "$dir/movie.mp4"
cp "$dir/movie.mp4" "$dir/ours/movie.mp4"
# A movie whose last frame FFmpeg gives no time (MPEG-4 with B-frames in AVI): Blade and Sorcery 564's
# "IMFSample::GetSampleTime ... Timestamp is not set" (stock winedmo's samples 165 and 370 of this one had none)
ffmpeg -v error -y -f lavfi -i testsrc=size=720x720:rate=30 -f lavfi -i sine=frequency=440:sample_rate=44100 -t 3 \
    -c:v mpeg4 -bf 2 -c:a mp3 "$dir/ours/movie.avi"
# A prefix of its own, set as Ghost VR's tiles are: Wine's media sources use winedmo, never GStreamer (the
# console has none). Without this, mfsrcsnk hands every movie to the GStreamer handler {317df618-...}.
[ -d "$WINEPREFIX" ] || "$wine" wineboot -u > /dev/null 2>&1
server=$(dirname "$wine")/wineserver
"$server" -k 2> /dev/null || true
"$server" -w 2> /dev/null || true
if [ -n "${GVR_REG_TOOL:-}" ]; then
    # written by the tile shell's own code (tests/pc/test_reg_ensure.c, from patch 0005) with Wine's server
    # stopped, as the shell writes before Wine starts: the run below passes only if Wine reads that file
    awk 'BEGIN { skip = 0 } /^\[Software\\\\Wine\\\\MediaFoundation\]/ { skip = 1; next } skip && /^$/ { skip = 0; next } !skip' \
        "$WINEPREFIX/user.reg" > "$WINEPREFIX/user.reg.new" && mv "$WINEPREFIX/user.reg.new" "$WINEPREFIX/user.reg"
    "$GVR_REG_TOOL" media "$WINEPREFIX" || { echo "winedmo: the shell's registry step FAILED"; exit 1; }
else
    "$wine" reg add 'HKCU\Software\Wine\MediaFoundation' /v DisableGstByteStreamHandler /t REG_DWORD /d 1 /f > /dev/null 2>&1
fi
status=0
cd "$dir"
# Wine's own winedmo: its Unix side can't load here (no FFmpeg dylibs), exactly as on the console
if WINEDLLOVERRIDES=winedmo=b "$wine" mf_client.exe movie.mp4 > "$dir/stock.txt" 2>&1; then
    echo "Wine's winedmo: passed, but its Unix side should be missing here as on the console"; status=1
else echo "Wine's winedmo (as on the console): $(grep 'mf_client:' "$dir/stock.txt" | tail -1)"; fi
# ours as the system's winedmo.dll (on the console it replaces the builtin; here a plain copy in system32)
python3 -c "import sys; d = bytearray(open(sys.argv[1], 'rb').read()); d[0x40:0x51] = bytes(17); open(sys.argv[2], 'wb').write(d)" \
    "$dir/ours/winedmo.dll" "$WINEPREFIX/drive_c/windows/system32/winedmo.dll"
cd "$dir/ours"
for movie in movie.mp4 movie.avi; do
    if WINEDLLOVERRIDES=winedmo=n "$wine" mf_client.exe $movie > "$dir/ours-$movie.txt" 2>&1; then
        echo "ours ($movie): $(grep 'mf_client:' "$dir/ours-$movie.txt" | tail -1)"
    else echo "ours ($movie): FAILED: $(grep 'mf_client:\|winedmo:' "$dir/ours-$movie.txt" | tail -3)"; status=1; fi
done
[ $status = 0 ] && echo "winedmo: all passed"
exit $status
