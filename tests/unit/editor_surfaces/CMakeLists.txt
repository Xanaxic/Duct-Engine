duct_add_gtest(duct_test_editor_surfaces
    SOURCES
        test_editor_animation_workspace_surface_contract.cpp
        test_editor_asset_browser_model_contract.cpp
        test_editor_asset_browser_surface_contract.cpp
        test_editor_context_toolbar_contract.cpp
        test_editor_global_toolbar_contract.cpp
        test_editor_inspector_surface_contract.cpp
        test_editor_material_workspace_surface_contract.cpp
        test_editor_pane_surface_contracts.cpp
        test_editor_profiler_workspace_surface_contract.cpp
        test_editor_scene_hierarchy_contract.cpp
        test_editor_scene_context_deck_contract.cpp
        test_editor_scene_viewport_surface_contract.cpp
        test_editor_scene_viewport_pane_surface.cpp
        test_editor_status_bar_surface_contract.cpp
        test_editor_workspace_host_surface.cpp
        test_editor_work_tray_surface_contract.cpp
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
