find_package(SDL3 CONFIG REQUIRED)

set(duct_forward_test_sources
    backends/forward_queue_gate.cpp
    forward/test_forward_transparency.cpp
    forward/test_forward_mesh_uploads.cpp
    forward/test_forward_depth_occlusion.cpp
    forward/test_forward_hiz.cpp
    forward/test_ocean_view_boundary.cpp
    forward/test_ocean_medium.cpp
    forward/test_forward_motion_taa.cpp
    forward/test_forward_shadow_depth_pcss.cpp
    forward/test_forward_sky_medium.cpp
    forward/test_forward_exposure_bloom.cpp
    forward/test_forward_local_lights.cpp
    forward/test_forward_indirect_lightmaps.cpp
    bake/test_forward_reflection_capture.cpp
    bake/test_forward_irradiance_isolation.cpp
    bake/test_forward_ray_lightmaps.cpp
    bake/test_forward_material_color.cpp
    bake/test_forward_irradiance_publication.cpp
    bake/test_forward_sponza_lighting.cpp
    bake/test_forward_reflection_bake.cpp
    forward/test_forward_local_reflections.cpp
    forward/test_forward_pipeline_disk_cache.cpp
    forward/forward_frame_fixture.cpp
    forward/forward_surface_fixture.cpp
    bake/forward_bake_fixture.cpp
)

if(DUCT_ENABLE_GPU_TESTS)
    set(DUCT_GPU_TEST_DISABLED 0)
else()
    set(DUCT_GPU_TEST_DISABLED 1)
endif()

duct_add_gtest(duct_test_vulkan_timestamps
    SOURCES rhi/test_gpu_timestamps.cpp
    LIBS duct_core duct_platform SDL3::SDL3 duct_rhi duct_rhi_dispatch duct_frame_graph duct_gpu_runtime
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES DISABLED ${DUCT_GPU_TEST_DISABLED}
)
if(DUCT_RHI_ENABLE_D3D12)
    duct_add_gtest(duct_test_d3d12_timestamps
        SOURCES rhi/test_gpu_timestamps.cpp
        LIBS duct_core duct_platform SDL3::SDL3 duct_rhi duct_rhi_dispatch duct_frame_graph duct_gpu_runtime
        LABELS "integration;d3d12;gpu;window"
        PROPERTIES DISABLED ${DUCT_GPU_TEST_DISABLED}
    )
    target_compile_definitions(duct_test_d3d12_timestamps PRIVATE DUCT_TIMESTAMP_TEST_D3D12=1)
endif()

