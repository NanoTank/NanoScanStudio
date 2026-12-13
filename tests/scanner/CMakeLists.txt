# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(scanner-test-peer scanner-test-peer.cpp)
target_link_libraries(scanner-test-peer PRIVATE nanoscan_control_protocol)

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
