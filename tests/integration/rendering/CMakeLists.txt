add_executable(duct_test_vulkan_clear
    test_vulkan_clear.cpp
)

target_link_libraries(duct_test_vulkan_clear PRIVATE
    duct_core
    duct_platform
    duct_rhi
    duct_rhi_vulkan
)

duct_set_target_warnings(duct_test_vulkan_clear)

add_test(NAME duct_test_vulkan_clear COMMAND duct_test_vulkan_clear)
set_tests_properties(duct_test_vulkan_clear PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

add_executable(duct_test_triangle_frame_graph
    test_triangle_frame_graph.cpp
)

target_link_libraries(duct_test_triangle_frame_graph PRIVATE
    duct_core
    duct_platform
    duct_rhi
    duct_rhi_vulkan
    duct_frame_graph
)

duct_set_target_warnings(duct_test_triangle_frame_graph)

target_compile_definitions(duct_test_triangle_frame_graph PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

add_test(NAME duct_test_triangle_frame_graph COMMAND duct_test_triangle_frame_graph)
set_tests_properties(duct_test_triangle_frame_graph PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

add_executable(duct_test_gpu_mesh_upload_integration
    test_gpu_mesh_upload.cpp
)

target_link_libraries(duct_test_gpu_mesh_upload_integration PRIVATE
    duct_core
    duct_platform
    duct_rhi
    duct_rhi_vulkan
    duct_gpu_bridge
    duct_resource
    duct_gpu_upload
)

duct_set_target_warnings(duct_test_gpu_mesh_upload_integration)

add_test(NAME duct_test_gpu_mesh_upload_integration COMMAND duct_test_gpu_mesh_upload_integration)
set_tests_properties(duct_test_gpu_mesh_upload_integration PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

add_executable(duct_test_textured_quad
    test_textured_quad.cpp
)

target_link_libraries(duct_test_textured_quad PRIVATE
    duct_core
    duct_platform
    duct_rhi
    duct_rhi_vulkan
    duct_frame_graph
    duct_gpu_bridge
)

duct_set_target_warnings(duct_test_textured_quad)

target_compile_definitions(duct_test_textured_quad PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

add_test(NAME duct_test_textured_quad COMMAND duct_test_textured_quad)
set_tests_properties(duct_test_textured_quad PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

add_executable(duct_test_scene_renderer_integration
    test_scene_renderer.cpp
)

target_link_libraries(duct_test_scene_renderer_integration PRIVATE
    duct_core
    duct_application
    duct_platform
    duct_rhi
    duct_rhi_vulkan
    duct_frame_graph
    duct_gpu_bridge
    duct_resource
    duct_ecs
    duct_scene
    duct_camera
    duct_scene_renderer
)

duct_set_target_warnings(duct_test_scene_renderer_integration)

target_compile_definitions(duct_test_scene_renderer_integration PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

add_test(NAME duct_test_scene_renderer_integration COMMAND duct_test_scene_renderer_integration)
set_tests_properties(duct_test_scene_renderer_integration PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

add_executable(duct_test_scene_renderer_e2e
    test_scene_renderer_e2e.cpp
)

target_link_libraries(duct_test_scene_renderer_e2e PRIVATE
    duct_core
    duct_platform
    duct_rhi
    duct_rhi_vulkan
    duct_gpu_bridge
    duct_resource
    duct_gpu_upload
    duct_scene_renderer
    duct_camera
)

duct_set_target_warnings(duct_test_scene_renderer_e2e)

add_test(NAME duct_test_scene_renderer_e2e COMMAND duct_test_scene_renderer_e2e)
set_tests_properties(duct_test_scene_renderer_e2e PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

add_executable(duct_test_textured_material_draw
    test_textured_material_draw.cpp
)

target_link_libraries(duct_test_textured_material_draw PRIVATE
    duct_core
    duct_platform
    duct_rhi
    duct_rhi_vulkan
    duct_gpu_bridge
    duct_resource
    duct_scene_renderer
    duct_camera
)

duct_set_target_warnings(duct_test_textured_material_draw)

target_compile_definitions(duct_test_textured_material_draw PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

add_test(NAME duct_test_textured_material_draw COMMAND duct_test_textured_material_draw)
set_tests_properties(duct_test_textured_material_draw PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)
