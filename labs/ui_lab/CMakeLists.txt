add_executable(ui_lab
    main.cpp
    ui_lab_app_state.h
    ui_lab_app_state.cpp
    ui_lab_render_path.h
    ui_lab_render_path.cpp
    screens/theme_gallery.h
    screens/theme_gallery.cpp
    screens/button_gallery.h
    screens/button_gallery.cpp
    screens/icon_gallery.h
    screens/icon_gallery.cpp
    screens/toolbar_gallery.h
    screens/toolbar_gallery.cpp
)

target_include_directories(ui_lab PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(ui_lab PRIVATE cxx_std_20)

target_link_libraries(ui_lab
    PRIVATE duct_application
            duct_core
            duct_imgui_backend
            duct_imgui_theme
            duct_ui_runtime
            duct_editor_widgets
)

duct_set_target_warnings(ui_lab)
duct_target_precompiled_headers(ui_lab)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    main.cpp
    ui_lab_app_state.h
    ui_lab_app_state.cpp
    ui_lab_render_path.h
    ui_lab_render_path.cpp
    screens/theme_gallery.h
    screens/theme_gallery.cpp
    screens/button_gallery.h
    screens/button_gallery.cpp
    screens/icon_gallery.h
    screens/icon_gallery.cpp
    screens/toolbar_gallery.h
    screens/toolbar_gallery.cpp
)
