find_package(SDL3 CONFIG REQUIRED)

duct_add_gtest(duct_test_vulkan_clear
    SOURCES test_vulkan_clear.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_vulkan
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

duct_add_gtest(duct_test_triangle_frame_graph
    SOURCES test_triangle_frame_graph.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_vulkan
    duct_frame_graph
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

target_compile_definitions(duct_test_triangle_frame_graph PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

duct_add_gtest(duct_test_gpu_mesh_upload_integration
    SOURCES test_gpu_mesh_upload.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_vulkan
    duct_gpu_bridge
    duct_resource
    duct_gpu_upload
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

duct_add_gtest(duct_test_textured_quad
    SOURCES test_textured_quad.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_vulkan
    duct_frame_graph
    duct_gpu_bridge
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

target_compile_definitions(duct_test_textured_quad PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

duct_add_gtest(duct_test_scene_renderer_integration
    SOURCES test_scene_renderer.cpp
    LIBS
    duct_core
    duct_application
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_vulkan
    duct_frame_graph
    duct_gpu_bridge
    duct_resource
    duct_ecs
    duct_scene
    duct_camera
    duct_scene_renderer
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

target_compile_definitions(duct_test_scene_renderer_integration PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

duct_add_gtest(duct_test_scene_renderer_e2e
    SOURCES test_scene_renderer_e2e.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_vulkan
    duct_gpu_bridge
    duct_resource
    duct_gpu_upload
    duct_scene_renderer
    duct_camera
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

duct_add_gtest(duct_test_textured_material_draw
    SOURCES test_textured_material_draw.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_vulkan
    duct_gpu_bridge
    duct_resource
    duct_scene_renderer
    duct_camera
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)

target_compile_definitions(duct_test_textured_material_draw PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)
