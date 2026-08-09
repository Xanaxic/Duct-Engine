duct_add_gtest(duct_test_editor_widgets
    SOURCES
        test_duct_button_compile.cpp
        test_duct_select.cpp
        test_duct_dock_tab_style.cpp
        test_duct_secondary_window_chrome.cpp
        test_duct_workspace_tab_strip.cpp
        test_duct_inspector_section_header.cpp
        test_duct_pane_surface.cpp
        test_duct_tool_rail.cpp
        test_duct_toolbar_state.cpp
    LIBS
        duct_core
        duct_ui_theme
        duct_ui_runtime
        duct_editor_widgets
    LABELS "unit;editor_widgets"
)
