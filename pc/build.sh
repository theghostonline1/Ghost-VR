#!/usr/bin/env bash
# Builds what every PC VR tile shares:
#   ./build.sh shell              out/shell: the one title eboot, Lapy helper and its module
#   ./build.sh runtime            out/runtime/<kit>: upstream.json's kit (Playden's build of prospero-win:
#                                 its Wine, DXVK, Mesa and OpenAL Soft) and the games' shared files
#   ./build.sh runtime kit012|pw020   the older runtimes, for comparison runs
# Run ./deps.sh once first. Needs LLVM 18 (Homebrew llvm@18), mingw-w64, CMake, Ninja and Python 3.
# A game's tile is made on the console by the Ghost VR app from out/shell, see engine/build_kit.sh.
set -euo pipefail
cd "$(dirname "$0")"
P=$PWD
O=$P/out
WHAT=${1:?usage: ./build.sh shell | ./build.sh runtime [name]}
KIT_NAME=$(python3 -c 'import json; print(json.load(open("upstream.json"))["kit"]["name"])')
KIT_DIR=dl/$(python3 -c 'import json,os; print(os.path.basename(json.load(open("upstream.json"))["kit"]["url"])[:-4])')-runtime
mkdir -p "$O"
export LLVM_CONFIG=${LLVM_CONFIG:-/opt/homebrew/opt/llvm@18/bin/llvm-config}

# One helper for every tile: it serves FAKE79### titles listed in a file only root can write.
helper() {
    (cd refs/leolobato_playden-ps5/third_party/PS5-Lapy-JB-Daemon &&
        python3 tools/build_owned_daemon.py --sdk "$P/refs/sdk/ps5-payload-sdk" \
            --logging-client "$P/prospero-win-src/native/ps5log" --elf-helper \
            --title-rule FAKE79 --allow-list /data/ghostvr/title-rule/allow-list)
}
case $WHAT in
shell)
    vrtitle/build_title.sh "$O/shell" -DPW_VR_TITLE=1 -DPW_VR_SHELL=1
    rm -rf "$O/shell/obj"
    helper
    cp refs/leolobato_playden-ps5/third_party/PS5-Lapy-JB-Daemon/build/owned_root_helper-FAKE79-rule/lapy.elf "$O/shell/"
    mkdir -p "$O/shell/sce_module"
    cp "$KIT_DIR/title/sce_module/libc.prx" "$O/shell/sce_module/"
    cp "$KIT_DIR/title/win/mesa-zink-manifest.json" "$O/shell/"
    ;;
runtime)
    NAME=${2:-$KIT_NAME}
    # PS VR2 and the WiVRn remote headset (Stream to headset, GV_REMOTE=1) in one wineopenxr.prx
    ../remote/build_ps5.sh
    GV_REMOTE_LIB=$PWD/../remote/build/ps5/libgv_remote.a wineopenxr/build_unix.sh wineopenxr/out-unix
    wineopenxr/build_pe.sh wineopenxr/out-pe
    nullmedia/build.sh
    python3 vrtitle/stage_runtime.py "$NAME" "$O"
    ;;
*) echo "unknown target $WHAT" >&2; exit 2 ;;
esac
echo "built $WHAT"
