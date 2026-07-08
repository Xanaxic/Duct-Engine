#pragma once

#include "labs/ui_lab/ui_lab_app_state.h"

namespace duct::ui_lab {

// Draws the live widget inspector window: grouped color pickers (sRGB),
// spacing/rounding/geometry sliders, a dirty indicator, and Reset / Export
// buttons. Mutates state.inspector; the render path reapplies the draft each
// frame so the Project Manager Showcase updates live.
//
// Auto-save is debounced: when any control finishes an edit this frame, the
// draft is written to the gitignored TOML scratch file. Guarded by
// state.windows.widgetInspector.
void DrawWidgetInspectorWindow(UiLabAppState& state);

} // namespace duct::ui_lab
