#!/usr/bin/env bash
# tests/oc's Unity legacy-input client on the Contabo box (x86-64 Linux, Wine 11, lavapipe) with the console's own
# DXVK (playden kit 0.28: v2.6.2-2-g159323a0). The Mac can only run dxvk-macOS 1.10.3 (MoltenVK has no Vulkan 1.3),
# and DXVK 2.x changed what FlushRenderingCommands and LockSubmissionQueue do, which wineopenxr calls on the console.
#
#   tests/oc/run_box.sh [openvr_api.dll] [runs]     (after tests/oc/run.sh built the client and stub on the Mac)
#
#   OC_TEST_OUT   the Mac build folder run.sh used (default $TMPDIR/gvr-oc-test)
#   GVR_DXVK2     DXVK 2.x x64 folder           default: pcvr/dl/playden-kit-0.28-runtime/dxvk/x64 (main checkout)
#   BOX           ssh host                      default: box
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
out=${OC_TEST_OUT:-${TMPDIR:-/tmp}/gvr-oc-test}
dll=${1:-$out/openvr_api.dll}
runs=${2:-4}
dxvk=${GVR_DXVK2:-$HOME/Developer/NuvioPS5/pcvr/dl/playden-kit-0.28-runtime/dxvk/x64}
box=${BOX:-box}
remote=gvr/octest
for need in "$out/client-unity.exe" "$out/gvr_stub_openxr.dll" "$dll" "$dxvk/d3d11.dll" "$dxvk/dxgi.dll"; do
    [ -e "$need" ] || { echo "missing: $need (run tests/oc/run.sh first)" >&2; exit 2; }
done
ssh "$box" "mkdir -p $remote/bin && rm -f $remote/bin/*"
scp -q "$out/client-unity.exe" "$out/gvr_stub_openxr.dll" "$dxvk/d3d11.dll" "$dxvk/dxgi.dll" "$dxvk/d3d10core.dll" \
    "$box:$remote/bin/"
scp -q "$dll" "$box:$remote/bin/openvr_api.dll"
ssh "$box" RUNS="$runs" bash -s <<'BOX'
set -u
cd ~/gvr/octest/bin
export WINEPREFIX=$HOME/gvr/octest/prefix WINEDEBUG=-all
[ -d "$WINEPREFIX" ] || xvfb-run -a wineboot -i > /dev/null 2>&1
cat > gvr_stub_runtime.json <<'EOF'
{ "file_format_version": "1.0.0", "runtime": { "name": "Ghost VR stub", "library_path": "gvr_stub_openxr.dll" } }
EOF
win_json="Z:$(pwd | tr / '\\')\\gvr_stub_runtime.json"
wine reg add 'HKLM\Software\Khronos\OpenXR\1' /v ActiveRuntime /d "$win_json" /f > /dev/null 2>&1
oclog="$WINEPREFIX/drive_c/users/$(id -un)/AppData/Local/OpenComposite/logs/opencomposite.log"
fail=0
for n in $(seq 1 "$RUNS"); do
    rm -f "$oclog"
    GVR_STUB_PROFILE=1 GVR_STUB_WINEOPENXR=1 GVR_STUB_LOG="Z:$(pwd)/stub-$n.log" \
        WINEDLLOVERRIDES="d3d11,dxgi,d3d10core=n,b" timeout 120 xvfb-run -a wine client-unity.exe > client-$n.txt 2> wine-$n.txt
    rc=$?
    wineserver -k 2> /dev/null
    [ -f "$oclog" ] && cp "$oclog" opencomposite-$n.log
    echo "== box run $n (exit $rc, DXVK $(strings d3d11.dll | grep -m1 -E '^v2\.'))"
    grep -E "^CHECK|^CLIENT" client-$n.txt || { echo "no client output"; tail -15 wine-$n.txt; }
    grep -q "^CLIENT PASS" client-$n.txt || fail=1
    echo "   oc: $(grep -c 'Restarting session for inputs' opencomposite-$n.log 2>/dev/null) restart(s), $(grep -c 'Session restart successful' opencomposite-$n.log 2>/dev/null) finished"
done
[ $fail = 0 ] && echo "OC BOX PASS" || echo "OC BOX FAIL (files in ~/gvr/octest/bin)"
exit $fail
BOX
