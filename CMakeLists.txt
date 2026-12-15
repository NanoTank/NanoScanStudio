# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
project(NanoScanStudio VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core)
find_package(PNG REQUIRED)
find_package(TIFF 4.5 REQUIRED)
find_package(JPEG REQUIRED)
find_package(ZLIB REQUIRED)
include(GNUInstallDirs)

add_subdirectory(src/scanner)
add_subdirectory(src/export)
add_subdirectory(src/multiscan)
add_subdirectory(src/gui)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Test)
    add_subdirectory(tests/scanner)
    add_subdirectory(tests/gui)
    add_subdirectory(tests/multiscan)
endif()
