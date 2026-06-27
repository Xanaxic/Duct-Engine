duct_add_gtest(duct_test_rhi_types
    SOURCES test_rhi_types.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_rhi_adapter
    SOURCES test_rhi_adapter.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_rhi_device_lost
    SOURCES test_rhi_device_lost.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_rhi_dispatch
    SOURCES test_rhi_dispatch.cpp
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
        SOURCES test_d3d12_resource_state.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_shader
        SOURCES test_d3d12_shader.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
        LABELS "unit;d3d12"
    )
    target_compile_definitions(duct_test_d3d12_shader PRIVATE
        DUCT_D3D12_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/d3d12"
    )

    duct_add_gtest(duct_test_d3d12_adapter
        SOURCES test_d3d12_adapter.cpp
        LIBS
            duct_core
            duct_rhi
            duct_rhi_d3d12
            dxgi.lib
            dxguid.lib
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_dxc_blob
        SOURCES test_d3d12_dxc_blob.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
            dxguid.lib
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_frame_fence
        SOURCES test_d3d12_frame_fence.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
        LABELS "unit;d3d12"
    )

    duct_add_gtest(duct_test_d3d12_descriptor_pipeline
        SOURCES test_d3d12_descriptor_pipeline.cpp
        LIBS
            duct_core
            duct_rhi_d3d12
            d3d12.lib
            dxgi.lib
            dxguid.lib
        LABELS "unit;d3d12"
    )
    target_compile_definitions(duct_test_d3d12_descriptor_pipeline PRIVATE
        DUCT_D3D12_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/d3d12"
    )

    duct_add_gtest(duct_test_d3d12_device_lost_debug
        SOURCES test_d3d12_device_lost_debug.cpp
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
    SOURCES test_rhi_resource_desc.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_rhi_bind_groups
    SOURCES test_rhi_bind_groups.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_frame_graph
    SOURCES test_frame_graph.cpp
    LIBS
        duct_core
        duct_frame_graph
    LABELS unit
)
add_test(NAME duct_test_frame_graph
    COMMAND $<TARGET_FILE:duct_test_frame_graph>
)
set_tests_properties(duct_test_frame_graph PROPERTIES
    LABELS unit
)

duct_add_gtest(duct_test_render_core
    SOURCES render_core/test_render_core.cpp
    LIBS
        duct_core
        duct_rhi
        duct_frame_graph
        duct_render_core
    LABELS unit
)

duct_add_gtest(duct_test_forward_pipeline
    SOURCES test_forward_pipeline.cpp
    LIBS
        duct_core
        duct_rhi
        duct_frame_graph
        duct_render_core
        duct_render_pipeline_forward
    LABELS unit
)
add_test(NAME duct_test_forward_pipeline
    COMMAND $<TARGET_FILE:duct_test_forward_pipeline>
)
set_tests_properties(duct_test_forward_pipeline PROPERTIES
    LABELS unit
)

duct_add_gtest(duct_test_material
    SOURCES test_material_contract.cpp
    LIBS
        duct_core
        duct_resource
        duct_render_assets
    LABELS "unit;material"
)
add_test(NAME duct_test_material
    COMMAND $<TARGET_FILE:duct_test_material>
)
set_tests_properties(duct_test_material PROPERTIES
    LABELS "unit;material"
)

duct_add_gtest(duct_test_shader
    SOURCES
        test_shader_material_capability.cpp
        test_shader_system.cpp
    LIBS
        duct_core
        duct_resource
        duct_render_assets
        duct_shader_system
    LABELS "unit;shader;material"
)
target_compile_definitions(duct_test_shader PRIVATE
    DUCT_SHADER_PACKAGE_ROOT="${PROJECT_SOURCE_DIR}/shaders"
)
add_test(NAME duct_test_shader
    COMMAND $<TARGET_FILE:duct_test_shader>
)
set_tests_properties(duct_test_shader PROPERTIES
    LABELS "unit;shader;material"
)

