duct_add_gtest(duct_test_rhi_types
    SOURCES rhi/test_rhi_types.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_gpu_frame_timing
    SOURCES runtime/test_gpu_frame_timing.cpp
    LIBS duct_core duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_rhi_adapter
    SOURCES rhi/test_rhi_adapter.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_rhi_device_lost
    SOURCES rhi/test_rhi_device_lost.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_presentation_target_registry
    SOURCES rhi/test_presentation_target_registry.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_presentation_target_retirement
    SOURCES rhi/test_presentation_target_retirement.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_rhi_presentation
    SOURCES rhi/test_rhi_presentation.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_rhi_dispatch
    SOURCES rhi/test_rhi_dispatch.cpp
    LIBS
        duct_core
        duct_rhi
        duct_rhi_dispatch
    LABELS unit
)
if(NOT DUCT_RHI_ENABLE_D3D12)
    target_compile_definitions(duct_test_rhi_dispatch PRIVATE DUCT_RHI_D3D12_DISABLED)
else()
    target_compile_definitions(duct_test_rhi_dispatch PRIVATE
        DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED
        DUCT_RHI_D3D12_PRESENT_READY
    )

    duct_add_gtest(duct_test_d3d12_resource_state
        SOURCES d3d12/test_d3d12_resource_state.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_shader
        SOURCES d3d12/test_d3d12_shader.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
        LABELS "unit;d3d12"
    )
    target_compile_definitions(duct_test_d3d12_shader PRIVATE
        DUCT_D3D12_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/d3d12"
        DUCT_SHADER_PACKAGE_DIR="${PROJECT_SOURCE_DIR}/shaders"
    )

    duct_add_gtest(duct_test_d3d12_adapter
        SOURCES d3d12/test_d3d12_adapter.cpp
        LIBS
            duct_core
            duct_rhi
            duct_rhi_d3d12
            dxgi.lib
            dxguid.lib
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_dxc_blob
        SOURCES d3d12/test_d3d12_dxc_blob.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
            dxguid.lib
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_frame_fence
        SOURCES d3d12/test_d3d12_frame_fence.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_present_status
        SOURCES d3d12/test_d3d12_present_status.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_descriptor_pipeline
        SOURCES d3d12/test_d3d12_descriptor_pipeline.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
            duct_shader_system
            d3d12.lib
            dxgi.lib
            dxguid.lib
        LABELS "unit;d3d12"
    )
    target_compile_definitions(duct_test_d3d12_descriptor_pipeline PRIVATE
        DUCT_D3D12_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/d3d12"
        DUCT_TEST_SHADER_PACKAGES="${PROJECT_SOURCE_DIR}/shaders"
    )

    duct_add_gtest(duct_test_d3d12_device_lost_debug
        SOURCES d3d12/test_d3d12_device_lost_debug.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
            d3d12.lib
            dxgi.lib
            dxguid.lib
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_resource_registry
        SOURCES d3d12/test_d3d12_resource_registry.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_gpu_allocator
        SOURCES d3d12/test_d3d12_gpu_allocator.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
            d3d12.lib
            dxgi.lib
            dxguid.lib
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_resource_draw_unit
        SOURCES d3d12/test_d3d12_resource_draw.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
            d3d12.lib
            dxgi.lib
            dxguid.lib
        LABELS "unit;d3d12"
    )
endif()

duct_add_gtest(duct_test_rhi_resource_desc
    SOURCES rhi/test_rhi_resource_desc.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_rhi_bind_groups
    SOURCES rhi/test_rhi_bind_groups.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_frame_graph
    SOURCES runtime/test_frame_graph.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_frame_graph
    LABELS unit
)

duct_add_gtest(duct_test_frame_graph_physicalize
    SOURCES runtime/test_frame_graph_physicalize.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
        duct_frame_graph
        duct_render_core
        duct_render_transient_runtime
    LABELS unit
)

duct_add_gtest(duct_test_render_core
    SOURCES
        render_core/test_render_core.cpp
        render_core/test_render_graph_semantics.cpp
    LIBS
        duct_core
        duct_rhi
        duct_frame_graph
        duct_render_core
    LABELS unit
)

