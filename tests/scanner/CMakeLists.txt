# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(scanner-test-peer scanner-test-peer.cpp)
target_link_libraries(scanner-test-peer PRIVATE nanoscan_active_job_store)

add_executable(test-control-protocol test-control-protocol.cpp)
set_target_properties(test-control-protocol PROPERTIES AUTOMOC ON)
target_link_libraries(test-control-protocol PRIVATE nanoscan_control_protocol Qt6::Test)
add_test(NAME scanner.control-protocol COMMAND test-control-protocol)

add_executable(test-scanner-controller test-scanner-controller.cpp)
set_target_properties(test-scanner-controller PROPERTIES AUTOMOC ON)
target_link_libraries(test-scanner-controller PRIVATE nanoscan_scanner_controller Qt6::Test)
target_compile_definitions(test-scanner-controller PRIVATE
    PRODUCTION_WORKER="$<TARGET_FILE:nanoscanstudio-worker>"
    TEST_PEER="$<TARGET_FILE:scanner-test-peer>")
add_dependencies(test-scanner-controller nanoscanstudio-worker scanner-test-peer)
add_test(NAME scanner.controller-worker COMMAND test-scanner-controller)
set_tests_properties(scanner.control-protocol scanner.controller-worker PROPERTIES
    LABELS scanner-engine-1.1 TIMEOUT 25)

add_library(scanner-sane-fixture MODULE sane-fixture.cpp)
target_include_directories(scanner-sane-fixture PRIVATE "${SANE_INCLUDE_DIR}")
target_link_libraries(scanner-sane-fixture PRIVATE "${CMAKE_DL_LIBS}")

add_executable(test-sane-session test-sane-session.cpp)
set_target_properties(test-sane-session PROPERTIES AUTOMOC ON)
target_link_libraries(test-sane-session PRIVATE nanoscan_scanner_controller Qt6::Test)
target_compile_definitions(test-sane-session PRIVATE
    PRODUCTION_WORKER="$<TARGET_FILE:nanoscanstudio-worker>"
    SANE_FIXTURE="$<TARGET_FILE:scanner-sane-fixture>"
    VIRTUAL_SANE_CONFIG="${PROJECT_SOURCE_DIR}/probes/sane-ksanecore/virtual")
add_dependencies(test-sane-session nanoscanstudio-worker scanner-sane-fixture)
add_test(NAME scanner.sane-session COMMAND test-sane-session)
set_tests_properties(scanner.sane-session PROPERTIES LABELS scanner-engine-1.2 TIMEOUT 40)

add_library(scanner-capture-fixture MODULE capture-fixture.cpp)
target_include_directories(scanner-capture-fixture PRIVATE "${SANE_INCLUDE_DIR}")
target_link_libraries(scanner-capture-fixture PRIVATE "${CMAKE_DL_LIBS}")

add_executable(test-scanner-capture test-scanner-capture.cpp)
set_target_properties(test-scanner-capture PROPERTIES AUTOMOC ON)
target_link_libraries(test-scanner-capture PRIVATE nanoscan_scanner_controller Qt6::Test)
target_compile_definitions(test-scanner-capture PRIVATE
    PRODUCTION_WORKER="$<TARGET_FILE:nanoscanstudio-worker>"
    TEST_PEER="$<TARGET_FILE:scanner-test-peer>"
    CAPTURE_FIXTURE="$<TARGET_FILE:scanner-capture-fixture>"
    VIRTUAL_SANE_CONFIG="${PROJECT_SOURCE_DIR}/probes/sane-ksanecore/virtual")
add_dependencies(test-scanner-capture nanoscanstudio-worker scanner-capture-fixture scanner-test-peer)
add_test(NAME scanner.capture COMMAND test-scanner-capture)
set_tests_properties(scanner.capture PROPERTIES LABELS "scanner-engine-1.3;scanner-engine-1.4" TIMEOUT 60)
