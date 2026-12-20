#!/usr/bin/env bash
# OpenComposite on the Mac: runs our openvr_api.dll under Wine with OpenVR clients built on four SDKs
# (openvr215_client.cpp; 2.15.6 is the shape of Steam's Half-Life: Alyx; openvr0911_client.cpp for Unreal 4.10's 0.9.11) against a stand-in OpenXR runtime
# (stub_openxr.cpp). Checks the client's
# own CHECK lines, that the app's red/green eye pictures reach the runtime's projection layer, and OpenComposite's
# log for aborts.
#
#   tests/oc/run.sh [openvr_api.dll]
#
#   OC_SRC        OpenComposite source with our patches applied (openxr-sdk + OpenVRHeaders/openvr-2.15.6.h, -0.9.11.h)
#                 default: pc/refs/OpenComposite, else the main checkout's
#   GVR_WINE      Wine's Resources/wine folder   default: ~/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine
#                 (Gcenx macOS build 11.0_1, the one Homebrew's disabled wine-stable cask pointed at)
#   WINEPREFIX    default: ~/.local/opt/wine-11.0_1/prefix
#   GVR_DXVK      DXVK's x64 folder (D3D11 over MoltenVK, as the console runs games on DXVK)
#                 default: ~/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64
#   OC_TEST_OUT   build/run folder               default: $TMPDIR/gvr-oc-test
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pc=$(cd -- "$here/../../pc" && pwd)
dll=${1:-$pc/opencomposite/out/openvr_api.dll}
src=${OC_SRC:-$pc/refs/OpenComposite}
[ -f "$src/OpenVRHeaders/openvr-2.15.6.h" ] || src=$HOME/Developer/NuvioPS5/ghostvr/pc/refs/OpenComposite
wine_root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
dxvk=${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}
out=${OC_TEST_OUT:-${TMPDIR:-/tmp}/gvr-oc-test}
cxx=x86_64-w64-mingw32-g++

for need in "$dxvk/d3d11.dll" "$dll" "$src/OpenVRHeaders/openvr-2.15.6.h" "$src/OpenVRHeaders/openvr-0.9.11.h" "$src/libs/openxr-sdk/include/openxr/openxr.h" "$wine_root/bin/wine"; do
    [ -e "$need" ] || { echo "missing: $need" >&2; exit 2; }
done
mkdir -p "$out"
cp "$dll" "$out/openvr_api.dll"
cp "$dxvk/d3d11.dll" "$dxvk/d3d10core.dll" "$out/"

# Import library from the DLL's own export table
{ echo "LIBRARY openvr_api.dll"; echo EXPORTS
  x86_64-w64-mingw32-objdump -p "$out/openvr_api.dll" \
      | awk '/\[Ordinal\/Name Pointer\] Table/{t=1;next} t==1&&/\[/{print $NF} t==1&&/^$/{t=2}'
} > "$out/openvr_api.def"
x86_64-w64-mingw32-dlltool -d "$out/openvr_api.def" -l "$out/libopenvr_api.dll.a"

$cxx -O2 -std=c++17 -shared -static -Wall -Wno-unused-function -o "$out/gvr_stub_openxr.dll" "$here/stub_openxr.cpp" \
    -I"$src/libs/openxr-sdk/include" -I"$src/libs/openxr-sdk/src/common" -ld3d11 -ldxgi

cat > "$out/gvr_stub_runtime.json" <<'EOF'
{ "file_format_version": "1.0.0", "runtime": { "name": "Ghost VR stub", "library_path": "gvr_stub_openxr.dll" } }
EOF

user_dir="$WINEPREFIX/drive_c/users/$(id -un)"
oclog="$user_dir/AppData/Local/OpenComposite/logs/opencomposite.log"
cd "$out"
# The loader skips XR_RUNTIME_JSON in a high-integrity process, and Wine runs everything as an elevated
# administrator: register the stub as the active runtime, as an installed runtime would
win_json="Z:$(echo "$out/gvr_stub_runtime.json" | tr / '\\')"
WINEDEBUG=-all "$wine_root/bin/wine" reg add 'HKLM\Software\Khronos\OpenXR\1' /v ActiveRuntime /d "$win_json" /f > /dev/null 2>&1

