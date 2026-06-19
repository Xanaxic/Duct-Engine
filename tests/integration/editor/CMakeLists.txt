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
