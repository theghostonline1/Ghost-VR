#!/usr/bin/env bash
# Builds the prospero-win title (eboot.bin) on macOS, the way the fork's
# tools/build_native.sh does on Linux: boilerplate 9c0b994's link layout,
# CRT and native tool, payload SDK v0.42, clang 18 (Homebrew llvm@18).
#
#   build_title.sh <out dir> [extra cflags...]
#
# Extra cflags carry the VR title's switches (-DPW_VR_TITLE=1 ...).
# The source is pc/upstream.json's prospero_win revision (Playden's fork:
# upstream's releases plus the fixes Playden's kits carry) with this repo's
# title patch. The source list comes from that revision's own build script,
# so files a newer prospero-win adds are built without a change here.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pcvr=$(cd -- "$here/.." && pwd)
lock() { python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d[sys.argv[2]][sys.argv[3]])' \
    "$pcvr/upstream.json" "$1" "$2"; }
# The source: PW_SOURCE as it is, or a fresh worktree of the pinned revision with
# this repo's title patch, removed afterwards. Never a shared, already-patched
# tree: one title's patch left there once shipped in another title (LESSONS).
if [[ -n ${PW_SOURCE:-} ]]; then
    root=$PW_SOURCE
else
    base=$pcvr/prospero-win
    rev=$(lock prospero_win revision)
    [[ -d $base/.git || -f $base/.git ]] || git clone --quiet "$(lock prospero_win repo)" "$base"
    git -C "$base" cat-file -e "$rev^{commit}" 2>/dev/null ||
        git -C "$base" fetch --quiet "$(lock prospero_win repo)" "$rev"
    root=$(mktemp -d "${TMPDIR:-/tmp}/pw-title.XXXXXX")
    git -C "$base" worktree add --quiet --detach "$root" "$rev"
    trap 'git -C "$base" worktree remove --force "$root"' EXIT
    git -C "$root" apply "$here/patches/0001-prospero-win-vr-title.patch"
    # Steam online (G3): steam = online and the [helper] from entry.ini (needs prospero-win's [helper], 1011-1015).
    [[ ! -f $root/native/pw_helper_child.c ]] || git -C "$root" apply "$here/patches/0003-steam-online.patch"
    # our own emulator's saves (GSE Saves) never keep the game's own Steam API (Half-Life: Alyx 470/471)
    git -C "$root" apply "$here/patches/0004-steam-own-saves.patch"
    # what every prefix needs whatever kit made it: Wine's own media sources (winedmo), Steam's keys (round 486)
    git -C "$root" apply "$here/patches/0005-prefix-registry.patch"
    # every steam_api64.dll in the game's folder gets the emulator, Unreal's Engine/.../Steamworks copy too (round 486)
    git -C "$root" apply "$here/patches/0006-steam-api-every-copy.patch"
    # every prefix with SteamVR set as the OpenXR runtime, as a PC game expects (VR Kanojo 539, round 48)
    git -C "$root" apply "$here/patches/0007-openxr-steamvr.patch"
    # gbe_fork told the game's own interface versions (steam_interfaces.txt): Dreadhalls 549, Operation Warcade 474;
    # Valve's DLL from Steamworks 1.46 on (SteamClient017 and its own) isn't an emulator (RoboCop: Rogue City 727)
    git -C "$root" apply "$here/patches/0008-steam-interfaces.patch"
    # a tile's own profile is read whatever the library's size: past 32 games it opened the desktop (Hotel Elera 563)
    git -C "$root" apply "$here/patches/0009-tile-profile-first.patch"
    # the runtime's winegstreamer in every prefix, with its registration: xWMA sound had no decoder (Fallout 4 VR 587)
    git -C "$root" apply "$here/patches/0010-runtime-media.patch"
    # entry.ini steam_net = on keeps the emulator's networking: Source 2's local socket pair (Half-Life: Alyx)
    git -C "$root" apply "$here/patches/0011-steam-net.patch"
    # the DualSense goes past PS5XR first (its settings menu in the headset keeps the presses from the game), the rumble with it
    git -C "$root" apply "$here/patches/0012-vr-pad-first.patch"
    # a message box the game opens: shown as a notification and answered (The Talos Principle VR 651, Pirates VR 602);
    # the Sense controllers as the gamepad also while the DualSense is off (Devil May Cry 5 571)
    git -C "$root" apply "$here/patches/0013-message-boxes.patch"
    # Meta's OVRPlugin 1.103 runs a command through cmd.exe, which no PS5 title can start: its runtime ended the game (Paradiddle 625)
    git -C "$root" apply "$here/patches/0014-ovrplugin-cmd.patch"
    # the driver crashed on its saved shaders: the next start makes them new (Resident Evil 3 648)
    git -C "$root" apply "$here/patches/0015-shader-cache.patch"
    # Unreal's own movies decode on the processor: their hardware path needs shared D3D11 textures (EXD 660, The Midnight Walk 576)
    git -C "$root" apply "$here/patches/0016-unreal-movies.patch"
    # the log writer goes ahead of the game's threads and says when the title's loop gets no turn (Fallout 4 VR 619 674 682)
    git -C "$root" apply "$here/patches/0017-log-first.patch"
    # the prefix becomes the running user's before Wine starts: a prefix another owner wrote stopped Wine (556), and
    # kit048's server still checks (our wineserver 1101 was kit028's)
    git -C "$root" apply "$here/patches/0018-prefix-owner.patch"
    # a game whose threads once kept every core waiting for one another gets round-robin turns (Fallout 4 VR 688)
    git -C "$root" apply "$here/patches/0019-take-turns.patch"
    # the emulator turns on the DLC installed in the folder (DepotDownloader's depot list too) and keeps a
    # configs.app.ini the player changed (Gal*Gun 2 692)
    git -C "$root" apply "$here/patches/0020-steam-dlc-installed.patch"
    # any other window the game waits on (Wine's Browse for Folder, a launcher's dialog): a notification with its caption
    # and text, and L3 + R3 closes it; the headset shows no window of the game's before its VR (Silent Hill 3 VR 721);
    # the log names its dialog resource and module (+edit, +resource: RoboCop: Rogue City 727)
    git -C "$root" apply "$here/patches/0021-other-dialogs.patch"
    # Steam's library list (steamapps\libraryfolders.vdf) naming the folder that holds SteamVR's manifest, in the prefix's
    # Steam folder and, with Steam online, in the Steam host's: games that find SteamVR through it (VR Kanojo w24 636)
    git -C "$root" apply "$here/patches/0022-steam-libraryfolders.patch"
    # a box asking for Valve's Steam client (steamclient64.dll, "Steam isn't running") under the emulator: the notification
    # and the log say Steam online runs that client (Hogwarts Legacy 756, Subnautica 2 751)
    git -C "$root" apply "$here/patches/0023-steam-client-box.patch"
    # REFramework's games read the clock without a system call: it and its scripts ask all through a frame (RE7, 12-28)
    git -C "$root" apply "$here/patches/0024-fast-clock.patch"
    # a Quest store game closing itself because Meta's platform turned it down (nobody signed in): a notification says so (12-28)
    git -C "$root" apply "$here/patches/0025-meta-account.patch"
    # a game Playden installed with a publisher's sign-in (EA) runs as Playden's user: root can't read its 0600 files on /data
    git -C "$root" apply "$here/patches/0026-app-user.patch"
    # entry.ini [registry]: what a game's store or launcher writes on a PC (Titanfall 2 VR: TF2VR_OPENXR, Install Dir)
    git -C "$root" apply "$here/patches/0027-registry-values.patch"
    # a patch that is in the folder and not above would be missing from the release without a word
    for p in "$here"/patches/*.patch; do
        n=$(basename "$p")
        [[ $n == 0002-lapy-keep-level.patch ]] || grep -q "^ .*git -C \"\$root\" apply \"\$here/patches/$n\"" "$here/build_title.sh" ||
            { echo "build_title.sh doesn't apply $n" >&2; exit 2; }
    done
fi
foundation=$pcvr/refs/boilerplate-9c0b994
export PS5_PAYLOAD_SDK=$pcvr/refs/sdk/ps5-payload-sdk
export LLVM_CONFIG=${LLVM_CONFIG:-/opt/homebrew/opt/llvm@18/bin/llvm-config}
export PS5_CLANG=${PS5_CLANG:-/opt/homebrew/opt/llvm@18/bin/clang}
sdk=$PS5_PAYLOAD_SDK
native=$foundation/tooling/native
tool=$foundation/build/host/ps5-native-tool
layout=$native/ps5-pie-high.ld
pin=$(sed -n 's/^pin=//p' "$root/tools/build_native.sh")
[[ $pin == 9c0b994* ]] || { echo "prospero-win now pins foundation $pin: add it to deps.sh" >&2; exit 2; }
out=$1; shift
extra=("$@")
build=$out/obj
rm -rf -- "$build"; mkdir -p "$build/import-stubs"

cc=(sh "$foundation/tooling/prospero-clang18")
build_id=$(git -C "$root" rev-parse --short HEAD)-vr
common=(-DPW_BUILD_ID=\""$build_id"\" -ffile-prefix-map="$root"=prospero-win -O2 -Wall -Wextra -Werror
        -ffunction-sections -fdata-sections
        -I"$root/include" -I"$root/src" -I"$root/native" -I"$root/native/ps5log"
        -I"$root/third_party/mbedtls-publication/include" -I"$root/third_party/mbedtls-publication"
        -DMBEDTLS_CONFIG_FILE=\"pw_publication_config.h\" -DPW_MANAGED_DESCRIPTOR_REQUIRED=0
        -DPW_WINE64_SCRIPT=0 -DPW_WINE64_SECONDS=0 -DPW_WINE64_SCRIPT_CYCLES=2 -DPW_WINE64_WAIT_WATCHDOG=0
        -DPW_FIXED_PROFILE=\"\" -DPW_WINE64_ROOT_DATA=\"/data/prospero-win\"
        -DPW_WINE64_ROOT_SANDBOX=\"/download0/prospero-win\" -DPW_TITLE_PROBE=0
        "${extra[@]}")
# The compiled title ID is only the fallback (the title asks the kernel); a title may name its own.
[[ " ${extra[*]} " == *" -DPW_TITLE_ID="* ]] || common+=(-DPW_TITLE_ID=\"PPSA99995\")
# The title's sources, as its build script lists them.
sources=()
while read -r word; do
    [[ -n $word ]] && sources+=("$word")
done < <(awk '/^sources=\(/{f=1;next} f&&/^\)/{exit} f' "$root/tools/build_native.sh" | tr -s ' \t' '\n\n')
(( ${#sources[@]} > 20 )) || { echo "no source list in $root/tools/build_native.sh" >&2; exit 2; }
objects=()
for source in "${sources[@]}"; do
    object="$build/${source//\//_}.o"
    "${cc[@]}" -std=c11 "${common[@]}" -c "$root/$source" -o "$object"
    objects+=("$object")
done
"${cc[@]}" -std=c11 "${common[@]}" -include "$root/native/ps5log/ps5log_ps5_net.h" \
    -c "$root/native/ps5log/ps5log.c" -o "$build/ps5log.o"
"${cc[@]}" -std=c11 "${common[@]}" -c "$root/native/ps5log/ps5log_ps5_net.c" -o "$build/ps5log_ps5_net.o"
"${cc[@]}" -std=c++20 -O2 -Wall -Wextra -Werror -fno-exceptions -fno-rtti \
    -ffunction-sections -fdata-sections -c "$native/app_crt.cpp" -o "$build/app_crt.o"
objects+=("$build/ps5log.o" "$build/ps5log_ps5_net.o" ${PW_EXTRA_OBJECTS:-})

"${cc[@]}" -std=c11 -O2 -fPIC -c "$root/native/stubs/libSceAgc.c" -o "$build/agc-import.o"
"$sdk/bin/prospero-lld" --shared -soname libSceAgc.prx -o "$build/import-stubs/libSceAgc.so" "$build/agc-import.o"
"${cc[@]}" -std=c11 -O2 -fPIC -c "$root/native/stubs/libSceAgcDriver.c" -o "$build/agc-driver-import.o"
"$sdk/bin/prospero-lld" --shared -soname libSceAgcDriver.prx \
    -o "$build/import-stubs/libSceAgcDriver.so" "$build/agc-driver-import.o"
# The microphone (kit029+ native/pw_audio_in_ps5.c): the payload SDK has no libSceAudioIn stub, so the revision's
# own facade names its imports, linked --no-as-needed as its build_native.sh does (weak references alone are dropped).
audio_in_link=() audio_in_stub=()
if [[ -f $root/native/stubs/libSceAudioIn.c ]]; then
    "${cc[@]}" -std=c11 -O2 -fPIC -c "$root/native/stubs/libSceAudioIn.c" -o "$build/audio-in-import.o"
    "$sdk/bin/prospero-lld" --shared -soname libSceAudioIn.prx \
        -o "$build/import-stubs/libSceAudioIn.so" "$build/audio-in-import.o"
    audio_in_link=(--no-as-needed "$build/import-stubs/libSceAudioIn.so")
    audio_in_stub=(--stub "$build/import-stubs/libSceAudioIn.so")
fi

# lld binds each import to the first library that defines it, and the SDK's
# other libkernel stubs (libkernel_stub_weak.so is soname libkernel_web.sprx,
# libkernel_sys.so, libkernel_web.so) define what libkernel.so does. A title
# that binds to them crashes at its first kernel call (FW 12.40, 13.60), so
# libkernel.so goes first and the others are left out, as build_native.sh does.
sdk_libs=("$sdk/target/lib/libkernel.so")
for library in "$sdk"/target/lib/*.so; do
    case ${library##*/} in libkernel*.so) ;; *) sdk_libs+=("$library") ;; esac
