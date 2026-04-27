add_executable(duct_test_vulkan_clear
    test_vulkan_clear.cpp
)

target_link_libraries(duct_test_vulkan_clear PRIVATE
    duct_core
    duct_platform
    duct_rhi
)

duct_set_target_warnings(duct_test_vulkan_clear)

add_test(NAME duct_test_vulkan_clear COMMAND duct_test_vulkan_clear)
set_tests_properties(duct_test_vulkan_clear PROPERTIES
    LABELS "integration;vulkan;gpu"
    DISABLED TRUE
)
