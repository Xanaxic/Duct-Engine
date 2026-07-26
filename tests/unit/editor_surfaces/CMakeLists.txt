duct_add_gtest(duct_test_editor_surfaces
    SOURCES
        test_project_manager_surface_controls.cpp
        test_project_manager_surface_intent.cpp
        test_project_manager_surface_model.cpp
        test_project_manager_surface_projection.cpp
        test_project_manager_surface_style.cpp
    LIBS
        duct_core
        duct_ui_theme
        duct_ui_runtime
        duct_editor_surfaces
    LABELS "unit;editor_surfaces"
)
target_compile_definitions(duct_test_editor_surfaces
    PRIVATE DUCT_REPO_ROOT="${PROJECT_SOURCE_DIR}"
)

duct_add_gtest(duct_test_project_manager_surface_layout
    SOURCES
        test_project_manager_surface_layout.cpp
    LIBS
        duct_core
        duct_editor_surfaces
    LABELS "unit;editor_surfaces"
)
