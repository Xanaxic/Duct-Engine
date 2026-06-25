find_package(imgui CONFIG REQUIRED)

duct_add_gtest(duct_test_ui_runtime
    SOURCES test_ui_runtime.cpp
    LIBS
        duct_core
        duct_imgui_backend
        duct_imgui_theme
        duct_ui_runtime
        imgui::imgui
    LABELS "unit;ui_runtime"
)
