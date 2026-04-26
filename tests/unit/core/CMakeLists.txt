add_executable(duct_tests
    test_smoke.cpp
)

target_link_libraries(duct_tests PRIVATE
    duct_core
    duct_platform
    duct_rhi
)

duct_set_target_warnings(duct_tests)

add_test(NAME duct_tests_smoke COMMAND duct_tests)
set_tests_properties(duct_tests_smoke PROPERTIES LABELS unit)

add_executable(duct_test_result
    test_result.cpp
)

target_link_libraries(duct_test_result PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_result)

add_test(NAME duct_test_result COMMAND duct_test_result)
set_tests_properties(duct_test_result PROPERTIES LABELS unit)

add_executable(duct_test_assert
    test_assert.cpp
)

target_link_libraries(duct_test_assert PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_assert)

add_test(NAME duct_test_assert COMMAND duct_test_assert)
set_tests_properties(duct_test_assert PROPERTIES LABELS unit)

add_executable(duct_test_log
    test_log.cpp
)

target_link_libraries(duct_test_log PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_log)

add_test(NAME duct_test_log COMMAND duct_test_log)
set_tests_properties(duct_test_log PROPERTIES LABELS unit)

add_executable(duct_test_allocator
    test_allocator.cpp
)

target_link_libraries(duct_test_allocator PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_allocator)

add_test(NAME duct_test_allocator COMMAND duct_test_allocator)
set_tests_properties(duct_test_allocator PROPERTIES LABELS unit)

add_executable(duct_test_cvar
    test_cvar_simple.cpp
)

target_link_libraries(duct_test_cvar PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_cvar)

add_test(NAME duct_test_cvar COMMAND duct_test_cvar)
set_tests_properties(duct_test_cvar PROPERTIES LABELS unit)
