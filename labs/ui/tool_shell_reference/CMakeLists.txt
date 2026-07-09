add_executable(ui_tool_shell_reference
    main.cpp
    ui_tool_shell_reference_app_state.h
    ui_tool_shell_reference_app_state.cpp
    ui_tool_shell_reference_render_path.h
    ui_tool_shell_reference_render_path.cpp
    runtime/ui_tool_shell_reference_runtime_host.h
    runtime/ui_tool_shell_reference_runtime_host.cpp
)

target_include_directories(ui_tool_shell_reference PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(ui_tool_shell_reference PRIVATE cxx_std_20)

target_link_libraries(ui_tool_shell_reference
    PRIVATE duct_application
            duct_core
            duct_imgui_backend
            duct_imgui_theme
            duct_ui_runtime
            duct_dgui
)

duct_set_target_warnings(ui_tool_shell_reference)
duct_target_precompiled_headers(ui_tool_shell_reference)
duct_copy_runtime_dlls(ui_tool_shell_reference)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    main.cpp
    ui_tool_shell_reference_app_state.h
    ui_tool_shell_reference_app_state.cpp
    ui_tool_shell_reference_render_path.h
    ui_tool_shell_reference_render_path.cpp
    runtime/ui_tool_shell_reference_runtime_host.h
    runtime/ui_tool_shell_reference_runtime_host.cpp
)
