find_package(imgui CONFIG REQUIRED)

duct_add_gtest(duct_test_imgui_theme
    SOURCES test_imgui_theme.cpp
    LIBS
        duct_core
        duct_imgui_theme
        imgui::imgui
    LABELS unit
)
