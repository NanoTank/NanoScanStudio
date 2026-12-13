# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
project(NanoScanGeometryProbe LANGUAGES CXX)

find_path(SANE_INCLUDE_DIR NAMES sane/sane.h REQUIRED)
find_library(SANE_LIBRARY NAMES sane REQUIRED)

add_executable(probe-scanner-geometry geometry.cpp)
target_compile_features(probe-scanner-geometry PRIVATE cxx_std_20)
set_target_properties(probe-scanner-geometry PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(probe-scanner-geometry PRIVATE "${SANE_INCLUDE_DIR}")
target_link_libraries(probe-scanner-geometry PRIVATE "${SANE_LIBRARY}")
