#pragma once

#include "editor_ui_preview_session.h"

#include "engine/core/error/result.h"

namespace duct::dgui {
class DguiFrame;
}

namespace duct::editor {

struct EditorUiPreviewLayout;

[[nodiscard]] auto DrawEditorUiPreviewWorkspace(dgui::DguiFrame& dguiFrame,
                                                const EditorUiPreviewLayout& layout,
                                                EditorUiPreviewWorkspacePage page, float uiScale,
                                                bool interactionEnabled,
                                                EditorUiPreviewSession& session) -> Result<void>;

} // namespace duct::editor
