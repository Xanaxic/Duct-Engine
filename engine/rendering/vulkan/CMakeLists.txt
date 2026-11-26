add_library(duct_rhi_vulkan STATIC
    vk_common.h
    vk_buffer.h
    vk_buffer.cpp
    vk_command_list.h
    vk_command_list.cpp
    vk_copy_service.h
    vk_copy_service.cpp
    vk_device.h
    vk_device_internal.h
    vk_device.cpp
    vk_acceleration_structure.cpp
    vk_timestamp.cpp
    vk_device_presentation.cpp
    vk_debug_internal.h
    vk_debug.cpp
    vk_descriptor.h
    vk_descriptor.cpp
    vk_descriptor_binder.h
    vk_descriptor_binder.cpp
    vk_descriptor_pool_manager.h
    vk_descriptor_pool_manager.cpp
    vk_factory.h
    vk_factory.cpp
    vk_frame.h
    vk_frame.cpp
    vk_frame_executor.h
    vk_frame_executor.cpp
    vk_gpu_allocator.h
    vk_gpu_allocator.cpp
    vk_instance.h
    vk_instance.cpp
    vk_pipeline.h
    vk_pipeline.cpp
    vk_pipeline_manager.h
    vk_pipeline_manager.cpp
    vk_physical_device.h
    vk_physical_device.cpp
    vk_presentation_owner_internal.h
    vk_presentation_owner.cpp
    vk_resource_manager.h
    vk_resource_manager.cpp
    vk_resource_state.h
    vk_resource_state.cpp
    vk_shader.h
    vk_shader.cpp
    vk_swapchain_policy.h
    vk_swapchain.h
    vk_swapchain.cpp
    vk_swapchain_status.h
    vk_sync.h
    vk_texture.h
    vk_texture.cpp
    vk_sampler.h
    vk_sampler.cpp
)

find_package(Vulkan REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)

target_include_directories(duct_rhi_vulkan PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_rhi_vulkan PUBLIC cxx_std_20)

target_link_libraries(duct_rhi_vulkan PUBLIC
    duct_rhi
    duct_platform
    Vulkan::Vulkan
    GPUOpen::VulkanMemoryAllocator
)

duct_set_target_warnings(duct_rhi_vulkan)
duct_target_precompiled_headers(duct_rhi_vulkan)

duct_sources_depend_on_headers(
    SOURCES
        vk_device.cpp
        vk_device_presentation.cpp
        vk_presentation_owner.cpp
    HEADERS ${DUCT_PLATFORM_ABI_HEADERS}
)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    vk_common.h
    vk_buffer.h
    vk_buffer.cpp
    vk_command_list.h
    vk_command_list.cpp
    vk_copy_service.h
    vk_copy_service.cpp
    vk_device.h
    vk_device_internal.h
    vk_device.cpp
    vk_timestamp.cpp
    vk_device_presentation.cpp
    vk_debug_internal.h
    vk_debug.cpp
    vk_descriptor.h
    vk_descriptor.cpp
    vk_descriptor_binder.h
    vk_descriptor_binder.cpp
    vk_descriptor_pool_manager.h
    vk_descriptor_pool_manager.cpp
    vk_factory.h
    vk_factory.cpp
    vk_frame.h
    vk_frame.cpp
    vk_frame_executor.h
    vk_frame_executor.cpp
    vk_gpu_allocator.h
    vk_gpu_allocator.cpp
    vk_instance.h
    vk_instance.cpp
    vk_pipeline.h
    vk_pipeline.cpp
    vk_pipeline_manager.h
    vk_pipeline_manager.cpp
    vk_physical_device.h
    vk_physical_device.cpp
    vk_presentation_owner_internal.h
    vk_presentation_owner.cpp
    vk_resource_manager.h
    vk_resource_manager.cpp
    vk_resource_state.h
    vk_resource_state.cpp
    vk_shader.h
    vk_shader.cpp
    vk_swapchain_policy.h
    vk_swapchain.h
    vk_swapchain.cpp
    vk_swapchain_status.h
    vk_sync.h
    vk_texture.h
    vk_texture.cpp
    vk_sampler.h
    vk_sampler.cpp
)