duct_add_gtest(duct_test_forward_pipeline
    SOURCES
        forward/test_csm_split_calculation.cpp
        forward/test_shadow_matrix_texel_snap.cpp
        forward/test_forward_pipeline.cpp
        forward/test_forward_light_shaft_projection.cpp
        forward/test_forward_frame_targets.cpp
        forward/test_indexed_object_mask.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
        duct_frame_graph
        duct_render_core
        duct_render_pipeline_forward
        duct_render_overlays
        duct_render_transient_runtime
        duct_shader_system
        duct_gpu_runtime
        duct_resource
        duct_ecs
        duct_scene
        duct_camera
        duct_jobs
        duct_postprocess
    LABELS unit
)
target_compile_options(duct_test_forward_pipeline PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/bigobj>")

duct_add_gtest(duct_test_material
    SOURCES scene_assets/test_material_contract.cpp scene_assets/test_cube_prefilter.cpp scene_assets/test_irradiance_probe_relocation.cpp
    LIBS
        duct_core
        duct_resource
        duct_render_assets
    LABELS "unit;material"
)

duct_add_gtest(duct_test_shader
    SOURCES
        forward/test_shader_material_capability.cpp
        forward/test_shader_system.cpp
    LIBS
        duct_core
        duct_resource
        duct_render_assets
        duct_render_pipeline_forward
        duct_shader_system
    LABELS "unit;shader;material"
)

duct_add_gtest(duct_test_pipeline_cache
    SOURCES runtime/test_pipeline_cache.cpp
    LIBS
        duct_core
        duct_rhi
        duct_shader_system
    LABELS "unit;shader;pipeline-cache"
)

duct_add_gtest(duct_test_d3d12_forward_shader_contract
    SOURCES d3d12/test_d3d12_forward_shader_contract.cpp
    LIBS
        duct_core
        duct_rhi
        duct_shader_system
    LABELS "unit;shader;d3d12;forward"
)

duct_add_gtest(duct_test_d3d12_overlay_shader_contract
    SOURCES d3d12/test_d3d12_overlay_shader_contract.cpp
    LIBS
        duct_core
        duct_rhi
        duct_shader_system
        duct_render_overlays
    LABELS "unit;shader;d3d12;overlay"
)

duct_add_gtest(duct_test_analytic_grid_overlay
    SOURCES forward/test_analytic_grid_overlay.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
        duct_frame_graph
        duct_render_core
        duct_render_overlays
        duct_shader_system
    LABELS "unit;rendering;overlay"
)

duct_add_gtest(duct_test_editor_selection_outline
    SOURCES forward/test_editor_selection_outline.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
        duct_frame_graph
        duct_render_core
        duct_render_overlays
        duct_shader_system
    LABELS "unit;rendering;overlay"
)

duct_add_gtest(duct_test_geometry
    SOURCES scene_assets/test_geometry_asset.cpp
    LIBS
        duct_core
        duct_resource
        duct_render_assets
    LABELS "unit;geometry"
)

duct_add_gtest(duct_test_geometry_golden
    SOURCES scene_assets/test_geometry_golden.cpp
    LIBS
        duct_core
        duct_resource
    LABELS "unit;gpu;geometry;golden"
)

duct_add_gtest(duct_test_render_runtime
    SOURCES
        runtime/test_render_runtime.cpp
        runtime/test_render_runtime_scene_views.cpp
        runtime/test_render_runtime_frame_lifecycle.cpp
        runtime/test_render_runtime_world_outputs.cpp
        runtime/render_runtime_fixture.cpp
        scene_assets/test_lighting_bake_gpu_lifecycle.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
        duct_frame_graph
        duct_render_core
        duct_render_pipeline_forward
        duct_render_pipeline_forward_runtime_provider
        duct_render_runtime
        duct_shader_system
        duct_gpu_runtime
        duct_resource
        duct_ecs
        duct_scene
        duct_camera
        duct_jobs
    LABELS unit
)

duct_add_gtest(duct_test_rhi_shader_pipeline
    SOURCES rhi/test_rhi_shader_pipeline.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_mock_rhi_texture_copy
    SOURCES rhi/test_mock_rhi_texture_copy.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_gpu_mesh_upload
    SOURCES runtime/test_gpu_mesh_upload.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_resource
        duct_rhi
        duct_gpu_runtime
        duct_gpu_upload
    LABELS unit
)
add_custom_target(duct_test_gpu_upload
    DEPENDS duct_test_gpu_mesh_upload
)

duct_add_gtest(duct_test_rhi_indexed_draw
    SOURCES rhi/test_rhi_indexed_draw.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_render_camera_system
    SOURCES scene_assets/test_render_camera_system.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_forward_frame_uniforms
    SOURCES forward/test_forward_frame_uniforms.cpp
    LIBS
        duct_core
        duct_scene_renderer
        duct_render_pipeline_forward
    LABELS unit
)

duct_add_gtest(duct_test_render_item_batch
    SOURCES scene_assets/test_render_item_batch.cpp
    LIBS
        duct_core
        duct_resource
        duct_ecs
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_render_lighting_system
    SOURCES scene_assets/test_render_lighting_system.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_scene_renderer
        duct_render_pipeline_forward
    LABELS unit
)

duct_add_gtest(duct_test_render_environment_system
    SOURCES scene_assets/test_render_environment_system.cpp scene_assets/test_reflection_probes.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_ecs
        duct_scene
        duct_scene_renderer
        duct_render_pipeline_forward
    LABELS unit
)

duct_add_gtest(duct_test_postprocess
    SOURCES forward/test_postprocess.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
        duct_frame_graph
        duct_postprocess
    LABELS unit
)

duct_add_gtest(duct_test_scene_renderer_unit
    SOURCES scene_assets/test_scene_renderer.cpp scene_assets/test_scene_lightmap_mount.cpp
    LIBS
        duct_core
        duct_resource
        duct_ecs
        duct_scene
        duct_scene_renderer
    LABELS unit
)
add_custom_target(duct_test_scene_renderer
    DEPENDS duct_test_scene_renderer_unit
)

duct_add_gtest(duct_test_depth_format_selection
    SOURCES rhi/test_depth_format_selection.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_culling_system
    SOURCES scene_assets/test_culling_system.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_scene_renderer
        duct_resource
        duct_jobs
    LABELS unit
)

duct_add_gtest(duct_test_scene_renderer_visibility
    SOURCES scene_assets/test_scene_renderer_visibility.cpp
    LIBS
        duct_core
        duct_resource
        duct_ecs
        duct_scene
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_rhi_frame_resource
    SOURCES rhi/test_rhi_frame_resource.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_gpu_progress
    SOURCES runtime/test_gpu_progress.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_rhi_backing
    SOURCES rhi/test_rhi_backing.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_gpu_runtime
    SOURCES runtime/test_gpu_runtime_targets.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_rhi
        duct_gpu_runtime
        duct_render_residency
    LABELS unit
)

duct_add_gtest(duct_test_render_residency_unit
    SOURCES runtime/test_render_residency.cpp
    LIBS duct_test_mock_rhi
        duct_core
        duct_resource
        duct_rhi
        duct_gpu_runtime
        duct_gpu_upload
        duct_render_assets
        duct_render_residency
    LABELS "unit;render_residency"
)

duct_add_gtest(duct_test_gpu_failure_evidence
    SOURCES runtime/test_gpu_failure_evidence.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

add_custom_target(duct_test_render_residency
    DEPENDS
        duct_test_gpu_runtime
        duct_test_render_residency_unit
)

set(DUCT_TEST_RHI_TARGETS
    duct_test_rhi_types
    duct_test_rhi_adapter
    duct_test_rhi_device_lost
    duct_test_presentation_target_registry
    duct_test_presentation_target_retirement
    duct_test_rhi_dispatch
    duct_test_rhi_resource_desc
    duct_test_rhi_bind_groups
    duct_test_rhi_shader_pipeline
    duct_test_rhi_indexed_draw
    duct_test_rhi_frame_resource
    duct_test_gpu_progress
    duct_test_rhi_backing
)

if(DUCT_RHI_ENABLE_D3D12)
    list(APPEND DUCT_TEST_RHI_TARGETS
        duct_test_d3d12_resource_state
        duct_test_d3d12_shader
        duct_test_d3d12_adapter
        duct_test_d3d12_dxc_blob
        duct_test_d3d12_frame_fence
        duct_test_d3d12_present_status
        duct_test_d3d12_descriptor_pipeline
        duct_test_d3d12_device_lost_debug
        duct_test_d3d12_resource_registry
        duct_test_d3d12_gpu_allocator
        duct_test_d3d12_resource_draw_unit
    )
endif()

add_custom_target(duct_test_rhi
    DEPENDS ${DUCT_TEST_RHI_TARGETS}
)

target_compile_definitions(duct_test_render_environment_system PRIVATE
    DUCT_REFLECTION_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/reflection_probes"
)
