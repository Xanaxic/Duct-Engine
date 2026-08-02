#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_material_workspace_surface.h"

namespace duct::editor {

struct EditorUiPreviewWorkspaceState;

[[nodiscard]] auto
BuildEditorUiPreviewMaterialWorkspaceModel(const EditorUiPreviewWorkspaceState& state)
    -> Result<EditorMaterialWorkspaceModel>;

[[nodiscard]] auto
ApplyEditorUiPreviewMaterialWorkspaceResult(EditorUiPreviewWorkspaceState& state,
                                            const EditorMaterialWorkspaceResult& result)
    -> Result<void>;

} // namespace duct::editor
