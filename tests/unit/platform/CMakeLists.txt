add_executable(duct_test_timer
    test_timer.cpp
)

target_link_libraries(duct_test_timer PRIVATE
    duct_platform
)

duct_set_target_warnings(duct_test_timer)

add_test(NAME duct_test_timer COMMAND duct_test_timer)
set_tests_properties(duct_test_timer PROPERTIES LABELS unit)

add_executable(duct_test_platform_types
    test_platform_types.cpp
)

target_link_libraries(duct_test_platform_types PRIVATE
    duct_platform
)

duct_set_target_warnings(duct_test_platform_types)

add_test(NAME duct_test_platform_types COMMAND duct_test_platform_types)
set_tests_properties(duct_test_platform_types PROPERTIES LABELS unit)

add_executable(duct_test_event_queue
    test_event_queue.cpp
)

target_link_libraries(duct_test_event_queue PRIVATE
    duct_platform
)

duct_set_target_warnings(duct_test_event_queue)

add_test(NAME duct_test_event_queue COMMAND duct_test_event_queue)
set_tests_properties(duct_test_event_queue PROPERTIES LABELS unit)

add_executable(duct_test_input_snapshot
    test_input_snapshot.cpp
)

target_link_libraries(duct_test_input_snapshot PRIVATE
    duct_platform
)

duct_set_target_warnings(duct_test_input_snapshot)

add_test(NAME duct_test_input_snapshot COMMAND duct_test_input_snapshot)
set_tests_properties(duct_test_input_snapshot PROPERTIES LABELS unit)
