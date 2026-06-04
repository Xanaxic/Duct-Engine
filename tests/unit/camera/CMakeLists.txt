duct_add_gtest(duct_test_camera_system
    SOURCES test_camera_system.cpp
    LIBS
    duct_core
    duct_ecs
    duct_scene
    duct_camera
    LABELS unit
)
