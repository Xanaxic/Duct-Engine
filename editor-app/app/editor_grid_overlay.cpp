#include "editor_grid_overlay.h"

#include "engine/ui/imgui_theme/imgui_theme.h"

#include <string>

namespace duct::editor {

auto BuildEditorGridOverlay(const imgui_theme::EditorThemeRuntimeStore& theme,
                            const EditorGridConfig& config, editor::EditorDebugDrawList& out)
    -> Result<void> {
    out.Clear();

    // Colours come exclusively from theme roles — no hardcoded fallback.
    auto minor = imgui_theme::TryColor(theme, imgui_theme::EditorColorRole::GridMinor);
    if (minor.IsErr()) {
        return Result<void>::Err(minor.GetError(), "BuildEditorGridOverlay minor color: " +
                                                       std::string(minor.GetMessage()));
    }
    auto major = imgui_theme::TryColor(theme, imgui_theme::EditorColorRole::GridMajor);
    if (major.IsErr()) {
        return Result<void>::Err(major.GetError(), "BuildEditorGridOverlay major color: " +
                                                       std::string(major.GetMessage()));
    }
    auto axisX = imgui_theme::TryColor(theme, imgui_theme::EditorColorRole::GizmoX);
    if (axisX.IsErr()) {
        return Result<void>::Err(axisX.GetError(), "BuildEditorGridOverlay X axis color: " +
                                                       std::string(axisX.GetMessage()));
    }
    auto axisZ = imgui_theme::TryColor(theme, imgui_theme::EditorColorRole::GizmoZ);
    if (axisZ.IsErr()) {
        return Result<void>::Err(axisZ.GetError(), "BuildEditorGridOverlay Z axis color: " +
                                                       std::string(axisZ.GetMessage()));
    }

    out.AddGridXZ(config.spacingMinor, config.halfLineCount, minor.Unwrap(), major.Unwrap(),
                  axisX.Unwrap(), axisZ.Unwrap());
    return Result<void>::Ok();
}

} // namespace duct::editor
