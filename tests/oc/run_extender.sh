#!/usr/bin/env bash
# Mods for Skyrim VR and Fallout 4 VR (pc/opencomposite OCOVR/script_extender.cpp): the real SKSEVR and F4SEVR started
# by our openvr_api.dll inside a stand-in of each game, and the plugins.txt made from the mods in Data. On the x86-64
# box (the Mac's Wine has no 64-bit x86 speed to speak of, and the extenders patch real code).
#
#   tests/oc/run_extender.sh [openvr_api.dll]
#
#   SKSEVR, F4SEVR   the extenders' unpacked release folders (silverlock.org); nothing of theirs is in this repo
#   BOX, BOX_WINE    ssh host (box) and its Wine (gvr/sf/build/wine)
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
dll=${1:-$here/../../pc/opencomposite/out/openvr_api.dll}
box=${BOX:-box}
wine=${BOX_WINE:-gvr/sf/build/wine}
: "${SKSEVR:?}" "${F4SEVR:?}"
out=$(mktemp -d "${TMPDIR:-/tmp}/gvr-extender.XXXXXX")
trap 'rm -rf "$out"' EXIT
CC=x86_64-w64-mingw32-gcc
lib() { printf 'LIBRARY %s\nEXPORTS\n%s\n' "$1" "$2" > "$out/$1.def"; x86_64-w64-mingw32-dlltool -d "$out/$1.def" -l "$out/lib$1.a"; }
lib openvr_api.dll "$(printf 'VR_GetGenericInterface\nVR_InitInternal2\nVR_ShutdownInternal\nVR_GetInitToken')"
lib VCRUNTIME140.dll __telemetry_main_invoke_trigger
lib MSVCR110.dll __crtGetShowWindowMode
game() { # folder, program, define, version, product, its library, extender's folder, extender's name
    mkdir -p "$out/$1/Data"
    x86_64-w64-mingw32-windres "-DGAME_VERSION=$4" "-DGAME_PRODUCT=\\\"$5\\\"" "-DGAME_VERSION_TEXT=\\\"${4//,/.}\\\"" "$here/extender/fake_game.rc" "$out/$1.o"
    $CC -O1 "-D$3" -nostdlib -Wl,-e,start -Wl,--image-base,0x140000000 -Wl,--disable-dynamicbase -o "$out/$1/$2" \
        "$here/extender/fake_game.c" "$out/$1.o" -L"$out" "-l$6" -lopenvr_api.dll -ldinput8 -lkernel32 -luser32
    cp "$dll" "$out/$1/openvr_api.dll"
    cp "$7/$8"_*.dll "$7/$8"_loader.exe "$out/$1/"
}
game skyrim SkyrimVR.exe GAME_SKYRIM 1,4,15,0 "TESV: Skyrim VR" VCRUNTIME140.dll "$SKSEVR" sksevr
game fallout Fallout4VR.exe GAME_FALLOUT 1,2,72,0 "Fallout 4 VR" MSVCR110.dll "$F4SEVR" f4sevr
python3 -I - "$out" <<'P'
import struct,sys,os
out=sys.argv[1]
def plugin(path,masters=(),flags=0,time=0):
    data=b'HEDR'+struct.pack('<H',12)+bytes(12)+b''.join(b'MAST'+struct.pack('<H',len(m)+1)+m.encode()+b'\0'+b'DATA'+struct.pack('<H',8)+bytes(8) for m in masters)
    open(path,'wb').write(b'TES4'+struct.pack('<II',len(data),flags)+bytes(12)+data+b'GRUP'+bytes(40)); os.utime(path,(1.6e9+time,)*2)
