duct_add_gtest(duct_test_vulkan_command_list
    SOURCES test_vulkan_command_list.cpp
    LIBS
        duct_core
        duct_rhi_vulkan
    LABELS "unit;vulkan"
)

duct_add_gtest(duct_test_vulkan_copy_service
    SOURCES test_vulkan_copy_service.cpp
    LIBS
        duct_core
        duct_rhi_vulkan
    LABELS "unit;vulkan"
)

duct_add_gtest(duct_test_vulkan_physical_device
    SOURCES test_vulkan_physical_device.cpp
    LIBS
        duct_core
        duct_rhi_vulkan
    LABELS "unit;vulkan"
)

duct_add_gtest(duct_test_vulkan_validation
    SOURCES test_vulkan_validation.cpp
    LIBS
        duct_core
        duct_rhi_vulkan
    LABELS "unit;vulkan"
)

duct_add_gtest(duct_test_vulkan_swapchain_status
    SOURCES test_vulkan_swapchain_status.cpp
    LIBS
        duct_core
        duct_rhi_vulkan
    LABELS "unit;vulkan"
)

duct_add_gtest(duct_test_rhi_blend
    SOURCES test_rhi_blend.cpp
    LIBS
        duct_core
        duct_rhi_vulkan
    LABELS "unit;vulkan"
)

duct_add_gtest(duct_test_vulkan_descriptor_pool_manager
    SOURCES test_vulkan_descriptor_pool_manager.cpp
    LIBS
        duct_core
        duct_rhi_vulkan
    LABELS "unit;vulkan"
)

duct_add_gtest(duct_test_vulkan_gpu_allocator
    SOURCES test_vulkan_gpu_allocator.cpp
    LIBS
        duct_core
        duct_rhi_vulkan
    LABELS "unit;vulkan"
)

duct_add_gtest(duct_test_vk_common_format
    SOURCES test_vk_common_format.cpp
    LIBS
        duct_core
        duct_rhi_vulkan
    LABELS "unit;vulkan"
)
