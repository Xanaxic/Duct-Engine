#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

/// Editor-only selection state: which entity is currently selected in the UI.
/// This is transient UI state, NOT scene/ECS state — it holds a runtime
/// EntityHandle only for the current editing session and is never persisted or
/// treated as a stable identity.
struct EditorSelection {
    ecs::EntityHandle selected = ecs::EntityHandle::Null();

    [[nodiscard]] auto HasSelection() const noexcept -> bool { return !selected.IsNull(); }
};

/// Read-only Scene Hierarchy panel: renders the scene's entities as a tree by
/// SceneId + parent chain, and updates `selection` when the user clicks a node.
/// Pure view over SceneWorld — it never mutates the scene.
class HierarchyPanel {
  public:
    /// Draw the "Scene Hierarchy" window. Must be called inside an active ImGui
    /// frame. Returns Err only on a contract violation; an empty scene simply
    /// renders an empty tree.
    auto Draw(const scene::SceneWorld& sceneWorld, EditorSelection& selection) -> Result<void>;
};

} // namespace duct::editor
