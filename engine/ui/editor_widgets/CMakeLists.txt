find_package(imgui CONFIG REQUIRED)

add_library(duct_editor_widgets STATIC
    ${PROJECT_SOURCE_DIR}/extern/imguizmo/ImGuizmo.cpp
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
    gizmo_matrix_adapter.h
    gizmo_matrix_adapter.cpp
    editor_gizmo.h
    editor_gizmo.cpp
    editor_view_gizmo.h
    editor_view_gizmo.cpp
)

target_include_directories(duct_editor_widgets PUBLIC
    ${PROJECT_SOURCE_DIR}
)

# ImGuizmo headers are PRIVATE: they must never leak into the public interface.
# The extern/imguizmo directory is added here as a PRIVATE include so that
# editor_gizmo.cpp and editor_view_gizmo.cpp can #include "ImGuizmo.h".
# No other target sees this include path.
target_include_directories(duct_editor_widgets PRIVATE
    ${PROJECT_SOURCE_DIR}/extern/imguizmo
)

set_source_files_properties(${PROJECT_SOURCE_DIR}/extern/imguizmo/ImGuizmo.cpp
    PROPERTIES
        COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/wd4244;/wd4245>;$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>"
)

target_compile_features(duct_editor_widgets PUBLIC cxx_std_20)

target_link_libraries(duct_editor_widgets
    PUBLIC  duct_ui_runtime
            duct_imgui_theme
    PRIVATE duct_core
            duct_dgui
            imgui::imgui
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
    gizmo_matrix_adapter.h
    gizmo_matrix_adapter.cpp
    editor_gizmo.h
    editor_gizmo.cpp
    editor_view_gizmo.h
    editor_view_gizmo.cpp
)

source_group("extern/imguizmo" FILES
    ${PROJECT_SOURCE_DIR}/extern/imguizmo/ImGuizmo.cpp
)
