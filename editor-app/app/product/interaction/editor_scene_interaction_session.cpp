#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_transaction.h"

#include <memory>
#include <utility>

namespace duct::editor {

namespace {

class SceneEntityTransformPreviewMutation final : public editor_framework::IEditorPreviewMutation {
  public:
    SceneEntityTransformPreviewMutation(scene::SceneWorld& world, core::SceneEntityId entityId,
                                        const scene::Transform& before,
                                        const scene::Transform& preview)
        : world_(&world), entityId_(entityId), before_(before), preview_(preview) {}

    [[nodiscard]] auto Apply() -> Result<void> override { return Write(preview_); }

    [[nodiscard]] auto Revert() -> Result<void> override { return Write(before_); }

  private:
    [[nodiscard]] auto Write(const scene::Transform& transform) -> Result<void> {
        const auto handle = world_->FindBySceneId(entityId_);
        if (!handle.has_value()) {
            return Result<void>::Err(ErrorCode::EntityNotFound,
                                     "Gizmo preview target is not in the SceneWorld",
                                     ErrorSubsystem::Editor);
        }
        return world_->SetTransform(*handle, transform);
    }

    scene::SceneWorld* world_ = nullptr;
    core::SceneEntityId entityId_{};
    scene::Transform before_{};
    scene::Transform preview_{};
};

[[nodiscard]] auto CancelContext(EditorInteractionCancelReason reason) -> const char* {
    switch (reason) {
    case EditorInteractionCancelReason::Escape:
        return "EditorSceneInteractionSession cancelled the interaction by Escape";
    case EditorInteractionCancelReason::PointerLeftControl:
        return "EditorSceneInteractionSession cancelled the interaction because the pointer left "
               "the control";
    case EditorInteractionCancelReason::PointerCaptureLost:
        return "EditorSceneInteractionSession cancelled the interaction after pointer capture loss";
    case EditorInteractionCancelReason::ViewportFocusLost:
        return "EditorSceneInteractionSession cancelled the interaction after viewport focus loss";
    case EditorInteractionCancelReason::WindowFocusLost:
        return "EditorSceneInteractionSession cancelled the interaction after window focus loss";
    case EditorInteractionCancelReason::SelectionChanging:
        return "EditorSceneInteractionSession cancelled the interaction because selection is "
               "changing";
    case EditorInteractionCancelReason::ToolChanging:
        return "EditorSceneInteractionSession cancelled the interaction because the tool is "
               "changing";
    case EditorInteractionCancelReason::DocumentChanging:
        return "EditorSceneInteractionSession cancelled the interaction because the document is "
               "changing";
    case EditorInteractionCancelReason::ModalOpening:
        return "EditorSceneInteractionSession cancelled the interaction because a modal is opening";
    case EditorInteractionCancelReason::FrameAborted:
        return "EditorSceneInteractionSession cancelled the interaction because the frame aborted";
    case EditorInteractionCancelReason::OwnerNotObserved:
        return "EditorSceneInteractionSession cancelled the interaction because the owner was not "
               "observed";
    case EditorInteractionCancelReason::TargetInvalidated:
        return "EditorSceneInteractionSession cancelled the interaction because the target is "
               "invalid";
    case EditorInteractionCancelReason::PreviewFailed:
        return "EditorSceneInteractionSession cancelled the interaction because the edit failed";
    }
    return "EditorSceneInteractionSession cancelled the interaction";
}

} // namespace

auto EditorSceneInteractionSession::Kind() const noexcept -> EditorInteractionKind {
    if (gizmo_.has_value()) {
        return EditorInteractionKind::GizmoTransform;
    }
    if (inspector_.has_value()) {
        return EditorInteractionKind::InspectorProperty;
    }
    return EditorInteractionKind::None;
}

auto EditorSceneInteractionSession::IsActive() const noexcept -> bool {
    return HasActiveGesture();
}

auto EditorSceneInteractionSession::HasActiveGesture() const noexcept -> bool {
    return gizmo_.has_value() || inspector_.has_value();
}

auto EditorSceneInteractionSession::Identity() const noexcept -> const EditorInteractionIdentity* {
    if (gizmo_.has_value()) {
        return &gizmo_->identity;
    }
    if (inspector_.has_value()) {
        return &inspector_->identity;
    }
    return nullptr;
}

auto EditorSceneInteractionSession::OwnerObservedThisFrame() const noexcept -> bool {
    return observedThisFrame_;
}

auto EditorSceneInteractionSession::GizmoBefore() const noexcept -> const scene::Transform* {
    return gizmo_.has_value() ? &gizmo_->before : nullptr;
}

auto EditorSceneInteractionSession::GizmoOperation() const noexcept
    -> const editor_widgets::EditorGizmoOperation* {
    return gizmo_.has_value() ? &gizmo_->operation : nullptr;
}

auto EditorSceneInteractionSession::InspectorKey() const noexcept -> const EditorUiKey* {
    return inspector_.has_value() ? &inspector_->key : nullptr;
}

auto EditorSceneInteractionSession::InspectorAddress() const noexcept
    -> const EditorInspectorPropertyAddress* {
    return inspector_.has_value() ? &inspector_->address : nullptr;
}

auto EditorSceneInteractionSession::AwaitingPointerRelease() const noexcept -> bool {
    return awaitingPointerRelease_;
}

void EditorSceneInteractionSession::ResetHeartbeat() noexcept {
    observedThisFrame_ = false;
}

void EditorSceneInteractionSession::ObserveOwner() noexcept {
    observedThisFrame_ = true;
}

void EditorSceneInteractionSession::NotePointerReleased() noexcept {
    awaitingPointerRelease_ = false;
}

auto EditorSceneInteractionSession::BeginGizmo(EditorInteractionIdentity identity,
                                               editor_widgets::EditorGizmoOperation operation,
                                               scene::Transform before,
                                               editor_framework::IEditorDocument& document)
    -> Result<void> {
    if (HasActiveGesture()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneInteractionSession already has an active interaction",
                                 ErrorSubsystem::Editor);
    }
    if (awaitingPointerRelease_) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorSceneInteractionSession cannot begin a gizmo until the pointer is released",
            ErrorSubsystem::Editor);
    }
    if (identity.entityId.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneInteractionSession cannot begin a gizmo without a "
                                 "SceneEntityId",
                                 ErrorSubsystem::Editor);
    }

    EditorGizmoInteractionState state;
    if (identity.leaseId == 0) {
        identity.leaseId = nextLeaseId_++;
    }
    state.identity = identity;
    state.operation = operation;
    state.before = before;
    state.preview = before;
    auto begun = state.transaction.Begin(document, {.label = "Transform Entity"});
    if (begun.IsErr()) {
        return begun;
    }
    gizmo_ = std::move(state);
    return Result<void>::Ok();
}