d=out+'/skyrim/Data/'
for i,m in enumerate(['Skyrim.esm','Update.esm','Dawnguard.esm','HearthFires.esm','Dragonborn.esm','SkyrimVR.esm']): plugin(d+m,flags=1)
plugin(d+'Hands.esp',['Skyrim.esm','Body Base.esm'],time=1)
plugin(d+'Body Base.esm',['Skyrim.esm'],1,time=9)
plugin(d+'Late Flag.esp',['Skyrim.esm'],1,time=5)
plugin(d+'Needs Hands.esp',['skyrim.esm','HANDS.ESP'],time=0)
plugin(d+'Orphan.esp',['Not Here.esm'],time=2); plugin(d+'Orphan Child.esp',['Orphan.esp'],time=3)
open(d+'Broken.esp','w').write('not a plugin')
d=out+'/fallout/Data/'
for i,m in enumerate(['Fallout4.esm','Fallout4_VR.esm','DLCNukaWorld.esm','DLCCoast.esm','DLCRobot.esm']): plugin(d+m,flags=1,time=9-i)
plugin(d+'Holster.esp',['Fallout4.esm'])
P
ssh "$box" 'rm -rf gvr/extender-test && mkdir -p gvr/extender-test'
printf 'Mac' > "$out/skyrim/._sksevr_steam_loader.dll"; printf 'Mac' > "$out/skyrim/Data/._Hands.esp" # a copy from a Mac has these
COPYFILE_DISABLE=1 tar -C "$out" -cf - skyrim fallout | ssh "$box" 'tar -C gvr/extender-test -xf - 2>/dev/null'
ssh "$box" WINE_REL="$wine" bash -s <<'BOX'
cd ~/gvr/extender-test || exit 2
wine=$HOME/$WINE_REL
export WINEPREFIX=$PWD/pfx WINEDEBUG=-all DISPLAY= WINEDLLOVERRIDES="openvr_api=n"
timeout 300 "$wine" wineboot -i > /dev/null 2>&1
user=$WINEPREFIX/drive_c/users/$(id -un); local=$user/AppData/Local; fail=0
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1"; printf '  want: %s\n  got:  %s\n' "$2" "$3"; fail=1; fi; }
run() { (cd "$1" && timeout 120 "$wine" "$2" 2>> ../err.txt | grep -a "^loader\|^core\|^patches\|^command" | tr -d '\r' | tr '\n' '|'); }
list() { cat "$local/$1/plugins.txt" 2>/dev/null | tr -d '\r' | tr '\n' '|'; }
started() { echo "$(grep -c 'init complete' "$log") $(grep -c 'exception\|fatal\|couldn' "$log")"; }
mkdir -p "$user/Documents"
check "SKSEVR runs inside the game" "loader before the start code 1|core loaded 1|patches yes|command GetSKSEVersion|" "$(run skyrim SkyrimVR.exe)"
log="$user/Documents/My Games/Skyrim VR/SKSE/sksevr.log"
check "SKSEVR finished its start" "1 0" "$(started)"
want='*Late Flag.esp|*Body Base.esm|*Hands.esp|*Needs Hands.esp|'
check "plugins: masters first, then in order" "$want" "$(list 'Skyrim VR')"
printf '*Hands.esp\r\n' > "$local/Skyrim VR/plugins.txt"; run skyrim SkyrimVR.exe > /dev/null
check "the player's change to the list stays" '*Hands.esp|' "$(list 'Skyrim VR')"
rm "skyrim/Data/Needs Hands.esp"; run skyrim SkyrimVR.exe > /dev/null
check "a mod taken out makes a new list" '*Late Flag.esp|*Body Base.esm|*Hands.esp|' "$(list 'Skyrim VR')"
printf '# mine\r\n*Body Base.esm\r\n*Hands.esp\r\n' > skyrim/plugins.txt; run skyrim SkyrimVR.exe > /dev/null
check "a plugins.txt beside the program wins" '# mine|*Body Base.esm|*Hands.esp|' "$(list 'Skyrim VR')"
check "F4SEVR runs inside the game" "loader before the start code 1|core loaded 1|patches yes|command GetF4SEVersion|" "$(run fallout Fallout4VR.exe)"
log="$user/Documents/My Games/Fallout4VR/F4SE/f4sevr.log"
check "F4SEVR finished its start" "1 0" "$(started)"
check "Fallout's DLC in its own order, then the mod" '*DLCRobot.esm|*DLCCoast.esm|*DLCNukaWorld.esm|*Holster.esp|' "$(list Fallout4VR)"
check "Fallout uses loose files" '[Archive]|bInvalidateOlderFiles=1|sResourceDataDirsFinal=|' "$(tr -d '\r' < "$user/Documents/My Games/Fallout4VR/Fallout4Custom.ini" | grep . | tr '\n' '|')"
rm skyrim/sksevr_loader.exe skyrim/plugins.txt; rm skyrim/Data/*.es?; rm -rf "$local/Skyrim VR"
check "no extender, no mods: nothing changes" "loader before the start code 0|core loaded 0|patches none|command ForceRSXCrash|" "$(run skyrim SkyrimVR.exe)"
check "and no list is made" "" "$(list 'Skyrim VR')"
grep -h "Mods:" "$local"/OpenComposite/logs/*.log 2>/dev/null | tail -5
[ $fail = 0 ] && echo "EXTENDER PASS" || { echo "EXTENDER FAIL"; tail -20 err.txt; }
exit $fail
BOX
