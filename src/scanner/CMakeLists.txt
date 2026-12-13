# SPDX-License-Identifier: GPL-3.0-or-later
add_library(nanoscan_control_protocol STATIC controlprotocol.cpp)
target_include_directories(nanoscan_control_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nanoscan_control_protocol PUBLIC Qt6::Core)

add_library(nanoscan_scanner_controller STATIC scannercontroller.cpp scannercontroller.h)
set_target_properties(nanoscan_scanner_controller PROPERTIES AUTOMOC ON)
target_include_directories(nanoscan_scanner_controller PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nanoscan_scanner_controller PUBLIC nanoscan_control_protocol)

add_executable(nanoscanstudio-worker scannerworker.cpp)
target_link_libraries(nanoscanstudio-worker PRIVATE nanoscan_control_protocol)
