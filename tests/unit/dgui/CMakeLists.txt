find_package(imgui CONFIG REQUIRED)

duct_add_gtest(duct_test_dgui
    SOURCES
        test_dgui_style.cpp
        test_dgui_layout.cpp
        test_dgui_frame_stats.cpp
        test_dgui_visual_budget.cpp
        test_dgui_draw_contracts.cpp
        test_dgui_widgets.cpp
    LIBS
        duct_core
        duct_imgui_theme
        duct_ui_runtime
        duct_dgui
        imgui::imgui
    LABELS "unit;dgui"
)