# One game per SDK generation: 2.15.6 (Steam's Half-Life: Alyx), 2.5.1 (what 0.9.17 spoke up to: System_022,
# Compositor_028, Input_010) and 1.0.10 (The Lab's era: System_017, Compositor_021, no IVRInput)
fail=0
# OC_TEST_ONLY=unity: the Unity client alone; x32: the 32-bit run alone
[ -n "${OC_TEST_ONLY:-}" ] && OC_TEST_SDKS=skip
for sdk in ${OC_TEST_SDKS:-2.15.6 2.5.1 1.0.10}; do
    [ "$sdk" = skip ] && continue
    case $sdk in
        2.15.6) defs="-DGVR_SDK_215 -DGVR_HAS_INPUT" ;;
        2.5.1) defs="-DGVR_HAS_INPUT" ;;
        *) defs="" ;;
    esac
    run="$out/sdk-$sdk"
    rm -rf "$run"; mkdir -p "$run/inc"
    cp "$src/OpenVRHeaders/openvr-$sdk.h" "$run/inc/openvr.h"
    $cxx -O1 -std=c++17 -static -Wall -Wno-unused-variable -Wno-unused-but-set-variable $defs -o "$out/client-$sdk.exe" \
        "$here/openvr215_client.cpp" -I"$run/inc" "$out/libopenvr_api.dll.a" -ld3d11
    rm -f "$oclog"
    # OpenComposite's temporary device needs D3D11 feature level 11_0, which wined3d on macOS gives neither through
    # OpenGL 4.1 nor through MoltenVK: DXVK's d3d11.dll next to the exe does
    set +e
    GVR_STUB_LOG="Z:$run/gvr_stub_openxr.log" WINEDEBUG=${WINEDEBUG:--all} WINEDLLOVERRIDES="d3d11,d3d10core=n,b" \
        timeout 120 "$wine_root/bin/wine" "client-$sdk.exe" > "$run/client.txt" 2> "$run/wine.txt"
    rc=$?
    "$wine_root/bin/wineserver" -k 2> /dev/null # an OpenComposite abort leaves its message box waiting
    set -e
    [ -f "$oclog" ] && cp "$oclog" "$run/opencomposite.log"

    echo "== OpenVR $sdk client (exit $rc): $(grep '^SDK header' "$run/client.txt" | cut -d' ' -f3-)"
    grep -E "^CHECK|^CLIENT" "$run/client.txt" || { echo "no client output"; tail -20 "$run/wine.txt"; }
    grep -q "^CLIENT PASS" "$run/client.txt" || fail=1
    grep -E "xrCreateSession|xrDestroySession|centre pixel|xrGetVulkanGraphicsDevice" "$run/gvr_stub_openxr.log" 2>/dev/null | sed 's/^/  runtime: /' || true
    # The last read-back of each eye: left red, right green
    l=$(grep "view 0 .*centre pixel" "$run/gvr_stub_openxr.log" 2>/dev/null | tail -1 || true)
    r=$(grep "view 1 .*centre pixel" "$run/gvr_stub_openxr.log" 2>/dev/null | tail -1 || true)
    if [[ "$l" == *"rgba ff 00 00"* && "$r" == *"rgba 00 ff 00"* ]]; then
        echo "CHECK ok   the app's eye pictures reached the runtime (left red, right green)"
    else
        echo "CHECK FAIL the app's eye pictures did not reach the runtime: left '${l##*: }' right '${r##*: }'"; fail=1
    fi
    if [ -f "$run/opencomposite.log" ]; then
        grep -E "\[once\]|Abort|Stub answered|IVR[A-Za-z]+_[0-9]{3}$|App built with|App asked" "$run/opencomposite.log" |
            cut -c27-200 | sed 's/^/  oc: /' | head -30
        if grep -q "uses a destroyed swapchain\|uses a unknown swapchain" "$run/gvr_stub_openxr.log" 2>/dev/null; then
            echo "CHECK FAIL xrEndFrame got a layer whose swapchain the app had destroyed (the console's GPU page fault)"
            grep "uses a" "$run/gvr_stub_openxr.log" | head -3 | sed 's/^/  runtime: /'; fail=1
        else
            echo "CHECK ok   no frame named a destroyed swapchain"
        fi
        if grep -q "xrCreateInstance .*XR_KHR_opengl_enable" "$run/gvr_stub_openxr.log" 2>/dev/null; then
            echo "CHECK FAIL OpenComposite took the runtime's OpenGL instead of its own bridge (patch 0021)"; fail=1
        fi
        # oovr_abort_raw_va writes "Abort!"; a soft abort only logs and carries on
        if grep -q "oovr_abort_raw_va" "$run/opencomposite.log"; then echo "CHECK FAIL OpenComposite aborted"; fail=1; fi
        # The 2.15.6 client stops sending frames for 17 s at its end
        if [ "$sdk" = 2.15.6 ]; then
            if grep -q "Frames stopped: where the app was: WaitGetPoses [0-9]* calls, last returned .*; Submit [0-9]* calls, last returned" "$run/opencomposite.log"; then
                echo "CHECK ok   frames that stop: OpenComposite says where the app was"
            else
                echo "CHECK FAIL frames stopped for 17 s and OpenComposite's log doesn't say where the app was"; fail=1
            fi
        fi
    else
        echo "CHECK FAIL no OpenComposite log"; fail=1
    fi
