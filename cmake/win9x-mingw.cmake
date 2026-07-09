set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR i586)

if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/mingw")
    set(TOOLCHAIN_ROOT "${CMAKE_CURRENT_LIST_DIR}/mingw")
elseif(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../mingw")
    set(TOOLCHAIN_ROOT "${CMAKE_CURRENT_LIST_DIR}/../mingw")
else()
    message(FATAL_ERROR "Could not find 'mingw' directory! Run setup_mingw32.sh first.")
endif()

set(CMAKE_C_COMPILER "${TOOLCHAIN_ROOT}/bin/i686-w64-mingw32-gcc-wrapper")
set(CMAKE_CXX_COMPILER "${TOOLCHAIN_ROOT}/bin/i686-w64-mingw32-g++-wrapper")
set(CMAKE_RC_COMPILER "${TOOLCHAIN_ROOT}/bin/i686-w64-mingw32-windres-wrapper")

set(CMAKE_C_IMPLICIT_INCLUDE_DIRECTORIES
    "${TOOLCHAIN_ROOT}/include"
    "${TOOLCHAIN_ROOT}/lib/gcc/i686-w64-mingw32/15/include"
    "${TOOLCHAIN_ROOT}/lib/gcc/i686-w64-mingw32/15/include-fixed"
)

set(CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES
    "${TOOLCHAIN_ROOT}/include/c++/15"
    "${TOOLCHAIN_ROOT}/include/c++/15/i686-w64-mingw32"
    "${TOOLCHAIN_ROOT}/include"
    "${TOOLCHAIN_ROOT}/lib/gcc/i686-w64-mingw32/15/include"
    "${TOOLCHAIN_ROOT}/lib/gcc/i686-w64-mingw32/15/include-fixed"
)

set(CMAKE_C_IMPLICIT_LINK_DIRECTORIES
    "${TOOLCHAIN_ROOT}/lib"
    "${TOOLCHAIN_ROOT}/lib/gcc/i686-w64-mingw32/15"
)

set(CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES
    "${TOOLCHAIN_ROOT}/lib"
    "${TOOLCHAIN_ROOT}/lib/gcc/i686-w64-mingw32/15"
)

set(CMAKE_C_FLAGS_INIT "-march=i586 -mno-sse -mno-sse2 -mfpmath=387 -D_WIN32_WINNT=0x0501 -static-libgcc")
set(CMAKE_CXX_FLAGS_INIT "-march=i586 -mno-sse -mno-sse2 -mfpmath=387 -D_WIN32_WINNT=0x0501 -static-libgcc -static-libstdc++")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-Wl,--major-os-version,5 -Wl,--minor-os-version,1 -Wl,--major-subsystem-version,5 -Wl,--minor-subsystem-version,1 -static")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-Wl,--major-os-version,5 -Wl,--minor-os-version,1 -Wl,--major-subsystem-version,5 -Wl,--minor-subsystem-version,1 -static")

set(CMAKE_FIND_ROOT_PATH "${TOOLCHAIN_ROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)