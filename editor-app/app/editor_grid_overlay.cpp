#include "editor_grid_overlay.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

namespace duct::editor {

auto BuildEditorGridOverlay(const imgui_theme::EditorThemeRuntimeStore& theme,
                            const EditorGridConfig& config,
                            editor::EditorDebugDrawList& out) -> Result<void> {
    out.Clear();

    // Colours come exclusively from theme roles — no hardcoded fallback. If no
    // theme has been applied yet, report an error rather than inventing colours.
    const auto* tokens = theme.Current();
    if (tokens == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BuildEditorGridOverlay: theme has no applied tokens");
    }

    const math::float4 colorMinor =
        imgui_theme::Color(*tokens, imgui_theme::EditorColorRole::GridMinor);
    const math::float4 colorMajor =
        imgui_theme::Color(*tokens, imgui_theme::EditorColorRole::GridMajor);
    const math::float4 colorAxisX =
        imgui_theme::Color(*tokens, imgui_theme::EditorColorRole::GizmoX);
    const math::float4 colorAxisZ =
        imgui_theme::Color(*tokens, imgui_theme::EditorColorRole::GizmoZ);

    out.AddGridXZ(config.spacingMinor, config.halfLineCount, colorMinor, colorMajor, colorAxisX,
                  colorAxisZ);
    return Result<void>::Ok();
}

} // namespace duct::editor
