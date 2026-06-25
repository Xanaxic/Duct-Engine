find_package(imgui CONFIG REQUIRED)

duct_add_gtest(duct_test_editor_project
    SOURCES
        test_editor_project.cpp
        test_project_index.cpp
    LIBS
        duct_core
        duct_scene
        duct_serialization
        duct_editor_framework
        duct_editor_project
        imgui::imgui
    LABELS unit
)
