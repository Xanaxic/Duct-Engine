add_library(duct_render_core STATIC
    reflection_probe_preview.h
    reflection_probe_preview.cpp
    render_ids.h
    render_indirect_lighting.h
    render_diagnostics.h
    residency_metrics.h
    render_capabilities.h
    render_capabilities.cpp
    render_output_surface.h
    render_output_surface.cpp
    render_output_texture.h
    render_output_content.h
    render_graph_semantics.h
    render_graph_semantics.cpp
    object_mask.h
    render_runtime_contract.h
    render_runtime_contract.cpp
    render_setup.h
    render_setup.cpp
    render_registry.h
    render_registry.cpp
    frame_context.h
    frame_context.cpp
    render_pipeline.h
    render_overlay.h
    render_frame_lifecycle.h
    render_frame_lifecycle.cpp
)

target_include_directories(duct_render_core PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_render_core PUBLIC cxx_std_20)
target_link_libraries(duct_render_core PUBLIC duct_core duct_rhi duct_frame_graph)

duct_set_target_warnings(duct_render_core)
duct_target_precompiled_headers(duct_render_core)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    render_ids.h
    render_indirect_lighting.h
    render_diagnostics.h
    residency_metrics.h
    render_capabilities.h
    render_capabilities.cpp
    render_output_surface.h
    render_output_surface.cpp
    render_output_texture.h
    render_output_content.h
    render_graph_semantics.h
    render_graph_semantics.cpp
    object_mask.h
    render_runtime_contract.h
    render_runtime_contract.cpp
    render_setup.h
    render_setup.cpp
    render_registry.h
    render_registry.cpp
    frame_context.h
    frame_context.cpp
    render_pipeline.h
    render_overlay.h
    render_frame_lifecycle.h
    render_frame_lifecycle.cpp
)
