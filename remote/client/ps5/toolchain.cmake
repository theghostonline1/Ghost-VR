# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
#
# CMake toolchain for the Stream from PC title (WiVRn client on the PS5): the
# PS5 target through PS5XR's compiler wrappers (ps5xr/toolchain: Homebrew clang
# for x86_64-sie-ps5, the payload SDK's headers and libc++), libraries from the
# SDK's homebrew sysroot (FreeType, HarfBuzz, OpenSSL, curl, iconv, zlib).
# Nothing links here: remote/client/build_ps5.sh links the title (link-title.sh).
set(CMAKE_SYSTEM_NAME FreeBSD) # the console's userland is FreeBSD's; WiVRn needs UNIX
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER $ENV{PS5XR_CC})
set(CMAKE_CXX_COMPILER $ENV{PS5XR_CXX})
set(CMAKE_AR $ENV{PS5XR_AR})
set(CMAKE_RANLIB $ENV{LLVM_BIN}/llvm-ranlib)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH $ENV{GV_PS5_HB})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(GV_PS5_DEFS "-DGV_WIVRN_PS5=1 -D__PS5__=1 -DVULKAN_HPP_ENABLE_DYNAMIC_LOADER_TOOL=0")
set(CMAKE_C_FLAGS_INIT "-fPIC -g0 ${GV_PS5_DEFS} $ENV{GV_SFPC_CFLAGS}")
set(CMAKE_CXX_FLAGS_INIT "-fPIC -g0 -fexceptions -fcxx-exceptions -frtti -fexperimental-library ${GV_PS5_DEFS} $ENV{GV_SFPC_CXXFLAGS}")
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
