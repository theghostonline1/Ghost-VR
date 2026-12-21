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
x86_64-w64-mingw32-gcc -O1 -municode -o "$dir/ours/mf_player.exe" "$here/mf_player.c" -lmfreadwrite -lmfplat -lmfuuid -lole32 -luuid
x86_64-w64-mingw32-gcc -O1 -o "$dir/ours/mf_rows.exe" "$here/mf_rows.c" -lmfreadwrite -lmfplat -lmf -lmfuuid -lole32 -loleaut32 -luuid \
    -lwindowscodecs -lshell32 -lgdi32
cp "$dir/mf_client.exe" "$dir/ours/"
"$root/pc/winedmo/build.sh" "$dir/ours" > "$dir/build.log" 2>&1 || { echo "winedmo: build FAILED"; tail -5 "$dir/build.log"; exit 1; }
"$root/pc/winedmo/srcsnk/build.sh" "$dir/ours" "$dir/ours" >> "$dir/build.log" 2>&1 || { echo "winedmo: the media sources' build FAILED"; tail -5 "$dir/build.log"; exit 1; }
"$root/pc/winedmo/dmo/build.sh" "$dir/ours" >> "$dir/build.log" 2>&1 || { echo "winedmo: the resampler's build FAILED"; tail -5 "$dir/build.log"; exit 1; }
x86_64-w64-mingw32-gcc -O1 -static -o "$dir/ours/dmo_client.exe" "$here/dmo_client.c" -lmfplat -lmfuuid -lole32 -luuid
ffmpeg -v error -y -f lavfi -i testsrc=size=320x240:rate=30 -f lavfi -i sine=frequency=440:sample_rate=48000 -t 3 \
    -c:v libx264 -pix_fmt yuv420p -c:a aac -movflags +faststart "$dir/movie.mp4"
cp "$dir/movie.mp4" "$dir/ours/movie.mp4"
ffmpeg -v error -y -i "$dir/movie.mp4" -c:v copy -c:a aac -ar 44100 "$dir/ours/movie44.mp4"
# A movie whose last frame FFmpeg gives no time (MPEG-4 with B-frames in AVI): Blade and Sorcery 564's
# "IMFSample::GetSampleTime ... Timestamp is not set" (stock winedmo's samples 165 and 370 of this one had none)
ffmpeg -v error -y -f lavfi -i testsrc=size=720x720:rate=30 -f lavfi -i sine=frequency=440:sample_rate=44100 -t 3 \
    -c:v mpeg4 -bf 2 -c:a mp3 "$dir/ours/movie.avi"
# Sound that ends long before the picture, in each of the three containers Wine has a media source for
ffmpeg -v error -y -f lavfi -i testsrc=size=1280x720:rate=30 -f lavfi -i sine=frequency=440:sample_rate=48000:duration=2 -t 20 \
    -c:v libx264 -preset veryfast -pix_fmt yuv420p -c:a aac "$dir/ours/short.mp4"
ffmpeg -v error -y -i "$dir/ours/short.mp4" -c:v wmv2 -b:v 2M -c:a wmav2 "$dir/ours/short.wmv"
ffmpeg -v error -y -i "$dir/ours/short.mp4" -c:v mpeg4 -bf 0 -c:a mp3 "$dir/ours/short.avi"
# A picture with a red top half and a blue bottom half, for mf_rows.exe
ffmpeg -v error -y -f lavfi -i color=red:size=320x120:rate=30 -f lavfi -i color=blue:size=320x120:rate=30 \
    -filter_complex '[0][1]vstack' -t 2 -c:v libx264 -pix_fmt yuv420p "$dir/ours/halves.mp4"
ffmpeg -v error -y -i "$dir/ours/halves.mp4" -c:v wmv2 -b:v 2M "$dir/ours/halves.wmv"
ffmpeg -v error -y -i "$dir/ours/halves.mp4" -c:v mpeg4 -q:v 2 "$dir/ours/halves.avi"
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
# ours as the system's DLLs (on the console they replace the builtins; here plain copies in system32)
for dll in winedmo resampledmo mfmp4srcsnk mfasfsrcsnk mfsrcsnk; do
    python3 -c "import sys; d = bytearray(open(sys.argv[1], 'rb').read()); d[0x40:0x51] = bytes(17); open(sys.argv[2], 'wb').write(d)" \
        "$dir/ours/$dll.dll" "$WINEPREFIX/drive_c/windows/system32/$dll.dll"
