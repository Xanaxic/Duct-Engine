#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"

namespace duct::editor {

auto EditorSceneInteractionSession::Kind() const noexcept -> EditorInteractionKind {
    return EditorInteractionKind::None;
}

auto EditorSceneInteractionSession::IsActive() const noexcept -> bool {
    return false;
}

auto EditorSceneInteractionSession::Identity() const noexcept -> const EditorInteractionIdentity* {
    return nullptr;
}

auto EditorSceneInteractionSession::OwnerObservedThisFrame() const noexcept -> bool {
    return observedThisFrame_;
}

void EditorSceneInteractionSession::ResetHeartbeat() noexcept {
    observedThisFrame_ = false;
}

void EditorSceneInteractionSession::ObserveOwner() noexcept {}

auto EditorSceneInteractionSession::Cancel(EditorInteractionCancelReason /*reason*/)
    -> Result<void> {
    return Result<void>::Ok();
}

} // namespace duct::editor
