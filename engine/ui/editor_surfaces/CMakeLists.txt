# engine/ui/editor_surfaces — Shared stateless editor surface drawing
#
# Layer ~L8. Provides stateless editor surfaces consumed by product paths
# (editor-app). Holds zero persistent business state; callers build view models
# and handle returned typed intents.
#
# Depends downward on: duct_ui_runtime, duct_dgui, duct_ui_theme,
# duct_editor_widgets, duct_core.
# No application/platform/controller deps.

add_library(duct_editor_surfaces STATIC
    editor_ui_key.h
    editor_surface_availability.h
    editor_surface_availability.cpp
    editor_asset_browser_model.h
    editor_asset_browser_model.cpp
    editor_asset_browser_surface.h
    editor_asset_browser_surface.cpp
    editor_work_tray_layout.h
    editor_work_tray_layout.cpp
    editor_work_tray_surface.h
    editor_work_tray_surface.cpp
    editor_work_tray_region_surface.h
    editor_work_tray_region_surface.cpp
    editor_console_surface.h
    editor_console_surface.cpp
    editor_output_log_surface.h
    editor_output_log_surface.cpp
    editor_scene_tool.h
    editor_inspector_surface.h
    editor_inspector_surface.cpp
    editor_scene_hierarchy_surface.h
    editor_scene_hierarchy_surface.cpp
    editor_scene_context_deck_surface.h
    editor_scene_context_deck_surface.cpp
    editor_toolbox_pane_surface.h
    editor_toolbox_pane_surface.cpp
    editor_scene_viewport_surface.h
    editor_scene_viewport_surface.cpp
    editor_scene_viewport_pane_surface.h
    editor_scene_viewport_pane_surface.cpp
    editor_scene_workspace_surface.h
    editor_scene_workspace_surface.cpp
    editor_status_bar_surface.h
    editor_status_bar_surface.cpp
    editor_workspace_layout.h
    editor_workspace_layout.cpp
    editor_workspace_shell_surface.h
    editor_workspace_shell_surface.cpp
    editor_workspace_surface.h
    editor_workspace_surface.cpp
    editor_workspace_host_surface.h
    editor_workspace_host_surface.cpp
    editor_workspace_empty_surface.h
    editor_workspace_empty_surface.cpp
    editor_context_toolbar_surface.h
    editor_context_toolbar_surface.cpp
    editor_global_toolbar_surface.h
    editor_global_toolbar_surface.cpp
    editor_animation_workspace_surface.h
    editor_animation_workspace_surface.cpp
    editor_profiler_workspace_surface.h
    editor_profiler_workspace_surface.cpp
    editor_material_workspace_surface.h
    editor_material_workspace_surface.cpp
    editor_workspace_page.h
    project_manager_responsive.h
    project_manager_responsive.cpp
    project_manager_surface_actions_internal.h
    project_manager_surface_actions_internal.cpp
    project_manager_surface_intent.h
    project_manager_surface_model.h
    project_manager_surface_model.cpp
    project_list_projection_internal.h
    project_list_projection_internal.cpp
    project_manager_surface_layout.h
    project_manager_surface_layout.cpp
    project_manager_surface_style.h
    project_manager_surface_style.cpp
    project_manager_surface_runtime.h
    project_manager_surface_runtime.cpp
    project_manager_surface_controls.h
    project_manager_surface_controls_internal.h
    project_manager_surface_controls.cpp
    project_manager_surface_controls_projects.cpp
    project_manager_surface_controls_templates.cpp
    project_manager_surface_controls_shell.cpp
    project_manager_surface_internal.h
    project_manager_surface_shared.cpp
    project_manager_surface_settings.cpp
    project_manager_surface_new_project.cpp
    project_manager_surface_save_template.cpp
    project_manager_surface_confirmation.cpp
    project_manager_surface_feedback.cpp
    project_manager_surface_shell.cpp
    project_manager_surface_projects.cpp
    project_manager_surface_templates.cpp
    project_manager_surface.h
    project_manager_surface.cpp
)

target_include_directories(duct_editor_surfaces PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_editor_surfaces PUBLIC cxx_std_20)

target_link_libraries(duct_editor_surfaces
    PUBLIC  duct_ui_runtime
            duct_dgui
            duct_ui_theme
            duct_editor_widgets
    PRIVATE duct_core
)

duct_set_target_warnings(duct_editor_surfaces)
