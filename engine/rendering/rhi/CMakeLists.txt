add_library(duct_rhi STATIC
    presentation_target_retirement_internal.h
    presentation_target_retirement_internal.cpp
    presentation_target_registry_internal.h
    presentation_target_registry_internal.cpp
    rhi.cpp
    rhi_adapter.h
    rhi_device.h
    rhi_device_lost.h
    rhi_config.h
    rhi_copy.h
    rhi_types.h
    rhi_depth_format.h
    rhi_gpu_diagnostics.h
    rhi_gpu_allocation_internal.h
    rhi_gpu_allocation_internal.cpp
    rhi_barrier_batch.h
    rhi_validation_diagnostics_internal.h
    rhi_validation_diagnostics_internal.cpp
    rhi_handles.h
    rhi_presentation.h
    rhi_bind_group.h
    rhi_resource_desc.h
    rhi_rendering.h
    rhi_command_list.h
    rhi_shader.h
    rhi_pipeline.h
    rhi_pipeline_cache.h
    rhi_pipeline_cache.cpp
)

target_include_directories(duct_rhi PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_rhi PUBLIC cxx_std_20)
target_link_libraries(duct_rhi PUBLIC duct_core)
target_link_libraries(duct_rhi PRIVATE duct_platform)

duct_set_target_warnings(duct_rhi)
duct_target_precompiled_headers(duct_rhi)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR}/.. FILES
    presentation_target_retirement_internal.h
    presentation_target_retirement_internal.cpp
    presentation_target_registry_internal.h
    presentation_target_registry_internal.cpp
    rhi.cpp
    rhi_adapter.h
    rhi_device.h
    rhi_device_lost.h
    rhi_config.h
    rhi_copy.h
    rhi_types.h
    rhi_depth_format.h
    rhi_gpu_diagnostics.h
    rhi_gpu_allocation_internal.h
    rhi_gpu_allocation_internal.cpp
    rhi_barrier_batch.h
    rhi_validation_diagnostics_internal.h
    rhi_validation_diagnostics_internal.cpp
    rhi_handles.h
    rhi_presentation.h
    rhi_bind_group.h
    rhi_resource_desc.h
    rhi_rendering.h
    rhi_command_list.h
    rhi_shader.h
    rhi_pipeline.h
    rhi_pipeline_cache.h
    rhi_pipeline_cache.cpp
)
