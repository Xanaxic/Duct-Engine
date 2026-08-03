#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_animation_workspace_surface.h"

namespace duct::editor {

struct EditorUiPreviewWorkspaceState;

[[nodiscard]] auto
BuildEditorUiPreviewAnimationWorkspaceModel(const EditorUiPreviewWorkspaceState& state)
    -> Result<EditorAnimationWorkspaceModel>;

[[nodiscard]] auto
ApplyEditorUiPreviewAnimationWorkspaceResult(EditorUiPreviewWorkspaceState& state,
                                             const EditorAnimationWorkspaceResult& result)
    -> Result<void>;

} // namespace duct::editor
