find_package(imgui CONFIG REQUIRED)

duct_add_gtest(duct_test_editor_surfaces
    SOURCES
        test_project_manager_surface.cpp
    LIBS
        duct_core
        duct_imgui_theme
        duct_ui_runtime
        duct_editor_surfaces
        imgui::imgui
    LABELS "unit;editor_surfaces"
)
