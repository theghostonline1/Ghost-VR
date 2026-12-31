#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# The DLC the Steam emulator turns on, through the shell's real start-up code on the Mac with every patch
# build_title.sh applies (pc/vrtitle/patches/0020): a DepotDownloader folder shaped like Gal*Gun 2's (692:
# "tile steam: state=2 dlc=0", the player turned the DLC on by hand) gets its installed DLC listed, a configs.app.ini
# the player changed stays (692's read-only one gave "Permission denied" and a notice at every start), and RE Engine's
# dlc/<prefix><id>.pak still counts. Every other copy of the emulator gets its settings at every start, so Hogwarts
# Legacy's (730/731) Engine copy gets the interface list a first start couldn't make.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
base=$repo/pc/prospero-win
rev=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["prospero_win"]["revision"])' "$repo/pc/upstream.json")
work=$(cd "$(mktemp -d "${TMPDIR:-/tmp}/gv-dlc.XXXXXX")" && pwd -P)
tree=$work/pw
git -C "$base" worktree add --quiet --detach "$tree" "$rev"
trap 'chmod -R u+w "$work"; git -C "$base" worktree remove --force "$tree"; rm -rf "$work"' EXIT
# The patches as build_title.sh applies them, in its order and with its conditions.
grep -E '^ *(\[\[ .* \]\] \|\| )?git -C "\$root" apply "\$here/patches/[0-9]{4}-' "$repo/pc/vrtitle/build_title.sh" > "$work/apply.sh"
(root=$tree here=$repo/pc/vrtitle; set -e; source "$work/apply.sh")

awk 'prev ~ /^#ifdef PW_VR_SHELL$/ && /^\/\* One shell eboot serves every game/ && !done {on=1; done=1; print prev}
     /Complete the one-shot helper exchange/ {on=0} on {print} {prev=$0}' \
    "$tree/native/wine64_main.c" > "$work/tile_block.inc"
grep -q 'static void tile_setup' "$work/tile_block.inc"
# What wine64_main.c has outside the cut block and the later patches call.
cat > "$work/prelude.h" <<'EOF'
#include <limits.h>
#include <stdio.h>
#include "pw_shader_cache.h"
#include "pw_unreal_movies.h"
#include "pw_ovrplugin.h"
#if __has_include("pw_steam_dlc.h")
#include "pw_steam_dlc.h"
#endif
#if __has_include("pw_app_user.h")
#include "pw_app_user.h"
#endif
static char shader_cache_mark[PATH_MAX];
static int pw_title_ps5_chown(const char *path, unsigned uid, unsigned gid) { (void)path; (void)uid; (void)gid; return 0; }
EOF
root=$work/fs
cc -std=gnu11 -w -DPW_VR_SHELL=1 '-Dpw_diagnostics_starved_mark(path)=((void)(path))' -DPW_WINE64_ROOT_DATA="\"$root/prospero-win\"" \
   -DTILE_RUNTIMES="\"$root/runtime\"" -DTILE_GAMES="\"$root/games\"" -I"$work" -I"$tree/src" -I"$tree/include" -I"$tree/native" \
   -include "$work/prelude.h" "$here/shell_harness.c" -o "$work/harness"

