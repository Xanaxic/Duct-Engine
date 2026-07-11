duct_add_gtest(duct_test_editor_surfaces
    SOURCES
        test_project_manager_surface.cpp
    LIBS
        duct_core
        duct_ui_theme
        duct_ui_runtime
        duct_editor_surfaces
    LABELS "unit;editor_surfaces"
)