auto EditorSceneInteractionSession::PreviewGizmo(scene::SceneWorld& world,
                                                 const scene::Transform& candidate)
    -> Result<void> {
    if (!gizmo_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneInteractionSession has no active gizmo to preview",
                                 ErrorSubsystem::Editor);
    }
    auto previewed =
        gizmo_->transaction.Preview(std::make_unique<SceneEntityTransformPreviewMutation>(
            world, gizmo_->identity.entityId, gizmo_->before, candidate));
    if (previewed.IsErr()) {
        return previewed;
    }
    gizmo_->preview = candidate;
    gizmo_->changed = true;
    return Result<void>::Ok();
}

auto EditorSceneInteractionSession::CommitGizmo(const scene::Transform& after) -> Result<void> {
    if (!gizmo_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneInteractionSession has no active gizmo to commit",
                                 ErrorSubsystem::Editor);
    }
    auto command = std::make_unique<editor_documents::SetTransformCommand>(
        gizmo_->identity.entityId, gizmo_->before, after);
    auto committed = gizmo_->transaction.Commit(std::move(command));
    gizmo_.reset();
    awaitingPointerRelease_ = false;
    if (committed.IsErr()) {
        return Result<void>::Err(std::move(committed).TakeError().WithContext(
            "EditorSceneInteractionSession failed to commit the gizmo transform"));
    }
    return Result<void>::Ok();
}

