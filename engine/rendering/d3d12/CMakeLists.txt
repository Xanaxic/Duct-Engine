add_library(duct_rhi_d3d12 STATIC
    d3d12_agility_exports.cpp
    d3d12_adapter.h
    d3d12_adapter.cpp
    d3d12_debug.h
    d3d12_debug.cpp
    d3d12_descriptor_storage.h
    d3d12_descriptor_storage.cpp
    d3d12_device.h
    d3d12_device_internal.h
    d3d12_device_util.h
    d3d12_device_resource_util_internal.h
    d3d12_device.cpp
    d3d12_timestamp.cpp
    d3d12_command_list.cpp
    d3d12_device_binding.cpp
    d3d12_device_memory.cpp
    d3d12_device_presentation.cpp
    d3d12_device_lost.h
    d3d12_device_lost.cpp
    d3d12_dxc_blob.h
    d3d12_dxc_blob.cpp
    d3d12_factory.h
    d3d12_factory.cpp
    d3d12_frame_executor.h
    d3d12_frame_executor.cpp
    d3d12_format.h
    d3d12_frame_fence.h
    d3d12_frame_fence.cpp
    d3d12_gpu_allocator.h
    d3d12_gpu_allocator.cpp
    d3d12_pipeline.h
    d3d12_pipeline.cpp
    d3d12_present_status.h
    d3d12_presentation_owner_internal.h
    d3d12_presentation_owner.cpp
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
    d3d12_validation_diagnostics.h
    d3d12_validation_diagnostics.cpp
    d3d12_window.h
    d3d12_window.cpp
)

find_package(SDL3 CONFIG REQUIRED)
find_package(D3D12MemoryAllocator CONFIG REQUIRED)
find_package(directx-headers CONFIG REQUIRED)
find_package(directx12-agility CONFIG REQUIRED)
set_property(TARGET Microsoft::DirectX12-Core PROPERTY IMPORTED_GLOBAL TRUE)
set_property(TARGET Microsoft::DirectX12-Layers PROPERTY IMPORTED_GLOBAL TRUE)

target_include_directories(duct_rhi_d3d12 PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_rhi_d3d12 PUBLIC cxx_std_20)

if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
    # D3D12SDKVersion/D3D12SDKPath live in this static library. Force the linker to retain their
    # object file so every final D3D12 executable exposes the Agility SDK loader contract.
    target_link_options(duct_rhi_d3d12 INTERFACE
        "/INCLUDE:D3D12SDKVersion"
        "/INCLUDE:D3D12SDKPath"
    )
endif()

target_link_libraries(duct_rhi_d3d12 PUBLIC
    duct_rhi
    duct_platform
    Microsoft::DirectX-Headers
)

target_link_libraries(duct_rhi_d3d12 PRIVATE
    SDL3::SDL3
    GPUOpen::D3D12MemoryAllocator
    Microsoft::DirectX-Guids
    d3d12.lib
    dwmapi.lib
    dcomp.lib
    dxgi.lib
    dxguid.lib
)

duct_set_target_warnings(duct_rhi_d3d12)
duct_target_precompiled_headers(duct_rhi_d3d12)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    d3d12_agility_exports.cpp
    d3d12_adapter.h
    d3d12_adapter.cpp
    d3d12_debug.h
    d3d12_debug.cpp
    d3d12_descriptor_storage.h
    d3d12_descriptor_storage.cpp
    d3d12_device.h
    d3d12_device_internal.h
    d3d12_device_util.h
    d3d12_device_resource_util_internal.h
    d3d12_device.cpp
    d3d12_timestamp.cpp
    d3d12_command_list.cpp
    d3d12_device_binding.cpp
    d3d12_device_memory.cpp
    d3d12_device_presentation.cpp
    d3d12_device_lost.h
    d3d12_device_lost.cpp
    d3d12_dxc_blob.h
    d3d12_dxc_blob.cpp
    d3d12_factory.h
    d3d12_factory.cpp
    d3d12_frame_executor.h
    d3d12_frame_executor.cpp
    d3d12_format.h
    d3d12_frame_fence.h
    d3d12_frame_fence.cpp
    d3d12_gpu_allocator.h
    d3d12_gpu_allocator.cpp
    d3d12_pipeline.h
    d3d12_pipeline.cpp
    d3d12_present_status.h
    d3d12_presentation_owner_internal.h
    d3d12_presentation_owner.cpp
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
    d3d12_validation_diagnostics.h
    d3d12_validation_diagnostics.cpp
    d3d12_window.h
    d3d12_window.cpp
)
