add_executable(native_chrome_lab
    main.cpp
    native_chrome_lab_render_path.h
    native_chrome_lab_render_path.cpp
)

target_include_directories(native_chrome_lab PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(native_chrome_lab PRIVATE cxx_std_20)

target_link_libraries(native_chrome_lab
    PRIVATE duct_application
            duct_core
            duct_imgui_backend
            duct_imgui_theme
            duct_editor_framework
            duct_editor_widgets
)

duct_set_target_warnings(native_chrome_lab)
duct_target_precompiled_headers(native_chrome_lab)
duct_copy_runtime_dlls(native_chrome_lab)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    main.cpp
    native_chrome_lab_render_path.h
    native_chrome_lab_render_path.cpp
)