duct_add_gtest(duct_test_pipeline_cache
    SOURCES test_pipeline_cache.cpp
    LIBS
        duct_core
        duct_rhi
        duct_shader_system
    LABELS "unit;shader;pipeline-cache"
)
add_test(NAME duct_test_pipeline_cache
    COMMAND $<TARGET_FILE:duct_test_pipeline_cache>
)
set_tests_properties(duct_test_pipeline_cache PROPERTIES
    LABELS "unit;shader;pipeline-cache"
)

duct_add_gtest(duct_test_d3d12_forward_pipeline
    SOURCES test_d3d12_forward_pipeline.cpp
    LIBS
        duct_core
        duct_rhi
        duct_shader_system
    LABELS "unit;shader;d3d12;forward"
)
target_compile_definitions(duct_test_d3d12_forward_pipeline PRIVATE
    DUCT_SHADER_PACKAGE_ROOT="${PROJECT_SOURCE_DIR}/shaders"
)
add_test(NAME duct_test_d3d12_forward_pipeline
    COMMAND $<TARGET_FILE:duct_test_d3d12_forward_pipeline>
)
set_tests_properties(duct_test_d3d12_forward_pipeline PROPERTIES
    LABELS "unit;shader;d3d12;forward"
)

duct_add_gtest(duct_test_geometry
    SOURCES test_geometry_asset.cpp
    LIBS
        duct_core
        duct_resource
        duct_render_assets
    LABELS "unit;geometry"
)
add_test(NAME duct_test_geometry
    COMMAND $<TARGET_FILE:duct_test_geometry>
)
set_tests_properties(duct_test_geometry PROPERTIES
    LABELS "unit;geometry"
)

duct_add_gtest(duct_test_geometry_golden
    SOURCES test_geometry_golden.cpp
    LIBS
        duct_core
        duct_resource
    LABELS "unit;gpu;geometry;golden"
)
add_test(NAME duct_test_geometry_golden
    COMMAND $<TARGET_FILE:duct_test_geometry_golden>
)
set_tests_properties(duct_test_geometry_golden PROPERTIES
    LABELS "unit;gpu;geometry;golden"
)

duct_add_gtest(duct_test_render_runtime
    SOURCES test_render_runtime.cpp
    LIBS
        duct_core
        duct_rhi
        duct_frame_graph
        duct_render_core
        duct_render_pipeline_forward
        duct_render_runtime
    LABELS unit
)
add_test(NAME duct_test_render_runtime
    COMMAND $<TARGET_FILE:duct_test_render_runtime>
)
set_tests_properties(duct_test_render_runtime PROPERTIES
    LABELS unit
)

duct_add_gtest(duct_test_rhi_shader_pipeline
    SOURCES test_rhi_shader_pipeline.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_gpu_bridge_types
    SOURCES test_gpu_bridge_types.cpp
    LIBS
        duct_core
        duct_rhi
        duct_gpu_bridge
    LABELS unit
)

duct_add_gtest(duct_test_gpu_bridge_upload_validation
    SOURCES test_gpu_bridge_upload_validation.cpp
    LIBS
        duct_core
        duct_rhi
        duct_gpu_bridge
    LABELS unit
)

duct_add_gtest(duct_test_mock_rhi_texture_copy
    SOURCES test_mock_rhi_texture_copy.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_gpu_mesh_upload
    SOURCES test_gpu_mesh_upload.cpp
    LIBS
        duct_core
        duct_resource
        duct_rhi
        duct_gpu_bridge
        duct_gpu_upload
    LABELS unit
)
add_custom_target(duct_test_gpu_upload
    DEPENDS duct_test_gpu_mesh_upload
)
add_test(NAME duct_test_gpu_upload
    COMMAND $<TARGET_FILE:duct_test_gpu_mesh_upload>
)
set_tests_properties(duct_test_gpu_upload PROPERTIES
    LABELS "unit;gpu-upload"
)

