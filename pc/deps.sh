#!/usr/bin/env bash
# Fetches what the build needs into refs/ and dl/ (pinned versions), and
# applies this project's patches to prospero-win and Lapy.
#
#   ./deps.sh
#
# Needs git, curl, unzip, tar and Python 3. FFmpeg is cross-built with
# x86_64-w64-mingw32-gcc (Homebrew: mingw-w64).
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p refs dl

clone() { # url commit-or-tag dir
    { [ -e "$3/.git" ] || [ -n "$(ls -A "$3" 2>/dev/null)" ]; } && return   # cloned, or put there already
    git clone --quiet "$1" "$3"
    git -C "$3" checkout --quiet "$2"
}
fetch() { # url file
    [ -f "$2" ] || curl -fL --retry 3 -o "$2" "$1"
}

# prospero-win (GPL-3.0) at upstream.json's revision: Playden's fork, upstream's releases plus the fixes
# its kits carry. prospero-win/ is the clone; prospero-win-src/ a clean checkout of the locked revision
# (wineopenxr's headers, the helper's logging client). build_title.sh patches its own fresh worktree.
lock() { python3 -c 'import json,sys; print(json.load(open("upstream.json"))[sys.argv[1]][sys.argv[2]])' "$1" "$2"; }
PW_REPO=$(lock prospero_win repo); PW_REV=$(lock prospero_win revision)
[ -e prospero-win/.git ] || git clone --quiet "$PW_REPO" prospero-win
git -C prospero-win cat-file -e "$PW_REV^{commit}" 2>/dev/null || git -C prospero-win fetch --quiet "$PW_REPO" "$PW_REV"
if [ -e prospero-win-src/.git ]; then
    git -C prospero-win-src checkout --quiet --detach "$PW_REV"
else
    git -C prospero-win worktree add --quiet --detach "$PWD/prospero-win-src" "$PW_REV"
fi
# The runtime kit Playden packaged from that revision: Wine, DXVK, Mesa, OpenAL Soft (fetch_kit_runtime.py).
KIT_URL=$(lock kit url); KIT_DIR=dl/$(basename "$KIT_URL" .zip)-runtime
grep -qs "$(lock kit runtime_revision)" "$KIT_DIR/REVISION" || python3 vrtitle/fetch_kit_runtime.py "$KIT_URL" "$KIT_DIR"
# prospero-win v0.2.0's released package: the title app's layout stage.py starts from (its Wine is replaced).
fetch https://github.com/mpereiraesaa/prospero-win/releases/download/v0.2.0/prospero-win-v0.2.0.zip dl/prospero-win-v0.2.0.zip
[ -d dl/pw020/PPSA99995 ] || { mkdir -p dl/pw020; unzip -q dl/prospero-win-v0.2.0.zip -d dl/pw020; }

# PC5 v1.0.0 (LGPL-2.1): its template prefix (DXVK 2.6.2-prospero2, VKD3D-Proton 2.14.1).
fetch https://github.com/bornaradusin/PC5/releases/download/v1.0.0/PPSA11018.zip dl/PPSA11018.zip
[ -d dl/pc5/PPSA11018 ] || { mkdir -p dl/pc5; unzip -q dl/PPSA11018.zip -d dl/pc5; }

# Build tools: the PS5 payload SDK v0.42 and ps5-native-app-boilerplate (module tool, link layout).
fetch https://github.com/ps5-payload-dev/sdk/releases/download/v0.42/ps5-payload-sdk.zip dl/ps5-payload-sdk.zip
[ -d refs/sdk/ps5-payload-sdk ] || { mkdir -p refs/sdk; unzip -q dl/ps5-payload-sdk.zip -d refs/sdk; }
clone https://github.com/mpereiraesaa/ps5-native-app-boilerplate.git 9c0b994 refs/boilerplate-9c0b994
clone https://github.com/mpereiraesaa/ps5-native-app-boilerplate.git 3059751 refs/boilerplate-3059751
for b in refs/boilerplate-9c0b994 refs/boilerplate-3059751; do
    n=$b/tooling/native
    [ -x "$b/build/host/ps5-native-tool" ] || { mkdir -p "$b/build/host"; clang++ -std=c++20 -O2 \
        "$n/native_app_builder.cpp" "$n/self_container.cpp" "$n/elf_object.cpp" "$n/sce_module_writer.cpp" \
        -lz -o "$b/build/host/ps5-native-tool"; }
