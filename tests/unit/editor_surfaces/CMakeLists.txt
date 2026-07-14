duct_add_gtest(duct_test_editor_surfaces
    SOURCES
        test_project_manager_surface.cpp
        test_project_manager_visual_preview_controls.cpp
        test_project_manager_visual_preview_intent.cpp
        test_project_manager_visual_preview_model.cpp
        test_project_manager_visual_preview_style.cpp
    LIBS
        duct_core
        duct_ui_theme
        duct_ui_runtime
        duct_editor_surfaces
    LABELS "unit;editor_surfaces"
)

duct_add_gtest(duct_test_project_manager_visual_preview_layout
    SOURCES
        test_project_manager_visual_preview_layout.cpp
    LIBS
        duct_core
        duct_editor_surfaces
    LABELS "unit;editor_surfaces"
)
