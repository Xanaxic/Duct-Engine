#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"

namespace duct::editor_framework {
struct EditContext;
} // namespace duct::editor_framework

namespace duct::editor {

/// Read-only Scene Hierarchy panel: renders the scene's entities as a tree by
/// SceneId + parent chain, and updates EditContext selection on click. It never
/// mutates scene components; edits go through command-stack paths elsewhere.
class HierarchyPanel final : public editor_framework::IEditorPanel {
  public:
    /// Draw the "Scene Hierarchy" window. Must be called inside an active DGUI
    /// frame/window. Returns Err only on a contract violation; an empty scene
    /// simply renders an empty tree.
    auto Draw(editor_framework::EditContext& context) -> Result<void>;

    [[nodiscard]] auto Desc() const noexcept -> const editor_framework::EditorPanelDesc& override;
    auto Draw(editor_framework::EditorPanelContext& ctx) -> Result<void> override;
};

} // namespace duct::editor
