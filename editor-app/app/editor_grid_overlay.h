#pragma once

// editor_grid_overlay.h (PR 8, E6.7) — builds the editor XZ grid floor overlay
// into an EditorDebugDrawList using theme-role colours.
//
// This is the CPU seam between the theme system (which owns the grid colours)
// and the EditorDebugDrawList primitive (which the GPU overlay pass uploads and
// draws). It lives in the editor-app layer because it bridges duct_editor_framework
// (EditorDebugDrawList) and duct_imgui_theme (colour roles); placing it here avoids
// adding an imgui_theme dependency to the framework.
//
// The grid is editor-only visualization: it does NOT create a SceneWorld entity
// and never enters the SceneSerializer (spec §6 / §0.1). Colours come exclusively
// from theme roles GridMinor / GridMajor (axes from GizmoX / GizmoZ).

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_debug_draw_list.h"
#include "engine/ui/imgui_theme/imgui_theme.h"

#include <cstdint>

namespace duct::editor {

/// Grid layout parameters. Defaults give a 1m-spaced grid spanning ±20m with a
/// major line every 10 cells, matching the spec's reference floor.
struct EditorGridConfig {
    float spacingMinor = 1.0F;        // world units between minor lines
    std::int32_t halfLineCount = 20;  // minor lines each side of origin per axis
};

/// Build the XZ grid floor overlay into `out`, pulling colours from `theme`.
///
/// Clears `out` first, then emits the grid via EditorDebugDrawList::AddGridXZ
/// using GridMinor / GridMajor / GizmoX / GizmoZ from the theme store.
///
/// Returns Err when the theme store has no applied tokens (Current()==nullptr):
/// the grid must not fall back to hardcoded colours (spec: colours from theme
/// roles only). On Err, `out` is left cleared (no partial grid).
[[nodiscard]] auto BuildEditorGridOverlay(const imgui_theme::EditorThemeRuntimeStore& theme,
                                          const EditorGridConfig& config,
                                          editor::EditorDebugDrawList& out) -> Result<void>;

} // namespace duct::editor
