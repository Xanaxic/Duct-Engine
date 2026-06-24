find_package(imgui CONFIG REQUIRED)

# duct_editor_tools — viewport tool layer (PR 9, E6.8).
#
# Layer: L11 (same layer as duct_editor_panels, above duct_editor_framework).
# Dependency chain per spec §6 / §20.3:
#   duct_core, duct_scene, duct_ecs,
#   duct_editor_framework, duct_editor_widgets, duct_editor_documents.
#
# MUST NOT depend on duct_editor_app (that is L12 — would create a cycle).
# Does NOT directly include ImGuizmo — that boundary lives in duct_editor_widgets.

add_library(duct_editor_tools STATIC
    editor_tools.h
    editor_tool.h
    editor_tool_manager.h
    editor_tool_manager.cpp
    select_tool.h
    gizmo_tool_base.h
    gizmo_tool_base.cpp
    translate_tool.h
    rotate_tool.h
    scale_tool.h
)

target_include_directories(duct_editor_tools PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_editor_tools PUBLIC cxx_std_20)

target_link_libraries(duct_editor_tools
    PUBLIC  duct_editor_framework
            duct_editor_widgets
            duct_editor_documents
            duct_scene
            duct_ecs
            duct_core
    PRIVATE imgui::imgui
)

duct_set_target_warnings(duct_editor_tools)
duct_target_precompiled_headers(duct_editor_tools)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    editor_tools.h
    editor_tool.h
    editor_tool_manager.h
    editor_tool_manager.cpp
    select_tool.h
    gizmo_tool_base.h
    gizmo_tool_base.cpp
    translate_tool.h
    rotate_tool.h
    scale_tool.h
)