done
cd "$dir/ours"
# Wine's own media source on our winedmo, as released until 1.4.1: it must go over the limit, or the next test shows nothing
if WINEDLLOVERRIDES="winedmo=n;mfmp4srcsnk=b" "$wine" mf_player.exe short.mp4 600 400 > "$dir/old-short.txt" 2>&1; then
    echo "Wine's media source: a short sound track stayed under the limit, so the test proves nothing"; status=1
else echo "Wine's media source (short sound track): $(grep 'mf_player:' "$dir/old-short.txt" | tail -1)"; fi
for movie in short.mp4 short.wmv short.avi; do
    if WINEDLLOVERRIDES=winedmo,mfmp4srcsnk,mfasfsrcsnk,mfsrcsnk=n "$wine" mf_player.exe $movie 600 400 > "$dir/ours-$movie.txt" 2>&1; then
        echo "ours ($movie): $(grep 'mf_player:' "$dir/ours-$movie.txt" | tail -1)"
    else echo "ours ($movie): FAILED: $(grep 'mf_player:\|winedmo:' "$dir/ours-$movie.txt" | tail -3)"; status=1; fi
done
for movie in movie.mp4 movie.avi; do
    if WINEDLLOVERRIDES=winedmo,mfmp4srcsnk,mfasfsrcsnk,mfsrcsnk=n "$wine" mf_client.exe $movie > "$dir/ours-$movie.txt" 2>&1; then
        echo "ours ($movie): $(grep 'mf_client:' "$dir/ours-$movie.txt" | tail -1)"
    else echo "ours ($movie): FAILED: $(grep 'mf_client:\|winedmo:' "$dir/ours-$movie.txt" | tail -3)"; status=1; fi
done
# Which way up the pictures are (Gal*Gun 2 692, "op video is upside down"): a session of the program's own gets RGB32 as a
# Windows bitmap has it, the bottom row first, which Unreal's player turns over; everybody else the top row first. Wine's own
# media source on our winedmo, as released until 1.4.6, must show the fault. Every case is a process of its own, side by side.
# On the newest kit's Media Foundation when it is here, in a copy of the prefix: the Mac's Wine 11.0 converts no RGB32.
kit=$(ls -d "$root"/pc/dl/playden-kit-*-runtime/lib/wine/x86_64-windows 2> /dev/null | sort | tail -1)
media=$WINEPREFIX kitdlls=
if [ -n "$kit" ] && "$server" -w && cp -cR "$WINEPREFIX" "$dir/rows-prefix"; then
    export WINEPREFIX=$dir/rows-prefix
    for dll in mf mfplat mfreadwrite mfmediaengine evr msvproc colorcnv rtworkq; do
        python3 -I -c "import sys; d = bytearray(open(sys.argv[1], 'rb').read()); d[0x40:0x51] = bytes(17); open(sys.argv[2], 'wb').write(d)" \
            "$kit/$dll.dll" "$WINEPREFIX/drive_c/windows/system32/$dll.dll"
        kitdlls="$kitdlls;$dll=n"
    done
fi
rows() { # <name> <DLLs of ours> <what must come> <mf_rows arguments>
    name=$1 dlls=$2 must=$3; shift 3
    WINEDLLOVERRIDES=$dlls$kitdlls "$wine" mf_rows.exe "$@" > "$dir/rows-$name.txt" 2>&1 || true
    line=$(tr -d '\r' < "$dir/rows-$name.txt" | grep -a '^ROWS' | tail -1)
    case $line in
        *"$must") echo "ok   $name" ;;
        *window*'no picture') echo "ok   $name (no window here, not judged)" ;;
        *) echo "FAIL $name: ${line:-nothing}, not: $must" ;;
    esac > "$dir/rows-$name.verdict"
}
all=winedmo,mfmp4srcsnk,mfasfsrcsnk,mfsrcsnk=n
rows released "winedmo=n;mfmp4srcsnk=b" "first row red, last row blue" halves.mp4 session &
for movie in halves.mp4 halves.wmv halves.avi; do
    rows "session-$movie" $all "first row blue, last row red" $movie session &
done
wait
rows reader $all "first row red, last row blue" halves.mp4 reader RGB32 &
cases=7
if [ -n "$kitdlls" ]; then
    cases=10
    for how in "ARGB32 1" "NV12 1" "YUY2 2"; do
        rows "reader-$(echo $how | tr ' ' -)" $all "first row red, last row blue" halves.mp4 reader $how &
    done
