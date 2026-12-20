#!/usr/bin/env bash
# Builds OpenComposite (OpenVR on OpenXR) as the game's openvr_api.dll, with
# mingw-w64 on macOS. Half-Life: Alyx only speaks OpenVR; OpenComposite turns
# that into OpenXR, which reaches PS5XR through wineopenxr. Patches 0001 + 0002 (OpenVR 2.15) via deps.sh;
# tests/oc/run.sh runs the result under Wine on the Mac.
#
#   opencomposite/build.sh        writes opencomposite/out/openvr_api.dll
#   OC_ARCH=i686 opencomposite/build.sh   the 32-bit one, opencomposite/out/openvr_api32.dll, for 32-bit OpenVR games
#                                 (Home Sweet Home 515, Qantas VR 394) under prospero-win's WoW64
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/.." && pwd)
src=${OC_SRC:-$root/refs/OpenComposite}
arch=${OC_ARCH:-x86_64}
case $arch in
    x86_64) lib=Lib; toolchain=mingw64.cmake; out=openvr_api.dll; built=vrclient_x64.dll ;;
    i686) lib=Lib32; toolchain=mingw32.cmake; out=openvr_api32.dll; built=vrclient.dll ;;
    *) echo "OC_ARCH: x86_64 or i686" >&2; exit 2 ;;
esac
build=${OC_BUILD:-$here/out/build$([ "$arch" != i686 ] || echo 32)}
mkdir -p "$build" "$here/out"

# OpenComposite's Windows build links Vulkan through the Vulkan SDK; mingw
# gets the headers from refs/Vulkan-Headers and an import library made here.
if [ ! -f "$src/libs/vulkan/$lib/vulkan-1.lib" ]; then
    mkdir -p "$src/libs/vulkan/$lib"
    ln -sfn "$root/refs/Vulkan-Headers/include" "$src/libs/vulkan/Include"
    names=$(grep -h -o 'VKAPI_CALL vk[A-Za-z0-9]*(' "$root/refs/Vulkan-Headers/include/vulkan/vulkan_core.h" \
          "$root/refs/Vulkan-Headers/include/vulkan/vulkan_win32.h" | sed 's/VKAPI_CALL //; s/(//' | sort -u)
    if [ "$arch" = i686 ]; then
        # i386 calls them stdcall, as vkFoo@N: the compiler names each one (an object taking every function's
        # address), and -k keeps the DLL's undecorated names
        { echo '#define VK_USE_PLATFORM_WIN32_KHR'; echo '#include <vulkan/vulkan.h>'; echo 'void *gvr_vk_refs[] = {'
          for n in $names; do echo "(void *)$n,"; done; echo '};'; } > "$build/vulkan-refs.c"
        i686-w64-mingw32-gcc -c -I"$root/refs/Vulkan-Headers/include" -o "$build/vulkan-refs.o" "$build/vulkan-refs.c"
        { echo "LIBRARY vulkan-1.dll"; echo EXPORTS
          i686-w64-mingw32-nm "$build/vulkan-refs.o" | awk '$1 == "U" && $2 ~ /^_vk/ {print substr($2, 2)}' | sort -u
        } > "$build/vulkan-1.def"
        i686-w64-mingw32-dlltool -k -d "$build/vulkan-1.def" -l "$src/libs/vulkan/$lib/vulkan-1.lib"
    else
        { echo "LIBRARY vulkan-1.dll"; echo EXPORTS; printf '%s\n' $names; } > "$build/vulkan-1.def"
        x86_64-w64-mingw32-dlltool -d "$build/vulkan-1.def" -l "$src/libs/vulkan/$lib/vulkan-1.lib"
    fi
fi

# A build configured before patch 0002 (or 0009, OpenVR 0.9.11) keeps its old generated interfaces (CMake only checks that vrtypes.h is
# there): without IVRSystem_026 in them the DLL would build and still lack OpenVR 2.15
if [ -f "$src/OpenVRHeaders/openvr-2.15.6.h" ] && [ -d "$build/generated" ] \
        && { [ ! -f "$build/generated/interfaces/IVRSystem_026.h" ] \
             || { [ -f "$src/OpenVRHeaders/openvr-0.9.11.h" ] && [ ! -f "$build/generated/interfaces/IVRSystem_007.h" ]; }; }; then
    echo "opencomposite: build predates the OpenVR 2.15 headers, regenerating" >&2
    rm -rf "$build"
    mkdir -p "$build"
fi

# The version its log starts with: the newest patch's number. Left alone, it asks git, which answers with whatever
# repository the build folder is in.
version="Ghost VR $(ls "$here/patches" | sed -n 's/^\([0-9]*\)-.*/\1/p' | tail -1)"
[ -f "$build/build.ninja" ] && grep -qxF "OC_VERSION:UNINITIALIZED=$version" "$build/CMakeCache.txt" ||
    cmake -S "$src" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DOC_VERSION=$version" \
        -DCMAKE_TOOLCHAIN_FILE="$here/$toolchain" > "$build/configure.log"
ninja -C "$build" -j3 OCOVR
$arch-w64-mingw32-strip -o "$here/out/$out" "$build/bin/$built"
ls -la "$here/out/$out"
