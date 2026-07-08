add_executable(ui_authoring_tool_reference_shell
    main.cpp
    ui_authoring_reference_app_state.h
    ui_authoring_reference_app_state.cpp
    ui_authoring_reference_render_path.h
    ui_authoring_reference_render_path.cpp
    runtime/ui_authoring_reference_runtime_host.h
    runtime/ui_authoring_reference_runtime_host.cpp
)

target_include_directories(ui_authoring_tool_reference_shell PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(ui_authoring_tool_reference_shell PRIVATE cxx_std_20)

target_link_libraries(ui_authoring_tool_reference_shell
    PRIVATE duct_application
            duct_core
            duct_ui_authoring
            duct_imgui_backend
            duct_imgui_theme
            duct_ui_runtime
            duct_dgui
)

duct_set_target_warnings(ui_authoring_tool_reference_shell)
duct_target_precompiled_headers(ui_authoring_tool_reference_shell)
duct_copy_runtime_dlls(ui_authoring_tool_reference_shell)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    main.cpp
    ui_authoring_reference_app_state.h
    ui_authoring_reference_app_state.cpp
    ui_authoring_reference_render_path.h
    ui_authoring_reference_render_path.cpp
    runtime/ui_authoring_reference_runtime_host.h
    runtime/ui_authoring_reference_runtime_host.cpp
)
