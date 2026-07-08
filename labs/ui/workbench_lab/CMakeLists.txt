add_executable(ui_workbench_lab
    main.cpp
    ui_workbench_app_state.h
    ui_workbench_app_state.cpp
    ui_workbench_render_path.h
    ui_workbench_render_path.cpp
    runtime/ui_workbench_runtime_host.h
    runtime/ui_workbench_runtime_host.cpp
)

target_include_directories(ui_workbench_lab PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(ui_workbench_lab PRIVATE cxx_std_20)

target_link_libraries(ui_workbench_lab
    PRIVATE duct_application
            duct_core
            duct_ui_authoring
            duct_imgui_backend
            duct_imgui_theme
            duct_ui_runtime
            duct_dgui
)

duct_set_target_warnings(ui_workbench_lab)
duct_target_precompiled_headers(ui_workbench_lab)
duct_copy_runtime_dlls(ui_workbench_lab)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    main.cpp
    ui_workbench_app_state.h
    ui_workbench_app_state.cpp
    ui_workbench_render_path.h
    ui_workbench_render_path.cpp
    runtime/ui_workbench_runtime_host.h
    runtime/ui_workbench_runtime_host.cpp
)
