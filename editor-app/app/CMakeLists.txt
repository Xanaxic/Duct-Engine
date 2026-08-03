find_package(imgui CONFIG REQUIRED)

set(DUCT_EDITOR_APP_SOURCES
    bootstrap/editor_app.h
    bootstrap/editor_app_internal.h
    bootstrap/editor_app.cpp
    bootstrap/editor_bootstrap.h
    bootstrap/editor_bootstrap.cpp
    bootstrap/editor_project_paths.h
    bootstrap/editor_project_paths.cpp
    bootstrap/editor_startup_gates.h
    bootstrap/editor_startup_gates.cpp
    startup/editor_startup_visual_spec.h
    startup/editor_startup_visual_spec.cpp
    startup/editor_startup_session.h
    startup/editor_startup_session_internal.h
    startup/editor_startup_session.cpp
    manager/project_manager_controller.h
    manager/project_manager_controller.cpp
    manager/project_manager_dialogs.h
    manager/project_manager_dialogs.cpp
    manager/project_manager/product/project_manager_product_content.h
    manager/project_manager/product/project_manager_product_content.cpp
    manager/project_manager/product/project_manager_scan_operation.h
    manager/project_manager/product/project_manager_scan_operation.cpp
    manager/project_manager/product/project_manager_product_session.h
    manager/project_manager/product/project_manager_product_session.cpp
    manager/project_manager/product/project_manager_product_session_actions.cpp
    manager/project_manager/product/project_manager_product_session_dialog.cpp
    manager/project_manager/product/project_manager_product_session_scan.cpp
    manager/project_manager/project_manager_finalized_action_queue.h
    manager/project_manager/project_manager_finalized_action_queue.cpp
    manager/project_manager/preview/project_manager_preview_scenarios.h
    manager/project_manager/preview/project_manager_preview_scenarios.cpp
    manager/project_manager/mock/project_manager_mock_catalog.h
    manager/project_manager/mock/project_manager_mock_catalog.cpp
    manager/project_manager/mock/project_manager_mock_intent_handler.h
    manager/project_manager/mock/project_manager_mock_intent_handler.cpp
    manager/project_manager_render_path.h
    manager/project_manager_render_path.cpp
    manager/project_manager_surface_route.h
    manager/project_manager_surface_route.cpp
    render/editor_product_ui_backend.h
    render/editor_product_ui_backend.cpp
    render/editor_product_ui_host.h
    render/editor_product_ui_host.cpp
    render/editor_ui_frame_session.h
    render/editor_ui_frame_session.cpp
    render/editor_interactive_resize_controller.h
    render/editor_interactive_resize_controller.cpp
    render/editor_ui_runtime_assets.h
    render/editor_ui_runtime_assets.cpp
    render/editor_render_path.h
    render/editor_render_path.cpp
    preview/editor_ui_preview_layout.h
    preview/editor_ui_preview_layout.cpp
    preview/editor_ui_preview_capture.h
    preview/editor_ui_preview_capture.cpp
    preview/editor_ui_preview_scenarios.h
    preview/editor_ui_preview_scenarios.cpp
    preview/editor_ui_preview_asset_browser.h
    preview/editor_ui_preview_asset_browser.cpp
    preview/editor_ui_preview_work_tray.h
    preview/editor_ui_preview_work_tray.cpp
    preview/editor_ui_preview_animation.h
    preview/editor_ui_preview_animation.cpp
    preview/editor_ui_preview_profiler.h
    preview/editor_ui_preview_profiler.cpp
    preview/editor_ui_preview_material.h
    preview/editor_ui_preview_material.cpp
    preview/editor_ui_preview_viewport.h
    preview/editor_ui_preview_viewport.cpp
    preview/editor_ui_preview_scale.h
    preview/editor_ui_preview_scale.cpp
    preview/editor_ui_preview_status_bar.h
    preview/editor_ui_preview_status_bar.cpp
    preview/editor_ui_preview_theme.h
    preview/editor_ui_preview_theme.cpp
    preview/editor_ui_preview_typography.h
    preview/editor_ui_preview_typography.cpp
    preview/editor_ui_preview_session.h
    preview/editor_ui_preview_workspace.h
    preview/editor_ui_preview_workspace.cpp
    preview/editor_ui_preview_surface.h
    preview/editor_ui_preview_surface.cpp
    workbench/editor_workbench.h
    workbench/editor_workbench.cpp
    workbench/command/editor_command_router.h
    workbench/command/editor_command_router.cpp
    workbench/command/editor_shortcuts.h
    workbench/command/editor_shortcuts.cpp
    workbench/document/editor_scene_binding.h
    workbench/document/editor_scene_binding.cpp
    workbench/document/editor_scene_file_io.h
    workbench/document/editor_scene_file_io.cpp
    workbench/document/editor_scene_document.h
    workbench/document/editor_scene_document.cpp
    workbench/document/editor_document_controller.h
    workbench/document/editor_document_controller.cpp
    workbench/document/editor_scene_document_controller.h
    workbench/document/editor_scene_document_controller.cpp
    workbench/document/editor_scene_document_source.h
    workbench/document/editor_scene_document_source.cpp
    workbench/document/editor_dirty_document_state.h
    workbench/document/editor_pending_close_surface.h
    workbench/document/editor_pending_close_surface.cpp
    workbench/settings/editor_settings_controller.h
    workbench/settings/editor_settings_controller.cpp
    workbench/viewport/editor_viewport_camera.h
    workbench/viewport/editor_viewport_camera.cpp
    workbench/viewport/editor_viewport_controller.h
    workbench/viewport/editor_viewport_controller.cpp
)

add_library(duct_editor_app STATIC
    ${DUCT_EDITOR_APP_SOURCES}
)

target_include_directories(duct_editor_app PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_editor_app PUBLIC cxx_std_20)

# duct_editor_app is the only library in the editor stack that may depend on
# duct_application.  All other editor libs (panels, widgets, etc.) must NOT.
target_link_libraries(duct_editor_app
    PUBLIC  duct_application
            duct_render_runtime
            duct_render_overlays
            duct_editor_panels
    PRIVATE duct_core
            duct_jobs
            duct_editor_framework
            duct_editor_tools
            duct_editor_project
            duct_editor_widgets
            duct_editor_surfaces
            duct_dgui
            duct_platform
            duct_ui_theme
            duct_imgui_backend
            # Dev-only app-local Editor UI preview. Source access is checker-confined to the
            # exact preview surface translation unit and will be removed after DGUI migration.
            imgui::imgui
            duct_render_pipeline_forward_runtime_provider
            duct_ui_runtime
            duct_shader_system
            duct_startup_presentation
)

duct_set_target_warnings(duct_editor_app)
duct_target_precompiled_headers(duct_editor_app)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    ${DUCT_EDITOR_APP_SOURCES}
)
