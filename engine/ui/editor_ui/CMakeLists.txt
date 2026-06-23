find_package(imgui CONFIG REQUIRED)

add_library(duct_editor_ui STATIC
    editor_ui.h
    editor_ui.cpp
    property_renderer.h
    property_renderer.cpp
)

target_include_directories(duct_editor_ui PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_editor_ui PUBLIC cxx_std_20)

target_link_libraries(duct_editor_ui
    PUBLIC  duct_core
    PRIVATE imgui::imgui
)

duct_set_target_warnings(duct_editor_ui)
duct_target_precompiled_headers(duct_editor_ui)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    editor_ui.h
    editor_ui.cpp
    property_renderer.h
    property_renderer.cpp
)
