#!/usr/bin/env bash
# Builds OpenComposite (OpenVR on OpenXR) as the game's openvr_api.dll, with
# mingw-w64 on macOS. Half-Life: Alyx only speaks OpenVR; OpenComposite turns
# that into OpenXR, which reaches PS5XR through wineopenxr. Patches 0001 + 0002 (OpenVR 2.15) via deps.sh;
# tests/oc/run.sh runs the result under Wine on the Mac.
#
#   opencomposite/build.sh        writes opencomposite/out/openvr_api.dll
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/.." && pwd)
src=${OC_SRC:-$root/refs/OpenComposite}
build=${OC_BUILD:-$here/out/build}
mkdir -p "$build" "$here/out"

# OpenComposite's Windows build links Vulkan through the Vulkan SDK; mingw
# gets the headers from refs/Vulkan-Headers and an import library made here.
if [ ! -f "$src/libs/vulkan/Lib/vulkan-1.lib" ]; then
    mkdir -p "$src/libs/vulkan/Lib"
    ln -sfn "$root/refs/Vulkan-Headers/include" "$src/libs/vulkan/Include"
    { echo "LIBRARY vulkan-1.dll"; echo EXPORTS
      grep -h -o 'VKAPI_CALL vk[A-Za-z0-9]*(' "$root/refs/Vulkan-Headers/include/vulkan/vulkan_core.h" \
          "$root/refs/Vulkan-Headers/include/vulkan/vulkan_win32.h" | sed 's/VKAPI_CALL //; s/(//' | sort -u
    } > "$build/vulkan-1.def"
    x86_64-w64-mingw32-dlltool -d "$build/vulkan-1.def" -l "$src/libs/vulkan/Lib/vulkan-1.lib"
fi

# A build configured before patch 0002 keeps its old generated interfaces (CMake only checks that vrtypes.h is
# there): without IVRSystem_026 in them the DLL would build and still lack OpenVR 2.15
if [ -f "$src/OpenVRHeaders/openvr-2.15.6.h" ] && [ -d "$build/generated" ] \
        && [ ! -f "$build/generated/interfaces/IVRSystem_026.h" ]; then
    echo "opencomposite: build predates the OpenVR 2.15 headers, regenerating" >&2
    rm -rf "$build"
    mkdir -p "$build"
fi

[ -f "$build/build.ninja" ] || cmake -S "$src" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$here/mingw64.cmake" > "$build/configure.log"
ninja -C "$build" -j3 OCOVR
x86_64-w64-mingw32-strip -o "$here/out/openvr_api.dll" "$build/bin/vrclient_x64.dll"
ls -la "$here/out/openvr_api.dll"
