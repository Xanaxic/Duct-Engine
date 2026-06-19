#pragma once

#include "engine/core/identity/entity_handle.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor_framework {

/// Editor-only selection state: which scene entity is selected in the UI.
///
/// Selection is transient editor framework state, not scene/ECS state. It may
/// hold a runtime EntityHandle for the active session, but commands must resolve
/// durable SceneEntityId values before mutating the scene.
struct EditorSelection {
    ecs::EntityHandle selected = ecs::EntityHandle::Null();

    [[nodiscard]] auto HasSelection() const noexcept -> bool { return !selected.IsNull(); }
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
