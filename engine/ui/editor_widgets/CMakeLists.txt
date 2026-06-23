add_library(duct_editor_widgets STATIC
    editor_widgets.h
    editor_widgets.cpp
)

target_include_directories(duct_editor_widgets PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_editor_widgets PUBLIC cxx_std_20)

target_link_libraries(duct_editor_widgets
    PUBLIC  duct_editor_ui
            duct_imgui_backend
    PRIVATE duct_core
)

duct_set_target_warnings(duct_editor_widgets)
duct_target_precompiled_headers(duct_editor_widgets)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    editor_widgets.h
    editor_widgets.cpp
)
