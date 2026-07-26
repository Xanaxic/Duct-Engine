add_executable(multi_window_lab
    README.md
    main.cpp
    multi_window_lab_render_path.h
    multi_window_lab_render_path.cpp
    scripted_detach_redock.h
    scripted_detach_redock.cpp
)

target_include_directories(multi_window_lab PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(multi_window_lab PRIVATE cxx_std_20)

target_compile_definitions(multi_window_lab PRIVATE
    DUCT_MULTI_WINDOW_LAB_VULKAN_CONFIG="${CMAKE_CURRENT_SOURCE_DIR}/config-vulkan.toml"
    DUCT_MULTI_WINDOW_LAB_D3D12_CONFIG="${CMAKE_CURRENT_SOURCE_DIR}/config-d3d12.toml"
    DUCT_MULTI_WINDOW_LAB_ENGINE_RESOURCES="${PROJECT_SOURCE_DIR}/resources/engine"
)

target_link_libraries(multi_window_lab
    PRIVATE duct_application
            duct_core
            duct_platform
            duct_rhi
            duct_render_core
            duct_frame_graph
            duct_imgui_backend
            duct_ui_theme
)

duct_set_target_warnings(multi_window_lab)
duct_target_precompiled_headers(multi_window_lab)
duct_copy_runtime_dlls(multi_window_lab)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    README.md
    main.cpp
    multi_window_lab_render_path.h
    multi_window_lab_render_path.cpp
    scripted_detach_redock.h
    scripted_detach_redock.cpp
)
