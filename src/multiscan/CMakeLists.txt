# SPDX-License-Identifier: GPL-3.0-or-later
add_library(nanoscan_multiscan STATIC multiscan.cpp multiscan.h registration.cpp registration.h samplewindow.h)
target_include_directories(nanoscan_multiscan PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nanoscan_multiscan PUBLIC nanoscan_active_job_store)

add_executable(nanoscan-multiscan acceptance.cpp)
target_link_libraries(nanoscan-multiscan PRIVATE nanoscan_multiscan nanoscan_image_export PNG::PNG)
set_target_properties(nanoscan-multiscan PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