if(DUCT_RHI_ENABLE_D3D12)
    duct_add_gtest(duct_test_d3d12_resource_contract
        SOURCES rhi/test_rhi_resource_contract.cpp backends/test_d3d12_frame_pixel_srv.cpp rhi/test_rhi_device_loss.cpp forward/test_shadow_depth_pass.cpp
            rhi/test_bc_texture_sampling.cpp bake/test_lighting_bake_gpu.cpp bake/test_lightmap_multipage.cpp bake/test_lightmap_denoise.cpp
            ${PROJECT_SOURCE_DIR}/tests/shared/rendering/bc_texture_fixture.cpp
        LIBS duct_core duct_platform SDL3::SDL3 duct_rhi duct_rhi_dispatch duct_shader_system
            duct_frame_graph duct_gpu_runtime duct_texture_codec duct_render_assets duct_jobs
            duct_render_runtime duct_render_transient_runtime duct_render_residency
        LABELS "integration;d3d12;gpu;window"
        PROPERTIES DISABLED ${DUCT_GPU_TEST_DISABLED}
    )
    target_compile_definitions(duct_test_d3d12_resource_contract PRIVATE DUCT_RESOURCE_TEST_D3D12=1)

    duct_add_gtest(duct_test_d3d12_hidden_multi_target_presentation
        SOURCES rhi/test_rhi_hidden_multi_target_presentation.cpp
        LIBS
        duct_core
        duct_platform
        SDL3::SDL3
        duct_rhi
        duct_rhi_dispatch
        LABELS "integration;d3d12;gpu;window;multi-target"
        PROPERTIES
        DISABLED ${DUCT_GPU_TEST_DISABLED}
    )
    target_compile_definitions(duct_test_d3d12_hidden_multi_target_presentation PRIVATE
        DUCT_RHI_MULTI_TARGET_TEST_BACKEND_D3D12=1
    )

    duct_add_gtest(duct_test_d3d12_clear
        SOURCES backends/test_d3d12_clear.cpp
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

    duct_add_gtest(duct_test_d3d12_resource_draw
        SOURCES backends/test_d3d12_resource_draw_integration.cpp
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
    target_compile_definitions(duct_test_d3d12_resource_draw PRIVATE
        DUCT_D3D12_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/d3d12"
    )

    duct_add_gtest(duct_test_d3d12_descriptor_device_config
        SOURCES backends/test_d3d12_descriptor_device_config.cpp
        LIBS
        duct_core
        duct_platform
        SDL3::SDL3
        duct_rhi
        duct_rhi_d3d12
        LABELS "integration;d3d12;gpu;window"
        PROPERTIES
        DISABLED ${DUCT_GPU_TEST_DISABLED}
    )

    duct_add_gtest(duct_test_d3d12_frame_graph_barriers
        SOURCES backends/test_d3d12_frame_graph_barriers.cpp
        LIBS
        duct_core
        duct_platform
        SDL3::SDL3
        duct_rhi
        duct_rhi_dispatch
        duct_frame_graph
        LABELS "integration;d3d12;gpu;window"
        PROPERTIES
        DISABLED ${DUCT_GPU_TEST_DISABLED}
    )

    duct_add_gtest(duct_test_d3d12_ray_tracing_unsupported_or_smoke
        SOURCES backends/test_d3d12_ray_tracing_unsupported_or_smoke.cpp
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

    duct_add_gtest(duct_test_d3d12_forward_pipeline
        SOURCES ${duct_forward_test_sources} bake/test_irradiance_ray_bake.cpp
        LIBS
        duct_asset_importer_core
        duct_core
        duct_render_overlays
        duct_platform
        SDL3::SDL3
        duct_rhi
        duct_rhi_dispatch
        duct_frame_graph
        duct_gpu_runtime
        duct_resource
        duct_gpu_upload
        duct_shader_system
        duct_render_pipeline_forward_runtime_provider
        duct_ecs
        duct_scene
        duct_scene_renderer
        duct_render_residency
        duct_camera
        LABELS "integration;d3d12;gpu;window;golden;forward"
        PROPERTIES
        DISABLED ${DUCT_GPU_TEST_DISABLED}
    )
    target_compile_definitions(duct_test_d3d12_forward_pipeline PRIVATE
        DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12=1
    )
    target_link_libraries(duct_test_d3d12_forward_pipeline PRIVATE duct_rhi_d3d12)
endif()

duct_add_gtest(duct_test_vulkan_hidden_multi_target_presentation
    SOURCES rhi/test_rhi_hidden_multi_target_presentation.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    LABELS "integration;vulkan;gpu;window;multi-target"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)
target_compile_definitions(duct_test_vulkan_hidden_multi_target_presentation PRIVATE
    DUCT_RHI_MULTI_TARGET_TEST_BACKEND_VULKAN=1
)

duct_add_gtest(duct_test_vulkan_resource_contract
    SOURCES rhi/test_rhi_resource_contract.cpp rhi/test_rhi_device_loss.cpp forward/test_shadow_depth_pass.cpp
            rhi/test_bc_texture_sampling.cpp bake/test_lighting_bake_gpu.cpp bake/test_lightmap_multipage.cpp bake/test_lightmap_denoise.cpp
            ${PROJECT_SOURCE_DIR}/tests/shared/rendering/bc_texture_fixture.cpp
    LIBS duct_core duct_platform SDL3::SDL3 duct_rhi duct_rhi_dispatch duct_shader_system
            duct_frame_graph duct_gpu_runtime duct_texture_codec duct_render_assets duct_jobs
            duct_render_runtime duct_render_transient_runtime duct_render_residency
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_vulkan_clear
    SOURCES backends/test_vulkan_clear.cpp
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
    SOURCES backends/test_vulkan_cube_texture.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_runtime
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_vulkan_texture_readback
    SOURCES backends/test_vulkan_texture_readback.cpp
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
    SOURCES backends/test_vulkan_rendering_golden.cpp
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
    SOURCES rhi/test_triangle_frame_graph.cpp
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

duct_add_gtest(duct_test_imgui_backend_gpu
    SOURCES rhi/test_imgui_backend_gpu.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_frame_graph
    duct_render_runtime
    duct_gpu_runtime
    duct_imgui_backend
    duct_editor_app
    LABELS "integration;gpu;window;editor;imgui"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

target_compile_definitions(duct_test_imgui_backend_gpu PRIVATE
    DUCT_REPO_ROOT="${PROJECT_SOURCE_DIR}"
    $<$<BOOL:${DUCT_RHI_ENABLE_D3D12}>:DUCT_TEST_IMGUI_D3D12=1>
)

duct_add_gtest(duct_test_gpu_mesh_upload_integration
    SOURCES rhi/test_gpu_mesh_upload.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_runtime
    duct_render_pipeline_forward_runtime_provider
    duct_resource
    duct_gpu_upload
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_textured_quad
    SOURCES rhi/test_textured_quad.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_frame_graph
    duct_gpu_runtime
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_scene_renderer_integration
    SOURCES forward/test_scene_renderer.cpp
    LIBS
    duct_core
    duct_application
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_frame_graph
    duct_gpu_runtime
    duct_resource
    duct_shader_system
    duct_ecs
    duct_scene
    duct_camera
    duct_scene_renderer
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_scene_renderer_e2e
    SOURCES forward/test_scene_renderer_e2e.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_runtime
    duct_resource
    duct_gpu_upload
    duct_scene_renderer
    duct_render_residency
    duct_camera
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

duct_add_gtest(duct_test_forward_transparency
    SOURCES ${duct_forward_test_sources} bake/test_irradiance_ray_bake.cpp
    LIBS
        duct_asset_importer_core
    duct_core
        duct_render_overlays
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_frame_graph
    duct_gpu_runtime
    duct_resource
    duct_gpu_upload
    duct_shader_system
    duct_render_pipeline_forward_runtime_provider
    duct_ecs
    duct_scene
    duct_scene_renderer
    duct_render_residency
    duct_camera
    LABELS "integration;vulkan;gpu;window;golden;forward"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)
target_link_libraries(duct_test_forward_transparency PRIVATE duct_rhi_vulkan)

duct_add_gtest(duct_test_textured_material_draw
    SOURCES rhi/test_textured_material_draw.cpp
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_runtime
    duct_resource
    duct_scene_renderer
    duct_render_residency
    duct_camera
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)

# Real-content rendering e2e: import a downloaded glTF model through the asset
# importer, round-trip it as .ductmesh, and render it on a real GPU. The sample
# assets are optional (DUCT_FETCH_TEST_ASSETS); the test skips cleanly at runtime
# when the model file is absent, so the path is defined unconditionally.
duct_add_gtest(duct_test_gpu_real_model_e2e
    SOURCES ${duct_real_model_test_sources}
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_runtime
    duct_resource
    duct_gpu_upload
    duct_render_overlays
    duct_shader_system
    duct_application
    duct_render_pipeline_forward_runtime_provider
    duct_ecs
    duct_scene
    duct_scene_renderer
    duct_render_residency
    duct_camera
    duct_asset_importer_core
    LABELS "integration;vulkan;gpu;window;importer;real-content"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)
target_compile_definitions(duct_test_gpu_real_model_e2e PRIVATE
    DUCT_GLTF_SAMPLE_ASSETS_DIR="${CMAKE_BINARY_DIR}/test_data/gltf_samples"
)
duct_add_gtest(duct_test_forward_real_model_golden
    SOURCES ${duct_real_model_test_sources}
    LIBS
    duct_core
    duct_platform
    SDL3::SDL3
    duct_rhi
    duct_rhi_dispatch
    duct_gpu_runtime
    duct_resource
    duct_gpu_upload
    duct_render_overlays
    duct_shader_system
    duct_application
    duct_render_pipeline_forward_runtime_provider
    duct_ecs
    duct_scene
    duct_scene_renderer
    duct_render_residency
    duct_camera
    duct_asset_importer_core
    LABELS "integration;vulkan;gpu;window;importer;real-content;golden;forward"
    PROPERTIES
    DISABLED ${DUCT_GPU_TEST_DISABLED}
)
target_compile_definitions(duct_test_forward_real_model_golden PRIVATE
    DUCT_FORWARD_REAL_MODEL_GOLDEN=1
    DUCT_GLTF_SAMPLE_ASSETS_DIR="${CMAKE_BINARY_DIR}/test_data/gltf_samples"
)

if(DUCT_RHI_ENABLE_D3D12)
    duct_add_gtest(duct_test_d3d12_real_model_e2e
        SOURCES ${duct_real_model_test_sources}
        LIBS
        duct_core
        duct_platform
        SDL3::SDL3
        duct_rhi
        duct_rhi_dispatch
        duct_gpu_runtime
        duct_resource
        duct_gpu_upload
        duct_render_overlays
        duct_shader_system
        duct_application
        duct_render_pipeline_forward_runtime_provider
        duct_ecs
        duct_scene
        duct_scene_renderer
        duct_render_residency
        duct_camera
        duct_asset_importer_core
        LABELS "integration;d3d12;gpu;window;importer;real-content;forward"
        PROPERTIES
        DISABLED ${DUCT_GPU_TEST_DISABLED}
    )
    target_compile_definitions(duct_test_d3d12_real_model_e2e PRIVATE
        DUCT_D3D12_REAL_MODEL_E2E=1
        DUCT_FORWARD_REAL_MODEL_GOLDEN=1
        DUCT_GLTF_SAMPLE_ASSETS_DIR="${CMAKE_BINARY_DIR}/test_data/gltf_samples"
    )
endif()

foreach(target IN ITEMS duct_test_gpu_real_model_e2e duct_test_forward_real_model_golden
                        duct_test_d3d12_real_model_e2e)
    if(TARGET ${target})
        target_link_libraries(${target} PRIVATE duct_editor_app)
        target_compile_definitions(${target} PRIVATE
            DUCT_REAL_MODEL_BASELINE_DIR="${PROJECT_SOURCE_DIR}/tests/data/golden/real_model"
            DUCT_REAL_MODEL_ACTUAL_DIR="${CMAKE_BINARY_DIR}/verification/real_model_golden")
    endif()
endforeach()

foreach(target duct_test_forward_transparency duct_test_d3d12_forward_pipeline)
    if(TARGET ${target})
        target_sources(${target} PRIVATE bake/test_irradiance_product.cpp bake/test_lightmap_product.cpp
            ${PROJECT_SOURCE_DIR}/runtime-app/runtime_project_scene.cpp)
        target_link_libraries(${target} PRIVATE duct_editor_app duct_asset_manifest_io duct_application)
        target_compile_definitions(${target} PRIVATE
            DUCT_REFLECTION_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/reflection_probes"
            DUCT_INDIRECT_BASELINE_DIR="${PROJECT_SOURCE_DIR}/tests/data/golden/indirect_lighting"
        )
    endif()
endforeach()

foreach(target duct_test_vulkan_resource_contract duct_test_d3d12_resource_contract)
    if(TARGET ${target})
        target_compile_definitions(${target} PRIVATE
            DUCT_RHI_SHADER_DIR="${PROJECT_SOURCE_DIR}/tests/data/rhi")
    endif()
endforeach()
