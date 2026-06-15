duct_add_gtest(duct_test_inspector_panel
    SOURCES test_inspector_panel.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_camera
        duct_editor_framework
        duct_editor_panels
    LABELS "unit;editor_panels"
)
