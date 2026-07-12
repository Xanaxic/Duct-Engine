duct_add_gtest(duct_test_editor_panels
    SOURCES test_editor_panels.cpp
    LIBS
        duct_editor_panels
        duct_dgui
        duct_ui_runtime
        duct_ui_theme
        duct_scene
        duct_ecs
        duct_camera
        duct_core
    LABELS "unit;editor_panels"
)
