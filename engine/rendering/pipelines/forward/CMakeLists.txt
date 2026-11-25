add_library(duct_render_pipeline_forward STATIC
    cascaded_shadow_manager.cpp
    cascaded_shadow_manager.h
    forward_environment.cpp
    forward_environment.h
    forward_frame_target_manager.cpp
    forward_frame_target_manager.h
    forward_frame_uniforms.cpp
    forward_frame_uniforms.h
    forward_geometry_pass.cpp
    forward_geometry_pass.h
    forward_contact_shadow_pass.cpp
    forward_contact_shadow_pass.h
    forward_gtao_pass.cpp
    forward_gtao_pass.h
    forward_temporal_pass.cpp
    forward_temporal_pass.h
    forward_light_clusters.cpp
    forward_light_clusters.h
    local_shadow_atlas.cpp
    local_shadow_atlas.h
    forward_material_bindings.cpp
    forward_material_bindings.h
    forward_material_support.cpp
    forward_material_support.h
    forward_pipeline_frame_state.cpp
    forward_pipeline_diagnostics.h
    forward_pipeline_frame_state.h
    forward_render_pipeline.cpp
    forward_render_pipeline.h
    forward_render_pipeline_internal.h
    forward_runtime_controls.h
    forward_shader_layout.cpp
    forward_shader_layout.h
    reflection_probe_preview_pass.cpp
    reflection_probe_preview_pass.h
    irradiance_probe_preview_pass.cpp
    irradiance_probe_preview_pass.h
    hdri_sky_pass.cpp
    hdri_sky_pass.h
    physical_sky_pass.cpp
    physical_sky_pass.h
    camera_medium_pass.cpp
    camera_medium_pass.h
    volumetric_fog_pass.cpp
    volumetric_fog_pass.h
    analytic_height_fog.inl
    indexed_object_mask_pass.cpp
    indexed_object_mask_pass.h
)

target_include_directories(duct_render_pipeline_forward PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_render_pipeline_forward PUBLIC cxx_std_20)

target_link_libraries(duct_render_pipeline_forward PUBLIC
    duct_core
    duct_rhi
    duct_frame_graph
    duct_render_core
    duct_shader_system
    duct_scene_renderer
)

target_link_libraries(duct_render_pipeline_forward PRIVATE
    duct_gpu_runtime
    duct_render_transient_runtime
    duct_render_assets
    duct_render_residency
    duct_resource
    duct_postprocess
)

duct_set_target_warnings(duct_render_pipeline_forward)
duct_target_precompiled_headers(duct_render_pipeline_forward)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    cascaded_shadow_manager.cpp
    cascaded_shadow_manager.h
    forward_environment.cpp
    forward_environment.h
    forward_frame_target_manager.cpp
    forward_frame_target_manager.h
    forward_frame_uniforms.cpp
    forward_frame_uniforms.h
    forward_geometry_pass.cpp
    forward_geometry_pass.h
    forward_contact_shadow_pass.cpp
    forward_contact_shadow_pass.h
    forward_gtao_pass.cpp
    forward_gtao_pass.h
    forward_temporal_pass.cpp
    forward_temporal_pass.h
    forward_light_clusters.cpp
    forward_light_clusters.h
    local_shadow_atlas.cpp
    local_shadow_atlas.h
    forward_material_bindings.cpp
    forward_material_bindings.h
    forward_material_support.cpp
    forward_material_support.h
    forward_pipeline_frame_state.cpp
    forward_pipeline_diagnostics.h
    forward_pipeline_frame_state.h
    forward_render_pipeline.cpp
    forward_render_pipeline.h
    forward_render_pipeline_internal.h
    forward_runtime_controls.h
    forward_shader_layout.cpp
    forward_shader_layout.h
    reflection_probe_preview_pass.cpp
    reflection_probe_preview_pass.h
    irradiance_probe_preview_pass.cpp
    irradiance_probe_preview_pass.h
    hdri_sky_pass.cpp
    hdri_sky_pass.h
    physical_sky_pass.cpp
    physical_sky_pass.h
    camera_medium_pass.cpp
    camera_medium_pass.h
    volumetric_fog_pass.cpp
    volumetric_fog_pass.h
    analytic_height_fog.inl
    indexed_object_mask_pass.cpp
    indexed_object_mask_pass.h
)
