set(DUCT_APPLICATION_SOURCES
    scene_render_path_adapter.cpp
    application.cpp
    application_worlds.cpp
    event_routing.cpp
    engine_context.cpp
    game_loop.cpp
    material_texture_reader.cpp
    gpu_frame_timer.cpp
    memory_sampling.cpp
    pipeline_cache_file.cpp
    prepared_render_frame_cleanup.cpp
    product_render_frame_driver.cpp
    rendering_backend_selection.cpp
    render_frame_transaction.cpp
    render_frame_resource_binding.cpp
    render_path.cpp
    render_path_runtime_contract.cpp
    rhi_frame_retirement_waiter.cpp
    startup_gates.cpp
    startup_handoff.cpp
    startup_transaction.cpp
    window_resize_coalescer.cpp
)

set(DUCT_APPLICATION_HEADERS
    application.h
    frame_timing.h
    cpu_scope_timing.h
    gpu_frame_timing.h
    gpu_frame_timer.h
    scene_render_path_adapter.h
    create_render_path.h
    engine_context.h
    engine_resources.h
    event_routing.h
    game_loop.h
    internal/application_internal.h
    application_worlds.h
    internal/render_frame_transaction.h
    memory_sampling.h
    material_texture_reader.h
    pipeline_cache_file.h
    prepared_render_frame_cleanup.h
    product_render_frame_driver.h
    product_render_frame_driver_detail.h
    render_frame_resource_binding.h
    render_frame_completion.h
    render_path.h
    render_path_runtime_contract.h
    rendering_backend_selection.h
    rhi_frame_retirement_waiter.h
    startup_gates.h
    startup_handoff.h
    startup_transaction.h
    supplemental_presentation_path.h
    window_resize_coalescer.h
)

add_library(duct_application STATIC
    ${DUCT_APPLICATION_SOURCES}
    ${DUCT_APPLICATION_HEADERS}
)

target_include_directories(duct_application PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_application PUBLIC cxx_std_20)

# ShaderPackage root for product runtime rendering. Direct SPIR-V path reads are limited to
# tool/test migration bridges.
target_compile_definitions(duct_application PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

target_link_libraries(duct_application PUBLIC
    duct_core
    duct_render_core
    duct_render_runtime
)

target_link_libraries(duct_application PRIVATE
    duct_platform
    duct_rhi
    duct_rhi_dispatch
    duct_frame_graph
    duct_gpu_runtime
    duct_render_pipeline_forward_runtime_provider
    duct_scene_renderer
    duct_shader_system
    duct_ecs
    duct_jobs
    duct_resource
    duct_scene
    duct_camera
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
