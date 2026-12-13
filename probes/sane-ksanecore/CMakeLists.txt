# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
project(NanoScanScannerProbes LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PROBE_SANE "Build the direct SANE probe" ON)
option(PROBE_KSANECORE "Build the KSaneCore probe" ON)

if(PROBE_SANE)
    find_path(SANE_INCLUDE_DIR NAMES sane/sane.h REQUIRED)
    find_library(SANE_LIBRARY NAMES sane REQUIRED)
    add_executable(probe-sane sane.cpp)
    target_include_directories(probe-sane PRIVATE "${SANE_INCLUDE_DIR}")
    target_link_libraries(probe-sane PRIVATE "${SANE_LIBRARY}")
endif()

if(PROBE_KSANECORE)
    find_package(Qt6 REQUIRED COMPONENTS Core Gui)
    add_executable(probe-ksanecore ksanecore.cpp)
    if(KSANECORE_INCLUDE_DIR AND KSANECORE_LIBRARY)
        # Permit extracted development headers with an installed runtime.
        target_include_directories(probe-ksanecore PRIVATE "${KSANECORE_INCLUDE_DIR}")
        target_link_libraries(probe-ksanecore PRIVATE "${KSANECORE_LIBRARY}")
    else()
        find_package(KSaneCore6 REQUIRED)
        target_link_libraries(probe-ksanecore PRIVATE KSane6::Core)
    endif()
    target_link_libraries(probe-ksanecore PRIVATE Qt6::Core Qt6::Gui)
endif()
