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
