#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_profiler_workspace_surface.h"

namespace duct::editor {

struct EditorUiPreviewWorkspaceState;

[[nodiscard]] auto
BuildEditorUiPreviewProfilerWorkspaceModel(const EditorUiPreviewWorkspaceState& state)
    -> Result<EditorProfilerWorkspaceModel>;

[[nodiscard]] auto
ApplyEditorUiPreviewProfilerWorkspaceResult(EditorUiPreviewWorkspaceState& state,
                                            const EditorProfilerWorkspaceResult& result)
    -> Result<void>;

} // namespace duct::editor
