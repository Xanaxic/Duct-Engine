#pragma once

#include "engine/core/identity/entity_handle.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

#include <algorithm>
#include <optional>
#include <vector>

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor_framework {

/// Editor-only selection state: multi-select with a designated primary.
///
/// Selection is transient editor framework state, not scene/ECS state. It holds
/// runtime EntityHandles for the active session. Commands that need a durable
/// identity must resolve SceneEntityId via SceneWorld::GetSceneId (see
/// inspector_panel.cpp:126-130 for the canonical pattern).
///
/// Shape: primary is the inspector/gizmo target; selected is the full set
/// (including primary). An empty selected set means nothing is selected.
struct EditorSelection {
    // Primary entity: the one inspected by the InspectorPanel / manipulated
    // by gizmos. nullopt means no entity is selected.
    std::optional<ecs::EntityHandle> primary;

    // Full multi-selection set (includes primary when non-empty).
    std::vector<ecs::EntityHandle> selected;

    // True iff at least one entity is selected (primary has value).
    [[nodiscard]] auto HasSelection() const noexcept -> bool {
        return primary.has_value();
    }

    // Select a single entity (replaces any previous selection).
    // Sets primary and replaces the selected set with just this entity.
    void SelectSingle(ecs::EntityHandle entity) {
        primary = entity;
        selected = {entity};
    }

    // Add an entity to the selection set. If primary is empty, entity becomes
    // primary. Does not add duplicates.
    void Add(ecs::EntityHandle entity) {
        for (const auto& e : selected) {
            if (e == entity) {
                return; // already in set
            }
        }
        selected.push_back(entity);
        if (!primary.has_value()) {
            primary = entity;
        }
    }

    // Remove an entity from the selection set. If it was primary, primary is
    // cleared (or set to the first remaining entity if any).
    void Remove(ecs::EntityHandle entity) {
        selected.erase(
            std::remove_if(selected.begin(), selected.end(),
                           [&](const ecs::EntityHandle& e) { return e == entity; }),
            selected.end());
        if (primary.has_value() && *primary == entity) {
            primary = selected.empty() ? std::optional<ecs::EntityHandle>{} : selected.front();
        }
    }

    // Set a specific entity as primary (must already be in the selection set,
    // or will be added).
    void SetPrimary(ecs::EntityHandle entity) {
        Add(entity); // ensures it's in the set
        primary = entity;
    }

    // Clear the entire selection.
    void Clear() {
        primary = std::nullopt;
        selected.clear();
    }

    // Returns true if the entity is in the selection set.
    [[nodiscard]] auto Contains(ecs::EntityHandle entity) const noexcept -> bool {
        for (const auto& e : selected) {
            if (e == entity) {
                return true;
            }
        }
        return false;
    }
};

/// Shared editor mutation context passed to panels.
///
/// Panels borrow the active SceneWorld each frame and route edits through the
/// command stack. Keeping this state out of scene World prevents editor-only UI
/// state from becoming serialized scene data.
struct EditContext {
    scene::SceneWorld* sceneWorld = nullptr;
    EditorCommandStack commandStack{};
    EditorSelection selection{};
};

} // namespace duct::editor_framework
