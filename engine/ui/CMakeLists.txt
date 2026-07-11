# engine/ui — UI sub-system libraries
#
# Dependency chain (each depends on the one above it):
#   duct_ui_theme       (~L7)  — Backend-neutral editor theme/font/icon token model
#   duct_imgui_backend  (~L7)  — Dear ImGui integration: consumes platform events/window
#                               through the platform abstraction and renders through the
#                               RHI abstraction; never includes SDL3 or Vulkan headers.
#   duct_ui_runtime     (~L7)  — Runtime owner for resolved editor UI theme/icon/font context
#   duct_dgui           (~L8)  — Duct-owned visual facade/layout/stat foundation
#   duct_editor_widgets (~L8)  — Stateless reusable widget helpers
#   duct_editor_surfaces (~L8) — Stateless reusable editor screen drawing
#                               (header + list + action column + modals); shared by
#                               product path and lab fixture harness
#   duct_editor_framework (~L10) — Cross-cutting editor infrastructure
#   duct_editor_panels  (L11)  — Concrete editor panels
#
# duct_editor_app (L12) lives in editor-app/app/ and is NOT added here.

add_subdirectory(ui_theme)
add_subdirectory(imgui_backend)
add_subdirectory(ui_runtime)
add_subdirectory(dgui)
add_subdirectory(editor_widgets)
add_subdirectory(editor_surfaces)
add_subdirectory(editor_framework)
add_subdirectory(editor_documents)
add_subdirectory(editor_panels)
add_subdirectory(editor_tools)
