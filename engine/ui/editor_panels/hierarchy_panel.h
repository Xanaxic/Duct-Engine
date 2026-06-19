#pragma once

#include "engine/core/error/result.h"

namespace duct::editor_framework {
struct EditContext;
} // namespace duct::editor_framework

namespace duct::editor {

/// Read-only Scene Hierarchy panel: renders the scene's entities as a tree by
/// SceneId + parent chain, and updates EditContext selection on click. It never
/// mutates scene components; edits go through command-stack paths elsewhere.
class HierarchyPanel {
  public:
    /// Draw the "Scene Hierarchy" window. Must be called inside an active ImGui
    /// frame. Returns Err only on a contract violation; an empty scene simply
    /// renders an empty tree.
    auto Draw(editor_framework::EditContext& context) -> Result<void>;
};

} // namespace duct::editor
