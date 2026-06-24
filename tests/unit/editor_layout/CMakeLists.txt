find_package(imgui CONFIG REQUIRED)

duct_add_gtest(duct_test_editor_layout
    SOURCES test_editor_layout.cpp
    LIBS
        duct_core
        duct_editor_framework
        imgui::imgui
    LABELS unit
)
