#pragma once

#include "editor_ui_preview_layout.h"
#include "editor_ui_preview_session.h"
#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"

#include <string_view>

namespace duct::editor {

struct EditorUiPreviewStatusBarDesc {
    EditorUiPreviewRect logicalRect{};
    EditorStatusBarFonts fonts{};
    EditorStatusBarStyle style{};
    float uiScale = 1.0F;
};

[[nodiscard]] auto
DrawEditorUiPreviewStatusBar(dgui::DguiCanvas& canvas, const EditorUiPreviewWorkspaceState& state,
                             EditorUiPreviewWorkspacePage page, std::string_view sceneToolLabel,
                             const EditorUiPreviewStatusBarDesc& desc) -> Result<void>;

} // namespace duct::editor
