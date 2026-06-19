duct_add_gtest(duct_test_editor_scene_dirty
    SOURCES test_editor_scene_dirty.cpp
    LIBS
        duct_editor_app
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_project_paths
    SOURCES test_editor_project_paths.cpp
    LIBS
        duct_editor_app
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_viewport_camera
    SOURCES test_editor_viewport_camera.cpp
    LIBS
        duct_editor_app
        duct_scene
        duct_core
    LABELS "unit;editor_app"
)