done

# Lapy (MIT): the /data helper, one per title, with its keep-level switch.
if [ ! -d refs/lapy-b48b7d7 ]; then
    clone https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon.git b48b7d7 refs/lapy-b48b7d7
    git -C refs/lapy-b48b7d7 apply "$PWD/vrtitle/patches/0002-lapy-keep-level.patch"
fi

# Vulkan headers.
[ -d refs/Vulkan-Headers ] || git clone --quiet --depth 1 --branch v1.4.354 \
    https://github.com/KhronosGroup/Vulkan-Headers.git refs/Vulkan-Headers

# OpenComposite (GPL-3.0) at cff07db: OpenVR on OpenXR, built as the game's openvr_api.dll, with this
# project's patch (mingw build, Half-Life: Alyx's struct returns and VRControlPanel, see the patch).
if [ ! -d refs/OpenComposite ]; then
    clone https://gitlab.com/znixian/OpenOVR.git cff07db75c4823afe93ed7027b03d5f7bc86f164 refs/OpenComposite
    git -C refs/OpenComposite submodule update --init --quiet libs/glm libs/openxr-sdk
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0001-opencomposite-ps5.patch"
fi
# 0002: OpenVR 2.12/2.15 interfaces (Steam's Half-Life: Alyx asks IVRSystem_026). Also lands on a checkout made
# before it existed; a build directory configured before it has to be removed (its generated interfaces are old)
if [ ! -f refs/OpenComposite/OpenVRHeaders/openvr-2.15.6.h ]; then
    git -C refs/OpenComposite apply --whitespace=nowarn "$PWD/opencomposite/patches/0002-openvr-2.15.patch"
