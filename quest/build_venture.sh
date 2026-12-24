#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# Venture for Ghost VR's Quest games: out/<name>, unpacked by the app into /data/ghostvr/runtime/<name>
# (app data/tiles.js ensureRuntime; engine/release.py venture zips it). quest/upstream.json says which Venture
# (version, name, build, url, sha256); tools/upstream/venture_check.py --write moves it to a newer one.
#
#   Venture's Windows build (github.com/Villagers654/Venture, GPL-3.0), pinned by hash, with:
#   - venture-runtime.exe: its guest arena at 384 GiB and the jitmap import (venture_patch.py)
#   - ghostvr_jitmap.dll: JIT memory from one pool, same-process WriteProcessMemory, a capped log, the
#     APK conversion in the game's JVM, the portable block cache off (jitmap/jitmap.c, jitmap/convert.c;
#     cache off: research/09-smp-launch-hook.md), a Quest 3 eye size (VENTURE_RESOLUTION), and the
#     app's Meta sign-in copied into each tile's Venture accounts (app data/meta.js), a working-set answer Wine lacks
#     (workingset.c), Android/obb for Java code where Venture's link can't be made (obbview.c), and the Java side of a
#     start with no first frame in the log (stall.c)
#   - java/ghostvr-quest.jar: Venture's converter steps run in-process (java/com/venture/dex)
#   - venture-framework.jar: the Android classes Venture has no version of, from Android's own API files, so a
#     game that names one starts instead of stopping on NoClassDefFoundError (android/FillAndroid.java)
#   - layoutlib/: Venture's Android 2D component (0.3.0 on: Android views, menus and set-up pages), pinned in
#     upstream.json. Venture's launcher downloads it when an app first needs it; a tile has no launcher, so it is staged
#     where venture-runtime.exe looks first (src/common/layoutlib_component.cpp find: <bin>/layoutlib/layoutlib.jar).
#   Its launcher (venture.exe) and WebView2 stay out: a tile starts venture-runtime.exe directly.
# Needs curl, unzip, python3, x86_64-w64-mingw32-gcc, a JDK 21 (javac, jar) and about 400 MB free.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
pin() { python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["venture"][sys.argv[2]])' "$here/upstream.json" "$1"; }
version=$(pin version) tag=$(pin tag) url=$(pin url) name=$(pin name) build=$(pin build)
lib() { python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["venture"].get("layoutlib", {}).get(sys.argv[2], ""))' "$here/upstream.json" "$1"; }
lib_url=$(lib url) lib_sha=$(lib sha256)
zip_sha=${VENTURE_ZIP_SHA256:-$(pin sha256)}
jdk=${JAVA_HOME:-/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home}
out=$here/out/$name
work=${WORK:-$(mktemp -d)}

mkdir -p "$work"
[[ -f $work/Venture-windows64.zip ]] && [[ $(shasum -a 256 "$work/Venture-windows64.zip" | cut -d' ' -f1) == "$zip_sha" ]] ||
  curl -fsSL -o "$work/Venture-windows64.zip" "$url"
got=$(shasum -a 256 "$work/Venture-windows64.zip" | cut -d' ' -f1)
if [[ -n $zip_sha && $got != "$zip_sha" ]]; then echo "Venture zip sha256 $got, expected $zip_sha" >&2; exit 1; fi
rm -rf "$work/unpacked" && mkdir -p "$work/unpacked"
unzip -q "$work/Venture-windows64.zip" -d "$work/unpacked"
src=$work/unpacked/Venture

# the Android 2D component, when this Venture has one: the same file its own layoutlib.json names
if [[ -f $src/layoutlib.json || -n $lib_url ]]; then
  want=$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["sha256"])' "$src/layoutlib.json")
  if [[ $want != "$lib_sha" ]]; then echo "Venture's layoutlib.json names $want, upstream.json pins '$lib_sha'" >&2; exit 1; fi
  [[ -f $work/layoutlib.zip ]] && [[ $(shasum -a 256 "$work/layoutlib.zip" | cut -d' ' -f1) == "$lib_sha" ]] ||
    curl -fsSL -o "$work/layoutlib.zip" "$lib_url"
  got_lib=$(shasum -a 256 "$work/layoutlib.zip" | cut -d' ' -f1)
  if [[ $got_lib != "$lib_sha" ]]; then echo "layoutlib zip sha256 $got_lib, expected $lib_sha" >&2; exit 1; fi
  rm -rf "$work/layoutlib" && mkdir -p "$work/layoutlib"
  unzip -q "$work/layoutlib.zip" -d "$work/layoutlib"
  if [[ ! -f $work/layoutlib/layoutlib/layoutlib.jar ]]; then echo "the layoutlib zip has no layoutlib/layoutlib.jar" >&2; exit 1; fi
fi

