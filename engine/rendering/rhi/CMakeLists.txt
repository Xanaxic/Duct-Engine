add_library(duct_rhi STATIC
    rhi.cpp
    rhi_device.h
    rhi_config.h
    rhi_types.h
    rhi_handles.h
    rhi_descriptor.h
    rhi_resource_desc.h
    rhi_rendering.h
    rhi_command_list.h
    rhi_swapchain.h
    rhi_shader.h
    rhi_pipeline.h
    ../vulkan/vk_common.h
    ../vulkan/vk_buffer.h
    ../vulkan/vk_buffer.cpp
    ../vulkan/vk_command_list.h
    ../vulkan/vk_command_list.cpp
    ../vulkan/vk_device.h
    ../vulkan/vk_device.cpp
    ../vulkan/vk_debug.h
    ../vulkan/vk_debug.cpp
    ../vulkan/vk_descriptor.h
    ../vulkan/vk_descriptor.cpp
    ../vulkan/vk_frame.h
    ../vulkan/vk_frame.cpp
    ../vulkan/vk_instance.h
    ../vulkan/vk_instance.cpp
    ../vulkan/vk_pipeline.h
    ../vulkan/vk_pipeline.cpp
    ../vulkan/vk_physical_device.h
    ../vulkan/vk_physical_device.cpp
    ../vulkan/vk_shader.h
    ../vulkan/vk_shader.cpp
    ../vulkan/vk_swapchain.h
    ../vulkan/vk_swapchain.cpp
    ../vulkan/vk_texture.h
    ../vulkan/vk_texture.cpp
    ../vulkan/vk_sampler.h
    ../vulkan/vk_sampler.cpp
)

find_package(Vulkan REQUIRED)

target_include_directories(duct_rhi PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_rhi PUBLIC cxx_std_20)
target_link_libraries(duct_rhi PUBLIC duct_core Vulkan::Vulkan duct_platform)

duct_set_target_warnings(duct_rhi)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR}/.. FILES
    rhi.cpp
    rhi_device.h
    rhi_config.h
    rhi_types.h
    rhi_handles.h
    rhi_descriptor.h
    rhi_resource_desc.h
    rhi_rendering.h
    rhi_command_list.h
    rhi_swapchain.h
    rhi_shader.h
    rhi_pipeline.h
    ../vulkan/vk_common.h
    ../vulkan/vk_buffer.h
    ../vulkan/vk_buffer.cpp
    ../vulkan/vk_command_list.h
    ../vulkan/vk_command_list.cpp
    ../vulkan/vk_device.h
    ../vulkan/vk_device.cpp
    ../vulkan/vk_debug.h
    ../vulkan/vk_debug.cpp
    ../vulkan/vk_descriptor.h
    ../vulkan/vk_descriptor.cpp
    ../vulkan/vk_frame.h
    ../vulkan/vk_frame.cpp
    ../vulkan/vk_instance.h
    ../vulkan/vk_instance.cpp
    ../vulkan/vk_pipeline.h
    ../vulkan/vk_pipeline.cpp
    ../vulkan/vk_physical_device.h
    ../vulkan/vk_physical_device.cpp
    ../vulkan/vk_shader.h
    ../vulkan/vk_shader.cpp
    ../vulkan/vk_swapchain.h
    ../vulkan/vk_swapchain.cpp
    ../vulkan/vk_texture.h
    ../vulkan/vk_texture.cpp
    ../vulkan/vk_sampler.h
    ../vulkan/vk_sampler.cpp
)