fi
# 0003: IVRNotifications_002 (Batman: Arkham VR stops on a box naming it, /gvr 230 308 347)
if [ ! -f refs/OpenComposite/OpenOVR/Reimpl/CVRNotifications.cpp ]; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0003-ivrnotifications.patch"
fi
# 0004: when frames stop, where the app was in WaitGetPoses/Submit/PostPresentHandoff (/gvr 331 348 352 353 356)
if ! grep -q probe_watch_start refs/OpenComposite/OpenOVR/Reimpl/BaseCompositor.cpp; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0004-frame-stop-probe.patch"
fi
# 0005: IVRIPCResourceManagerClient (Steam's current Half-Life: Alyx stops on a box naming _004, /gvr 336); an interface
# nobody has answers InterfaceNotFound as SteamVR does, instead of a box that ends the game
if ! grep -q ipc_resource_manager refs/OpenComposite/OCOVR/openvr_api.cpp; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0005-missing-interfaces.patch"
fi
# 0006: on PS5XR (XR_PS5XR_reattach_action_sets) a game's inputs go on the running session; the input restart is
# what Unity games hung in (/gvr 340 352 353 356 365 366 377 378 406)
if ! grep -q oc_xr_reattach_action_sets refs/OpenComposite/DrvOpenXR/XrBackend.h; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0006-reattach-action-sets.patch"
fi
# 0007: a Touch binding written with the other hand's face buttons (right x/y, left a/b) goes to the button in the
# same place on this hand instead of being dropped (/gvr 444 452 456 458: "Built invalid input path ... skipping")
if ! grep -q SameFaceButtonOnThisHand refs/OpenComposite/OpenOVR/Reimpl/BaseInput.cpp; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0007-touch-face-buttons.patch"
fi
# 0008: VR_RuntimePath answers instead of aborting, and VR_GetRuntimePath (Valve's DLL since SDK 1.8) is there: both
# give the runtime openvrpaths.vrpath names, as Valve's DLL does
if ! grep -q VR_GetRuntimePath refs/OpenComposite/OCOVR/openvr_api.cpp; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0008-runtime-path.patch"
fi
# 0009: OpenVR 0.9.11 (Unreal 4.10's plugin, Trials on Tatooine 536): IVRSystem_007, IVRCompositor_008, IVROverlay_006 and
# IVRApplications_001, and with `openvr0911 = on` in opencomposite.ini (the install writes it) the old exports hand them out
if [ ! -f refs/OpenComposite/OpenVRHeaders/openvr-0.9.11.h ]; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0009-openvr-0911.patch"
fi
# 0010: builds for i386 too (OC_ARCH=i686 opencomposite/build.sh), for 32-bit OpenVR games (Home Sweet Home 515,
# Qantas VR 394): MSVC's thiscall struct returns get their own thunks, a swapchain handle is a 64-bit integer there
if ! grep -q "xchg %ecx, 4(%esp)" refs/OpenComposite/OpenOVR/Misc/msvc_aggregate_returns.cpp; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0010-i386.patch"
fi
# 0011: SKSEVR and F4SEVR started inside the game and plugins.txt made from the mods in Data (Skyrim VR 430)
if [ ! -f refs/OpenComposite/OCOVR/script_extender.cpp ]; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0011-script-extenders.patch"
fi
# 0012: the keyboard's answer (Skyrim VR's and Fallout 4 VR's name): the game's own text, no abort when it's placed
if ! grep -q 'already answered' refs/OpenComposite/OpenOVR/Reimpl/BaseOverlay.cpp; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0012-keyboard-answer.patch"
fi
# 0013: SetDominantHand swaps the bindings' left- and right-hand inputs for games whose manifest says
# supports_dominant_hand_setting (HL:A left-handed: the gun was in the left hand, its trigger still on the right). The hand
# is kept per manifest in %LOCALAPPDATA%\OpenComposite and used at the next manifest load (the next start of the game)
if ! grep -q DominantHandFile refs/OpenComposite/OpenOVR/Reimpl/BaseInput.h; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0013-dominant-hand.patch"
fi
# 0012: a loading screen between the mailbox's hlvr/interstitials begin_loading and end_loading (SteamVR draws one there,
# the game sends no picture of its own: the headset went black on every HL:A level load)
if [ ! -f refs/OpenComposite/OpenOVR/Misc/gv_loading_screen.h ]; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0014-loading-screen.patch"
fi
# 0013: on that loading screen and at start-up, HL:A's City 17 hologram from the game's own map_hologram_steamvr model,
# with a LOADING title behind it, as SteamVR shows it
if [ ! -f refs/OpenComposite/OpenOVR/Misc/gv_hologram.h ]; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0015-hologram.patch"
fi
# 0016: a picture in a format the runtime has no swapchain for (BC1 skyboxes, 16-bit, float) is drawn into an RGBA8 one,
# and a skybox or overlay that can't be shown is left out: both ended the game (The Thrill of the Fight 629)
if ! grep -q DrawToImage refs/OpenComposite/OpenOVR/Compositor/dx11compositor.h; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0016-any-picture-format.patch"
fi
# 0017: a render model's texture loaded into no texture, or one that can't take it, gets OpenVR's error (it crashed: 617)
if ! grep -q ProtectContext refs/OpenComposite/OpenOVR/Reimpl/BaseRenderModels.cpp; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0017-render-model-textures.patch"
fi
# 0018: a second openvr_api.dll in the same game (a player's own beside ours) answers from the running one: the game asked
# the copy that never started, and its hands stayed on the floor (618)
if ! grep -q OPENCOMPOSITE_RUNNING_COPY refs/OpenComposite/OCOVR/openvr_api.cpp; then
    git -C refs/OpenComposite apply "$PWD/opencomposite/patches/0018-one-running-copy.patch"
