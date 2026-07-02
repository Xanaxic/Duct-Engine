add_library(duct_editor_app STATIC
    editor_app.h
    editor_app.cpp
    editor_bootstrap.h
    editor_bootstrap.cpp
    editor_product_ui_backend.h
    editor_product_ui_backend.cpp
    project_launcher.h
    project_launcher.cpp
    project_launcher_dialogs.h
    project_launcher_dialogs.cpp
    project_launcher_render_path.h
    project_launcher_render_path.cpp
    editor_imgui_frame_scope.h
    editor_imgui_frame_scope.cpp
    editor_ui_runtime_assets.h
    editor_ui_runtime_assets.cpp
    editor_scene_binding.h
    editor_scene_binding.cpp
    editor_scene_file_io.h
    editor_scene_file_io.cpp
    editor_scene_document.h
    editor_scene_document.cpp
    editor_scene_document_controller.h
    editor_scene_document_controller.cpp
    editor_scene_document_source.h
    editor_scene_document_source.cpp
    editor_pending_close_surface.h
    editor_pending_close_surface.cpp
    editor_chrome_controller.h
    editor_chrome_controller.cpp
    editor_project_paths.h
    editor_project_paths.cpp
    editor_shortcuts.h
    editor_shortcuts.cpp
    editor_viewport_camera.h
    editor_viewport_camera.cpp
    editor_workbench.h
    editor_workbench.cpp
    editor_render_path.h
    editor_render_path.cpp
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
            duct_editor_framework
            duct_editor_tools
            duct_editor_project
            duct_editor_widgets
            duct_dgui
            duct_platform
            duct_imgui_theme
            duct_imgui_backend
            duct_render_pipeline_forward_runtime_provider
            duct_ui_runtime
            duct_shader_system
)

duct_set_target_warnings(duct_editor_app)
duct_target_precompiled_headers(duct_editor_app)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    editor_app.h
    editor_app.cpp
    editor_bootstrap.h
    editor_bootstrap.cpp
    editor_product_ui_backend.h
    editor_product_ui_backend.cpp
    project_launcher.h
    project_launcher.cpp
    project_launcher_dialogs.h
    project_launcher_dialogs.cpp
    project_launcher_render_path.h
    project_launcher_render_path.cpp
    editor_imgui_frame_scope.h
    editor_imgui_frame_scope.cpp
    editor_ui_runtime_assets.h
    editor_ui_runtime_assets.cpp
    editor_scene_binding.h
    editor_scene_binding.cpp
    editor_scene_file_io.h
    editor_scene_file_io.cpp
    editor_scene_document.h
    editor_scene_document.cpp
    editor_scene_document_controller.h
    editor_scene_document_controller.cpp
    editor_scene_document_source.h
    editor_scene_document_source.cpp
    editor_pending_close_surface.h
    editor_pending_close_surface.cpp
    editor_chrome_controller.h
    editor_chrome_controller.cpp
    editor_project_paths.h
    editor_project_paths.cpp
    editor_shortcuts.h
    editor_shortcuts.cpp
    editor_viewport_camera.h
    editor_viewport_camera.cpp
    editor_workbench.h
    editor_workbench.cpp
    editor_render_path.h
    editor_render_path.cpp
)