fi
rows engine $all "top row red, bottom row blue" halves.mp4 engine &
rows window $all "top row red, bottom row blue" halves.mp4 window &
wait
if [ "$(cat "$dir"/rows-*.verdict | grep -c '^ok')" = $cases ]; then
    echo "ours (which way up): $cases cases$([ -z "$kitdlls" ] || echo " on $(echo "$kit" | sed 's|.*playden-\(kit-[0-9.]*\)-.*|\1|')")"
else grep -h '^FAIL' "$dir"/rows-*.verdict; status=1; fi
if [ "$WINEPREFIX" != "$media" ]; then "$server" -k 2> /dev/null || true; rm -rf "$dir/rows-prefix"; export WINEPREFIX=$media; fi
# The kit's tree: every build of ours a console may have gets the new one (tiles.js peFixFor looks up same.txt by size)
cp "$root/pc/winedmo/released.txt" "$dir/released.txt"
if python3 "$root/pc/winedmo/pe_tree.py" "$dir/ours" "$dir/pe" "$dir/released.txt" > /dev/null \
    && grep -qx '105472 131584' "$dir/pe/mfmp4srcsnk.dll/same.txt" && grep -qx '8374784 30208' "$dir/pe/winedmo.dll/same.txt" \
    && (for dll in winedmo mfmp4srcsnk mfasfsrcsnk mfsrcsnk; do
        size=$(($(wc -c < "$dir/ours/$dll.dll")))
        grep -q "^$dll.dll .* $size\( \|$\)" "$dir/released.txt" && grep -q "^$size " "$dir/pe/$dll.dll/same.txt" \
            && cmp -s "$dir/ours/$dll.dll" "$dir/pe/$dll.dll"/[0-9]*/$dll.dll || exit 1
    done); then echo "the kit's tree: earlier builds are replaced too"
else echo "the kit's tree: FAILED"; status=1; fi
# The resampler: every rate keeps its times, and a movie whose sound is asked for in a game's own format (Tin Can VR 624)
if WINEDLLOVERRIDES=resampledmo=n "$wine" dmo_client.exe 'C:\windows\system32\resampledmo.dll' > "$dir/dmo.txt" 2>&1; then
    echo "ours (resampler): $(grep -c '^ok' "$dir/dmo.txt") rates"
else echo "ours (resampler): FAILED: $(grep 'FAIL' "$dir/dmo.txt" | head -3)"; status=1; fi
for movie in movie.mp4 movie44.mp4; do
    if WINEDLLOVERRIDES=winedmo,resampledmo,mfmp4srcsnk,mfasfsrcsnk,mfsrcsnk=n "$wine" mf_client.exe $movie 48000 > "$dir/ours-48-$movie.txt" 2>&1; then
        echo "ours ($movie, 48 kHz stereo): $(grep 'mf_client:' "$dir/ours-48-$movie.txt" | tail -1)"
    else echo "ours ($movie, 48 kHz stereo): FAILED: $(grep 'mf_client:\|winedmo:' "$dir/ours-48-$movie.txt" | tail -3)"; status=1; fi
done
# the kit's own resampler has to fail here, or the test shows nothing (GVR_KIT_RESAMPLER: the kit's resampledmo.dll)
if [ -n "${GVR_KIT_RESAMPLER:-}" ]; then
    python3 -c "import sys; d = bytearray(open(sys.argv[1], 'rb').read()); d[0x40:0x51] = bytes(17); open(sys.argv[2], 'wb').write(d)" \
        "$GVR_KIT_RESAMPLER" "$WINEPREFIX/drive_c/windows/system32/resampledmo.dll"
    if WINEDLLOVERRIDES=winedmo,resampledmo,mfmp4srcsnk,mfasfsrcsnk,mfsrcsnk=n "$wine" mf_client.exe movie.mp4 48000 > "$dir/kit-48.txt" 2>&1; then
        echo "the kit's resampler: passed, so the test proves nothing"; status=1
    else echo "the kit's resampler: $(grep 'mf_client:' "$dir/kit-48.txt" | tail -1)"; fi
    python3 -c "import sys; d = bytearray(open(sys.argv[1], 'rb').read()); d[0x40:0x51] = bytes(17); open(sys.argv[2], 'wb').write(d)" \
        "$dir/ours/resampledmo.dll" "$WINEPREFIX/drive_c/windows/system32/resampledmo.dll"
fi
"$server" -k 2> /dev/null || true
[ $status = 0 ] && echo "winedmo: all passed"
exit $status
