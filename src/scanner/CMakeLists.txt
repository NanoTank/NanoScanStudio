# SPDX-License-Identifier: GPL-3.0-or-later
add_library(nanoscan_control_protocol STATIC controlprotocol.cpp deviceprotocol.cpp captureprotocol.cpp)
target_include_directories(nanoscan_control_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nanoscan_control_protocol PUBLIC Qt6::Core)

add_library(nanoscan_scanner_controller STATIC scannercontroller.cpp scannercontroller.h)
add_library(nanoscan_active_job_store STATIC activejobstore.cpp)
target_link_libraries(nanoscan_active_job_store PUBLIC nanoscan_control_protocol)
set_target_properties(nanoscan_scanner_controller PROPERTIES AUTOMOC ON)
target_include_directories(nanoscan_scanner_controller PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nanoscan_scanner_controller PUBLIC nanoscan_active_job_store)

find_path(SANE_INCLUDE_DIR NAMES sane/sane.h REQUIRED)
find_library(SANE_LIBRARY NAMES sane REQUIRED)
add_executable(nanoscanstudio-worker scannerworker.cpp sanesession.cpp sanecapture.cpp)
set_target_properties(nanoscanstudio-worker PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_include_directories(nanoscanstudio-worker PRIVATE "${SANE_INCLUDE_DIR}")
target_link_libraries(nanoscanstudio-worker PRIVATE nanoscan_active_job_store "${SANE_LIBRARY}")
install(TARGETS nanoscanstudio-worker RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