# Android's public API (AOSP prebuilts/sdk, Apache-2.0): whole classes from 16, members of Venture's own from 12L,
# the version it tells games it is
android_api() {  # LEVEL SHA256
  local file=$work/android-$1.txt
  [[ -f $file ]] || curl -fsSL "https://android.googlesource.com/platform/prebuilts/sdk/+/3af7c93524be6f51e092b87b17f009f13ee98b43/$1/public/api/android.txt?format=TEXT" |
    python3 -c 'import base64, sys; sys.stdout.buffer.write(base64.b64decode(sys.stdin.buffer.read()))' > "$file"
  local sum; sum=$(shasum -a 256 "$file" | cut -d' ' -f1)
  if [[ $sum != "$2" ]]; then echo "Android $1's API file has sha256 $sum, expected $2" >&2; rm -f "$file"; exit 1; fi
}
android_api 36 c90c76f4aba36b78659643533aacb5028e3178258bb4a83f6de23d8b35a83f38
android_api 32 a7a6e062b68acdb0a9faa09045bd06c38ca6f7ecb3a3c9aa6697394f51433355

# the shim and the converter jar
(cd "$here/jitmap" && x86_64-w64-mingw32-gcc -O2 -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type \
  -Iinclude -I"$jdk/include" -s -shared -o ghostvr_jitmap.dll jitmap.c convert.c workingset.c obbview.c stall.c)
classes=$work/gvq && rm -rf "$classes" && mkdir -p "$classes"
"$jdk/bin/javac" --release 21 -nowarn -cp "$src/java/dex/classes:$src/java/asm/asm.jar" -d "$classes" \
  "$here"/java/com/venture/dex/*.java
"$jdk/bin/jar" --create --file "$work/ghostvr-quest.jar" -C "$classes" .

# the framework's gaps, then a check of every class in it (android/check/CheckAndroid.java)
fill=$work/fill && rm -rf "$fill" && mkdir -p "$fill/tool" "$fill/rt"
"$jdk/bin/javac" -nowarn -cp "$src/java/asm/asm.jar" -d "$fill/tool" "$here/android/FillAndroid.java"
"$jdk/bin/javac" --release 17 -nowarn -cp "$src/venture-framework.jar" -d "$fill/rt" "$here"/android/com/ghostvr/android/*.java
"$jdk/bin/java" -cp "$src/java/asm/asm.jar:$fill/tool" FillAndroid "$src/venture-framework.jar" "$fill/framework.jar" \
  "$work/android-36.txt" "$work/android-32.txt" --absent "$fill/rt"
"$jdk/bin/javac" -nowarn -cp "$src/java/asm/asm.jar:$fill/framework.jar" -d "$fill/tool" "$here/android/check/CheckAndroid.java"
"$jdk/bin/java" -Xverify:all -cp "$src/java/asm/asm.jar:$fill/tool:$fill/framework.jar" CheckAndroid \
  "$src/venture-framework.jar" "$fill/framework.jar" ${ANDROID_JAR:+"$ANDROID_JAR"}

rm -rf "$out" && mkdir -p "$out"
cp -R "$src/." "$out/"
rm -f "$out/venture.exe" "$out/WebView2Loader.dll"
patched=$(python3 "$here/venture_patch.py" "$src/venture-runtime.exe" "$out/venture-runtime.exe") && echo "$patched"
exe_changes="xrPollEvent takes the game's buffer as it comes, no empty export request in sync_fd_chain, an import of ghostvr_jitmap.dll"
grep -q "arena Venture's own" <<<"$patched" || exe_changes="guest arena 384 GiB, $exe_changes"
layoutlib_note=""
[[ -d $work/layoutlib/layoutlib ]] && layoutlib_note="layoutlib/: Venture's Android 2D component, unchanged, staged so the runtime finds it without the launcher
(Venture-layoutlib-windows64.zip sha256 $lib_sha).
"
cp "$here/jitmap/ghostvr_jitmap.dll" "$out/"
cp "$work/ghostvr-quest.jar" "$out/java/"
cp "$fill/framework.jar" "$out/venture-framework.jar"
[[ -d $work/layoutlib/layoutlib ]] && cp -R "$work/layoutlib/layoutlib" "$out/layoutlib"
cat > "$out/GHOSTVR-BUILD.txt" <<EOF
$build
Venture $version (github.com/Villagers654/Venture, GPL-3.0) for Ghost VR on the PS5, changed as follows.
Source of the changes: quest/ in Ghost VR's repository (theghostonline.dev/theghostonline/Ghost-VR):
venture_patch.py (venture-runtime.exe: $exe_changes),
jitmap/ (ghostvr_jitmap.dll, which also turns off the portable block cache: VENTURE_JIT_PTC=0, sets a Quest 3 eye size:
VENTURE_RESOLUTION=2064x2208 with VENTURE_EYE_SCALE=off, gives Venture the Ghost VR app's Meta sign-in, answers the
working-set query Wine lacks, gives Java code Android/obb where Venture can't link it, and logs the Java side of a stall), java/
(ghostvr-quest.jar, from Venture's own ApkCache.java) and android/ (venture-framework.jar: the Android classes Venture
has none of, made from Android's API files, AOSP prebuilts/sdk, Apache-2.0).
${layoutlib_note}Venture's source for this version: https://github.com/Villagers654/Venture/tree/$tag
Venture-windows64.zip sha256 $got
EOF
du -sh "$out"
echo "built $out ($build)"