done
# An OpenVR 0.9.11 game (Unreal 4.10's plugin, Trials on Tatooine 536): exported VR_Init/VRCompositor() with no
# version string. Its own folder, as the game's: our DLL with the opencomposite.ini the install writes beside it
if [ -z "${OC_TEST_ONLY:-}" ]; then
    run="$out/sdk-0.9.11"
    rm -rf "$run"; mkdir -p "$run/inc" "$run/game"
    cp "$src/OpenVRHeaders/openvr-0.9.11.h" "$run/inc/openvr.h"
    $cxx -O1 -std=c++17 -static -Wall -o "$run/game/client-0.9.11.exe" "$here/openvr0911_client.cpp" -I"$run/inc" \
        "$out/libopenvr_api.dll.a" -ld3d11
    cp "$out/openvr_api.dll" "$out/d3d11.dll" "$out/d3d10core.dll" "$out/gvr_stub_openxr.dll" "$run/game/"
    printf '; Ghost VR: this game speaks OpenVR 0.9.11\nopenvr0911 = on\n' > "$run/game/opencomposite.ini"
    rm -f "$oclog"
    set +e
    (cd "$run/game" && GVR_STUB_LOG="Z:$run/gvr_stub_openxr.log" WINEDEBUG=${WINEDEBUG:--all} WINEDLLOVERRIDES="d3d11,d3d10core=n,b" \
        timeout 120 "$wine_root/bin/wine" client-0.9.11.exe > "$run/client.txt" 2> "$run/wine.txt")
    rc=$?
    "$wine_root/bin/wineserver" -k 2> /dev/null
    set -e
    [ -f "$oclog" ] && cp "$oclog" "$run/opencomposite.log"
    echo "== OpenVR 0.9.11 client (exit $rc): $(grep '^SDK header' "$run/client.txt" | cut -d' ' -f3-)"
    grep -E "^CHECK|^CLIENT" "$run/client.txt" || { echo "no client output"; tail -20 "$run/wine.txt"; }
    grep -q "^CLIENT PASS" "$run/client.txt" || fail=1
    l=$(grep "view 0 .*centre pixel" "$run/gvr_stub_openxr.log" 2>/dev/null | tail -1 || true)
    r=$(grep "view 1 .*centre pixel" "$run/gvr_stub_openxr.log" 2>/dev/null | tail -1 || true)
    if [[ "$l" == *"rgba ff 00 00"* && "$r" == *"rgba 00 ff 00"* ]]; then
        echo "CHECK ok   the app's eye pictures reached the runtime (left red, right green)"
    else
        echo "CHECK FAIL the app's eye pictures did not reach the runtime: left '${l##*: }' right '${r##*: }'"; fail=1
    fi
    if grep -q "oovr_abort_raw_va" "$run/opencomposite.log" 2>/dev/null; then echo "CHECK FAIL OpenComposite aborted"; fail=1; fi
fi
# A Unity game with legacy input on two threads (unity_legacy_client.cpp), against a stub that reports the Touch
# profile after the first sync as PS5XR does and holds the game's queue as wineopenxr does. On the console these
# games' main thread restarted the session from GetControllerState while the render thread was in Submit, and the
# restart never finished (/gvr 340 352 353 356 365 366 377 378 406: `Restarting session for inputs...`, no
# `Session restart successful!`). Two ways, a few runs each:
#   reattach  PS5XR's XR_PS5XR_reattach_action_sets (patch 0006): the inputs go on the running session, no restart
#   restart   a runtime without it: OpenComposite's own restart, which must still finish
run="$out/unity"
rm -rf "$run"; mkdir -p "$run/inc"
cp "$src/OpenVRHeaders/openvr-1.0.10.h" "$run/inc/openvr.h"
$cxx -O1 -std=c++17 -static -Wall -o "$out/client-unity.exe" "$here/unity_legacy_client.cpp" -I"$run/inc" \
    "$out/libopenvr_api.dll.a" -ld3d11
