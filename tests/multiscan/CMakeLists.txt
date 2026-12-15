# SPDX-License-Identifier: GPL-3.0-or-later
find_package(Qt6 6.4 REQUIRED COMPONENTS Gui)
add_executable(test-multiscan test-multiscan.cpp)
set_target_properties(test-multiscan PROPERTIES AUTOMOC ON)
target_link_libraries(test-multiscan PRIVATE nanoscan_multiscan Qt6::Gui Qt6::Test)
add_test(NAME multiscan.registration COMMAND test-multiscan)
set_tests_properties(multiscan.registration PROPERTIES
    ENVIRONMENT "XDG_CACHE_HOME=${CMAKE_CURRENT_BINARY_DIR}/cache"
    LABELS multiscan-5.1
    TIMEOUT 45
)
