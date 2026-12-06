set(DUCT_FORWARD_PIPELINE_SOURCES
    analytic_height_fog.inl
    cascaded_shadow_manager.h
    forward_environment.h
    forward_frame_target_manager.h
    forward_frame_uniforms.h
    forward_geometry_pass.h
    forward_gtao_pass.h
    forward_light_clusters.h
    forward_material_bindings.h
    forward_material_support.h
    forward_pipeline_diagnostics.h
    forward_pipeline_frame_state.h
    forward_render_pipeline.h
    forward_render_pipeline_internal.h
    forward_runtime_controls.h
    forward_shader_layout.h
    forward_temporal_pass.h
    indexed_object_mask_pass.h
    light_shaft_pass.h
    local_shadow_atlas.h
    reflection_probe_preview_pass.h
    scene_view_normal.h
    volumetric_fog_pass.h
    environment/camera_medium_pass.cpp
    environment/camera_medium_pass.h
    environment/forward_environment.cpp
    environment/hdri_sky_pass.cpp
    environment/hdri_sky_pass.h
    environment/light_shaft_pass.cpp
    environment/physical_sky_pass.cpp
    environment/ocean_pass.h
    environment/ocean_medium_pass.cpp
    environment/ocean_medium_pass.h
    environment/ocean_boundary_pass.cpp
    environment/ocean_view_boundary.cpp
    environment/ocean_view_boundary.h
    environment/ocean_pass.cpp
    environment/ocean_ssr_pass.h
    environment/ocean_ssr_pass.cpp
    lighting/forward_hiz_pass.h
    lighting/forward_hiz_pass.cpp
    environment/ocean_quadtree.h
    environment/ocean_quadtree.cpp
    environment/physical_sky_pass.h
    environment/volumetric_fog_pass.cpp
    frame/forward_frame_physicalization.cpp
    frame/forward_frame_target_manager.cpp
    frame/forward_frame_uniforms.cpp
    frame/forward_pipeline_frame_state.cpp
    frame/forward_render_pipeline.cpp
    frame/forward_view_graph.cpp
    frame/forward_view_preparation.cpp
    geometry/forward_geometry_pass.cpp
    geometry/forward_lightmap_binding.cpp
    geometry/forward_lightmap_binding.h
    geometry/forward_material_bindings.cpp
    geometry/forward_material_support.cpp
    geometry/forward_shader_layout.cpp
    geometry/indexed_object_mask_pass.cpp
    lighting/cascaded_shadow_manager.cpp
    lighting/forward_contact_shadow_pass.cpp
    lighting/forward_contact_shadow_pass.h
    lighting/forward_gtao_pass.cpp
    lighting/forward_light_clusters.cpp
    lighting/forward_temporal_pass.cpp
    lighting/irradiance_probe_preview_pass.cpp
    lighting/irradiance_probe_preview_pass.h
    lighting/local_shadow_atlas.cpp
    lighting/reflection_probe_preview_pass.cpp
)

add_library(duct_render_pipeline_forward STATIC ${DUCT_FORWARD_PIPELINE_SOURCES})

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

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${DUCT_FORWARD_PIPELINE_SOURCES})
