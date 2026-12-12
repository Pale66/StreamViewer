cmake_minimum_required(VERSION 3.27)

project(StreamViewer VERSION 0.1.0 LANGUAGES C CXX)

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

# ---------------------------------------------------------------------------
# libmpv
# ---------------------------------------------------------------------------
set(MPV_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libmpv" CACHE PATH "libmpv package root")
find_path(MPV_INCLUDE_DIR NAMES mpv/client.h HINTS "${MPV_ROOT}/include" REQUIRED)
find_library(MPV_LIBRARY NAMES libmpv mpv HINTS "${MPV_ROOT}" REQUIRED)

# ---------------------------------------------------------------------------
# SQLite (amalgamation, compiled into the application)
# ---------------------------------------------------------------------------
set(SQLITE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite")
if(NOT EXISTS "${SQLITE_DIR}/sqlite3.c")
    message(FATAL_ERROR "Missing ${SQLITE_DIR}/sqlite3.c. Run tools/fetch-deps.ps1 first.")
endif()

# ---------------------------------------------------------------------------
# Core library shared by the application and the tests
# ---------------------------------------------------------------------------
file(GLOB_RECURSE STREAMVIEWER_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)
file(GLOB_RECURSE STREAMVIEWER_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)
list(REMOVE_ITEM STREAMVIEWER_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")

qt_add_library(streamviewer_core STATIC
    ${STREAMVIEWER_SOURCES}
    ${STREAMVIEWER_HEADERS}
    "${SQLITE_DIR}/sqlite3.c"
)

if(MSVC)
    set_source_files_properties("${SQLITE_DIR}/sqlite3.c" PROPERTIES COMPILE_OPTIONS "/W0")
endif()

target_include_directories(streamviewer_core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
    PRIVATE "${MPV_INCLUDE_DIR}" "${SQLITE_DIR}"
)

target_compile_definitions(streamviewer_core
    PUBLIC QT_NO_CAST_FROM_ASCII
    PRIVATE SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION
)

target_link_libraries(streamviewer_core
    PUBLIC
        Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Sql Qt6::Concurrent Qt6::OpenGLWidgets
        "${MPV_LIBRARY}"
)

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
qt_add_executable(StreamViewer WIN32 src/main.cpp)
target_link_libraries(StreamViewer PRIVATE streamviewer_core)

# Keep the runtime assets next to the build output so the development build is runnable.
add_custom_command(TARGET StreamViewer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MPV_ROOT}/libmpv-2.dll" "$<TARGET_FILE_DIR:StreamViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/bin/yt-dlp.exe" "$<TARGET_FILE_DIR:StreamViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg/bin/ffmpeg.exe" "$<TARGET_FILE_DIR:StreamViewer>"
    VERBATIM
)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
option(STREAMVIEWER_BUILD_TESTS "Build the Qt Test targets" ON)
if(STREAMVIEWER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
