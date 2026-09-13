find_package(SDL3 CONFIG REQUIRED)

if(DUCT_ENABLE_GPU_TESTS)
    set(DUCT_APPLICATION_GPU_TEST_DISABLED 0)
else()
    set(DUCT_APPLICATION_GPU_TEST_DISABLED 1)
endif()

duct_add_gtest(duct_test_application_backend_selection_gpu
    SOURCES test_application_backend_selection_gpu.cpp
    LIBS
        duct_application
        duct_core
        duct_platform
        duct_rhi
        SDL3::SDL3
    LABELS "integration;application;gpu;window"
    PROPERTIES
        DISABLED ${DUCT_APPLICATION_GPU_TEST_DISABLED}
)

if(WIN32)
    duct_add_gtest(duct_test_application_startup_handoff_gpu
        SOURCES test_application_startup_handoff_gpu.cpp
        LIBS
            duct_application
            duct_core
            duct_platform
            duct_rhi
            SDL3::SDL3
        LABELS "integration;application;gpu;window;startup"
        PROPERTIES
            DISABLED ${DUCT_APPLICATION_GPU_TEST_DISABLED}
    )

    duct_add_gtest(duct_test_editor_render_path_startup_failure_gpu
        SOURCES test_editor_render_path_startup_failure_gpu.cpp
        LIBS
            duct_editor_app
            duct_application
            duct_core
            duct_platform
            duct_rhi
            SDL3::SDL3
        LABELS "integration;application;gpu;window;startup"
        PROPERTIES
            DISABLED ${DUCT_APPLICATION_GPU_TEST_DISABLED}
    )

    target_compile_definitions(duct_test_editor_render_path_startup_failure_gpu PRIVATE
        DUCT_ENGINE_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/engine"
    )
endif()

if(WIN32 AND DUCT_RHI_ENABLE_D3D12)
    foreach(application_gpu_target IN ITEMS
            duct_test_application_backend_selection_gpu
            duct_test_application_startup_handoff_gpu)
        target_compile_definitions(${application_gpu_target} PRIVATE
            DUCT_TEST_APPLICATION_D3D12_PRESENT_READY=1
        )
    endforeach()
endif()
