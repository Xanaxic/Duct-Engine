duct_add_gtest(duct_test_asset_to_frame_e2e
    SOURCES test_asset_to_frame_e2e.cpp
    LIBS
    duct_core
    duct_resource
    duct_ecs
    duct_scene
    duct_camera
    duct_scene_renderer
    duct_render_residency
    duct_gpu_runtime
    duct_gpu_upload
    LABELS "integration;asset_to_frame"
)