for way in $([ "${OC_TEST_ONLY:-}" = x32 ] || echo reattach restart); do
    for n in $(seq 1 "${OC_UNITY_RUNS:-3}"); do
        rm -f "$oclog"
        set +e
        GVR_STUB_REATTACH=$([ $way = reattach ] && echo 1 || echo 0) GVR_STUB_PROFILE=1 \
            GVR_STUB_WINEOPENXR=${GVR_STUB_WINEOPENXR:-1} GVR_STUB_LOG="Z:$run/gvr_stub_openxr-$way-$n.log" \
            WINEDEBUG=${WINEDEBUG:--all} WINEDLLOVERRIDES="d3d11,d3d10core=n,b" \
            timeout 90 "$wine_root/bin/wine" client-unity.exe > "$run/client-$way-$n.txt" 2> "$run/wine-$way-$n.txt"
        rc=$?
        "$wine_root/bin/wineserver" -k 2> /dev/null
        set -e
        [ -f "$oclog" ] && cp "$oclog" "$run/opencomposite-$way-$n.log"
        echo "== Unity legacy-input client, $way, run $n (exit $rc)"
        grep -E "^CHECK|^CLIENT" "$run/client-$way-$n.txt" || { echo "no client output"; tail -20 "$run/wine-$way-$n.txt"; }
        grep -q "^CLIENT PASS" "$run/client-$way-$n.txt" || fail=1
        log="$run/opencomposite-$way-$n.log"
        restarts=$(grep -c "Restarting session for inputs" "$log" 2>/dev/null || true)
        done_=$(grep -c "Session restart successful" "$log" 2>/dev/null || true)
        if [ $way = reattach ]; then
            again=$(grep -c "again, on the running session" "$run/gvr_stub_openxr-$way-$n.log" 2>/dev/null || true)
            if grep -q "Inputs attach to the running session" "$log" 2>/dev/null && [ "${restarts:-0}" = 0 ] && [ "${again:-0}" -ge 1 ]; then
                echo "CHECK ok   the game's inputs went on the running session: no restart, attached again ($again)"
            else
                echo "CHECK FAIL reattach: ${restarts:-0} restart(s), ${again:-0} second attach(es)"; fail=1
            fi
        elif [ "${restarts:-0}" -ge 1 ] && [ "${restarts:-0}" = "${done_:-0}" ]; then
            echo "CHECK ok   without the extension OpenComposite's input restart finished ($restarts of $restarts)"
        else
            echo "CHECK FAIL input restart: ${restarts:-0} started, ${done_:-0} finished"; fail=1
        fi
    done
