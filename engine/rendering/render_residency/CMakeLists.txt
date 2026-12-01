add_library(duct_render_residency STATIC
    environment_probe_residency.cpp
    lightmap_atlas_residency.h
    lightmap_atlas_residency.cpp
    material_residency.cpp
    material_texture_streaming.cpp
    material_texture_streaming.h
    mesh_texture_residency.cpp
    render_residency_internal.h
    render_residency_manager.h
    render_residency_manager.cpp
    render_residency_state.h
    render_residency_state.cpp
)

target_include_directories(duct_render_residency PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_render_residency PUBLIC cxx_std_20)
target_link_libraries(duct_render_residency PUBLIC
    duct_core
    duct_render_core
    duct_gpu_runtime
    duct_gpu_upload
    duct_resource
    duct_render_assets
    duct_rhi
)

duct_set_target_warnings(duct_render_residency)
duct_target_precompiled_headers(duct_render_residency)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    environment_probe_residency.cpp
    lightmap_atlas_residency.h
    lightmap_atlas_residency.cpp
    material_residency.cpp
    material_texture_streaming.cpp
    material_texture_streaming.h
    mesh_texture_residency.cpp
    render_residency_internal.h
    render_residency_manager.h
    render_residency_manager.cpp
    render_residency_state.h
    render_residency_state.cpp
)
