add_library(duct_editor_widgets STATIC
    editor_widgets.h
    editor_widgets.cpp
    duct_badge.h
    duct_badge.cpp
    duct_button.h
    duct_button.cpp
    duct_widget_action.h
    duct_widget_internal.h
    duct_widget_internal.cpp
    duct_status_pill.h
    duct_status_pill.cpp
    duct_shell_chrome.h
    duct_shell_chrome.cpp
    duct_window_chrome.h
    duct_window_chrome.cpp
    duct_compact_divider.h
    duct_compact_divider.cpp
    duct_pane_surface.h
    duct_pane_surface.cpp
    duct_dock_tab_style.h
    duct_dock_tab_style.cpp
    duct_dock_empty_state.h
    duct_dock_empty_state.cpp
    duct_raised_surface.h
    duct_raised_surface.cpp
    duct_inspector_section_header.h
    duct_inspector_section_header.cpp
    duct_tool_rail.h
    duct_tool_rail.cpp
    duct_tab_bar.h
    duct_tab_bar.cpp
    duct_toolbar.h
    duct_toolbar.cpp
    duct_panel_shell.h
    duct_panel_shell.cpp
    duct_feedback.h
    duct_feedback.cpp
    duct_project_card.h
    duct_project_card.cpp
    duct_project_widgets.h
    duct_project_widgets.cpp
    duct_viewport_chrome.h
    duct_viewport_chrome.cpp
    editor_viewport_rect.h
    editor_gizmo.h
    editor_gizmo.cpp
    editor_view_gizmo.h
    editor_view_gizmo.cpp
)

target_include_directories(duct_editor_widgets PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_editor_widgets PUBLIC cxx_std_20)

target_link_libraries(duct_editor_widgets
    PUBLIC  duct_ui_runtime
            duct_ui_theme
            duct_dgui
    PRIVATE duct_core
)

duct_set_target_warnings(duct_editor_widgets)
duct_target_precompiled_headers(duct_editor_widgets)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    editor_widgets.h
    editor_widgets.cpp
    duct_badge.h
    duct_badge.cpp
    duct_button.h
    duct_button.cpp
    duct_widget_action.h
    duct_widget_internal.h
    duct_widget_internal.cpp
    duct_status_pill.h
    duct_status_pill.cpp
    duct_shell_chrome.h
    duct_shell_chrome.cpp
    duct_window_chrome.h
    duct_window_chrome.cpp
    duct_compact_divider.h
    duct_compact_divider.cpp
    duct_pane_surface.h
    duct_pane_surface.cpp
    duct_dock_tab_style.h
    duct_dock_tab_style.cpp
    duct_dock_empty_state.h
    duct_dock_empty_state.cpp
    duct_raised_surface.h
    duct_raised_surface.cpp
    duct_inspector_section_header.h
    duct_inspector_section_header.cpp
    duct_tool_rail.h
    duct_tool_rail.cpp
    duct_tab_bar.h
    duct_tab_bar.cpp
    duct_toolbar.h
    duct_toolbar.cpp
    duct_panel_shell.h
    duct_panel_shell.cpp
    duct_feedback.h
    duct_feedback.cpp
    duct_project_card.h
    duct_project_card.cpp
    duct_project_widgets.h
    duct_project_widgets.cpp
    duct_viewport_chrome.h
    duct_viewport_chrome.cpp
    editor_viewport_rect.h
    editor_gizmo.h
    editor_gizmo.cpp
    editor_view_gizmo.h
    editor_view_gizmo.cpp
)