done
# Valve's own openvr_api.dll anywhere in a game reaches OpenComposite through the prefix's openvrpaths.vrpath, as
# SteamVR's install would point it (the app writes it into OpenVR tiles' prefixes, tiles.js placeOpenVrRuntime):
# our DLL is the runtime's bin/vrclient_x64.dll. The game folder here holds Valve's DLL, not ours.
valve=${OC_VALVE_DLL:-$pc/refs/praydog_REFramework/dependencies/openvr/bin/win64/openvr_api.dll}
if [ -f "$valve" ] && [ -z "${OC_TEST_ONLY:-}" ] && [ -f "$out/client-1.0.10.exe" ]; then
    vr="$out/vrpath"
    rm -rf "$vr"; mkdir -p "$vr/game" "$vr/runtime/bin"
    cp "$out/client-1.0.10.exe" "$out/d3d11.dll" "$out/d3d10core.dll" "$out/gvr_stub_openxr.dll" "$vr/game/"
    cp "$valve" "$vr/game/openvr_api.dll"
    cp "$out/openvr_api.dll" "$vr/runtime/bin/vrclient_x64.dll"
    vrpath="$user_dir/AppData/Local/openvr/openvrpaths.vrpath"
    mkdir -p "$(dirname "$vrpath")"
    [ -f "$vrpath" ] && cp "$vrpath" "$vr/vrpath.before"
    python3 -I -c 'import json,sys; json.dump({"config": ["C:\\ghostvr\\openvr\\config"], "external_drivers": None, "jsonid": "vrpathreg",
        "log": ["C:\\ghostvr\\openvr\\logs"], "runtime": [sys.argv[1]], "version": 1}, open(sys.argv[2], "w"))' \
        "Z:$(echo "$vr/runtime" | tr / '\\')" "$vrpath"
    rm -f "$oclog"
    set +e
    (cd "$vr/game" && GVR_STUB_LOG="Z:$vr/gvr_stub_openxr.log" WINEDEBUG=-all WINEDLLOVERRIDES="d3d11,d3d10core=n,b" \
        timeout 120 "$wine_root/bin/wine" client-1.0.10.exe > "$vr/client.txt" 2> "$vr/wine.txt")
    "$wine_root/bin/wineserver" -k 2> /dev/null
    # the same prefix with our DLL in the game's folder: the runtime path it answers is Valve's DLL's
    mkdir -p "$vr/ours"
    cp "$vr/game/client-1.0.10.exe" "$vr/game/d3d11.dll" "$vr/game/d3d10core.dll" "$vr/game/gvr_stub_openxr.dll" "$vr/ours/"
    cp "$out/openvr_api.dll" "$vr/ours/openvr_api.dll"
    (cd "$vr/ours" && GVR_STUB_LOG="Z:$vr/gvr_stub_ours.log" WINEDEBUG=-all WINEDLLOVERRIDES="d3d11,d3d10core=n,b" \
        timeout 120 "$wine_root/bin/wine" client-1.0.10.exe > "$vr/ours.txt" 2> "$vr/wine-ours.txt")
    "$wine_root/bin/wineserver" -k 2> /dev/null
    set -e
    if [ -f "$vr/vrpath.before" ]; then cp "$vr/vrpath.before" "$vrpath"; else rm -f "$vrpath"; fi
    valve_path=$(grep -m1 '^RUNTIME PATH' "$vr/client.txt" | cut -c14- | tr -d '\r' || true)
    our_path=$(grep -m1 '^RUNTIME PATH' "$vr/ours.txt" | cut -c14- | tr -d '\r' || true)
    if [ -n "$valve_path" ] && [ "$valve_path" != "(none)" ] && [ "$our_path" = "$valve_path" ] && grep -q "^CLIENT PASS" "$vr/ours.txt"; then
        echo "CHECK ok   OpenComposite answers the runtime path Valve's DLL answers ($our_path)"
    else
        echo "CHECK FAIL runtime path: Valve's '$valve_path', ours '$our_path' $(grep -E '^CHECK FAIL' "$vr/ours.txt" | head -2)"
        fail=1
    fi
    l=$(grep "view 0 .*centre pixel" "$vr/gvr_stub_openxr.log" 2>/dev/null | tail -1 || true)
    if grep -q "^CLIENT PASS" "$vr/client.txt" && [[ "$l" == *"rgba ff 00 00"* ]]; then
        echo "CHECK ok   Valve's openvr_api.dll reached OpenComposite through openvrpaths.vrpath, frames to the runtime"
    else
        echo "CHECK FAIL Valve's openvr_api.dll through openvrpaths.vrpath: $(grep -E '^CHECK FAIL|^CLIENT' "$vr/client.txt" | head -3)"
        fail=1
    fi
