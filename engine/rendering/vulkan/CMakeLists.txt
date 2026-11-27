set(DUCT_RHI_VULKAN_SOURCES
    vk_buffer.h
    vk_command_list.h
    vk_common.h
    vk_copy_service.h
    vk_debug_internal.h
    vk_descriptor_binder.h
    vk_descriptor_pool_manager.h
    vk_device.h
    vk_device_internal.h
    vk_factory.h
    vk_frame.h
    vk_gpu_allocator.h
    vk_physical_device.h
    vk_resource_state.h
    vk_swapchain_policy.h
    vk_swapchain_status.h
    vk_texture.h
    device/vk_debug.cpp
    device/vk_device.cpp
    device/vk_factory.cpp
    device/vk_instance.cpp
    device/vk_instance.h
    device/vk_physical_device.cpp
    execution/vk_command_list.cpp
    execution/vk_copy_service.cpp
    execution/vk_frame.cpp
    execution/vk_frame_executor.cpp
    execution/vk_frame_executor.h
    execution/vk_sync.h
    execution/vk_timestamp.cpp
    pipeline/vk_descriptor.cpp
    pipeline/vk_descriptor.h
    pipeline/vk_descriptor_binder.cpp
    pipeline/vk_descriptor_pool_manager.cpp
    pipeline/vk_pipeline.cpp
    pipeline/vk_pipeline.h
    pipeline/vk_pipeline_manager.cpp
    pipeline/vk_pipeline_manager.h
    pipeline/vk_shader.cpp
    pipeline/vk_shader.h
    presentation/vk_device_presentation.cpp
    presentation/vk_presentation_owner.cpp
    presentation/vk_presentation_owner_internal.h
    presentation/vk_swapchain.cpp
    presentation/vk_swapchain.h
    resources/vk_acceleration_structure.cpp
    resources/vk_buffer.cpp
    resources/vk_gpu_allocator.cpp
    resources/vk_resource_manager.cpp
    resources/vk_resource_manager.h
    resources/vk_resource_state.cpp
    resources/vk_sampler.cpp
    resources/vk_sampler.h
    resources/vk_texture.cpp
)

add_library(duct_rhi_vulkan STATIC ${DUCT_RHI_VULKAN_SOURCES})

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
        device/vk_device.cpp
        presentation/vk_device_presentation.cpp
        presentation/vk_presentation_owner.cpp
    HEADERS ${DUCT_PLATFORM_ABI_HEADERS}
)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${DUCT_RHI_VULKAN_SOURCES})