done
"$sdk/bin/prospero-lld" -T "$layout" --eh-frame-hdr -e _start \
    -o "$build/llvm-pie.elf" "$build/app_crt.o" "${objects[@]}" \
    --as-needed "${sdk_libs[@]}" "$build/import-stubs/libSceAgc.so" \
    "$build/import-stubs/libSceAgcDriver.so" ${audio_in_link[@]+"${audio_in_link[@]}"}
"$tool" link --in "$build/llvm-pie.elf" --out "$build/eboot.elf" \
    --stub-dir "$sdk/target/lib" --module-sdk 0x02000009 \
    --stub "$build/import-stubs/libSceAgc.so" --stub "$build/import-stubs/libSceAgcDriver.so" \
    ${audio_in_stub[@]+"${audio_in_stub[@]}"} \
    --companion-sdk 0x08050001 --file-name eboot.elf
"$tool" self --sign --in "$build/eboot.elf" --out "$out/eboot.bin" --magic 0x1D3D154F
# The local process of a profile's [helper] (prospero-win native/pw_helper_child.c), as the revision's own
# build_native.sh makes it: the title starts it as bdj.elf, for which the system skips its module preload, so it has
# its own _start and links libkernel, the system C library and the module loader only (it loads libSceNet itself).
if [[ -f $root/native/pw_helper_child.c ]]; then
    child_objects=()
    for source in native/pw_helper_child.c src/pw_wine_start.c wine/ps5/pw_wine_prx.c; do
        object="$build/child_${source//\//_}.o"
        "${cc[@]}" -std=c11 "${common[@]}" -fno-stack-protector -c "$root/$source" -o "$object"
        child_objects+=("$object")
    done
    "$sdk/bin/prospero-lld" -T "$layout" --eh-frame-hdr -e _start -o "$build/bdj-pie.elf" "${child_objects[@]}" \
        --as-needed "$sdk/target/lib/libkernel.so" "$sdk/target/lib/libSceLibcInternal.so" "$sdk/target/lib/libSceSysmodule.so"
    "$tool" link --in "$build/bdj-pie.elf" --out "$build/bdj.elf" --stub-dir "$sdk/target/lib" --module-sdk 0x02000009 \
        --companion-sdk 0x08050001 --file-name bdj.elf
    "$tool" self --sign --in "$build/bdj.elf" --out "$out/bdj.elf" --magic 0x1D3D154F
    shasum -a 256 "$out/bdj.elf"
fi
/opt/homebrew/opt/llvm@18/bin/llvm-readelf --dyn-syms "$build/llvm-pie.elf" |
    awk '$7 == "UND" { print $8 }' | sort -u > "$build/PW_DYNAMIC_IMPORTS.txt"
! grep -qx strcasestr "$build/PW_DYNAMIC_IMPORTS.txt" || { echo "strcasestr is banned" >&2; exit 2; }
git -C "$root" rev-parse HEAD > "$out/PROSPERO_WIN_REVISION"
shasum -a 256 "$out/eboot.bin"