fi
# 0019: a binding's held, single, long, toggle_button and scalar_constant inputs (cyubeVR's buttons are all held: 11 of its
# 69 actions were bound, 650 658), and a double press that one press read twice doesn't set off
if ! grep -q counted_press refs/OpenComposite/OpenOVR/Reimpl/BaseInput.h; then
    git -C refs/OpenComposite apply --whitespace=nowarn "$PWD/opencomposite/patches/0019-button-inputs.patch"
fi
# 0020: a vibration with numbers OpenXR doesn't take (a negative frequency, a strength above 1) is played, and one the
# runtime can't play ends nothing: Fruit Ninja VR 2 closed on its menu (655)
if ! grep -q trigger_code refs/OpenComposite/OpenOVR/Reimpl/BaseInput.cpp; then
    git -C refs/OpenComposite apply --whitespace=nowarn "$PWD/opencomposite/patches/0020-any-vibration.patch"
fi

# The Wine runtime of Playden's kit 0.12 (prospero-win f729534, github.com/leolobato/prospero-win):
# v0.2.0's plus the memory fixes a game this size needs (patches 0603 and 0982). Its lib/ and share/ only.
[ -f dl/playden-kit-0.12-runtime/REVISION ] || python3 vrtitle/fetch_kit_runtime.py \
    https://github.com/leolobato/playden-ps5/releases/download/v0.6.0/playden-kit-0.12.zip dl/playden-kit-0.12-runtime

# REFramework nightly 01433 (MIT) and its VR files (the OpenXR loader, Apache-2.0).
R=https://github.com/praydog/REFramework-nightly/releases/download/nightly-01433-d4611aef1d63effd3a736bdf9404ea702428017d
mkdir -p dl/reframework
fetch $R/REFramework.zip dl/reframework/REFramework.zip
fetch $R/VR.zip dl/reframework/VR.zip
if [ ! -d dl/reframework/stage ]; then
    mkdir -p dl/reframework/stage
    unzip -q dl/reframework/REFramework.zip -d dl/reframework/stage
    unzip -q dl/reframework/VR.zip openxr_loader.dll 'reframework/*' -d dl/reframework/stage
fi

# gbe_fork (LGPL-3.0), the Goldberg Steam emulator: its regular 64-bit steam_api64.dll, unmodified.
G=https://github.com/Detanup01/gbe_fork
fetch $G/releases/download/release-2026_09_27/emu-win-release-vs22.7z dl/gbe-emu-win-release-vs22.7z
if [ ! -f dl/gbe/steam/steam_api64.dll ]; then
    mkdir -p dl/gbe/steam
    tar -xOf dl/gbe-emu-win-release-vs22.7z release/regular/x64/steam_api64.dll > dl/gbe/steam/steam_api64.dll
    echo "70d9826a402d3a78b0c07e9f7ea7c6832468a1113013f31ea570fccaa5445ea9  dl/gbe/steam/steam_api64.dll" | shasum -a 256 -c -
    curl -fL --retry 3 -o dl/gbe/steam/LICENSE https://raw.githubusercontent.com/Detanup01/gbe_fork/release-2026_09_27/LICENSE
fi

# FFmpeg 7.1.1 (LGPL-2.1+), static for x86_64 Windows, for MFReadWrite.dll.
fetch https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz dl/ffmpeg-7.1.1.tar.xz
if [ ! -f refs/ffmpeg/install-mingw/lib/libavcodec.a ]; then
    mkdir -p refs/ffmpeg/build-mingw
    [ -d refs/ffmpeg/ffmpeg-7.1.1 ] || tar -xf dl/ffmpeg-7.1.1.tar.xz -C refs/ffmpeg
    root=$(cd refs/ffmpeg && pwd)
    (cd refs/ffmpeg/build-mingw && sh "$PWD/../../../nullmedia/ffmpeg-configure.sh" "$root" && make -s -j4 && make -s install)
fi
echo "deps ready"
