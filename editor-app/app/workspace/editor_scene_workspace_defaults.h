#pragma once

#include "editor_workspace_persistence.h"

namespace duct::editor {

[[nodiscard]] auto BuildDefaultEditorSceneWorkspaceDocument()
    -> Result<EditorWorkspaceLayoutDocument>;

} // namespace duct::editor
