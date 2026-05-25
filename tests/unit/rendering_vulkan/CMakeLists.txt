add_executable(duct_test_vulkan_command_list
    test_vulkan_command_list.cpp
)

target_link_libraries(duct_test_vulkan_command_list PRIVATE
    duct_core
    duct_rhi_vulkan
)

duct_set_target_warnings(duct_test_vulkan_command_list)

add_test(NAME duct_test_vulkan_command_list COMMAND duct_test_vulkan_command_list)
set_tests_properties(duct_test_vulkan_command_list PROPERTIES LABELS "unit;vulkan")