fails=0
expect() {
    local name=$1 ok
    shift
    if (($# == 1)); then eval "$1" > /dev/null 2>&1 && ok=1 || ok=0; else "$@" > /dev/null 2>&1 && ok=1 || ok=0; fi
    if ((ok)); then echo "ok   $name"; else echo "FAIL $name"; fails=$((fails + 1)); fi
}

kit=$root/runtime/kit028
mkdir -p "$kit/pcvr/prefix/drive_c/windows" "$kit/pcvr/prefix-update/drive_c/windows/system32" "$kit/pcvr/steam"
echo reg > "$kit/pcvr/prefix/system.reg"
echo xr > "$kit/pcvr/prefix-update/drive_c/windows/system32/wineopenxr.dll"
echo ini > "$kit/pcvr/ps5xr.ini"
printf 'GOLDBERG' > "$kit/pcvr/steam/steam_api64.dll"

# depot.config as DepotDownloader writes it: protobuf-net's map entries {1: depot, 2: manifest}, raw deflate.
depot_config() {
    python3 -I -c '
import sys, zlib
def varint(n):
    out = b""
    while True:
        b = n & 0x7f; n >>= 7
        if n: out += bytes([b | 0x80])
        else: return out + bytes([b])
body = b""
for i, depot in enumerate(sys.argv[2:]):
    entry = b"\x08" + varint(int(depot)) + b"\x10" + varint(0x7000000000000000 + i * 7919)
    body += b"\x0a" + varint(len(entry)) + entry
z = zlib.compressobj(9, zlib.DEFLATED, -15)
open(sys.argv[1], "wb").write(z.compress(body) + z.flush())' "$@"
}

# Gal*Gun 2 (692): a DepotDownloader folder, Unreal's own DLCPaks, the Steam API under Engine/.../Steamv139/Win64 and a
# second copy beside the program. The base depot and three DLC depots were downloaded.
game=$root/steamapps/GalGun2
api=$game/Engine/Binaries/ThirdParty/Steamworks/Steamv139/Win64
mkdir -p "$game/GalGun2/Binaries/Win64" "$game/GalGun2/DLCPaks" "$game/.DepotDownloader" "$api" "$root/games/FAKE79006"
printf 'exe' > "$game/GalGun2/Binaries/Win64/GalGun2-Win64-Shipping.exe"
printf 'ownsteamdll' > "$api/steam_api64.dll"
printf 'ownsteamdll' > "$game/GalGun2/Binaries/Win64/steam_api64.dll"
: > "$game/GalGun2/DLCPaks/GalGun2-WindowsNoEditor_DLC001.pak"
depot_config "$game/.DepotDownloader/depot.config" 851891 920010 920020 851890 920030
cat > "$root/games/FAKE79006/entry.ini" <<INI
[game]
id = FAKE79006
profile = fake79006
name = Gal*Gun 2
dir = $game
exe = GalGun2/Binaries/Win64/GalGun2-Win64-Shipping.exe
launcher =
method = openvr
runtime = kit028
overrides = d3d8,d3d9,d3d10core,d3d11,d3d12,d3d12core,dxgi=n;vulkan-1=b;openvr_api=n
args = GalGun2 -vr
graphics =
winedebug = err+all,warn+module
steam_appid = 851890
steam_dir = Engine/Binaries/ThirdParty/Steamworks/Steamv139/Win64
dlc_prefix =

[env]
MESA_VK_WSI_HEADLESS_SWAPCHAIN=true

[settings]
INI
ini=$api/steam_settings/configs.app.ini
"$work/harness" FAKE79006 "$work/none" > "$work/gg1.log"
expect 'setup finished'                   grep -q 'setup done' "$work/gg1.log"
expect 'emulator swapped in'              "grep -q GOLDBERG '$api/steam_api64.dll'"
expect 'installed DLC listed'             "grep -q '^920010=' '$ini' && grep -q '^920020=' '$ini' && grep -q '^920030=' '$ini'"
expect "the game's own app id isn't a DLC" "! grep -q '^851890=' '$ini'"
expect 'only the DLC listed stay owned'   grep -q '^unlock_all=0$' "$ini"
expect 'the count in the log'             grep -q 'tile steam: state=1 dlc=4' "$work/gg1.log"
expect 'where they came from in the log'  grep -q "DLC installed: 0 from dlc/\*.pak, 4 from DepotDownloader's depot.config$" "$work/gg1.log"
expect 'the other copy has the same list' "cmp -s '$ini' '$game/GalGun2/Binaries/Win64/steam_settings/configs.app.ini'"
expect 'no notice that it failed'        "! grep -q 'notify: Can' '$work/gg1.log' && grep -q 'status=0' '$work/gg1.log'"
# Steam's library list in the prefix's Steam folder, naming the folder with SteamVR's manifest (0022, VR Kanojo w24)
expect "Steam's library list written"     "grep -q 'tile steam libraries: .*/drive_c/Program Files (x86)/Steam/steamapps/libraryfolders.vdf 1 ' '$work/gg1.log' && grep -rqF '\"250820\"' '$root' --include=libraryfolders.vdf"

# The player turned the DLC on by hand and made the file read-only (692): it stays, with no notice.
printf '[app::dlcs]\nunlock_all=1\n' > "$ini"; chmod 444 "$ini"
"$work/harness" FAKE79006 "$work/none" > "$work/gg2.log"
expect "the player's file stays"          "grep -q '^unlock_all=1$' '$ini' && ! grep -q '^920010=' '$ini'"
expect 'said in the log'                  grep -q "the player's own configs.app.ini kept in $api" "$work/gg2.log"
expect "Steam's library list kept"        grep -q 'tile steam libraries: .*libraryfolders.vdf 0 ' "$work/gg2.log"
expect 'no write, no notice'              "! grep -q 'configs.app.ini failed' '$work/gg2.log' && ! grep -q 'notify: Can' '$work/gg2.log' && grep -q 'status=0' '$work/gg2.log'"
chmod 644 "$ini"
# A DLC the player named by hand, in a file that can be written: it stays too.
printf '[app::dlcs]\nunlock_all=0\n920010=Swimsuit Pack\n' > "$ini"
"$work/harness" FAKE79006 "$work/none" > "$work/gg3.log"
expect 'a named DLC stays'                "grep -q '^920010=Swimsuit Pack$' '$ini' && ! grep -q '^920020=' '$ini'"
# The shell's own file from before (no DLC at all) is the shell's, and gets the list.
printf '[app::dlcs]\nunlock_all=0\n' > "$ini"
"$work/harness" FAKE79006 "$work/none" > "$work/gg4.log"
expect "the shell's old file gets the list" "grep -q '^920030=DLC 920030$' '$ini'"
"$work/harness" FAKE79006 "$work/none" > "$work/gg4b.log"
expect 'a second start: the same list'    "grep -q 'state=2 dlc=4' '$work/gg4b.log' && grep -q '^920030=DLC 920030$' '$ini'"
# A depot.config that isn't one: said, and the game still starts with the DLC it has from elsewhere.
printf 'not deflate at all' > "$game/.DepotDownloader/depot.config"
"$work/harness" FAKE79006 "$work/none" > "$work/gg5.log"
expect 'a broken depot.config: said'      grep -q "DLC installed: 0 from dlc/\*.pak, 0 from DepotDownloader's depot.config (not readable)" "$work/gg5.log"
expect 'a broken depot.config: starts'    "grep -q 'setup done' '$work/gg5.log' && grep -q 'dlc=0' '$work/gg5.log'"

# RE Engine's dlc/<prefix><id>.pak, as RE7 has it, with a DepotDownloader list that names one of them again.
re=$root/pcvr/RE7
mkdir -p "$re/dlc" "$re/.DepotDownloader" "$root/games/FAKE79000"
printf 'exe' > "$re/re7.exe"
printf 'ownsteamdll' > "$re/steam_api64.dll"
: > "$re/dlc/re_dlc_stm_1234567.pak"; : > "$re/dlc/re_dlc_stm_7654321.pak"; : > "$re/dlc/other.pak"
depot_config "$re/.DepotDownloader/depot.config" 418371 1234567
sed -e 's/FAKE79006/FAKE79000/' -e 's/fake79006/re7/' -e "s|^dir = .*|dir = $re|" -e 's|^exe = .*|exe = re7.exe|' \
    -e 's|^steam_appid = .*|steam_appid = 418370|' -e 's|^steam_dir = .*|steam_dir =|' -e 's|^dlc_prefix =.*|dlc_prefix = re_dlc_stm_|' \
    "$root/games/FAKE79006/entry.ini" > "$root/games/FAKE79000/entry.ini"
"$work/harness" FAKE79000 "$work/none" > "$work/re7.log"
expect 'RE7: its dlc/ files listed'       "grep -q '^1234567=DLC 1234567$' '$re/steam_settings/configs.app.ini' && grep -q '^7654321=' '$re/steam_settings/configs.app.ini'"
expect 'RE7: a DLC named twice, once'     "test \$(grep -c '^1234567=' '$re/steam_settings/configs.app.ini') = 1"
expect 'RE7: the log says both'           grep -q "DLC installed: 2 from dlc/re_dlc_stm_\*.pak, 1 from DepotDownloader's depot.config$" "$work/re7.log"
expect 'RE7: the count'                   grep -q 'tile steam: state=1 dlc=3' "$work/re7.log"

# Hogwarts Legacy 730/731 (1.4.11): the Steam API only under Engine/.../Steamworks/Steamv154/Win64, which Unreal loads
# by path; steam_dir is empty, so the shell's own copy goes to the game's root. The swap said "-2 interface versions from
# steam_api64.dll.orig" / "can't be read" with no reason, and every later start skipped the copy as ours, so it never
# got gbe_fork's steam_interfaces.txt. Here the original can't be opened at the first start and can at the second.
hl=$root/pcvr/Hogwarts
hlapi=$hl/Engine/Binaries/ThirdParty/Steamworks/Steamv154/Win64
mkdir -p "$hl/Phoenix/Binaries/Win64" "$hlapi" "$root/games/FAKE79076"
printf 'exe' > "$hl/Phoenix/Binaries/Win64/HogwartsLegacy.exe"
printf 'MZ..SteamUser023\0SteamFriends017\0SteamUtils010\0STEAMUGC_INTERFACE_VERSION017\0..SteamClient017\0..SteamClient021\0' > "$hlapi/steam_api64.dll"
chmod 0 "$hlapi/steam_api64.dll"
sed -e 's/FAKE79006/FAKE79076/' -e 's/fake79006/fake79076/' -e "s|^dir = .*|dir = $hl|" \
    -e 's|^exe = .*|exe = Phoenix/Binaries/Win64/HogwartsLegacy.exe|' -e 's|^steam_appid = .*|steam_appid = 990080|' \
    -e 's|^steam_dir = .*|steam_dir =|' "$root/games/FAKE79006/entry.ini" > "$root/games/FAKE79076/entry.ini"
"$work/harness" FAKE79076 "$work/none" > "$work/hl1.log"
expect 'Hogwarts: the Engine copy swapped' "grep -q GOLDBERG '$hlapi/steam_api64.dll' && grep -q '1 more copies of steam_api64.dll swapped' '$work/hl1.log'"
expect 'Hogwarts: why the original can'"'"'t be read' grep -q "steam_api64.dll.orig ([0-9]* bytes) can't be read (open: errno 13, Permission denied)" "$work/hl1.log"
expect 'Hogwarts: no list then'           "test ! -e '$hlapi/steam_settings/steam_interfaces.txt'"
chmod 644 "$hlapi/steam_api64.dll.orig"
"$work/harness" FAKE79076 "$work/none" > "$work/hl2.log"
expect 'Hogwarts: next start, the list in the copy Unreal loads' \
    "grep -qx SteamUser023 '$hlapi/steam_settings/steam_interfaces.txt' && grep -qx SteamClient017 '$hlapi/steam_settings/steam_interfaces.txt' && ! grep -q SteamClient021 '$hlapi/steam_settings/steam_interfaces.txt'"
expect 'Hogwarts: said'                   grep -q '5 interface versions from steam_api64.dll.orig' "$work/hl2.log"
expect 'Hogwarts: nothing swapped again'  "! grep -q 'more copies of steam_api64.dll swapped' '$work/hl2.log' && grep -q 'status=0' '$work/hl2.log'"
"$work/harness" FAKE79076 "$work/none" > "$work/hl3.log"
expect 'Hogwarts: a third start reads the list it has' grep -q "gbe_fork's steam_interfaces.txt names 5 interface versions" "$work/hl3.log"

[[ ${KEEP:-} ]] && { cp -R "$root" "$KEEP"; cp "$work"/*.log "$KEEP"/; }
[[ $fails == 0 ]] && echo 'shell dlc: all passed' || { echo "shell dlc: $fails failed"; exit 1; }
