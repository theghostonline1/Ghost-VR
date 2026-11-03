set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH /opt/homebrew/opt/mingw-w64/toolchain-x86_64)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
# mingw only defines WIN32 in GNU mode; OpenComposite checks it. ATL comes from oc-compat.
# Source and build paths are left out of the DLL (its log macros use __FILE__).
set(OC_PATHS "-ffile-prefix-map=${CMAKE_SOURCE_DIR}=OpenComposite -ffile-prefix-map=${CMAKE_BINARY_DIR}=build")
set(CMAKE_C_FLAGS_INIT "-DWIN32 -D_WINDOWS ${OC_PATHS}")
set(CMAKE_CXX_FLAGS_INIT "-DWIN32 -D_WINDOWS -I${CMAKE_CURRENT_LIST_DIR}/compat ${OC_PATHS}")
