add_library(duct_render_runtime STATIC
    migration_scene_preview.cpp
    migration_scene_preview.h
)

target_include_directories(duct_render_runtime PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_render_runtime PUBLIC cxx_std_20)

target_link_libraries(duct_render_runtime PUBLIC
    duct_core
    duct_rhi
    duct_frame_graph
    duct_scene
)

target_link_libraries(duct_render_runtime PRIVATE
    duct_platform
    duct_gpu_bridge
    duct_gpu_upload
    duct_ecs
    duct_jobs
    duct_resource
    duct_camera
    duct_scene_renderer
    duct_postprocess
)

duct_set_target_warnings(duct_render_runtime)
duct_target_precompiled_headers(duct_render_runtime)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    migration_scene_preview.cpp
    migration_scene_preview.h
)
