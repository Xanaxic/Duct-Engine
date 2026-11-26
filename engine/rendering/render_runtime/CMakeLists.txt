add_library(duct_render_runtime STATIC
    render_pipeline_device_services.h
    render_runtime_instance.cpp
    render_runtime_instance.h
    render_runtime_pipeline_registry.cpp
    render_runtime_pipeline_registry.h
    render_view_request.h
    reflection_bake_gpu_images.cpp
    reflection_bake_gpu_images.h
    irradiance_bake_gpu_volume.cpp
    irradiance_bake_gpu_volume.h
    lighting_bake_gpu_processor.cpp
    lighting_bake_gpu_processor.h
    lightmap_bake_gpu_processor.cpp
    lightmap_bake_gpu_processor.h
    ray_bake_gpu_scene.cpp
    ray_bake_gpu_scene.h
    ray_bake_scene_layout.h
    hdr_cube_capture.cpp
    hdr_cube_capture.h
    reflection_cube_encoder.h
    reflection_cube_encoder.cpp
)

target_include_directories(duct_render_runtime PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_render_runtime PUBLIC cxx_std_20)

target_link_libraries(duct_render_runtime PUBLIC
    duct_core
    duct_rhi
    duct_frame_graph
    duct_render_core
    duct_scene
    duct_scene_renderer
    duct_gpu_runtime
    duct_render_assets
    duct_shader_system
)

duct_set_target_warnings(duct_render_runtime)
duct_target_precompiled_headers(duct_render_runtime)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    render_pipeline_device_services.h
    render_runtime_instance.cpp
    render_runtime_instance.h
    render_runtime_pipeline_registry.cpp
    render_runtime_pipeline_registry.h
    render_view_request.h
    reflection_bake_gpu_images.cpp
    reflection_bake_gpu_images.h
    irradiance_bake_gpu_volume.cpp
    irradiance_bake_gpu_volume.h
    lighting_bake_gpu_processor.cpp
    lighting_bake_gpu_processor.h
    lightmap_bake_gpu_processor.cpp
    lightmap_bake_gpu_processor.h
    ray_bake_gpu_scene.cpp
    ray_bake_gpu_scene.h
    ray_bake_scene_layout.h
    hdr_cube_capture.cpp
    hdr_cube_capture.h
    reflection_cube_encoder.h
    reflection_cube_encoder.cpp
)
