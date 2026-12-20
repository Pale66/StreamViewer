cmake_minimum_required(VERSION 3.27)

project(StreamTile VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Widgets Network Sql Concurrent OpenGLWidgets)

qt_standard_project_setup()

set(STREAMTILE_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")

# ---------------------------------------------------------------------------
# libmpv
# ---------------------------------------------------------------------------
set(MPV_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libmpv" CACHE PATH "libmpv package root")
find_path(MPV_INCLUDE_DIR NAMES mpv/client.h HINTS "${MPV_ROOT}/include" REQUIRED)
find_library(MPV_LIBRARY NAMES libmpv mpv HINTS "${MPV_ROOT}" REQUIRED)

# ---------------------------------------------------------------------------
# WebView2 SDK (headers and loader; the runtime is installed on demand)
# ---------------------------------------------------------------------------
set(WEBVIEW2_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2" CACHE PATH "WebView2 package root")
set(WEBVIEW2_SDK_DIR "${WEBVIEW2_ROOT}/sdk")
if(NOT EXISTS "${WEBVIEW2_SDK_DIR}/build/native/include/WebView2.h"
   OR NOT EXISTS "${WEBVIEW2_SDK_DIR}/build/native/x64/WebView2Loader.dll.lib"
   OR NOT EXISTS "${WEBVIEW2_SDK_DIR}/build/native/x64/WebView2Loader.dll")
    message(FATAL_ERROR "Missing pinned WebView2 SDK in ${WEBVIEW2_ROOT}. Run tools/fetch-deps.ps1 first.")
endif()

# ---------------------------------------------------------------------------
# SQLite (amalgamation, compiled into the application)
# ---------------------------------------------------------------------------
set(SQLITE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite")
if(NOT EXISTS "${SQLITE_DIR}/sqlite3.c")
    message(FATAL_ERROR "Missing ${SQLITE_DIR}/sqlite3.c. Run tools/fetch-deps.ps1 first.")
endif()

# ---------------------------------------------------------------------------
# Target graph
#
#   streamtile_core   core/, database/, platforms/, services/
#                       Platform-agnostic logic. No Qt Widgets, no libmpv.
#   streamtile_mpv    players/mpv/
#                       The only place that includes mpv/client.h.
#   streamtile_ui     ui/
#                       Widgets, depends on the core and the mpv backend.
#   StreamTile        main.cpp and app/
#
# The unit tests link streamtile_core only. Keeping libmpv out of that target
# is deliberate: the backend needs Vulkan and OpenGL at load time, which a
# headless CI runner does not provide, and AGENTS.md asks for the real backend to
# be exercised by integration runs rather than unit tests.
# ---------------------------------------------------------------------------
file(GLOB_RECURSE STREAMTILE_CORE_SOURCES CONFIGURE_DEPENDS
    "${STREAMTILE_SRC_DIR}/core/*.cpp"
    "${STREAMTILE_SRC_DIR}/database/*.cpp"
    "${STREAMTILE_SRC_DIR}/platforms/*.cpp"
    "${STREAMTILE_SRC_DIR}/services/*.cpp"
)
file(GLOB_RECURSE STREAMTILE_CORE_HEADERS CONFIGURE_DEPENDS
    "${STREAMTILE_SRC_DIR}/core/*.h"
    "${STREAMTILE_SRC_DIR}/database/*.h"
    "${STREAMTILE_SRC_DIR}/platforms/*.h"
    "${STREAMTILE_SRC_DIR}/services/*.h"
)
# Configuration and logging are plain app-level services without UI dependencies.
# They belong to the core so the tests can cover them.
set(STREAMTILE_SUPPORT_SOURCES
    "${STREAMTILE_SRC_DIR}/app/build_info.cpp"
    "${STREAMTILE_SRC_DIR}/app/config.cpp"
    "${STREAMTILE_SRC_DIR}/app/log_reader.cpp"
    "${STREAMTILE_SRC_DIR}/app/logging.cpp"
)
set(STREAMTILE_SUPPORT_HEADERS
    "${STREAMTILE_SRC_DIR}/app/build_info.h"
    "${STREAMTILE_SRC_DIR}/app/config.h"
    "${STREAMTILE_SRC_DIR}/app/log_reader.h"
    "${STREAMTILE_SRC_DIR}/app/logging.h"
)
file(GLOB_RECURSE STREAMTILE_MPV_SOURCES CONFIGURE_DEPENDS "${STREAMTILE_SRC_DIR}/players/mpv/*.cpp")
file(GLOB_RECURSE STREAMTILE_MPV_HEADERS CONFIGURE_DEPENDS "${STREAMTILE_SRC_DIR}/players/mpv/*.h")
file(GLOB_RECURSE STREAMTILE_WEBVIEW_SOURCES CONFIGURE_DEPENDS "${STREAMTILE_SRC_DIR}/webview/*.cpp")
file(GLOB_RECURSE STREAMTILE_WEBVIEW_HEADERS CONFIGURE_DEPENDS "${STREAMTILE_SRC_DIR}/webview/*.h")
file(GLOB_RECURSE STREAMTILE_UI_SOURCES CONFIGURE_DEPENDS "${STREAMTILE_SRC_DIR}/ui/*.cpp")
file(GLOB_RECURSE STREAMTILE_UI_HEADERS CONFIGURE_DEPENDS "${STREAMTILE_SRC_DIR}/ui/*.h")

# ---------------------------------------------------------------------------
# Build metadata
#
# A generated header carries the Git commit and the build timestamp shown at the
# bottom of the settings page. It is produced at build time by a custom target
# so the timestamp reflects the build rather than the last configure run, and the
# script only rewrites the file when its content changes.
# ---------------------------------------------------------------------------
set(STREAMTILE_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(STREAMTILE_BUILD_INFO_HEADER "${STREAMTILE_GENERATED_DIR}/build_info_generated.h")

add_custom_target(streamtile_build_info
    COMMAND ${CMAKE_COMMAND}
        "-DOUTPUT_FILE=${STREAMTILE_BUILD_INFO_HEADER}"
        "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenerateBuildInfo.cmake"
    COMMENT "Generating build information"
    VERBATIM
)

# ---------------------------------------------------------------------------
# Core library, shared by the application and the tests
# ---------------------------------------------------------------------------
qt_add_library(streamtile_core STATIC
    ${STREAMTILE_CORE_SOURCES}
    ${STREAMTILE_CORE_HEADERS}
    ${STREAMTILE_SUPPORT_SOURCES}
    ${STREAMTILE_SUPPORT_HEADERS}
    "${SQLITE_DIR}/sqlite3.c"
)

add_dependencies(streamtile_core streamtile_build_info)

if(MSVC)
    set_source_files_properties("${SQLITE_DIR}/sqlite3.c" PROPERTIES COMPILE_OPTIONS "/W0")
endif()

target_include_directories(streamtile_core
    PUBLIC "${STREAMTILE_SRC_DIR}"
    PRIVATE "${SQLITE_DIR}" "${STREAMTILE_GENERATED_DIR}"
)

target_compile_definitions(streamtile_core
    PUBLIC QT_NO_CAST_FROM_ASCII
    PRIVATE SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION
)

target_link_libraries(streamtile_core
    PUBLIC Qt6::Core Qt6::Gui Qt6::Network Qt6::Sql Qt6::Concurrent
)

# ---------------------------------------------------------------------------
# Playback backend
# ---------------------------------------------------------------------------
qt_add_library(streamtile_mpv STATIC
    ${STREAMTILE_MPV_SOURCES}
    ${STREAMTILE_MPV_HEADERS}
)

# The public headers include <mpv/client.h>, so consumers need the include path.
target_include_directories(streamtile_mpv PUBLIC "${MPV_INCLUDE_DIR}")

target_link_libraries(streamtile_mpv
    PUBLIC streamtile_core Qt6::Widgets Qt6::OpenGLWidgets
    PRIVATE "${MPV_LIBRARY}"
)

# ---------------------------------------------------------------------------
# WebView2 host (chat tiles only; the runtime is installed on demand)
# ---------------------------------------------------------------------------
qt_add_library(streamtile_webview STATIC
    ${STREAMTILE_WEBVIEW_SOURCES}
    ${STREAMTILE_WEBVIEW_HEADERS}
)

target_include_directories(streamtile_webview
    PUBLIC "${STREAMTILE_SRC_DIR}"
    PRIVATE "${WEBVIEW2_SDK_DIR}/build/native/include"
)

target_link_libraries(streamtile_webview
    PUBLIC Qt6::Widgets Qt6::Gui Qt6::Core
    PRIVATE "${WEBVIEW2_SDK_DIR}/build/native/x64/WebView2Loader.dll.lib" ole32
)

# ---------------------------------------------------------------------------
# User interface
# ---------------------------------------------------------------------------
qt_add_library(streamtile_ui STATIC
    ${STREAMTILE_UI_SOURCES}
    ${STREAMTILE_UI_HEADERS}
)

target_link_libraries(streamtile_ui
    PUBLIC streamtile_core streamtile_mpv streamtile_webview Qt6::Widgets Qt6::OpenGLWidgets
)

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
qt_add_executable(StreamTile WIN32
    src/main.cpp
    "${STREAMTILE_SRC_DIR}/app/application.cpp"
    "${STREAMTILE_SRC_DIR}/app/application.h"
    resources/StreamTile.rc
    resources/resources.qrc
)
target_link_libraries(StreamTile PRIVATE streamtile_ui)

# Keep the runtime DLLs next to the build output so the development build is
# runnable. yt-dlp, FFmpeg and the WebView2 runtime are installed on demand
# into the application directory's Third party folder.
add_custom_command(TARGET StreamTile POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MPV_ROOT}/libmpv-2.dll" "$<TARGET_FILE_DIR:StreamTile>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${WEBVIEW2_SDK_DIR}/build/native/x64/WebView2Loader.dll" "$<TARGET_FILE_DIR:StreamTile>"
    VERBATIM
)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
option(STREAMTILE_BUILD_TESTS "Build the Qt Test targets" ON)
if(STREAMTILE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
