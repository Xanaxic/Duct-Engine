#pragma once

#include "editor_ui_preview_session.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"

namespace duct::editor {

[[nodiscard]] auto
BuildEditorUiPreviewSceneViewportModel(const EditorUiPreviewWorkspaceState& state)
    -> Result<EditorSceneViewportModel>;

[[nodiscard]] auto ApplyEditorUiPreviewSceneViewportResult(EditorUiPreviewWorkspaceState& state,
                                                           const EditorSceneViewportResult& result)
    -> Result<void>;

} // namespace duct::editor
