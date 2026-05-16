add_executable(duct_test_asset_to_frame_e2e
    test_asset_to_frame_e2e.cpp
)

target_link_libraries(duct_test_asset_to_frame_e2e PRIVATE
    duct_core
    duct_resource
    duct_ecs
    duct_scene
    duct_camera
    duct_scene_renderer
    duct_gpu_bridge
    duct_gpu_upload
    duct_test_shared
)

duct_set_target_warnings(duct_test_asset_to_frame_e2e)

add_test(NAME duct_test_asset_to_frame_e2e COMMAND duct_test_asset_to_frame_e2e)
set_tests_properties(duct_test_asset_to_frame_e2e PROPERTIES LABELS "integration;asset_to_frame")
