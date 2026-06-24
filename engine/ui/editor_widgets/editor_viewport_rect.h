#pragma once

// EditorViewportRect — axis-aligned viewport rectangle in screen coordinates.
//
// Defined in duct_editor_widgets so that EditorGizmo (and other viewport-aware
// widgets) can reference the viewport area without depending on the concrete
// ViewportPanel implementation.
//
// x, y are the top-left corner in ImGui window-space (from ImGui::GetCursorScreenPos()
// after calling ImGui::BeginChild or at window start). width, height are in pixels.

namespace duct::editor_widgets {

struct EditorViewportRect {
    float x      = 0.0F;
    float y      = 0.0F;
    float width  = 1.0F;
    float height = 1.0F;
};

} // namespace duct::editor_widgets
