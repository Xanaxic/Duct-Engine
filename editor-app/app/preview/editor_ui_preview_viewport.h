#pragma once

#include "editor_ui_preview_layout.h"
#include "editor_ui_preview_session.h"
#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"

namespace duct::editor {

struct EditorUiPreviewSceneViewportDesc {
    EditorUiPreviewRect logicalViewport{};
    std::array<EditorUiPreviewRect, 4> logicalCells{};
    float logicalOccludedBottom = 0.0F;
    EditorSceneViewportFonts fonts{};
    EditorSceneViewportStyle style{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

[[nodiscard]] auto
BuildEditorUiPreviewSceneViewportModel(const EditorUiPreviewWorkspaceState& state)
    -> Result<EditorSceneViewportModel>;

[[nodiscard]] auto ApplyEditorUiPreviewSceneViewportResult(EditorUiPreviewWorkspaceState& state,
                                                           const EditorSceneViewportResult& result)
    -> Result<void>;

[[nodiscard]] auto DrawEditorUiPreviewSceneViewport(dgui::DguiCanvas& canvas,
                                                    EditorUiPreviewWorkspaceState& state,
                                                    const EditorUiPreviewSceneViewportDesc& desc)
    -> Result<void>;

} // namespace duct::editor
