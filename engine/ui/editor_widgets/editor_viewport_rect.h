#pragma once

// EditorViewportRect — axis-aligned viewport rectangle in screen coordinates.
//
// Defined in duct_editor_widgets so that EditorGizmo, product surfaces, and
// controllers share viewport geometry without depending on a concrete pane.
//
// x, y are the top-left corner in DGUI window-space. width and height are in
// logical pixels.

namespace duct::editor_widgets {

struct EditorViewportRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 1.0F;
    float height = 1.0F;
};

} // namespace duct::editor_widgets
