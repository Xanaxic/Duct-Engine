add_executable(duct_test_rhi_types
    test_rhi_types.cpp
)

target_link_libraries(duct_test_rhi_types PRIVATE
    duct_core
    duct_rhi
)

duct_set_target_warnings(duct_test_rhi_types)

add_test(NAME duct_test_rhi_types COMMAND duct_test_rhi_types)
set_tests_properties(duct_test_rhi_types PROPERTIES LABELS unit)
