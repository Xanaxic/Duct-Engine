add_executable(dgui_lab
    main.cpp
    dgui_lab_app_state.h
    dgui_lab_app_state.cpp
    dgui_lab_render_path.h
    dgui_lab_render_path.cpp
    runtime/dgui_lab_runtime_host.h
    runtime/dgui_lab_runtime_host.cpp
    runtime/dgui_lab_router.h
    runtime/dgui_lab_router.cpp
    windows/dgui_lab_control_window.h
    windows/dgui_lab_control_window.cpp
    windows/diagnostics_window.h
    windows/diagnostics_window.cpp
    windows/dgui_foundation_window.h
    windows/dgui_foundation_window.cpp
    windows/dgui_quality_matrix_window.h
    windows/dgui_quality_matrix_window.cpp
    windows/dialog_feedback_matrix_window.h
    windows/dialog_feedback_matrix_window.cpp
    windows/theme_gallery_window.h
    windows/theme_gallery_window.cpp
    windows/button_gallery_window.h
    windows/button_gallery_window.cpp
    windows/icon_gallery_window.h
    windows/icon_gallery_window.cpp
    windows/toolbar_gallery_window.h
    windows/toolbar_gallery_window.cpp
    windows/panel_shell_matrix_window.h
    windows/panel_shell_matrix_window.cpp
    windows/viewport_chrome_matrix_window.h
    windows/viewport_chrome_matrix_window.cpp
)

target_include_directories(dgui_lab PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(dgui_lab PRIVATE cxx_std_20)

target_link_libraries(dgui_lab
    PRIVATE duct_application
            duct_core
            duct_imgui_backend
            duct_imgui_theme
            duct_ui_runtime
            duct_dgui
            duct_editor_widgets
)

duct_set_target_warnings(dgui_lab)
duct_target_precompiled_headers(dgui_lab)
duct_copy_runtime_dlls(dgui_lab)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    main.cpp
    dgui_lab_app_state.h
    dgui_lab_app_state.cpp
    dgui_lab_render_path.h
    dgui_lab_render_path.cpp
    runtime/dgui_lab_runtime_host.h
    runtime/dgui_lab_runtime_host.cpp
    runtime/dgui_lab_router.h
    runtime/dgui_lab_router.cpp
    windows/dgui_lab_control_window.h
    windows/dgui_lab_control_window.cpp
    windows/diagnostics_window.h
    windows/diagnostics_window.cpp
    windows/dgui_foundation_window.h
    windows/dgui_foundation_window.cpp
    windows/dgui_quality_matrix_window.h
    windows/dgui_quality_matrix_window.cpp
    windows/dialog_feedback_matrix_window.h
    windows/dialog_feedback_matrix_window.cpp
    windows/theme_gallery_window.h
    windows/theme_gallery_window.cpp
    windows/button_gallery_window.h
    windows/button_gallery_window.cpp
    windows/icon_gallery_window.h
    windows/icon_gallery_window.cpp
    windows/toolbar_gallery_window.h
    windows/toolbar_gallery_window.cpp
    windows/panel_shell_matrix_window.h
    windows/panel_shell_matrix_window.cpp
    windows/viewport_chrome_matrix_window.h
    windows/viewport_chrome_matrix_window.cpp
)
