find_package(imgui CONFIG REQUIRED)

add_library(duct_editor_panels STATIC
    editor_panels.h
    editor_panels.cpp
    hierarchy_panel.h
    hierarchy_panel.cpp
    inspector_panel.h
    inspector_panel.cpp
    project_panel.h
    project_panel.cpp
)

target_include_directories(duct_editor_panels PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_editor_panels PUBLIC cxx_std_20)

# duct_editor_panels is L11. It MUST NOT link duct_application (also L12).
# Camera is a real dependency needed for viewport panels.
target_link_libraries(duct_editor_panels
    PUBLIC  duct_editor_framework
            duct_editor_documents
            duct_camera
            duct_scene
            duct_ecs
    PRIVATE duct_core
            imgui::imgui
)

duct_set_target_warnings(duct_editor_panels)
duct_target_precompiled_headers(duct_editor_panels)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    editor_panels.h
    editor_panels.cpp
    hierarchy_panel.h
    hierarchy_panel.cpp
    inspector_panel.h
    inspector_panel.cpp
    project_panel.h
    project_panel.cpp
)
