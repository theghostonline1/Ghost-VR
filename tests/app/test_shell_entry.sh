#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# The shell title's run-time entry on the Mac: entry.ini in, set-up files and a profile out, for a
# REFramework game with an add-on and the Steam emulator swap, and an OpenVR game with a long env.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
base=$repo/pc/prospero-win
rev=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["prospero_win"]["revision"])' "$repo/pc/upstream.json")
work=$(cd "$(mktemp -d "${TMPDIR:-/tmp}/gv-shell.XXXXXX")" && pwd -P)
tree=$work/pw
git -C "$base" worktree add --quiet --detach "$tree" "$rev"
trap 'git -C "$base" worktree remove --force "$tree"; rm -rf "$work"' EXIT
git -C "$tree" apply "$repo/pc/vrtitle/patches/0001-prospero-win-vr-title.patch"
# Steam online (G3) on a revision with prospero-win's [helper], as build_title.sh applies it
[[ ! -f $tree/native/pw_helper_child.c ]] || git -C "$tree" apply "$repo/pc/vrtitle/patches/0003-steam-online.patch"
# entry.ini steam_net (the emulator's networking for Half-Life: Alyx), on the [game] keys 0003 adds
[[ ! -f $tree/native/pw_helper_child.c ]] || git -C "$tree" apply "$repo/pc/vrtitle/patches/0011-steam-net.patch"
# threads that take turns for a game that froze with every core busy (Fallout 4 VR 688): its profile part
git -C "$tree" apply --include=native/wine64_main.c "$repo/pc/vrtitle/patches/0019-take-turns.patch"

# The block, from its opening #ifdef (the one before "One shell eboot serves every game's Home tile")
# to the #endif before the helper exchange.
awk 'prev ~ /^#ifdef PW_VR_SHELL$/ && /^\/\* One shell eboot serves every game/ && !done {on=1; done=1; print prev}
     /Complete the one-shot helper exchange/ {on=0} on {print} {prev=$0}' \
    "$tree/native/wine64_main.c" > "$work/tile_block.inc"
grep -q 'static void tile_setup' "$work/tile_block.inc"
root=$work/fs
cc -std=gnu11 -w -DPW_VR_SHELL=1 '-Dpw_diagnostics_starved_mark(path)=((void)(path))' -DPW_WINE64_ROOT_DATA="\"$root/prospero-win\"" -DTILE_RUNTIMES="\"$root/runtime\"" \
   -DTILE_GAMES="\"$root/games\"" -I"$work" -I"$tree/src" -I"$tree/include" "$here/shell_harness.c" -o "$work/harness"
# The parser's own sources. pw_result.c and pw_steam_view.c ([steam]
# install_dir, prospero-win d9c00be on) are only in the revisions that have
# them, so each is named only when the pinned tree carries it.
profile_src="$tree/src/pw_game_profile.c $tree/src/pw_app_profile.c"
for optional in pw_result.c pw_steam_view.c; do
    [ -f "$tree/src/$optional" ] && profile_src="$profile_src $tree/src/$optional"
done
# shellcheck disable=SC2086
cc -std=gnu11 -w -I"$tree/src" -I"$tree/include" "$here/profile_check.c" $profile_src -o "$work/check"

