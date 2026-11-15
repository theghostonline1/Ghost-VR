#!/bin/sh
# Ghost VR Wireless: the WiVRn v26.9 client with remote/patches/wivrn (side-by-side
# stream, colour range, ...) as its own app, dev.theghostonline.ghostvr.wireless, for
# Quest headsets. Writes remote/build/apk/GhostVR-Wireless-<version>.apk.
#   remote/tools/build_apk.sh [version]        (default: 26.9-gv2)
#   remote/tools/build_apk.sh [version] quest1  the Quest 1's own APK (GhostVR-Wireless-<version>-quest1.apk):
#                                               its system refuses an app listing "quest3" (adam 11-15)
# Needs: JDK 21 (Homebrew openjdk@21), the Android SDK at ANDROID_HOME with its
# licences accepted (the Gradle plugin fetches NDK 29.0.14206865, CMake 3.31.5 and
# platform 34 itself). The release key lives outside the repo,
# ~/.config/ghostvr-wireless/release.keystore (+ password); made on first use. Keep it:
# an update signed with another key won't install over the old one.
set -eu
VERSION=${1:-26.9-gv2}
VARIANT=${2:-}
DEVICES="quest|quest2|quest3|questpro"
NAME=GhostVR-Wireless-$VERSION
if [ "$VARIANT" = quest1 ]; then
	DEVICES="quest|quest2|questpro" # what adam's Quest 1 opened with
	NAME=$NAME-quest1
fi
HERE=$(cd "$(dirname "$0")" && pwd)
GV=$(cd "$HERE/../.." && pwd)
SRC=$("$HERE/wivrn_src.sh")
OUT=$GV/remote/build/apk
KEYDIR=${GV_APK_KEYDIR:-$HOME/.config/ghostvr-wireless}
export JAVA_HOME=${JAVA_HOME:-/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home}
export ANDROID_HOME=${ANDROID_HOME:-/opt/homebrew/share/android-commandlinetools}
export ANDROID_SDK_ROOT=$ANDROID_HOME
export PATH=$JAVA_HOME/bin:$GV/remote/tools/apk-assets:$PATH
export GV_WIVRN_APK_ASSETS=${GV_WIVRN_APK_ASSETS:-$GV/../ghostvr/refs/wivrn-deps/apk-v26.9/assets}
mkdir -p "$OUT" "$KEYDIR"

# release key, once
if [ ! -f "$KEYDIR/release.keystore" ]; then
	umask 077
	openssl rand -hex 24 > "$KEYDIR/password"
	keytool -genkeypair -keystore "$KEYDIR/release.keystore" -storepass "$(cat "$KEYDIR/password")" \
		-keypass "$(cat "$KEYDIR/password")" -alias default_key -keyalg RSA -keysize 4096 -validity 36500 \
		-dname "CN=Ghost VR Wireless, O=theghostonline" >/dev/null 2>&1
	echo "build_apk: made the release key in $KEYDIR (keep it)"
fi
cp "$KEYDIR/release.keystore" "$SRC/ks.keystore"

# launcher icons: the Ghost apps' template with a wireless glyph (apk-icon/make_icons.py)
export GV_APK_ICONS=$OUT/icons
python3 "$HERE/apk-icon/make_icons.py" "$GV_APK_ICONS" --preview "$OUT/icon-512.png"

printf 'sdk.dir=%s\ncmake.dir=%s\n' "$ANDROID_HOME" "$ANDROID_HOME/cmake/3.31.5" > "$SRC/local.properties"
# (CMake 3.31.5: the Gradle plugin does not fetch it; Google's cmake-3.31.5-darwin.zip unpacked there)
# no build machine path in the app: __FILE__ and debug paths under this tree are mapped out
# (gv_prefix_map, patch 0008; OpenSSL gets a neutral prefix there too)
cd "$SRC"
./gradlew --no-daemon assembleOculus \
	-Pgv_application_id=dev.theghostonline.ghostvr.wireless \
	-Pwivrn_app_name="Ghost VR Wireless" \
	-Pwivrn_git_tag=v26.9 \
	-Pwivrn_version="$VERSION" \
	-Pwivrn_versionCode="${GV_APK_VERSION_CODE:-2}" \
	-Pwivrn_css=images/wivrn-release.css \
	-Pfetchcontent_base_dir="$GV/remote/build/android/_deps" \
	-Pgv_prefix_map="$GV=/ghostvr" \
	-Pgv_supported_devices="$DEVICES" \
	-PsigningKeyPassword="$(cat "$KEYDIR/password")"
apk=$(ls -t "$SRC"/build/outputs/apk/oculus/*.apk | head -1)
cp "$apk" "$OUT/$NAME.apk"
rm -f "$SRC/ks.keystore"
# the same check the release makes: no home folder path in any native library
if unzip -p "$OUT/$NAME.apk" 'lib/*' | strings -a | grep -q "$HOME"; then
	echo "build_apk: a native library still names $HOME" >&2
	exit 1
fi
echo "build_apk: $OUT/$NAME.apk"
