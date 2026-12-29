cmake_minimum_required(VERSION 3.16)
project(SnipRecorder VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK4 REQUIRED IMPORTED_TARGET gtk4)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-1.0)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0 gio-unix-2.0)
pkg_check_modules(X11_DEPS IMPORTED_TARGET gtk4-x11 x11)

add_executable(snip-recorder
    src/main.cpp
    src/ui.cpp
    src/monitors.cpp
    src/audio_mixer.cpp
    src/region_overlay.cpp
    src/recording_frame.cpp
    src/recorder.cpp
    src/timeline.cpp
    src/window.cpp
)

target_include_directories(snip-recorder PRIVATE src)

target_compile_definitions(snip-recorder PRIVATE
    SNIP_APP_ID="io.github.sniprecorder.SnipRecorder"
    SNIP_REPO_URL="https://github.com/InterCentury/Snip-Recorder"
    SNIP_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(snip-recorder PRIVATE
    PkgConfig::GTK4
    PkgConfig::GST
    PkgConfig::GIO
    pthread
)

if(X11_DEPS_FOUND)
    target_compile_definitions(snip-recorder PRIVATE SNIP_HAS_X11=1)
    target_link_libraries(snip-recorder PRIVATE PkgConfig::X11_DEPS)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(snip-recorder PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

install(TARGETS snip-recorder DESTINATION bin)
install(FILES assets/logo.png DESTINATION share/icons/hicolor/256x256/apps RENAME io.github.sniprecorder.SnipRecorder.png)
