add_executable(duct_test_rhi_types
    test_rhi_types.cpp
)

target_link_libraries(duct_test_rhi_types PRIVATE
    duct_core
    duct_rhi
)

duct_set_target_warnings(duct_test_rhi_types)

add_test(NAME duct_test_rhi_types COMMAND duct_test_rhi_types)
set_tests_properties(duct_test_rhi_types PROPERTIES LABELS unit)

add_executable(duct_test_rhi_resource_desc
    test_rhi_resource_desc.cpp
)

target_link_libraries(duct_test_rhi_resource_desc PRIVATE
    duct_core
    duct_rhi
)

duct_set_target_warnings(duct_test_rhi_resource_desc)

add_test(NAME duct_test_rhi_resource_desc COMMAND duct_test_rhi_resource_desc)
set_tests_properties(duct_test_rhi_resource_desc PROPERTIES LABELS unit)

add_executable(duct_test_rhi_descriptors
    test_rhi_descriptors.cpp
)

target_link_libraries(duct_test_rhi_descriptors PRIVATE
    duct_core
    duct_rhi
)

duct_set_target_warnings(duct_test_rhi_descriptors)

add_test(NAME duct_test_rhi_descriptors COMMAND duct_test_rhi_descriptors)
set_tests_properties(duct_test_rhi_descriptors PROPERTIES LABELS unit)

add_executable(duct_test_frame_graph
    test_frame_graph.cpp
)

target_link_libraries(duct_test_frame_graph PRIVATE
    duct_core
    duct_frame_graph
    duct_test_shared
)

duct_set_target_warnings(duct_test_frame_graph)

add_test(NAME duct_test_frame_graph COMMAND duct_test_frame_graph)
set_tests_properties(duct_test_frame_graph PROPERTIES LABELS unit)

add_executable(duct_test_rhi_shader_pipeline
    test_rhi_shader_pipeline.cpp
)

target_link_libraries(duct_test_rhi_shader_pipeline PRIVATE
    duct_core
    duct_rhi
)

duct_set_target_warnings(duct_test_rhi_shader_pipeline)

add_test(NAME duct_test_rhi_shader_pipeline COMMAND duct_test_rhi_shader_pipeline)
set_tests_properties(duct_test_rhi_shader_pipeline PROPERTIES LABELS unit)

add_executable(duct_test_gpu_bridge_types
    test_gpu_bridge_types.cpp
)

target_link_libraries(duct_test_gpu_bridge_types PRIVATE
    duct_core
    duct_rhi
    duct_gpu_bridge
    duct_test_shared
)

duct_set_target_warnings(duct_test_gpu_bridge_types)

add_test(NAME duct_test_gpu_bridge_types COMMAND duct_test_gpu_bridge_types)
set_tests_properties(duct_test_gpu_bridge_types PROPERTIES LABELS unit)

add_executable(duct_test_gpu_mesh_upload
    test_gpu_mesh_upload.cpp
)

target_link_libraries(duct_test_gpu_mesh_upload PRIVATE
    duct_core
    duct_resource
    duct_rhi
    duct_gpu_bridge
    duct_gpu_upload
    duct_test_shared
)

duct_set_target_warnings(duct_test_gpu_mesh_upload)

add_test(NAME duct_test_gpu_mesh_upload COMMAND duct_test_gpu_mesh_upload)
set_tests_properties(duct_test_gpu_mesh_upload PROPERTIES LABELS unit)

add_executable(duct_test_rhi_indexed_draw
    test_rhi_indexed_draw.cpp
)

target_link_libraries(duct_test_rhi_indexed_draw PRIVATE
    duct_core
    duct_rhi
)

duct_set_target_warnings(duct_test_rhi_indexed_draw)

add_test(NAME duct_test_rhi_indexed_draw COMMAND duct_test_rhi_indexed_draw)
set_tests_properties(duct_test_rhi_indexed_draw PROPERTIES LABELS unit)

add_executable(duct_test_render_camera_system
    test_render_camera_system.cpp
)

target_link_libraries(duct_test_render_camera_system PRIVATE
    duct_core
    duct_ecs
    duct_scene
    duct_scene_renderer
)

duct_set_target_warnings(duct_test_render_camera_system)

add_test(NAME duct_test_render_camera_system COMMAND duct_test_render_camera_system)
set_tests_properties(duct_test_render_camera_system PROPERTIES LABELS unit)

