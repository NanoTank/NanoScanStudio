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

add_executable(test-scanner-window test-scanner-window.cpp)
add_executable(external-app-test-peer external-app-test-peer.cpp)
target_link_libraries(external-app-test-peer PRIVATE PkgConfig::GIO)
set_target_properties(test-scanner-window PROPERTIES AUTOMOC ON)
target_link_libraries(test-scanner-window PRIVATE nanoscan_main_window Qt6::Test TIFF::TIFF)
target_compile_definitions(test-scanner-window PRIVATE
    PRODUCTION_WORKER="$<TARGET_FILE:nanoscanstudio-worker>"
    SANE_FIXTURE="$<TARGET_FILE:scanner-sane-fixture>"
    CAPTURE_FIXTURE="$<TARGET_FILE:scanner-capture-fixture>"
    HANDOFF_PEER="$<TARGET_FILE:external-app-test-peer>"
    GUI_TRANSLATION="${PROJECT_BINARY_DIR}/src/gui/nanoscanstudio_de.qm"
    VIRTUAL_SANE_CONFIG="${PROJECT_SOURCE_DIR}/probes/sane-ksanecore/virtual")
add_dependencies(test-scanner-window nanoscanstudio scanner-sane-fixture scanner-capture-fixture external-app-test-peer)
add_test(NAME gui.scanner-workflow COMMAND test-scanner-window)
set_tests_properties(gui.scanner-workflow PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    LABELS gui-2.2
    TIMEOUT 45
)

add_executable(test-image-view test-image-view.cpp)
set_target_properties(test-image-view PROPERTIES AUTOMOC ON)
target_link_libraries(test-image-view PRIVATE nanoscan_main_window Qt6::Test)
add_test(NAME gui.image-view COMMAND test-image-view)
set_tests_properties(gui.image-view PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    LABELS gui-3.1
    TIMEOUT 25
)

find_package(Qt6 6.4 REQUIRED COMPONENTS Gui)
add_executable(test-image-export test-image-export.cpp)
set_target_properties(test-image-export PROPERTIES AUTOMOC ON)
target_link_libraries(test-image-export PRIVATE nanoscan_image_export Qt6::Gui Qt6::Test PNG::PNG TIFF::TIFF JPEG::JPEG)
add_test(NAME gui.image-export COMMAND test-image-export)
set_tests_properties(gui.image-export PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    LABELS gui-4.1
    TIMEOUT 65
)
