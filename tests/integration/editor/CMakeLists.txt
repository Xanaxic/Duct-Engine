duct_add_gtest(duct_test_scene_save_load_roundtrip
    SOURCES test_scene_save_load_roundtrip.cpp
    LIBS
    duct_core
    duct_ecs
    duct_scene
    duct_serialization
    LABELS "integration;editor"
)
