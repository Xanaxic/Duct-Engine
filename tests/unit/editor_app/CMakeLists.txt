find_package(imgui CONFIG REQUIRED)

duct_add_gtest(duct_test_editor_project_paths
    SOURCES test_editor_project_paths.cpp
    LIBS
        duct_editor_app
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_bootstrap
    SOURCES test_editor_bootstrap.cpp
    LIBS
        duct_editor_app
        duct_editor_project
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_project_manager
    SOURCES test_project_manager.cpp
    LIBS
        duct_editor_app
        duct_editor_project
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_project_manager_dialogs
    SOURCES test_project_manager_dialogs.cpp
    LIBS
        duct_editor_app
        duct_platform
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_project_manager_surface_adapter
    SOURCES test_project_manager_surface_adapter.cpp
    LIBS
        duct_editor_app
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_project_manager_visual_preview_layout
    SOURCES test_project_manager_visual_preview_layout.cpp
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

duct_add_gtest(duct_test_editor_shortcuts
    SOURCES test_editor_shortcuts.cpp
    LIBS
        duct_editor_app
        duct_application
        duct_platform
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_chrome_controller
    SOURCES test_editor_chrome_controller.cpp
    LIBS
        duct_editor_app
        duct_platform
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_scene_file_io
    SOURCES test_editor_scene_file_io.cpp
    LIBS
        duct_editor_app
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_scene_document
    SOURCES test_editor_scene_document.cpp
    LIBS
        duct_editor_app
        duct_scene
        duct_ecs
        duct_core
        duct_test_shared
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_scene_document_controller
    SOURCES test_editor_scene_document_controller.cpp
    LIBS
        duct_editor_app
        duct_scene
        duct_ecs
        duct_core
        duct_test_shared
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_scene_document_source
    SOURCES test_editor_scene_document_source.cpp
    LIBS
        duct_editor_app
        duct_scene
        duct_ecs
        duct_core
        duct_test_shared
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_workbench
    SOURCES test_editor_workbench.cpp
    LIBS
        duct_editor_app
        duct_editor_project
        duct_scene
        duct_ecs
        duct_platform
        duct_core
        imgui::imgui
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_pending_close_surface
    SOURCES test_editor_pending_close_surface.cpp
    LIBS
        duct_editor_app
        duct_core
        imgui::imgui
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_ui_runtime_assets
    SOURCES test_editor_ui_runtime_assets.cpp
    LIBS
        duct_editor_app
        duct_imgui_backend
        duct_imgui_theme
        duct_rhi
        duct_ui_runtime
        imgui::imgui
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_interactive_resize_controller
    SOURCES test_editor_interactive_resize_controller.cpp
    LIBS
        duct_editor_app
        duct_core
    LABELS "unit;editor_app"
)

duct_add_gtest(duct_test_editor_project_session
    SOURCES test_editor_project_session.cpp
    LIBS
        duct_core
        duct_editor_framework
    LABELS unit
)
