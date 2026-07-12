cmake_minimum_required(VERSION 3.18)
project(ocapps CXX C)

string(APPEND CMAKE_C_LINK_EXECUTABLE " -lws2_32 -lcrypt32 -liphlpapi")
string(APPEND CMAKE_CXX_LINK_EXECUTABLE " -lws2_32 -lcrypt32 -liphlpapi")

include(FetchContent)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CPR_USE_SYSTEM_CURL OFF CACHE BOOL "" FORCE)
set(CPR_ENABLE_CURL_HTTP_ONLY ON CACHE BOOL "" FORCE)
set(CPR_CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
set(CPR_FORCE_OPENSSL_BACKEND ON CACHE BOOL "" FORCE)
set(CPR_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(CURL_ZLIB OFF CACHE BOOL "" FORCE)

set(LOCAL_DEPS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/build_libcpr")
set(OPENSSL_ROOT_DIR "${LOCAL_DEPS_ROOT}/openssl-dist" CACHE PATH "" FORCE)

FetchContent_Declare(
    curl
    SOURCE_DIR "${LOCAL_DEPS_ROOT}/curl"
)

FetchContent_Declare(
    cpr
    SOURCE_DIR "${LOCAL_DEPS_ROOT}/cpr"
)

FetchContent_MakeAvailable(curl cpr)

FetchContent_Declare(
        rebuildtui
        GIT_REPOSITORY https://github.com/shorthorn-project/xp-apps-tui
        GIT_TAG feat/emoji_fallback_support
        GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(rebuildtui)

set(SOURCES
    src/main.cpp
    src/core/parser.cpp
    src/core/repo.cpp
    src/core/db.cpp
    src/core/installer.cpp
    src/core/pe.cpp
    src/core/utils.cpp
    src/core/search.cpp
    src/tui/views.cpp
    src/tui/watchdog.cpp
    src/cli/args.cpp
    src/cli/commands.cpp
)

add_executable(ocapps ${SOURCES})

if(TOOLCHAIN_ROOT)
  target_include_directories(ocapps SYSTEM PRIVATE
        "${TOOLCHAIN_ROOT}/include/c++/15"
        "${TOOLCHAIN_ROOT}/include/c++/15/i686-w64-mingw32"
        "${TOOLCHAIN_ROOT}/include"
        "${TOOLCHAIN_ROOT}/lib/gcc/i686-w64-mingw32/15/include"
        "${TOOLCHAIN_ROOT}/lib/gcc/i686-w64-mingw32/15/include-fixed"
    )
endif()

target_include_directories(ocapps PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${rebuildtui_SOURCE_DIR}/include"
    "${rebuildtui_SOURCE_DIR}/include/rebuildTUI"
    "${OPENSSL_ROOT_DIR}/include"
)

target_link_libraries(ocapps PRIVATE
    rebuildTUI::rebuildTUI
    cpr::cpr
)

add_custom_command(TARGET ocapps POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/config"
        "$<TARGET_FILE_DIR:ocapps>/config"
)
