set(DUCT_APPLICATION_SOURCES
    app_scene_render_path_adapter.cpp
    application.cpp
    event_routing.cpp
    engine_context.cpp
    game_loop.cpp
    render_path.cpp
    scene_preview_render_path.cpp
    textured_quad_render_path.cpp
    triangle_render_path.cpp
)

set(DUCT_APPLICATION_HEADERS
    application.h
    app_scene_render_path_adapter.h
    create_render_path.h
    engine_resources.h
    event_routing.h
    internal/application_internal.h
    engine_context.h
    game_loop.h
    render_path.h
    scene_preview_render_path.h
    textured_quad_render_path.h
    triangle_render_path.h
)

add_library(duct_application STATIC
    ${DUCT_APPLICATION_SOURCES}
    ${DUCT_APPLICATION_HEADERS}
)

target_include_directories(duct_application PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_application PUBLIC cxx_std_20)

# Shader directory for runtime SPIR-V loading.
target_compile_definitions(duct_application PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

target_link_libraries(duct_application PUBLIC
    duct_core
    duct_render_core
)

target_link_libraries(duct_application PRIVATE
    duct_platform
    duct_rhi
    duct_rhi_dispatch
    duct_frame_graph
    duct_gpu_bridge
    duct_gpu_upload
    duct_ecs
    duct_jobs
    duct_resource
    duct_scene
    duct_camera
    duct_scene_renderer
    duct_postprocess
)

duct_set_target_warnings(duct_application)
duct_target_precompiled_headers(duct_application)

duct_sources_depend_on_headers(
    SOURCES ${DUCT_APPLICATION_SOURCES}
    HEADERS ${DUCT_PLATFORM_ABI_HEADERS}
)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    ${DUCT_APPLICATION_SOURCES}
    ${DUCT_APPLICATION_HEADERS}
)
