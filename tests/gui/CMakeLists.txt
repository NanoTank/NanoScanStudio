# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(test-main-window test-main-window.cpp)
set_target_properties(test-main-window PROPERTIES AUTOMOC ON)
target_link_libraries(test-main-window PRIVATE nanoscan_main_window Qt6::Test)

add_test(NAME gui.main-window COMMAND test-main-window)
set_tests_properties(gui.main-window PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    LABELS gui-2.1
    TIMEOUT 20
)
