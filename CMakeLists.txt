cmake_minimum_required(VERSION 3.20)
project(ocapps VERSION 0.2.0 LANGUAGES CXX C)

include(FetchContent)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(OCAPPS_ENABLE_ISA_SCAN "Enable Zydis PE CPU ISA scanner" ON)
option(OCAPPS_ENABLE_LIBARCHIVE "Enable libarchive (.7z/.cab/.rar/.tar) icon extraction in ocapps-repo" OFF)
set(OCAPPS_LOCAL_TUI_DIR "" CACHE PATH "Optional local path to xp-apps-tui checkout")

if(NOT OCAPPS_LOCAL_TUI_DIR AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/xp-apps-tui/CMakeLists.txt")
    set(OCAPPS_LOCAL_TUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/xp-apps-tui")
endif()

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

if(WIN32)
    add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0500 WINVER=0x0500)
endif()

set(OCAPPS_CA_PEM "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cacert.pem")
set(OCAPPS_CA_GENERATED_C "${CMAKE_CURRENT_BINARY_DIR}/generated/ca_bundle_data.c")
add_custom_command(
    OUTPUT "${OCAPPS_CA_GENERATED_C}"
    COMMAND ${CMAKE_COMMAND}
        -DINPUT_PEM=${OCAPPS_CA_PEM}
        -DOUTPUT_C=${OCAPPS_CA_GENERATED_C}
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_ca.cmake"
    DEPENDS "${OCAPPS_CA_PEM}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_ca.cmake"
    COMMENT "Embedding CA trust bundle into C source"
)

FetchContent_Declare(
    tomlc17
    GIT_REPOSITORY https://github.com/cktan/tomlc17.git
    GIT_TAG R261116
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(tomlc17)

add_library(ocapps_tomlc17 STATIC "${tomlc17_SOURCE_DIR}/src/tomlc17.c")
target_include_directories(ocapps_tomlc17 PUBLIC "${tomlc17_SOURCE_DIR}/src")

set(MINIZ_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(MINIZ_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(INSTALL_PROJECT OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    miniz
    GIT_REPOSITORY https://github.com/richgel999/miniz.git
    GIT_TAG 3.1.2
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(miniz)
if(WIN32 AND NOT MSVC)
    target_compile_options(miniz PRIVATE -include "${CMAKE_CURRENT_SOURCE_DIR}/cmake/win32_crt_compat.h")
endif()

if(OCAPPS_ENABLE_ISA_SCAN)
    # Keep OFF at compile time so Zydis populates meta.isa_set; minimal mode is enabled at runtime.
    set(ZYDIS_MINIMAL_MODE OFF CACHE BOOL "" FORCE)
    set(ZYAN_NO_LIBC ON CACHE BOOL "" FORCE)
    set(ZYDIS_FEATURE_DECODER ON CACHE BOOL "" FORCE)
    set(ZYDIS_FEATURE_FORMATTER OFF CACHE BOOL "" FORCE)
    set(ZYDIS_FEATURE_ENCODER OFF CACHE BOOL "" FORCE)
    set(ZYDIS_FEATURE_AVX512 OFF CACHE BOOL "" FORCE)
    set(ZYDIS_FEATURE_KNC OFF CACHE BOOL "" FORCE)
    set(ZYDIS_FEATURE_SEGMENT OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_MAN OFF CACHE BOOL "" FORCE)
    set(ZYCORE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ZYCORE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ZYCORE_BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        zydis
        GIT_REPOSITORY https://github.com/zyantific/zydis.git
        GIT_TAG v4.1.1
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(zydis)
endif()

set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    mbedtls
    GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git
    GIT_TAG v3.6.8
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(mbedtls)

target_include_directories(mbedcrypto PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
target_compile_definitions(mbedcrypto PUBLIC
    MBEDTLS_USER_CONFIG_FILE="mbedtls_user_config.h"
)
if(WIN32)
    target_sources(mbedcrypto PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/entropy_win32.c")
    target_link_libraries(mbedcrypto PUBLIC advapi32)
    if(NOT MSVC)
        target_compile_options(mbedcrypto PRIVATE -include "${CMAKE_CURRENT_SOURCE_DIR}/cmake/win32_crt_compat.h")
    endif()
endif()

set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
set(ENABLE_CURL_MANUAL OFF CACHE BOOL "" FORCE)
set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
set(CURL_ENABLE_EXPORT_TARGET OFF CACHE BOOL "" FORCE)
set(PICKY_COMPILER OFF CACHE BOOL "" FORCE)
set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
set(CURL_USE_MBEDTLS ON CACHE BOOL "" FORCE)
set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
set(CURL_USE_SCHANNEL OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
set(CURL_ZLIB OFF CACHE BOOL "" FORCE)
set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
set(CURL_ZSTD OFF CACHE BOOL "" FORCE)
set(ENABLE_IPV6 OFF CACHE BOOL "" FORCE)
set(ENABLE_ARES OFF CACHE BOOL "" FORCE)
set(ENABLE_THREADED_RESOLVER OFF CACHE BOOL "" FORCE)
set(USE_WIN32_IDN OFF CACHE BOOL "" FORCE)
set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
set(CURL_WINDOWS_SSPI OFF CACHE BOOL "" FORCE)
set(HTTP_ONLY ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_LDAP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_LDAPS ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_NTLM ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_ALTSVC ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_HSTS ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_WEBSOCKETS ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_DOH ON CACHE BOOL "" FORCE)
set(CURL_CA_BUNDLE "none" CACHE STRING "" FORCE)
set(CURL_CA_PATH "none" CACHE STRING "" FORCE)
set(CURL_CA_FALLBACK OFF CACHE BOOL "" FORCE)

set(MBEDTLS_INCLUDE_DIR "${mbedtls_SOURCE_DIR}/include" CACHE PATH "" FORCE)
set(MBEDTLS_LIBRARY mbedtls CACHE STRING "" FORCE)
set(MBEDX509_LIBRARY mbedx509 CACHE STRING "" FORCE)
set(MBEDCRYPTO_LIBRARY mbedcrypto CACHE STRING "" FORCE)

FetchContent_Declare(
    curl
    GIT_REPOSITORY https://github.com/curl/curl.git
    GIT_TAG curl-8_11_1
    GIT_SHALLOW TRUE
)
# curl 8.11 requires _WIN32_WINNT>=0x0501 at configure time; strip getaddrinfo after so Win2k uses gethostbyname.
if(WIN32)
    set(_OCAPPS_SAVED_C_FLAGS "${CMAKE_C_FLAGS}")
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -U_WIN32_WINNT -D_WIN32_WINNT=0x0501")
    FetchContent_MakeAvailable(curl)
    set(CMAKE_C_FLAGS "${_OCAPPS_SAVED_C_FLAGS}")
    set(_CURL_CFG "${curl_BINARY_DIR}/lib/curl_config.h")
    if(EXISTS "${_CURL_CFG}")
        file(READ "${_CURL_CFG}" _CURL_CFG_TEXT)
        string(REPLACE "#define HAVE_GETADDRINFO 1" "/* #undef HAVE_GETADDRINFO */" _CURL_CFG_TEXT "${_CURL_CFG_TEXT}")
        string(REPLACE "#define HAVE_FREEADDRINFO 1" "/* #undef HAVE_FREEADDRINFO */" _CURL_CFG_TEXT "${_CURL_CFG_TEXT}")
        string(REPLACE "#define HAVE_GETADDRINFO_THREADSAFE 1" "/* #undef HAVE_GETADDRINFO_THREADSAFE */" _CURL_CFG_TEXT "${_CURL_CFG_TEXT}")
        file(WRITE "${_CURL_CFG}" "${_CURL_CFG_TEXT}")
    endif()
else()
    FetchContent_MakeAvailable(curl)
endif()

if(TARGET libcurl_static)
    set(OCAPPS_CURL_TARGET libcurl_static)
else()
    set(OCAPPS_CURL_TARGET CURL::libcurl)
endif()
target_include_directories(${OCAPPS_CURL_TARGET} PRIVATE "${mbedtls_SOURCE_DIR}/include")
target_link_libraries(${OCAPPS_CURL_TARGET} PRIVATE mbedtls mbedx509 mbedcrypto)

set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(INSTALL_REBUILDTUI OFF CACHE BOOL "" FORCE)
set(REBUILDTUI_ENABLE_GRADIENTS OFF CACHE BOOL "" FORCE)
if(OCAPPS_LOCAL_TUI_DIR)
    FetchContent_Declare(
        rebuildtui
        SOURCE_DIR "${OCAPPS_LOCAL_TUI_DIR}"
    )
else()
    FetchContent_Declare(
        rebuildtui
        GIT_REPOSITORY https://github.com/shorthorn-project/xp-apps-tui.git
        GIT_TAG main
        GIT_SHALLOW TRUE
    )
endif()
FetchContent_MakeAvailable(rebuildtui)

add_library(ocapps_platform STATIC
    "${OCAPPS_CA_GENERATED_C}"
)
target_include_directories(ocapps_platform PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(ocapps_platform PUBLIC
    ocapps_tomlc17
    miniz
    ${OCAPPS_CURL_TARGET}
    mbedtls
    mbedx509
    mbedcrypto
)
if(OCAPPS_ENABLE_ISA_SCAN)
    target_link_libraries(ocapps_platform PUBLIC Zydis)
    target_compile_definitions(ocapps_platform PUBLIC OCAPPS_ENABLE_ISA_SCAN=1)
endif()
if(WIN32)
    target_link_libraries(ocapps_platform PUBLIC ws2_32 advapi32 crypt32 shell32)
endif()

add_library(ocapps_core STATIC
    src/core/version.cpp
    src/core/parser.cpp
    src/core/db.cpp
    src/core/net.cpp
    src/core/utils.cpp
    src/core/image.cpp
    src/core/repo.cpp
    src/core/search.cpp
    src/core/system.cpp
    src/core/oca.cpp
    src/core/oca_releases.cpp
    src/core/pe.cpp
    src/core/inspect.cpp
    src/core/installer.cpp
)
target_include_directories(ocapps_core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb")
target_link_libraries(ocapps_core PUBLIC ocapps_platform)
if(NOT MSVC)
    target_compile_options(ocapps_core PRIVATE -Wall -Wextra)
endif()

set(OCAPPS_SOURCES
    src/main.cpp
    src/cli/args.cpp
    src/cli/commands.cpp
    src/tui/views.cpp
    src/tui/watchdog.cpp
)
if(WIN32)
    set(OCAPPS_GUI_SOURCES
        src/gui/i18n.cpp
        src/gui/win32_util.cpp
        src/gui/settings.cpp
        src/gui/markdown.cpp
        src/gui/media.cpp
        src/gui/tray.cpp
        src/gui/app.cpp
        src/gui/tile_view.cpp
        src/gui/details_view.cpp
        src/gui/tab_catalog.cpp
        src/gui/tab_installed.cpp
        src/gui/tab_oca.cpp
        src/gui/tab_repos.cpp
        src/gui/tab_settings.cpp
        src/gui/install_dialog.cpp
        src/gui/oca_dialog.cpp
    )
    set_source_files_properties(${OCAPPS_GUI_SOURCES} PROPERTIES COMPILE_DEFINITIONS "UNICODE;_UNICODE")
    list(APPEND OCAPPS_SOURCES ${OCAPPS_GUI_SOURCES} resources/ocapps.rc)
    if(NOT MSVC)
        set_source_files_properties(resources/ocapps.rc PROPERTIES COMPILE_FLAGS "-c 65001")
    endif()
    add_executable(ocapps WIN32 ${OCAPPS_SOURCES})
    target_link_libraries(ocapps PRIVATE
        ocapps_core
        rebuildTUI::rebuildTUI
        comctl32
        gdi32
        user32
        ole32
    )
else()
    add_executable(ocapps ${OCAPPS_SOURCES})
    target_link_libraries(ocapps PRIVATE
        ocapps_core
        rebuildTUI::rebuildTUI
    )
endif()
if(NOT MSVC)
    target_compile_options(ocapps PRIVATE -Wall -Wextra)
endif()

add_custom_command(TARGET ocapps POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/config"
        "$<TARGET_FILE_DIR:ocapps>/config"
)

if(WIN32)
    set(OCAPPS_REPO_GUI_SOURCES
        src/gui/i18n.cpp
        src/gui/win32_util.cpp
        src/repo_gui/app.cpp
        src/repo_gui/tab_packages.cpp
        src/repo_gui/tab_inspector.cpp
        src/repo_gui/tab_repository.cpp
    )
    set_source_files_properties(${OCAPPS_REPO_GUI_SOURCES} PROPERTIES COMPILE_DEFINITIONS "UNICODE;_UNICODE")
    if(NOT MSVC)
        set_source_files_properties(resources/repo_gui.rc PROPERTIES COMPILE_FLAGS "-c 65001")
    endif()
    add_executable(ocapps-repo WIN32
        src/repo_cli/main.cpp
        src/core/icon_extract.cpp
        ${OCAPPS_REPO_GUI_SOURCES}
        resources/repo_gui.rc
    )
    target_link_libraries(ocapps-repo PRIVATE
        ocapps_core
        comctl32
        gdi32
        user32
        ole32
        comdlg32
    )
else()
    add_executable(ocapps-repo
        src/repo_cli/main.cpp
        src/core/icon_extract.cpp
    )
    target_link_libraries(ocapps-repo PRIVATE ocapps_core)
endif()
target_include_directories(ocapps-repo PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb")
if(OCAPPS_ENABLE_LIBARCHIVE)
    find_package(LibArchive REQUIRED)
    target_link_libraries(ocapps-repo PRIVATE LibArchive::LibArchive)
    target_compile_definitions(ocapps-repo PRIVATE OCAPPS_ENABLE_LIBARCHIVE=1)
endif()
if(NOT MSVC)
    target_compile_options(ocapps-repo PRIVATE -Wall -Wextra)
endif()
