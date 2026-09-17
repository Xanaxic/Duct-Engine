duct_add_gtest(duct_test_render_path_factory
    SOURCES test_render_path_factory.cpp
    LIBS
        duct_application
        duct_core
    LABELS "unit;application"
)

duct_add_gtest(duct_test_application_backend_selection
    SOURCES test_rendering_backend_selection.cpp
    LIBS
        duct_application
        duct_core
        duct_platform
        duct_rhi
    LABELS "unit;application"
)

duct_add_gtest(duct_test_startup_transaction
    SOURCES test_startup_transaction.cpp
    LIBS
        duct_application
        duct_core
    LABELS "unit;application;startup"
)

duct_add_gtest(duct_test_startup_handoff
    SOURCES test_startup_handoff.cpp
    LIBS
        duct_application
        duct_core
        duct_platform
    LABELS "unit;application;startup"
)

duct_add_gtest(duct_test_application_render_path
    SOURCES test_application_render_path_lifecycle.cpp
    LIBS
        duct_application
        duct_render_core
        duct_render_runtime
        duct_frame_graph
        duct_gpu_runtime
        duct_shader_system
        duct_render_pipeline_forward_runtime_provider
        duct_resource
        duct_ecs
        duct_scene
        duct_camera
        duct_jobs
        duct_rhi
        duct_core
    LABELS "unit;application"
)
target_compile_definitions(duct_test_application_render_path PRIVATE
    DUCT_SHADER_PACKAGE_ROOT="${PROJECT_SOURCE_DIR}/shaders"
    DUCT_ENGINE_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/engine"
)

duct_add_gtest(duct_test_event_routing
    SOURCES test_event_routing.cpp
    LIBS
        duct_application
        duct_platform
        duct_core
    LABELS "unit;application"
)

duct_add_gtest(duct_test_window_resize_coalescer
    SOURCES test_window_resize_coalescer.cpp
    LIBS
        duct_application
        duct_platform
        duct_core
    LABELS "unit;application"
)

duct_add_gtest(duct_test_engine_builtin_resources
    SOURCES test_engine_builtin_resources.cpp
    LIBS
        duct_application
        duct_resource
        duct_core
    LABELS "unit;application"
)
target_compile_definitions(duct_test_engine_builtin_resources PRIVATE
    DUCT_ENGINE_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/engine"
)

duct_add_gtest(duct_test_application_resource_root
    SOURCES test_application_resource_root.cpp
    LIBS
        duct_application
        duct_platform
        duct_core
    LABELS "unit;application"
)
target_compile_definitions(duct_test_application_resource_root PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)
