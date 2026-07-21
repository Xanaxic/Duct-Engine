add_library(duct_rhi_d3d12 STATIC
    d3d12_adapter.h
    d3d12_adapter.cpp
    d3d12_debug.h
    d3d12_debug.cpp
    d3d12_descriptor_storage.h
    d3d12_descriptor_storage.cpp
    d3d12_device.h
    d3d12_device.cpp
    d3d12_device_lost.h
    d3d12_device_lost.cpp
    d3d12_dxc_blob.h
    d3d12_dxc_blob.cpp
    d3d12_factory.h
    d3d12_factory.cpp
    d3d12_frame_executor.h
    d3d12_frame_executor.cpp
    d3d12_frame_fence.h
    d3d12_frame_fence.cpp
    d3d12_gpu_allocator.h
    d3d12_gpu_allocator.cpp
    d3d12_pipeline.h
    d3d12_pipeline.cpp
    d3d12_present_status.h
    d3d12_presentation_target.h
    d3d12_presentation_target.cpp
    d3d12_resource_registry.h
    d3d12_resource_registry.cpp
    d3d12_resource_state.h
    d3d12_resource_state.cpp
    d3d12_root_signature.h
    d3d12_root_signature.cpp
    d3d12_shader.h
    d3d12_shader.cpp
    d3d12_window.h
    d3d12_window.cpp
)

find_package(SDL3 CONFIG REQUIRED)
find_package(D3D12MemoryAllocator CONFIG REQUIRED)

target_include_directories(duct_rhi_d3d12 PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_rhi_d3d12 PUBLIC cxx_std_20)

target_link_libraries(duct_rhi_d3d12 PUBLIC
    duct_rhi
    duct_platform
)

target_link_libraries(duct_rhi_d3d12 PRIVATE
    SDL3::SDL3
    GPUOpen::D3D12MemoryAllocator
    d3d12.lib
    dwmapi.lib
    dxgi.lib
    dxguid.lib
)

duct_set_target_warnings(duct_rhi_d3d12)
duct_target_precompiled_headers(duct_rhi_d3d12)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    d3d12_adapter.h
    d3d12_adapter.cpp
    d3d12_debug.h
    d3d12_debug.cpp
    d3d12_descriptor_storage.h
    d3d12_descriptor_storage.cpp
    d3d12_device.h
    d3d12_device.cpp
    d3d12_device_lost.h
    d3d12_device_lost.cpp
    d3d12_dxc_blob.h
    d3d12_dxc_blob.cpp
    d3d12_factory.h
    d3d12_factory.cpp
    d3d12_frame_executor.h
    d3d12_frame_executor.cpp
    d3d12_frame_fence.h
    d3d12_frame_fence.cpp
    d3d12_gpu_allocator.h
    d3d12_gpu_allocator.cpp
    d3d12_pipeline.h
    d3d12_pipeline.cpp
    d3d12_present_status.h
    d3d12_presentation_target.h
    d3d12_presentation_target.cpp
    d3d12_resource_registry.h
    d3d12_resource_registry.cpp
    d3d12_resource_state.h
    d3d12_resource_state.cpp
    d3d12_root_signature.h
    d3d12_root_signature.cpp
    d3d12_shader.h
    d3d12_shader.cpp
    d3d12_window.h
    d3d12_window.cpp
)