duct_add_gtest(duct_test_rhi_indexed_draw
    SOURCES test_rhi_indexed_draw.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_render_camera_system
    SOURCES test_render_camera_system.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_scene_frame_uniforms
    SOURCES test_scene_frame_uniforms.cpp
    LIBS
        duct_core
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_render_item_batch
    SOURCES test_render_item_batch.cpp
    LIBS
        duct_core
        duct_resource
        duct_ecs
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_render_lighting_system
    SOURCES test_render_lighting_system.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_render_environment_system
    SOURCES test_render_environment_system.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_gpu_mesh_cache
    SOURCES test_gpu_mesh_cache.cpp
    LIBS
        duct_core
        duct_resource
        duct_rhi
        duct_gpu_bridge
        duct_gpu_upload
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_gpu_texture_cache
    SOURCES test_gpu_texture_cache.cpp
    LIBS
        duct_core
        duct_resource
        duct_rhi
        duct_gpu_bridge
        duct_render_assets
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_gpu_material_cache
    SOURCES test_gpu_material_cache.cpp
    LIBS
        duct_core
        duct_resource
        duct_rhi
        duct_gpu_bridge
        duct_render_assets
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_gpu_environment_cache
    SOURCES test_gpu_environment_cache.cpp
    LIBS
        duct_core
        duct_resource
        duct_rhi
        duct_gpu_bridge
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_postprocess
    SOURCES test_postprocess.cpp
    LIBS
        duct_core
        duct_rhi
        duct_frame_graph
        duct_postprocess
    LABELS unit
)
add_test(NAME duct_test_postprocess
    COMMAND $<TARGET_FILE:duct_test_postprocess>
)
set_tests_properties(duct_test_postprocess PROPERTIES
    LABELS unit
)

duct_add_gtest(duct_test_scene_renderer_unit
    SOURCES test_scene_renderer.cpp
    LIBS
        duct_core
        duct_resource
        duct_rhi
        duct_gpu_bridge
        duct_gpu_upload
        duct_ecs
        duct_scene
        duct_scene_renderer
    LABELS unit
)
add_custom_target(duct_test_scene_renderer
    DEPENDS duct_test_scene_renderer_unit
)
add_test(NAME duct_test_scene_renderer
    COMMAND $<TARGET_FILE:duct_test_scene_renderer_unit>
)
set_tests_properties(duct_test_scene_renderer PROPERTIES
    LABELS unit
)

duct_add_gtest(duct_test_depth_format_selection
    SOURCES test_depth_format_selection.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

duct_add_gtest(duct_test_culling_system
    SOURCES test_culling_system.cpp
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
    SOURCES test_scene_renderer_visibility.cpp
    LIBS
        duct_core
        duct_resource
        duct_rhi
        duct_gpu_bridge
        duct_gpu_upload
        duct_ecs
        duct_scene
        duct_scene_renderer
    LABELS unit
)

duct_add_gtest(duct_test_rhi_frame_resource
    SOURCES test_rhi_frame_resource.cpp
    LIBS
        duct_core
        duct_rhi
    LABELS unit
)

set(DUCT_TEST_RHI_TARGETS
    duct_test_rhi_types
    duct_test_rhi_adapter
    duct_test_rhi_device_lost
    duct_test_rhi_dispatch
    duct_test_rhi_resource_desc
    duct_test_rhi_bind_groups
    duct_test_rhi_shader_pipeline
    duct_test_rhi_indexed_draw
    duct_test_rhi_frame_resource
)

if(DUCT_RHI_ENABLE_D3D12)
    list(APPEND DUCT_TEST_RHI_TARGETS
        duct_test_d3d12_resource_state
        duct_test_d3d12_shader
        duct_test_d3d12_adapter
        duct_test_d3d12_dxc_blob
        duct_test_d3d12_frame_fence
        duct_test_d3d12_descriptor_pipeline
        duct_test_d3d12_device_lost_debug
    )
endif()

add_custom_target(duct_test_rhi
    DEPENDS ${DUCT_TEST_RHI_TARGETS}
)

string(JOIN "|" DUCT_TEST_RHI_CTEST_REGEX ${DUCT_TEST_RHI_TARGETS})
add_test(NAME duct_test_rhi
    COMMAND ${CMAKE_CTEST_COMMAND}
        --test-dir ${CMAKE_BINARY_DIR}
        --output-on-failure
        -R "^(${DUCT_TEST_RHI_CTEST_REGEX})$"
)
set_tests_properties(duct_test_rhi PROPERTIES
    LABELS "unit;rhi"
)
