duct_add_gtest(duct_bench_scene_capture
    SOURCES bench_scene_capture.cpp allocation_probe.cpp
    LIBS duct_render_pipeline_forward duct_camera duct_jobs
    LABELS benchmark
)

if(DUCT_ENABLE_GPU_TESTS)
    find_package(SDL3 CONFIG REQUIRED)
    find_package(Stb REQUIRED)
    foreach(backend IN ITEMS vulkan d3d12)
        if(backend STREQUAL "d3d12" AND NOT DUCT_RHI_ENABLE_D3D12)
            continue()
        endif()
        set(comparison_target duct_bench_real_model_comparison_${backend})
        duct_add_gtest(${comparison_target}
            SOURCES ../../integration/rendering/test_gpu_real_model_e2e.cpp
            LIBS duct_editor_app duct_asset_importer_core duct_asset_database
                 duct_scene_renderer duct_render_residency duct_gpu_upload duct_camera
                 SDL3::SDL3 duct_rhi_dispatch
            LABELS "benchmark;gpu;window;${backend};real-content;comparison")
        target_include_directories(${comparison_target} SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
        target_compile_options(${comparison_target} PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/bigobj>")
        target_compile_definitions(${comparison_target} PRIVATE
            DUCT_FORWARD_REAL_MODEL_GOLDEN=1
            DUCT_REAL_MODEL_COMPARISON=1
            DUCT_GLTF_SAMPLE_ASSETS_DIR="${CMAKE_BINARY_DIR}/test_data/gltf_samples"
            DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
            DUCT_ENGINE_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/engine"
            DUCT_REAL_MODEL_COMPARISON_DIR="${PROJECT_SOURCE_DIR}/build/verification/R0/capture")
        if(backend STREQUAL "d3d12")
            target_compile_definitions(${comparison_target} PRIVATE DUCT_D3D12_REAL_MODEL_E2E=1)
        endif()
    endforeach()

    add_executable(duct_bench_gpu_frame_timing bench_gpu_frame_timing.cpp)
    target_link_libraries(duct_bench_gpu_frame_timing PRIVATE
        duct_application duct_scene duct_camera duct_resource duct_asset_importer_core duct_asset_database
        duct_scene_renderer duct_render_pipeline_forward)
    target_compile_definitions(duct_bench_gpu_frame_timing PRIVATE
        DUCT_REFLECTION_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/data/reflection_probes"
        DUCT_GLTF_SAMPLE_ASSETS_DIR="${CMAKE_BINARY_DIR}/test_data/gltf_samples"
        DUCT_ENGINE_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/engine")
    duct_set_target_warnings(duct_bench_gpu_frame_timing)
    duct_configure_test_runtime_dlls(duct_bench_gpu_frame_timing)
    foreach(backend IN ITEMS vulkan d3d12)
        if(backend STREQUAL "d3d12" AND NOT DUCT_RHI_ENABLE_D3D12)
            continue()
        endif()
        duct_add_runtime_test(duct_bench_gpu_frame_timing duct_bench_gpu_frame_timing_${backend}
            --backend ${backend} --width 1920 --height 1080
            --out "${CMAKE_BINARY_DIR}/verification/gpu_frame_timing_${backend}.csv")
        set_tests_properties(duct_bench_gpu_frame_timing_${backend} PROPERTIES
            LABELS "benchmark;gpu;window;${backend}" SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)
        foreach(extent IN ITEMS "1920x1080" "2560x1440" "3840x2160")
            string(REPLACE "x" ";" dimensions "${extent}")
            list(GET dimensions 0 width)
            list(GET dimensions 1 height)
            set(case duct_bench_gpu_frame_timing_local_lights_${backend}_${extent})
            duct_add_runtime_test(duct_bench_gpu_frame_timing ${case}
                --sample Sponza --backend ${backend} --width ${width} --height ${height}
                --local-light-sweep on --cpu-work on --cpu-scopes on
                --out "${PROJECT_SOURCE_DIR}/build/verification/local-lighting/06/bench/${backend}/${extent}.csv")
            set_tests_properties(${case} PROPERTIES
                LABELS "benchmark;gpu;window;local-lighting;${backend}"
                SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)
        endforeach()
        set(case duct_bench_gpu_frame_timing_local_lights_${backend}_four_views)
        duct_add_runtime_test(duct_bench_gpu_frame_timing ${case}
            --sample Sponza --backend ${backend} --width 3840 --height 2160 --views 4
            --local-light-sweep on --cpu-work on --cpu-scopes on
            --out "${PROJECT_SOURCE_DIR}/build/verification/local-lighting/06/bench/${backend}/four-views.csv")
        set_tests_properties(${case} PROPERTIES
            LABELS "benchmark;gpu;window;local-lighting;${backend}" SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)
    endforeach()
endif()
