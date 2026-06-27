find_package(SDL3 CONFIG REQUIRED)

if(DUCT_ENABLE_GPU_TESTS)
    set(DUCT_GPU_TEST_DISABLED 0)
else()
    set(DUCT_GPU_TEST_DISABLED 1)
endif()

if(DUCT_RHI_ENABLE_D3D12)
    duct_add_gtest(duct_test_d3d12_clear
        SOURCES test_d3d12_clear.cpp
        LIBS
        duct_core
        duct_platform
        SDL3::SDL3
        duct_rhi
        duct_rhi_dispatch
        LABELS "integration;d3d12;gpu;window"
        PROPERTIES
        DISABLED ${DUCT_GPU_TEST_DISABLED}
    )

    duct_add_gtest(duct_test_d3d12_resource_unsupported
        SOURCES test_d3d12_resource_unsupported.cpp
        LIBS
        duct_core
        duct_platform
        SDL3::SDL3
        duct_rhi
        duct_rhi_dispatch
        LABELS "integration;d3d12;gpu;window"
        PROPERTIES
        DISABLED ${DUCT_GPU_TEST_DISABLED}
    )
endif()

duct_add_gtest(duct_test_vulkan_clear
    SOURCES test_vulkan_clear.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_vulkan_cube_texture
    SOURCES test_vulkan_cube_texture.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_bridge
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_vulkan_texture_readback
    SOURCES test_vulkan_texture_readback.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_vulkan_rendering_golden
    SOURCES test_vulkan_rendering_golden.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_frame_graph
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_triangle_frame_graph
    SOURCES test_triangle_frame_graph.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_frame_graph
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

target_compile_definitions(duct_test_triangle_frame_graph PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

# PR 8 (E6.7) — editor grid floor overlay GPU smoke: LineList pipeline + grid
# line-vertex upload + line draw. GPU-gated (DISABLED without a device); on a
# machine without a GPU it is registered but NOT EXECUTED.
duct_add_gtest(duct_test_editor_grid_overlay_gpu
    SOURCES test_editor_grid_overlay_gpu.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_frame_graph
    duct_editor_framework
    LABELS "integration;vulkan;gpu;window;editor"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

target_compile_definitions(duct_test_editor_grid_overlay_gpu PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

duct_add_gtest(duct_test_imgui_backend_gpu
    SOURCES test_imgui_backend_gpu.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_frame_graph
    duct_render_runtime
    duct_gpu_bridge
    duct_imgui_backend
    duct_test_shared
    LABELS "integration;vulkan;gpu;window;editor;imgui"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

target_compile_definitions(duct_test_imgui_backend_gpu PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

duct_add_gtest(duct_test_gpu_mesh_upload_integration
    SOURCES test_gpu_mesh_upload.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_bridge
    duct_resource
    duct_gpu_upload
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_textured_quad
    SOURCES test_textured_quad.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_frame_graph
    duct_gpu_bridge
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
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
    duct_rhi_dispatch
    duct_frame_graph
    duct_gpu_bridge
    duct_resource
    duct_ecs
    duct_scene
    duct_camera
    duct_scene_renderer
    duct_test_shared
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

target_compile_definitions(duct_test_scene_renderer_integration PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
    DUCT_ENGINE_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/engine"
)

duct_add_gtest(duct_test_scene_renderer_e2e
    SOURCES test_scene_renderer_e2e.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_bridge
    duct_resource
    duct_gpu_upload
    duct_scene_renderer
    duct_camera
    duct_test_shared
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_textured_material_draw
    SOURCES test_textured_material_draw.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_bridge
    duct_resource
    duct_scene_renderer
    duct_camera
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

target_compile_definitions(duct_test_textured_material_draw PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

# Real-content rendering e2e: import a downloaded glTF model through the asset
# importer, round-trip it as .ductmesh, and render it on a real GPU. The sample
# assets are optional (DUCT_FETCH_TEST_ASSETS); the test skips cleanly at runtime
# when the model file is absent, so the path is defined unconditionally.
duct_add_gtest(duct_test_gpu_real_model_e2e
    SOURCES test_gpu_real_model_e2e.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_bridge
    duct_resource
    duct_gpu_upload
    duct_application
    duct_ecs
    duct_scene
    duct_scene_renderer
    duct_camera
    duct_asset_importer_core
    duct_test_shared
    LABELS "integration;vulkan;gpu;window;importer"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)
add_test(NAME duct_test_gpu_real_model_e2e
    COMMAND $<TARGET_FILE:duct_test_gpu_real_model_e2e>
)
set_tests_properties(duct_test_gpu_real_model_e2e PROPERTIES
    LABELS "integration;vulkan;gpu;window;importer"
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

target_compile_definitions(duct_test_gpu_real_model_e2e PRIVATE
    DUCT_GLTF_SAMPLE_ASSETS_DIR="${CMAKE_BINARY_DIR}/test_data/gltf_samples"
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
    DUCT_ENGINE_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/engine"
)

duct_add_gtest(duct_test_forward_real_model_golden
    SOURCES test_gpu_real_model_e2e.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_bridge
    duct_resource
    duct_gpu_upload
    duct_application
    duct_ecs
    duct_scene
    duct_scene_renderer
    duct_camera
    duct_asset_importer_core
    duct_test_shared
    LABELS "integration;vulkan;gpu;window;importer;golden;forward"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)
add_test(NAME duct_test_forward_real_model_golden
    COMMAND $<TARGET_FILE:duct_test_forward_real_model_golden>
)
set_tests_properties(duct_test_forward_real_model_golden PROPERTIES
    LABELS "integration;vulkan;gpu;window;importer;golden;forward"
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

target_compile_definitions(duct_test_forward_real_model_golden PRIVATE
    DUCT_FORWARD_REAL_MODEL_GOLDEN=1
    DUCT_GLTF_SAMPLE_ASSETS_DIR="${CMAKE_BINARY_DIR}/test_data/gltf_samples"
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
    DUCT_ENGINE_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/engine"
)
