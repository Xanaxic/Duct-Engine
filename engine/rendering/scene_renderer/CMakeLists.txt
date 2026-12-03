add_library(duct_scene_renderer STATIC
    builtin_assets.h
    render_camera.h
    render_camera_system.h
    render_camera_system.cpp
    render_lighting.h
    render_lighting_system.h
    render_lighting_system.cpp
    render_environment.h
    render_environment_system.h
    render_environment_system.cpp
    render_ocean.h
    render_ocean_system.h
    render_ocean_system.cpp
    physical_atmosphere_shared.h
    physical_atmosphere_scatter.inl
    physical_sky.h
    physical_sky.cpp
    render_metrics.h
    render_metrics.cpp
    render_item.h
    visibility_set.h
    visibility_set.cpp
    render_item_batch.h
    render_item_batch.cpp
    loaded_resource_resolver.h
    culling_types.h
    culling_system.h
    culling_system.cpp
    render_scene_frame.h
    render_scene_source.h
    render_scene_source.cpp
    render_irradiance_volume.h
    render_reflection_probes.h
    render_reflection_probes.cpp
    scene_renderer.h
    scene_renderer.cpp
    scene_lightmap_mount.h
    scene_lightmap_mount.cpp
)

target_include_directories(duct_scene_renderer PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_scene_renderer PUBLIC cxx_std_20)

target_link_libraries(duct_scene_renderer PUBLIC
    duct_core
    duct_rhi
    duct_frame_graph
    duct_render_core
    duct_render_assets
    duct_ecs
    duct_jobs
    duct_resource
    duct_scene
)

duct_set_target_warnings(duct_scene_renderer)
duct_target_precompiled_headers(duct_scene_renderer)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    builtin_assets.h
    render_camera.h
    render_camera_system.h
    render_camera_system.cpp
    render_lighting.h
    render_lighting_system.h
    render_lighting_system.cpp
    render_environment.h
    render_environment_system.h
    render_environment_system.cpp
    render_ocean.h
    render_ocean_system.h
    render_ocean_system.cpp
    physical_atmosphere_shared.h
    physical_atmosphere_scatter.inl
    physical_sky.h
    physical_sky.cpp
    render_metrics.h
    render_metrics.cpp
    render_item.h
    visibility_set.h
    visibility_set.cpp
    render_item_batch.h
    render_item_batch.cpp
    loaded_resource_resolver.h
    culling_types.h
    culling_system.h
    culling_system.cpp
    render_scene_frame.h
    render_scene_source.h
    render_scene_source.cpp
    render_irradiance_volume.h
    render_reflection_probes.h
    render_reflection_probes.cpp
    scene_renderer.h
    scene_renderer.cpp
    scene_lightmap_mount.h
    scene_lightmap_mount.cpp
)