fails=0
expect() {
    local name=$1 ok
    shift
    if (($# == 1)); then eval "$1" > /dev/null 2>&1 && ok=1 || ok=0; else "$@" > /dev/null 2>&1 && ok=1 || ok=0; fi
    if ((ok)); then echo "ok   $name"; else echo "FAIL $name"; fails=$((fails + 1)); fi
}

kit=$root/runtime/pw020
mkdir -p "$kit/pcvr/prefix/drive_c/windows" "$kit/pcvr/prefix-update/drive_c/windows/system32" "$kit/pcvr/steam"
mkdir -p "$kit/pcvr/addons/re7-reloaded/mod/reframework/autorun" "$kit/pcvr/addons/re7-reloaded/mod/data" \
         "$kit/pcvr/addons/re7-reloaded/files/reframework/autorun" "$kit/pcvr/addons/re7-reloaded/game/natives" \
         "$kit/pcvr/addons/re7-reloaded/game-defaults"
echo reg > "$kit/pcvr/prefix/system.reg"
echo xr > "$kit/pcvr/prefix-update/drive_c/windows/system32/wineopenxr.dll"
echo ini > "$kit/pcvr/ps5xr.ini"
printf 'GOLDBERG' > "$kit/pcvr/steam/steam_api64.dll"
a=$kit/pcvr/addons/re7-reloaded
echo main > "$a/mod/reframework/autorun/re7_vr_reload.lua"
echo mine > "$a/mod/data/settings.json"
echo compat > "$a/files/reframework/autorun/0ps5_reloaded_compat.lua"
echo tex > "$a/game/natives/prompts.tex"
echo cfg > "$a/game-defaults/re2_fw_config.txt"
printf 'take reframework\nkeep data\ntake data\n' > "$a/rules"

game=$root/pcvr/RE7
mkdir -p "$game" "$root/games/FAKE79000"
printf 'exe' > "$game/re7.exe"
printf 'ownsteamdll' > "$game/steam_api64.dll"
mkdir -p "$game/dlc"; : > "$game/dlc/re_dlc_stm_1234567.pak"
printf 'VR_Something=1\nVR_ForceAntiAliasing=true\n' > "$game/re2_fw_config.txt"

cat > "$root/games/FAKE79000/entry.ini" <<INI
[game]
id = FAKE79000
profile = re7
name = Resident Evil 7 Biohazard
dir = $game
exe = re7.exe
method = refw
runtime = pw020
overrides = d3d8,d3d9,d3d10core,d3d11,d3d12,d3d12core,dxgi=n;dinput8=n,b;mfreadwrite=n
args =
winedebug = err+all,+loaddll
steam_appid = 418370
steam_dir =
dlc_prefix = re_dlc_stm_

[env]
MESA_VK_WSI_HEADLESS_SWAPCHAIN=true
DXVK_CONFIG=dxvk.allowMemoryOvercommit=True

[settings]
re2_fw_config.txt VR_ForceAntiAliasing=false

[addon]
dir = pcvr/RE7-Reloaded
mark = reframework/autorun/re7_vr_reload.lua
name = RE7 VR Reloaded
kit = re7-reloaded
INI
"$work/harness" FAKE79000 "$work/none" > "$work/re7.log"
cat "$work/re7.log" | sed 's/^/  | /' | grep -v '^$' | head -12
p=$root/prospero-win
expect 'setup finished'                grep -q 'setup done' "$work/re7.log"
expect 'profile written'               test -f "$p/profiles/re7.profile"
expect 'exe as a Windows path'         "grep -qF 'executable = Z:' $p/profiles/re7.profile && grep -q 'RE7.re7.exe' $p/profiles/re7.profile"
expect 'prefix named re7'              grep -q '^prefix = re7$' "$p/profiles/re7.profile"
expect 'env in the profile'            grep -q '^env = MESA_VK_WSI_HEADLESS_SWAPCHAIN=true$' "$p/profiles/re7.profile"
expect 'prospero-win takes it'         "$work/check $p/profiles/re7.profile"
expect 'prefix copied on first run'    test -f "$p/prefixes/re7/system.reg"
expect 'prefix runtime files in step'  test -f "$p/prefixes/re7/drive_c/windows/system32/wineopenxr.dll"
expect 'ps5xr.ini copied'              test -f "$p/ps5xr.ini"
expect 'TAA setting flipped'           grep -q '^VR_ForceAntiAliasing=false$' "$game/re2_fw_config.txt"
expect 'other settings kept'           grep -q '^VR_Something=1$' "$game/re2_fw_config.txt"
expect 'add-on mod beside the game'    test -f "$game/reframework/autorun/re7_vr_reload.lua"
expect 'add-on files beside the game'  test -f "$game/reframework/autorun/0ps5_reloaded_compat.lua"
expect 'add-on kept file copied'       test -f "$game/data/settings.json"
expect 'add-on game files'             test -f "$game/natives/prompts.tex"
expect 'add-on list written'           test -f "$game/pcvr-addon-files.txt"
expect 'emulator swapped in'           "grep -q GOLDBERG $game/steam_api64.dll"
expect "game's DLL kept"               "grep -q ownsteamdll $game/steam_api64.dll.orig"
expect 'app id for the emulator'       grep -q '^418370$' "$game/steam_settings/steam_appid.txt"
expect 'emulator networking off'      grep -q '^disable_networking=1$' "$game/steam_settings/configs.main.ini"
expect 'DLC listed from the folder'    grep -q '^1234567=' "$game/steam_settings/configs.app.ini"

expect 'threads as the title runs them' "! grep -q '^\[runtime\]' $p/profiles/re7.profile"
# A game that froze with every core busy has turns.txt beside its entry: its threads take turns, and prospero-win takes it.
: > "$root/games/FAKE79000/turns.txt"
"$work/harness" FAKE79000 "$work/none" > "$work/re7t.log"
expect 'turns.txt: threads take turns' "grep -A1 '^\[runtime\]' $p/profiles/re7.profile | grep -q '^thread_scheduling = true$'"
expect 'prospero-win takes that'       "$work/check $p/profiles/re7.profile | grep -q 'turns=1'"
rm "$root/games/FAKE79000/turns.txt"
"$work/harness" FAKE79000 "$work/none" > "$work/re7t.log"
expect 'without it: as before'         "! grep -q '^\[runtime\]' $p/profiles/re7.profile && $work/check $p/profiles/re7.profile | grep -q 'turns=0'"

# A first launch has no REFramework config yet: the setting makes the file.
rm "$game/re2_fw_config.txt"
"$work/harness" FAKE79000 "$work/none" > "$work/re7n.log"
expect 'setting makes a missing config' grep -q '^VR_ForceAntiAliasing=false$' "$game/re2_fw_config.txt"

# The player's own copy of the mod wins; -off takes it all out again.
echo kept > "$game/data/settings.json"
mkdir -p "$root/pcvr/RE7-off-test"
"$work/harness" FAKE79000 "$work/none" > "$work/re7b.log"
expect 'second start changes nothing'  grep -q 'profile=0' "$work/re7b.log"
expect 'kept file stays the same'      grep -q '^kept$' "$game/data/settings.json"

# An existing prefix keeps its saves; a game with saves keeps its own Steam DLL.
mkdir -p "$p/prefixes/re7/drive_c/users/x/418370/remote"; echo save > "$p/prefixes/re7/drive_c/users/x/418370/remote/s"
mv "$game/steam_api64.dll.orig" "$game/steam_api64.dll"
"$work/harness" FAKE79000 "$work/none" > "$work/re7c.log"
expect 'saved game keeps its DLL'      "grep -q ownsteamdll $game/steam_api64.dll"
expect 'state 0 logged'                grep -q 'tile steam: state=0' "$work/re7c.log"

# Steam online (G3, patch 0003): the game keeps its own Steam API (an earlier offline start swapped gbe_fork in), the
# library and the game's folder get steam_appid.txt, and the profile's [helper] names the Steam host for the title.
if grep -q tile_steam_online "$tree/native/wine64_main.c"; then
    on="$root/pcvr/Portal 2"
    mkdir -p "$on/bin/win64" "$root/games/FAKE79009"
    printf 'exe' > "$on/portal2.exe"
    printf 'GOLDBERG' > "$on/bin/win64/steam_api64.dll"
    printf 'realsteam' > "$on/bin/win64/steam_api64.dll.orig"
    online_entry() {
        cat <<INI
[game]
id = FAKE79009
profile = fake79009
name = Portal 2
dir = $on
exe = portal2.exe
launcher =
method = openvr
runtime = pw020
overrides = d3d8,d3d9,d3d10core,d3d11,d3d12,d3d12core,dxgi=n;vulkan-1=b
args =
graphics =
winedebug = err+all,+loaddll,+dialog,+msgbox
steam_appid = 620
steam_dir = bin/win64
dlc_prefix =
$1
[env]
MESA_VK_WSI_HEADLESS_SWAPCHAIN=true

[settings]
$2
INI
    }
    online_entry 'steam = online' $'\n[helper]\nprogram = Z:\\data\\ghostvr\\steam-client\\client\\steam.exe\nready = ghostvr/steam-host.ready\nwait = 60' \
        > "$root/games/FAKE79009/entry.ini"
    "$work/harness" FAKE79009 "$work/none" > "$work/online.log"
    pf=$p/profiles/fake79009.profile
    expect 'online: setup finished'           grep -q 'setup done' "$work/online.log"
    expect "online: the game's own DLL back"  "grep -q realsteam '$on/bin/win64/steam_api64.dll' && test ! -e '$on/bin/win64/steam_api64.dll.orig'"
    expect 'online: no emulator settings'     test ! -e "$on/bin/win64/steam_settings"
    expect 'online: app id beside the library' grep -q '^620$' "$on/bin/win64/steam_appid.txt"
    expect 'online: app id where it starts'   grep -q '^620$' "$on/steam_appid.txt"
    expect 'online: [helper] in the profile'  "grep -q '^\[helper\]$' '$pf' && grep -qF 'program = Z:\data\ghostvr\steam-client\client\steam.exe' '$pf' && grep -q '^ready = ghostvr/steam-host.ready$' '$pf' && grep -q '^wait = 60$' '$pf'"
    expect 'online: prospero-win takes it'    "$work/check" "$pf"
    expect 'online: state 3 logged'           grep -q 'tile steam: online state=3 helper=yes' "$work/online.log"
    echo 480 > "$on/steam_appid.txt"
    "$work/harness" FAKE79009 "$work/none" > "$work/online2.log"
    expect 'online again: nothing changes'    "grep -q 'online state=4' '$work/online2.log' && grep -q 'profile=0' '$work/online2.log'"
    expect "online: a player's appid file stays" grep -q '^480$' "$on/steam_appid.txt"
    # Back to offline (the app took steam = online and [helper] out): gbe_fork again, no [helper].
    online_entry '' '' > "$root/games/FAKE79009/entry.ini"
    "$work/harness" FAKE79009 "$work/none" > "$work/offline.log"
    expect 'offline again: emulator back'     "grep -q GOLDBERG '$on/bin/win64/steam_api64.dll' && grep -q realsteam '$on/bin/win64/steam_api64.dll.orig'"
    expect 'offline again: no [helper]'       "! grep -q 'helper' '$pf'"
    expect 'offline again: prospero-win takes it' "$work/check" "$pf"
    # The emulator with no game DLL to put back: said in the log, the game still starts.
    rm "$on/bin/win64/steam_api64.dll.orig"
    online_entry 'steam = online' $'\n[helper]\nprogram = Z:\\data\\ghostvr\\steam-client\\client\\steam.exe' > "$root/games/FAKE79009/entry.ini"
    "$work/harness" FAKE79009 "$work/none" > "$work/online3.log"
    expect 'online, no own DLL: state -2'     "grep -q 'online state=-2' '$work/online3.log' && grep -q 'setup done' '$work/online3.log'"
    expect 'online, no ready line: still taken' "$work/check" "$pf"
fi

# A UEVR game's profile goes from beside its program into the prefix, once per file.
ue="$root/pcvr/Racer Game"
mkdir -p "$ue/Racer/Binaries/Win64/uevr-profile/scripts" "$root/games/FAKE79007"
printf 'exe' > "$ue/Racer/Binaries/Win64/Racer-Win64-Shipping.exe"
echo fromprofile > "$ue/Racer/Binaries/Win64/uevr-profile/config.txt"
echo lua > "$ue/Racer/Binaries/Win64/uevr-profile/scripts/cockpit.lua"
mkdir -p "$kit/pcvr/prefix/drive_c/users/prospero/AppData/Roaming"
cat > "$root/games/FAKE79007/entry.ini" <<INI
[game]
id = FAKE79007
profile = racer
name = Racer
dir = $ue
exe = Racer/Binaries/Win64/Racer-Win64-Shipping.exe
method = uevr
runtime = pw020
overrides = version=n,b
winedebug = err+all

[env]
MESA_VK_WSI_HEADLESS_SWAPCHAIN=true
INI
"$work/harness" FAKE79007 "$work/none" > "$work/ue.log"
vrmod=$p/prefixes/racer/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/Racer-Win64-Shipping
expect 'UEVR profile set up'            grep -q 'setup done' "$work/ue.log"
expect 'UEVR profile in the prefix'     grep -q '^fromprofile$' "$vrmod/config.txt"
expect 'UEVR profile folders too'       test -f "$vrmod/scripts/cockpit.lua"
echo player > "$vrmod/config.txt"
"$work/harness" FAKE79007 "$work/none" > "$work/ue2.log"
expect "player's UEVR settings stay"    grep -q '^player$' "$vrmod/config.txt"
rm -r "$ue/Racer/Binaries/Win64/uevr-profile" "$vrmod"
"$work/harness" FAKE79007 "$work/none" > "$work/ue3.log"
expect 'no profile, nothing made'       test ! -e "$vrmod"
expect 'no profile, setup still fine'   grep -q 'setup done' "$work/ue3.log"

# A Quest game (method quest): the tile starts Venture from its shared runtime folder with the game's
# folder in the arguments (data/entry.js questArgs); no Steam emulator, nothing written into Venture's folder.
kit012=$root/runtime/kit012
mkdir -p "$kit012/pcvr/prefix/drive_c/windows" "$kit012/pcvr/prefix-update"
echo reg > "$kit012/pcvr/prefix/system.reg"
echo ini > "$kit012/pcvr/ps5xr.ini"
ven=$root/runtime/venture-0251
quest="$root/quest/Open Brush"
mkdir -p "$ven" "$quest" "$root/games/FAKE79008"
printf 'exe' > "$ven/venture-runtime.exe"
printf 'apk' > "$quest/base.apk"
cat > "$root/games/FAKE79008/entry.ini" <<INI
[game]
id = FAKE79008
profile = fake79008
name = Open Brush
dir = $ven
exe = venture-runtime.exe
launcher =
method = quest
runtime = kit012
overrides = d3d8,d3d9,d3d10core,d3d11,d3d12,d3d12core,dxgi=n;vulkan-1=b
args = --runtime-worker --game "Z:${quest//\//\\}" --log "Z:${quest//\//\\}\\venture.log"
graphics =
winedebug = err+all,+loaddll,+dialog,+msgbox
steam_appid =
steam_dir =
dlc_prefix =

[env]
MESA_VK_WSI_HEADLESS_SWAPCHAIN=true
DXVK_CONFIG=dxvk.allowMemoryOvercommit=True

[settings]
INI
"$work/harness" FAKE79008 "$work/none" > "$work/quest.log"
qp=$p/profiles/fake79008.profile
expect 'quest: set up'                 grep -q 'setup done' "$work/quest.log"
expect 'quest: Venture is the program' "grep -qF 'venture-0251\\venture-runtime.exe' $qp"
expect 'quest: game folder quoted'     "grep -qF 'arguments = --runtime-worker --game \"Z:' $qp && grep -qF 'Open Brush\"' $qp"
expect 'quest: prospero-win takes it'  "$work/check $qp"
expect 'quest: no emulator in Venture' test ! -e "$ven/steam_api64.dll"
expect 'quest: Venture folder as is'   "test \$(ls -A $ven | wc -l) -eq 1"

# OpenVR, a Steam DLL under the game, more env than prospero-win took before, launch options.
hla="$root/pcvr/Half-Life Alyx (v1.5)"
mkdir -p "$hla/game/bin/win64" "$root/games/FAKE79001"
printf 'exe' > "$hla/game/bin/win64/hlvr.exe"
printf 'own' > "$hla/game/bin/win64/steam_api64.dll"
cat > "$root/games/FAKE79001/entry.ini" <<INI
[game]
id = FAKE79001
profile = hla
name = Half-Life: Alyx
dir = $hla
exe = game/bin/win64/hlvr.exe
method = openvr
runtime = pw020
overrides = d3d8,d3d9,d3d10core,d3d11,d3d12,d3d12core,dxgi=n;openvr_api=n
args = -vr -novid -condebug -w 1280 -h 720 +vr_fidelity_level_auto 0 +vr_fidelity_level 3 +vr_msaa 2
winedebug = err+all,+loaddll
steam_appid = 546560
steam_dir = game/bin/win64
dlc_prefix =
steam_net = on

[env]
MESA_VK_WSI_HEADLESS_SWAPCHAIN=true
DXVK_CONFIG=dxvk.allowMemoryOvercommit=True
DXVK_NO_VR=1
PW_PS5XR_REFRESH=60
PW_PS5XR_GRIP_PITCH=32.0
PW_PS5XR_AIM_PITCH=32.0
PW_VR_AUDIO=tv
PW_GV_REMOTE=1

[settings]
INI
"$work/harness" FAKE79001 "$work/none" > "$work/hla.log"
expect 'hla: exe under the folder'     "grep -qF 'game\\bin\\win64\\hlvr.exe' $p/profiles/hla.profile"
expect 'hla: arguments line'           grep -q '^arguments = -vr ' "$p/profiles/hla.profile"
expect 'hla: eight env lines parse (Stream to headset on)' "$work/check $p/profiles/hla.profile"
expect 'hla: the stream line reaches the profile' grep -q '^env = PW_GV_REMOTE=1$' "$p/profiles/hla.profile"
expect 'hla: emulator in steam_dir'    grep -q GOLDBERG "$hla/game/bin/win64/steam_api64.dll"
[[ ! -f $tree/native/pw_helper_child.c ]] || {
    # Source 2 joins its own server over a Steam socket pair, which gbe_fork drops with networking off
    expect 'hla: emulator networking on'  grep -q '^disable_networking=0$' "$hla/game/bin/win64/steam_settings/configs.main.ini"
    expect 'hla: networking logged'       grep -q 'tile steam: emulator networking on' "$work/hla.log"
}

# What can go wrong tells the player, and stops cleanly.
rm -rf "$root/games/FAKE79001"
"$work/harness" FAKE79001 "$work/none" > "$work/none.log" || true
expect 'no entry: says so'             grep -q 'notify: This tile has lost its game' "$work/none.log"
sed -i '' "s|^dir = .*|dir = $root/gone|" "$root/games/FAKE79000/entry.ini"
"$work/harness" FAKE79000 "$work/none" > "$work/gone.log" || true
expect 'no folder: says where'         grep -q 'notify: Game folder not found' "$work/gone.log"
sed -i '' 's|^profile = .*|profile = ../../evil|' "$root/games/FAKE79000/entry.ini"
"$work/harness" FAKE79000 "$work/none" > "$work/bad.log" || true
expect 'path in profile refused'       grep -q 'notify: This tile has lost its game' "$work/bad.log"

[[ ${KEEP:-} ]] && { cp -R "$root" "$KEEP"; }
[[ $fails == 0 ]] && echo 'shell entry: all passed' || { echo "shell entry: $fails failed"; exit 1; }
