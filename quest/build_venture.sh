#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# Venture for Ghost VR's Quest games: out/venture-0201, unpacked by the app into
# /data/ghostvr/runtime/venture-0201 (app data/tiles.js ensureRuntime; engine/release.py venture zips it).
#
#   Venture 0.2.0.1's Windows build (github.com/Villagers654/Venture, GPL-3.0), pinned by hash, with:
#   - venture-runtime.exe: its guest arena at 384 GiB and the jitmap import (venture_patch.py)
#   - ghostvr_jitmap.dll: JIT memory from one pool, same-process WriteProcessMemory, a capped log, the
#     APK conversion in the game's JVM, the portable block cache off (jitmap/jitmap.c, jitmap/convert.c;
#     cache off: research/09-smp-launch-hook.md), a Quest 3 eye size (VENTURE_RESOLUTION), and the
#     app's Meta sign-in copied into each tile's Venture accounts (app data/meta.js)
#   - java/ghostvr-quest.jar: Venture's converter steps run in-process (java/com/venture/dex)
#   Its launcher (venture.exe) and WebView2 stay out: a tile starts venture-runtime.exe directly.
# Needs curl, unzip, x86_64-w64-mingw32-gcc, a JDK 21 (javac, jar) and about 400 MB free.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
url=https://github.com/Villagers654/Venture/releases/download/v0.2.0.1/Venture-windows64.zip
zip_sha=${VENTURE_ZIP_SHA256:-15626d2e5154ea7fe86779f19188e98a0bf162cf77ebacb6929bba8ab4bd5eff}
jdk=${JAVA_HOME:-/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home}
out=$here/out/venture-0201
work=${WORK:-$(mktemp -d)}
build=gv4

mkdir -p "$work"
[[ -f $work/Venture-windows64.zip ]] || curl -fsSL -o "$work/Venture-windows64.zip" "$url"
got=$(shasum -a 256 "$work/Venture-windows64.zip" | cut -d' ' -f1)
if [[ -n $zip_sha && $got != "$zip_sha" ]]; then echo "Venture zip sha256 $got, expected $zip_sha" >&2; exit 1; fi
rm -rf "$work/unpacked" && mkdir -p "$work/unpacked"
unzip -q "$work/Venture-windows64.zip" -d "$work/unpacked"
src=$work/unpacked/Venture

# the shim and the converter jar
(cd "$here/jitmap" && x86_64-w64-mingw32-gcc -O2 -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type \
  -Iinclude -I"$jdk/include" -s -shared -o ghostvr_jitmap.dll jitmap.c convert.c)
classes=$work/gvq && rm -rf "$classes" && mkdir -p "$classes"
"$jdk/bin/javac" --release 21 -nowarn -cp "$src/java/dex/classes:$src/java/asm/asm.jar" -d "$classes" \
  "$here"/java/com/venture/dex/*.java
"$jdk/bin/jar" --create --file "$work/ghostvr-quest.jar" -C "$classes" .

rm -rf "$out" && mkdir -p "$out"
cp -R "$src/." "$out/"
rm -f "$out/venture.exe" "$out/WebView2Loader.dll"
python3 "$here/venture_patch.py" "$src/venture-runtime.exe" "$out/venture-runtime.exe"
cp "$here/jitmap/ghostvr_jitmap.dll" "$out/"
cp "$work/ghostvr-quest.jar" "$out/java/"
cat > "$out/GHOSTVR-BUILD.txt" <<EOF
$build
Venture 0.2.0.1 (github.com/Villagers654/Venture, GPL-3.0) for Ghost VR on the PS5, changed as follows.
Source of the changes: quest/ in Ghost VR's repository (theghostonline.dev/theghostonline/Ghost-VR):
venture_patch.py (venture-runtime.exe: guest arena 384 GiB, an import of ghostvr_jitmap.dll),
jitmap/ (ghostvr_jitmap.dll, which also turns off the portable block cache: VENTURE_JIT_PTC=0, sets a Quest 3 eye size:
VENTURE_RESOLUTION=2064x2208, and gives Venture the Ghost VR app's Meta sign-in) and java/ (ghostvr-quest.jar, from Venture's own ApkCache.java).
Venture's source for this version: https://github.com/Villagers654/Venture/tree/v0.2.0.1
Venture-windows64.zip sha256 $got
EOF
du -sh "$out"
echo "built $out ($build)"
