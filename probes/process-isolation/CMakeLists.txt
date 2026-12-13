# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
project(NanoScanProcessProbe LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 REQUIRED COMPONENTS Core Network)
add_executable(probe-controller controller.cpp)
add_executable(probe-worker worker.cpp)
foreach(target probe-controller probe-worker)
    target_link_libraries(${target} PRIVATE Qt6::Core Qt6::Network)
endforeach()
