#pragma once

#include "editor-app/app/workspace/editor_pane_registry.h"
#include "engine/core/error/result.h"

namespace duct::editor {

[[nodiscard]] auto RegisterFormalScenePanes(EditorPaneRegistry& registry) -> Result<void>;

} // namespace duct::editor
