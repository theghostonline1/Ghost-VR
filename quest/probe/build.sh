#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# probe.apk: build.sh SDK HELLO_XR_VULKAN.apk OUT.apk   (SDK: build-tools 34.0.0 and platforms/android-32;
# hello_xr-Vulkan-release-1.1.65.apk from github.com/KhronosGroup/OpenXR-SDK-Source)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); sdk=$1; hello=$2; out=$3
tools=$sdk/build-tools/${BUILD_TOOLS:-34.0.0}; jar=$sdk/platforms/${PLATFORM:-android-32}/android.jar
ndk=$(ls -d "$sdk"/ndk/*/toolchains/llvm/prebuilt/*/bin | tail -1)   # for storage.c
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir -p "$work/classes" "$work/apk"
javac --release 11 -nowarn -cp "$jar" -d "$work/classes" "$here"/java/com/ghostvr/probe/*.java
"$tools/d8" --min-api 29 --lib "$jar" --output "$work/apk" $(find "$work/classes" -name '*.class')
"$tools/aapt2" link --manifest "$here/AndroidManifest.xml" -I "$jar" -o "$work/probe.apk"
unzip -q "$hello" 'lib/arm64-v8a/*' -d "$work/apk"
"$ndk/clang" --target=aarch64-linux-android29 -O1 -shared -s -Wall -o "$work/apk/lib/arm64-v8a/libprobe.so" "$here/storage.c"
(cd "$work/apk" && zip -q -r "$work/probe.apk" classes.dex lib)
keytool -genkeypair -keystore "$work/k" -storepass android -keypass android -alias k -keyalg RSA -validity 9999 -dname CN=probe 2>/dev/null
"$tools/zipalign" -f 4 "$work/probe.apk" "$work/aligned.apk"
"$tools/apksigner" sign --ks "$work/k" --ks-pass pass:android --out "$out" "$work/aligned.apk"
rm -f "$out.idsig"; ls -la "$out"