auto EditorSceneInteractionSession::BeginInspector(EditorInteractionIdentity identity,
                                                   EditorUiKey key,
                                                   EditorInspectorPropertyAddress address,
                                                   editor_framework::IEditorDocument& document)
    -> Result<void> {
    if (HasActiveGesture()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneInteractionSession already has an active interaction",
                                 ErrorSubsystem::Editor);
    }
    if (!key.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneInteractionSession cannot begin an Inspector edit "
                                 "without a property key",
                                 ErrorSubsystem::Editor);
    }
    if (identity.entityId.IsNull() || address.entity.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneInteractionSession cannot begin an Inspector edit "
                                 "without a SceneEntityId",
                                 ErrorSubsystem::Editor);
    }

    if (identity.leaseId == 0) {
        identity.leaseId = nextLeaseId_++;
    }
    if (nextMergeGestureId_ == 0) {
        nextMergeGestureId_ = 1;
    }
    const editor_framework::EditorCommandMergeKey mergeKey{.gestureId = nextMergeGestureId_++};
    DUCT_TRY(document.CommandStack().BeginMergeGesture(mergeKey));

    inspector_ = EditorInspectorInteractionState{
        .identity = identity,
        .key = key,
        .address = std::move(address),
        .mergeKey = mergeKey,
        .document = &document,
    };
    return Result<void>::Ok();
}

auto EditorSceneInteractionSession::UpdateInspector(
    std::unique_ptr<editor_framework::IEditorCommand> command) -> Result<void> {
    if (!inspector_.has_value() || inspector_->document == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneInteractionSession has no active Inspector edit",
                                 ErrorSubsystem::Editor);
    }
    auto executed = inspector_->document->CommandStack().Execute(
        std::move(command), inspector_->document->CommandContext(), inspector_->mergeKey);
    if (executed.IsErr()) {
        return executed;
    }
    inspector_->changed = true;
    return Result<void>::Ok();
}

auto EditorSceneInteractionSession::CommitInspector() -> Result<void> {
    if (!inspector_.has_value() || inspector_->document == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneInteractionSession has no active Inspector edit to "
                                 "commit",
                                 ErrorSubsystem::Editor);
    }
    auto* document = inspector_->document;
    const auto mergeKey = inspector_->mergeKey;
    inspector_.reset();
    return document->CommandStack().CommitMergeGesture(mergeKey);
}

auto EditorSceneInteractionSession::FinishWithoutCommand() -> Result<void> {
    if (inspector_.has_value()) {
        return CommitInspector();
    }
    awaitingPointerRelease_ = false;
    return ReleaseGizmo();
}

auto EditorSceneInteractionSession::Cancel(EditorInteractionCancelReason reason) -> Result<void> {
    if (inspector_.has_value()) {
        auto released = ReleaseInspector();
        if (released.IsErr()) {
            return Result<void>::Err(
                std::move(released).TakeError().WithContext(CancelContext(reason)));
        }
        return Result<void>::Ok();
    }
    if (!gizmo_.has_value()) {
        return Result<void>::Ok();
    }
    awaitingPointerRelease_ = true;
    auto released = ReleaseGizmo();
    if (released.IsErr()) {
        return Result<void>::Err(
            std::move(released).TakeError().WithContext(CancelContext(reason)));
    }
    return Result<void>::Ok();
}

auto EditorSceneInteractionSession::ReleaseGizmo() -> Result<void> {
    if (!gizmo_.has_value()) {
        return Result<void>::Ok();
    }
    Result<void> cancelled = Result<void>::Ok();
    if (gizmo_->transaction.IsActive()) {
        cancelled = gizmo_->transaction.Cancel();
    }
    gizmo_.reset();
    if (cancelled.IsErr()) {
        return cancelled;
    }
    return Result<void>::Ok();
}

auto EditorSceneInteractionSession::ReleaseInspector() -> Result<void> {
    if (!inspector_.has_value()) {
        return Result<void>::Ok();
    }
    auto* document = inspector_->document;
    const auto mergeKey = inspector_->mergeKey;
    inspector_.reset();
    if (document == nullptr) {
        return Result<void>::Ok();
    }
    return document->CommandStack().CancelMergeGesture(mergeKey, document->CommandContext());
}

} // namespace duct::editor
