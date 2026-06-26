find_package(imgui CONFIG REQUIRED)

duct_add_gtest(duct_test_editor_widgets
    SOURCES
        test_duct_button_compile.cpp
        test_duct_toolbar_state.cpp
        test_certified_product_widgets.cpp
    LIBS
        duct_core
        duct_imgui_theme
        duct_ui_runtime
        duct_editor_widgets
        imgui::imgui
    LABELS "unit;editor_widgets"
)
