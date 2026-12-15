cmake_minimum_required(VERSION 3.19)
project(openkogama-launcher LANGUAGES CXX)

set(LAUNCHER_UI "auto" CACHE STRING "UI backend: auto, qt6, or gtk3")
set_property(CACHE LAUNCHER_UI PROPERTY STRINGS auto qt6 gtk3)

string(TOLOWER "${LAUNCHER_UI}" _launcher_ui_req)
if(NOT _launcher_ui_req MATCHES "^(auto|qt6|gtk3)$")
    message(FATAL_ERROR "Invalid LAUNCHER_UI='${LAUNCHER_UI}'. Expected one of: auto, qt6, gtk3")
endif()

if(NOT (UNIX AND NOT APPLE))
    if(_launcher_ui_req STREQUAL "gtk3")
        message(FATAL_ERROR "LAUNCHER_UI=gtk3 is supported on Linux only. Use LAUNCHER_UI=qt6 on Windows/macOS.")
    endif()
    set(_launcher_ui_selected "qt6")
elseif(_launcher_ui_req STREQUAL "qt6")
    set(_launcher_ui_selected "qt6")
elseif(_launcher_ui_req STREQUAL "gtk3")
    set(_launcher_ui_selected "gtk3")
else()
    # auto on Linux: use Qt6 if installed (preserves upstream default & KDE/Plasma builds),
    # otherwise fall back to native GTK3 (GNOME/XFCE/GTK desktops).
    find_package(Qt6 6.5 QUIET COMPONENTS Core CorePrivate Widgets Network Concurrent LinguistTools)
    if(Qt6_FOUND)
        set(_launcher_ui_selected "qt6")
    else()
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(_GTK3_PROBE QUIET gtk+-3.0)
        endif()
        if(_GTK3_PROBE_FOUND)
            set(_launcher_ui_selected "gtk3")
        else()
            message(FATAL_ERROR
                "Neither Qt6 (>= 6.5) nor GTK3 (gtk+-3.0) was found.\n"
                "Install Qt6 development packages (or pass -DCMAKE_PREFIX_PATH=<Qt6>) for Qt6,\n"
                "or install libgtk-3-dev libcurl4-openssl-dev libzip-dev zlib1g-dev for GTK3.")
        endif()
    endif()
endif()

message(STATUS "OpenKogama Launcher UI backend: ${_launcher_ui_selected}")

if(_launcher_ui_selected STREQUAL "gtk3")
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/gtk3.cmake)
else()
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/qt6.cmake)
endif()
