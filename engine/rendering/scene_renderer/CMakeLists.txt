add_library(duct_scene_renderer STATIC
    builtin_assets.h
    gpu_texture_cache.h
    gpu_texture_cache.cpp
    gpu_material_cache.h
    gpu_material_cache.cpp
    gpu_mesh_cache.h
    gpu_mesh_cache.cpp
    gpu_environment_cache.h
    gpu_environment_cache.cpp
    render_camera.h
    render_camera_system.h
    render_camera_system.cpp
    render_lighting.h
    render_lighting_system.h
    render_lighting_system.cpp
    render_environment.h
    render_environment_system.h
    render_environment_system.cpp
    render_metrics.h
    render_metrics.cpp
    render_item.h
    visibility_set.h
    visibility_set.cpp
    render_item_batch.h
    render_item_batch.cpp
    scene_frame_uniforms.h
    scene_frame_uniforms.cpp
    draw_command.h
    loaded_mesh_resolver.h
    loaded_resource_policy.h
    culling_types.h
    culling_system.h
    culling_system.cpp
    scene_renderer.h
    scene_renderer.cpp
)

target_include_directories(duct_scene_renderer PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_scene_renderer PUBLIC cxx_std_20)

target_link_libraries(duct_scene_renderer PUBLIC
    duct_core
    duct_rhi
    duct_frame_graph
    duct_gpu_bridge
    duct_gpu_upload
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
    gpu_texture_cache.h
    gpu_texture_cache.cpp
    gpu_material_cache.h
    gpu_material_cache.cpp
    gpu_mesh_cache.h
    gpu_mesh_cache.cpp
    gpu_environment_cache.h
    gpu_environment_cache.cpp
    render_camera.h
    render_camera_system.h
    render_camera_system.cpp
    render_lighting.h
    render_lighting_system.h
    render_lighting_system.cpp
    render_environment.h
    render_environment_system.h
    render_environment_system.cpp
    render_metrics.h
    render_metrics.cpp
    render_item.h
    visibility_set.h
    visibility_set.cpp
    render_item_batch.h
    render_item_batch.cpp
    scene_frame_uniforms.h
    scene_frame_uniforms.cpp
    draw_command.h
    loaded_mesh_resolver.h
    loaded_resource_policy.h
    culling_types.h
    culling_system.h
    culling_system.cpp
    scene_renderer.h
    scene_renderer.cpp
)