add_executable(duct_test_scene_frame_uniforms
    test_scene_frame_uniforms.cpp
)

target_link_libraries(duct_test_scene_frame_uniforms PRIVATE
    duct_core
    duct_scene_renderer
)

duct_set_target_warnings(duct_test_scene_frame_uniforms)

add_test(NAME duct_test_scene_frame_uniforms COMMAND duct_test_scene_frame_uniforms)
set_tests_properties(duct_test_scene_frame_uniforms PROPERTIES LABELS unit)

add_executable(duct_test_render_lighting_system
    test_render_lighting_system.cpp
)

target_link_libraries(duct_test_render_lighting_system PRIVATE
    duct_core
    duct_ecs
    duct_scene
    duct_scene_renderer
)

duct_set_target_warnings(duct_test_render_lighting_system)

add_test(NAME duct_test_render_lighting_system COMMAND duct_test_render_lighting_system)
set_tests_properties(duct_test_render_lighting_system PROPERTIES LABELS unit)

add_executable(duct_test_gpu_mesh_cache
    test_gpu_mesh_cache.cpp
)

target_link_libraries(duct_test_gpu_mesh_cache PRIVATE
    duct_core
    duct_resource
    duct_rhi
    duct_gpu_bridge
    duct_gpu_upload
    duct_scene_renderer
    duct_test_shared
)

duct_set_target_warnings(duct_test_gpu_mesh_cache)

add_test(NAME duct_test_gpu_mesh_cache COMMAND duct_test_gpu_mesh_cache)
set_tests_properties(duct_test_gpu_mesh_cache PROPERTIES LABELS unit)

add_executable(duct_test_gpu_texture_cache
    test_gpu_texture_cache.cpp
)

target_link_libraries(duct_test_gpu_texture_cache PRIVATE
    duct_core
    duct_resource
    duct_rhi
    duct_gpu_bridge
    duct_scene_renderer
    duct_test_shared
)

duct_set_target_warnings(duct_test_gpu_texture_cache)

add_test(NAME duct_test_gpu_texture_cache COMMAND duct_test_gpu_texture_cache)
set_tests_properties(duct_test_gpu_texture_cache PROPERTIES LABELS unit)

add_executable(duct_test_gpu_material_cache
    test_gpu_material_cache.cpp
)

target_link_libraries(duct_test_gpu_material_cache PRIVATE
    duct_core
    duct_resource
    duct_rhi
    duct_gpu_bridge
    duct_scene_renderer
    duct_test_shared
)

duct_set_target_warnings(duct_test_gpu_material_cache)

add_test(NAME duct_test_gpu_material_cache COMMAND duct_test_gpu_material_cache)
set_tests_properties(duct_test_gpu_material_cache PROPERTIES LABELS unit)

add_executable(duct_test_postprocess
    test_postprocess.cpp
)

target_link_libraries(duct_test_postprocess PRIVATE
    duct_core
    duct_rhi
    duct_frame_graph
    duct_postprocess
)

duct_set_target_warnings(duct_test_postprocess)

add_test(NAME duct_test_postprocess COMMAND duct_test_postprocess)
set_tests_properties(duct_test_postprocess PROPERTIES LABELS unit)

add_executable(duct_test_scene_renderer_unit
    test_scene_renderer.cpp
)

target_link_libraries(duct_test_scene_renderer_unit PRIVATE
    duct_core
    duct_resource
    duct_rhi
    duct_gpu_bridge
    duct_gpu_upload
    duct_ecs
    duct_scene
    duct_scene_renderer
    duct_test_shared
)

duct_set_target_warnings(duct_test_scene_renderer_unit)

add_test(NAME duct_test_scene_renderer_unit COMMAND duct_test_scene_renderer_unit)
set_tests_properties(duct_test_scene_renderer_unit PROPERTIES LABELS unit)

add_executable(duct_test_depth_format_selection
    test_depth_format_selection.cpp
)

target_link_libraries(duct_test_depth_format_selection PRIVATE
    duct_core
    duct_rhi
)

duct_set_target_warnings(duct_test_depth_format_selection)

add_test(NAME duct_test_depth_format_selection COMMAND duct_test_depth_format_selection)
set_tests_properties(duct_test_depth_format_selection PROPERTIES LABELS unit)