fi
# 32-bit games (Home Sweet Home 515, Qantas VR 394): openvr_api32.dll under Wine's WoW64, with a 32-bit stub runtime
# that a 32-bit process's OpenXR loader finds under Wow6432Node, DXVK's x32 D3D11. The clients are the same sources
# built i686: their MSVC-shaped struct returns are thiscall there.
dll32=${OC_DLL32:-$pc/opencomposite/out/openvr_api32.dll}
dxvk32=${GVR_DXVK32:-$(dirname "$dxvk")/x32}
if [ -f "$dll32" ] && [ -f "$dxvk32/d3d11.dll" ] && { [ -z "${OC_TEST_ONLY:-}" ] || [ "$OC_TEST_ONLY" = x32 ]; }; then
    x32="$out/x32"
    rm -rf "$x32"; mkdir -p "$x32/inc" "$x32/game"
    cp "$dll32" "$x32/game/openvr_api.dll"
    cp "$dxvk32/d3d11.dll" "$dxvk32/d3d10core.dll" "$x32/game/"
    { echo "LIBRARY openvr_api.dll"; echo EXPORTS
      i686-w64-mingw32-objdump -p "$x32/game/openvr_api.dll" \
          | awk '/\[Ordinal\/Name Pointer\] Table/{t=1;next} t==1&&/\[/{print $NF} t==1&&/^$/{t=2}'
    } > "$x32/openvr_api.def"
    i686-w64-mingw32-dlltool -d "$x32/openvr_api.def" -l "$x32/libopenvr_api.dll.a"
    # --kill-at: the loader asks for xrNegotiateLoaderRuntimeInterface, not its stdcall name (...@8)
    i686-w64-mingw32-g++ -O2 -std=c++17 -shared -static -Wl,--kill-at -Wall -Wno-unused-function -o "$x32/game/gvr_stub_openxr.dll" \
        "$here/stub_openxr.cpp" -I"$src/libs/openxr-sdk/include" -I"$src/libs/openxr-sdk/src/common" -ld3d11 -ldxgi
    printf '{ "file_format_version": "1.0.0", "runtime": { "name": "Ghost VR stub 32", "library_path": "gvr_stub_openxr.dll" } }\n' \
        > "$x32/game/gvr_stub_runtime.json"
    WINEDEBUG=-all "$wine_root/bin/wine" reg add 'HKLM\Software\Wow6432Node\Khronos\OpenXR\1' /v ActiveRuntime \
        /d "Z:$(echo "$x32/game/gvr_stub_runtime.json" | tr / '\\')" /f > /dev/null 2>&1
    cp "$src/OpenVRHeaders/openvr-1.0.10.h" "$x32/inc/openvr.h"
    i686-w64-mingw32-g++ -O1 -std=c++17 -static -Wall -Wno-unused-variable -Wno-unused-but-set-variable \
        -o "$x32/game/client-1.0.10.exe" "$here/openvr215_client.cpp" -I"$x32/inc" "$x32/libopenvr_api.dll.a" -ld3d11
    rm -f "$oclog"
    set +e
    (cd "$x32/game" && GVR_STUB_LOG="Z:$x32/gvr_stub_openxr.log" WINEDEBUG=${WINEDEBUG:--all} WINEDLLOVERRIDES="d3d11,d3d10core=n,b" \
        timeout 120 "$wine_root/bin/wine" client-1.0.10.exe > "$x32/client.txt" 2> "$x32/wine.txt")
    rc=$?
    "$wine_root/bin/wineserver" -k 2> /dev/null
    set -e
    [ -f "$oclog" ] && cp "$oclog" "$x32/opencomposite.log"
    echo "== 32-bit OpenVR 1.0.10 client (exit $rc)"
    grep -E "^CHECK|^CLIENT" "$x32/client.txt" || { echo "no client output"; tail -20 "$x32/wine.txt"; }
    grep -q "^CLIENT PASS" "$x32/client.txt" || fail=1
    l=$(grep "view 0 .*centre pixel" "$x32/gvr_stub_openxr.log" 2>/dev/null | tail -1 || true)
    r=$(grep "view 1 .*centre pixel" "$x32/gvr_stub_openxr.log" 2>/dev/null | tail -1 || true)
    if [[ "$l" == *"rgba ff 00 00"* && "$r" == *"rgba 00 ff 00"* ]]; then
        echo "CHECK ok   32-bit: the app's eye pictures reached the runtime (left red, right green)"
    else
        echo "CHECK FAIL 32-bit: the app's eye pictures did not reach the runtime: left '${l##*: }' right '${r##*: }'"; fail=1
    fi
    if grep -q "oovr_abort_raw_va" "$x32/opencomposite.log" 2>/dev/null; then echo "CHECK FAIL 32-bit OpenComposite aborted"; fail=1; fi
else
    echo "32-bit: skipped (no $dll32 or no DXVK x32 at $dxvk32)"
fi
# Pictures in formats the runtime has no swapchain for, a render model without its texture, two copies of the DLL
# (The Thrill of the Fight 617, 618, 629)
if [ -z "${OC_TEST_ONLY:-}" ]; then
    OC_PICTURES_OUT="$out/pictures" "$here/run_pictures.sh" "$dll" "$dll32" || fail=1
fi
# What a SteamVR binding asks of a button besides a click (cyubeVR 650, 658)
# (timed: nothing else may run beside it. OC_TEST_SKIP=inputs leaves it for a run of its own, OC_TEST_ONLY=inputs)
if { [ -z "${OC_TEST_ONLY:-}" ] && [ "${OC_TEST_SKIP:-}" != inputs ]; } || [ "${OC_TEST_ONLY:-}" = inputs ]; then
    OC_INPUTS_OUT="$out/inputs" "$here/run_inputs.sh" "$dll" || fail=1
fi
[ $fail = 0 ] && echo "OC TEST PASS (OpenVR 2.15.6, 2.5.1, 1.0.10, 0.9.11, Unity legacy input, 32-bit)" || echo "OC TEST FAIL (files in $out)"
exit $fail
