duct_add_gtest(duct_test_scene_save_load_roundtrip
    SOURCES test_scene_save_load_roundtrip.cpp
    LIBS
    duct_core
    duct_ecs
    duct_scene
    duct_serialization
    LABELS "integration;editor"
)

duct_add_gtest(duct_test_editor_scene_binding
    SOURCES test_editor_scene_binding.cpp
    LIBS
    duct_editor_app
    duct_core
    duct_ecs
    duct_scene
    duct_serialization
    duct_test_shared
    LABELS "integration;editor"
)

if(WIN32)
    duct_add_gtest(duct_test_editor_startup_native_product
        SOURCES
            test_editor_startup_native_product.cpp
            ${PROJECT_SOURCE_DIR}/resources/windows/editor.manifest
        LIBS
            duct_editor_app
            duct_startup_presentation
            duct_core
        LABELS "integration;editor;editor_app;startup;no_window"
    )

    target_compile_definitions(duct_test_editor_startup_native_product PRIVATE
        DUCT_ENGINE_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/resources/engine"
    )
endif()
