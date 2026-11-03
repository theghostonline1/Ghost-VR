#!/usr/bin/env bash
# Builds prospero-win v0.2.0's title (eboot.bin) on macOS, the way
# tools/build_native.sh does on Linux: boilerplate 9c0b994's link layout,
# CRT and native tool, payload SDK v0.42, clang 18 (Homebrew llvm@18).
#
#   build_title.sh <out dir> [extra cflags...]
#
# Extra cflags carry the VR title's switches (-DPW_VR_TITLE=1 ...).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pcvr=$(cd -- "$here/.." && pwd)
# The source: PW_SOURCE as it is, or a fresh worktree of prospero-win v0.2.0 with
# this repo's title patch, removed afterwards. Never a shared, already-patched
# tree: one title's patch left there once shipped in another title (LESSONS).
if [[ -n ${PW_SOURCE:-} ]]; then
    root=$PW_SOURCE
else
    base=$pcvr/prospero-win-v020
    root=$(mktemp -d "${TMPDIR:-/tmp}/pw-title.XXXXXX")
    git -C "$base" worktree add --quiet --detach "$root" HEAD
    trap 'git -C "$base" worktree remove --force "$root"' EXIT
    git -C "$root" apply "$here/patches/0001-prospero-win-vr-title.patch"
fi
foundation=$pcvr/refs/boilerplate-9c0b994
export PS5_PAYLOAD_SDK=$pcvr/refs/sdk/ps5-payload-sdk
export LLVM_CONFIG=${LLVM_CONFIG:-/opt/homebrew/opt/llvm@18/bin/llvm-config}
export PS5_CLANG=${PS5_CLANG:-/opt/homebrew/opt/llvm@18/bin/clang}
sdk=$PS5_PAYLOAD_SDK
native=$foundation/tooling/native
tool=$foundation/build/host/ps5-native-tool
layout=$native/ps5-pie-high.ld
out=$1; shift
extra=("$@")
build=$out/obj
rm -rf -- "$build"; mkdir -p "$build/import-stubs"

cc=(sh "$foundation/tooling/prospero-clang18")
build_id=$(git -C "$root" rev-parse --short HEAD)-vr
common=(-DPW_BUILD_ID=\""$build_id"\" -ffile-prefix-map="$root"=prospero-win -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections
        -I"$root/include" -I"$root/src" -I"$root/native" -I"$root/native/ps5log"
        -DPW_WINE64_SCRIPT=0 -DPW_WINE64_SECONDS=0 -DPW_WINE64_SCRIPT_CYCLES=2 -DPW_WINE64_WAIT_WATCHDOG=0
        "${extra[@]}")
sources=(
    native/wine64_main.c native/pw_diagnostics.c native/pw_audio_ps5.c native/pw_pad_ps5.c native/pw_agc_ps5.c
    native/pw_agc_submit_lifecycle.c native/pw_videoout_ps5.c native/pw_data_mount.c
    native/pw_lapy_elevation.c
    native/pw_wine_display.c native/pw_wine_library.c native/pw_hid_ps5.c native/pw_wine_prefix.c
    src/pw_result.c src/pw_wine_start.c src/pw_wine_launch.c src/pw_game_profile.c src/pw_prefix_temp.c
    src/pw_app_profile.c src/pw_profile_catalog.c src/pw_launcher_render.c src/pw_present.c
    src/pw_pad.c src/pw_game_menu.c src/pw_hid.c src/pw_spinner.c src/pw_script_input.c src/pw_tsc_calibrate.c
    wine/ps5/pw_wine_prx.c
)
objects=()
for source in "${sources[@]}"; do
    [[ -f $root/$source ]] || continue   # v0.2.0 may not have every later file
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

# lld binds each import to the first library that defines it, and the SDK's
# libkernel_stub_weak.so (soname libkernel_web.sprx), libkernel_sys.so and
# libkernel_web.so define what libkernel.so does. A glob that sorts them first
# (Homebrew bash 5.3 does) gives a title that crashes at its first kernel call
# on FW 12.40, so they are left out.
sdk_libs=()
for library in "$sdk"/target/lib/*.so; do
    case ${library##*/} in *_stub_weak.so|libkernel_sys.so|libkernel_web.so) ;; *) sdk_libs+=("$library") ;; esac
done
"$sdk/bin/prospero-lld" -T "$layout" --eh-frame-hdr -e _start \
    -o "$build/llvm-pie.elf" "$build/app_crt.o" "${objects[@]}" \
    --as-needed "${sdk_libs[@]}" "$build/import-stubs/libSceAgc.so" \
    "$build/import-stubs/libSceAgcDriver.so"
"$tool" link --in "$build/llvm-pie.elf" --out "$build/eboot.elf" \
    --stub-dir "$sdk/target/lib" --module-sdk 0x02000009 \
    --stub "$build/import-stubs/libSceAgc.so" --stub "$build/import-stubs/libSceAgcDriver.so" \
    --companion-sdk 0x08050001 --file-name eboot.elf
"$tool" self --sign --in "$build/eboot.elf" --out "$out/eboot.bin" --magic 0x1D3D154F
/opt/homebrew/opt/llvm@18/bin/llvm-readelf --dyn-syms "$build/llvm-pie.elf" |
    awk '$7 == "UND" { print $8 }' | sort -u > "$build/PW_DYNAMIC_IMPORTS.txt"
! grep -qx strcasestr "$build/PW_DYNAMIC_IMPORTS.txt" || { echo "strcasestr is banned" >&2; exit 2; }
shasum -a 256 "$out/eboot.bin"
