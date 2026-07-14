# engine/ui/editor_surfaces — Shared stateless editor surface drawing
#
# Layer ~L8 (sibling of duct_editor_widgets). Provides stateless, reusable
# editor screen drawing (header + banners + list + action column + modals)
# consumed by the product path (editor-app). Holds zero persistent business
# state; callers build a view
# model and handle returned action intents.
#
# Depends downward on: duct_editor_widgets, duct_ui_runtime, duct_dgui,
# duct_ui_theme, duct_core. No application/platform/controller deps.

add_library(duct_editor_surfaces STATIC
    project_manager_surface_model.h
    project_manager_surface_model.cpp
    project_manager_surface_actions_internal.h
    project_manager_surface_actions_internal.cpp
    project_manager_responsive.h
    project_manager_responsive.cpp
    project_manager_visual_preview_actions_internal.h
    project_manager_visual_preview_actions_internal.cpp
    project_manager_visual_preview_intent.h
    project_manager_visual_preview_model.h
    project_manager_visual_preview_model.cpp
    project_manager_visual_preview_layout.h
    project_manager_visual_preview_layout.cpp
    project_manager_visual_preview_style.h
    project_manager_visual_preview_style.cpp
    project_manager_visual_preview_runtime.h
    project_manager_visual_preview_runtime.cpp
    project_manager_visual_preview_controls.h
    project_manager_visual_preview_controls.cpp
    project_manager_visual_preview_surface.h
    project_manager_visual_preview_surface.cpp
    project_manager_surface.h
    project_manager_surface.cpp
)

target_include_directories(duct_editor_surfaces PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_editor_surfaces PUBLIC cxx_std_20)

target_link_libraries(duct_editor_surfaces
    PUBLIC  duct_editor_widgets
            duct_ui_runtime
            duct_dgui
            duct_ui_theme
    PRIVATE duct_core
)

duct_set_target_warnings(duct_editor_surfaces)
