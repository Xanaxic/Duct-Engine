duct_add_gtest(duct_bench_scene_capture
    SOURCES bench_scene_capture.cpp allocation_probe.cpp
    LIBS duct_render_pipeline_forward duct_camera duct_jobs duct_test_shared
    LABELS benchmark
)
