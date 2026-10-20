#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/epsilon.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_transaction.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace duct::editor {

namespace {

// Matches the native gizmo's positive scale floor, applied to the resulting scale.
constexpr float kMinimumGizmoScale = 0.001F;

class TransformPreviewMutation final : public editor_framework::IPreviewMutation {
  public:
    TransformPreviewMutation(scene::World& world,
                             std::unique_ptr<editor_framework::ICommand> command)
        : context_(world), command_(std::move(command)) {}
    [[nodiscard]] auto Apply() -> Result<void> override { return command_->Apply(context_); }
    [[nodiscard]] auto Revert() -> Result<void> override { return command_->Revert(context_); }

  private:
    editor_documents::SceneCommandContext context_;
    std::unique_ptr<editor_framework::ICommand> command_;
};

[[nodiscard]] auto CancelContext(InteractionCancelReason reason) -> const char* {
    switch (reason) {
    case InteractionCancelReason::Escape:
        return "SceneInteractionSession cancelled the interaction by Escape";
    case InteractionCancelReason::PointerLeftControl:
        return "SceneInteractionSession cancelled the interaction because the pointer left "
               "the control";
    case InteractionCancelReason::PointerCaptureLost:
        return "SceneInteractionSession cancelled the interaction after pointer capture loss";
    case InteractionCancelReason::ViewportFocusLost:
        return "SceneInteractionSession cancelled the interaction after viewport focus loss";
    case InteractionCancelReason::WindowFocusLost:
        return "SceneInteractionSession cancelled the interaction after window focus loss";
    case InteractionCancelReason::SelectionChanging:
        return "SceneInteractionSession cancelled the interaction because selection is "
               "changing";
    case InteractionCancelReason::ToolChanging:
        return "SceneInteractionSession cancelled the interaction because the tool is "
               "changing";
    case InteractionCancelReason::DocumentChanging:
        return "SceneInteractionSession cancelled the interaction because the document is "
               "changing";
    case InteractionCancelReason::DocumentSaving:
        return "SceneInteractionSession cancelled the interaction because the document is "
               "saving";
    case InteractionCancelReason::ModalOpening:
        return "SceneInteractionSession cancelled the interaction because a modal is opening";
    case InteractionCancelReason::FrameAborted:
        return "SceneInteractionSession cancelled the interaction because the frame aborted";
    case InteractionCancelReason::OwnerNotObserved:
        return "SceneInteractionSession cancelled the interaction because the owner was not "
               "observed";
    case InteractionCancelReason::TargetInvalidated:
        return "SceneInteractionSession cancelled the interaction because the target is "
               "invalid";
    case InteractionCancelReason::PreviewFailed:
        return "SceneInteractionSession cancelled the interaction because the edit failed";
    }
    return "SceneInteractionSession cancelled the interaction";
}

} // namespace

auto SceneInteractionSession::Kind() const noexcept -> InteractionKind {
    if (gizmo_.has_value()) {
        return InteractionKind::GizmoTransform;
    }
    if (inspector_.has_value()) {
        return InteractionKind::InspectorProperty;
    }
    return InteractionKind::None;
}

auto SceneInteractionSession::IsActive() const noexcept -> bool {
    return HasActiveGesture();
}

auto SceneInteractionSession::HasActiveGesture() const noexcept -> bool {
    return gizmo_.has_value() || inspector_.has_value();
}

auto SceneInteractionSession::Identity() const noexcept -> const InteractionIdentity* {
    if (gizmo_.has_value()) {
        return &gizmo_->identity;
    }
    if (inspector_.has_value()) {
        return &inspector_->identity;
    }
    return nullptr;
}

auto SceneInteractionSession::OwnerObservedThisFrame() const noexcept -> bool {
    return observedThisFrame_;
}

auto SceneInteractionSession::GizmoPreview() const noexcept -> const scene::Transform* {
    return gizmo_.has_value() ? &gizmo_->preview : nullptr;
}

auto SceneInteractionSession::GizmoBefore() const noexcept -> const scene::Transform* {
    return gizmo_.has_value() ? &gizmo_->before : nullptr;
}

auto SceneInteractionSession::GizmoOperation() const noexcept
    -> const editor_widgets::GizmoOperation* {
    return gizmo_.has_value() ? &gizmo_->operation : nullptr;
}

auto SceneInteractionSession::InspectorKey() const noexcept -> const UiKey* {
    return inspector_.has_value() ? &inspector_->key : nullptr;
}

auto SceneInteractionSession::InspectorAddress() const noexcept -> const InspectorPropertyAddress* {
    return inspector_.has_value() ? &inspector_->address : nullptr;
}

auto SceneInteractionSession::AwaitingPointerRelease() const noexcept -> bool {
    return awaitingPointerRelease_;
}

void SceneInteractionSession::ResetHeartbeat() noexcept {
    observedThisFrame_ = false;
}

void SceneInteractionSession::ObserveOwner() noexcept {
    observedThisFrame_ = true;
}

void SceneInteractionSession::NotePointerReleased() noexcept {
    awaitingPointerRelease_ = false;
}

auto SceneInteractionSession::BeginGizmo(InteractionIdentity identity,
                                         editor_widgets::GizmoOperation operation,
                                         scene::Transform before,
                                         editor_framework::IDocument& document, scene::World& world,
                                         std::span<const core::SceneEntityId> selected,
                                         PivotPoint pivotPoint, CoordinateSpace space)
    -> Result<void> {
    if (HasActiveGesture()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SceneInteractionSession already has an active interaction",
                                 ErrorSubsystem::Editor);
    }
    if (awaitingPointerRelease_) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "SceneInteractionSession cannot begin a gizmo until the pointer is released",
            ErrorSubsystem::Editor);
    }
    if (identity.entityId.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SceneInteractionSession cannot begin a gizmo without a "
                                 "SceneEntityId",
                                 ErrorSubsystem::Editor);
    }

    GizmoInteractionState state;
    if (identity.leaseId == 0) {
        identity.leaseId = nextLeaseId_++;
    }
    state.identity = identity;
    state.operation = operation;
    state.pivotPoint = pivotPoint;
    state.space = space;
    DUCT_TRY_ASSIGN(state.targets, editor_documents::CaptureTransformTargets(world, selected));
    if (state.targets.empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Gizmo requires selected transform targets",
                                 ErrorSubsystem::Editor);
    }
    state.before = before;
    state.preview = before;
    if (operation == editor_widgets::GizmoOperation::Scale) {
        const auto primary = world.FindBySceneId(identity.entityId);
        const auto* transform = primary.has_value()
                                    ? world.GetWorld().TryGetComponent<scene::Transform>(*primary)
                                    : nullptr;
        if (transform == nullptr) {
            return Result<void>::Err(ErrorCode::ComponentTypeNotFound,
                                     "Scale gizmo requires the primary Transform",
                                     ErrorSubsystem::Editor);
        }
        state.initialScale = {std::abs(transform->scale.x), std::abs(transform->scale.y),
                              std::abs(transform->scale.z)};
        if (!math::IsFinite(state.initialScale) || state.initialScale.x <= 0.0F ||
            state.initialScale.y <= 0.0F || state.initialScale.z <= 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scale gizmo requires finite non-zero axes; use Reset Scale "
                                     "to restore an exactly zero scale",
                                     ErrorSubsystem::Editor);
        }
    }
    auto begun = state.transaction.Begin(document, {.label = "Transform Entity"});
    if (begun.IsErr()) {
        return begun;
    }
    gizmo_ = std::move(state);
    return Result<void>::Ok();
}

auto SceneInteractionSession::PreviewGizmo(scene::World& world, const scene::Transform& candidate,
                                           math::float3 scaleDelta, bool uniformScale)
    -> Result<void> {
    if (!gizmo_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SceneInteractionSession has no active gizmo to preview",
                                 ErrorSubsystem::Editor);
    }
    const auto& before = gizmo_->before;
    DUCT_TRY_ASSIGN(
        auto inverse,
        math::float4x4::TRS(before.position, before.rotation, before.scale).TryInverse());
    auto applied = candidate;
    math::float3 requestedScale{};
    if (gizmo_->operation == editor_widgets::GizmoOperation::Scale) {
        if (!math::IsFinite(scaleDelta) || (uniformScale && scaleDelta.x <= -1.0F)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Scale gizmo gesture must be finite with a positive uniform factor",
                ErrorSubsystem::Editor);
        }
        // Native activation reports a preview before the pointer has moved. It must not
        // decompose unchanged thin matrices or create an undo entry.
        if (scaleDelta == math::float3{} && !gizmo_->changed) {
            return Result<void>::Ok();
        }
        const auto increment = scaleDelta;
        const auto initial = gizmo_->initialScale;
        const auto scaleAxis = [](float initial, float increment) {
            return increment == 0.0F ? initial : std::max(initial + increment, kMinimumGizmoScale);
        };
        requestedScale = uniformScale ? initial * (1.0F + increment.x)
                                      : math::float3{scaleAxis(initial.x, increment.x),
                                                     scaleAxis(initial.y, increment.y),
                                                     scaleAxis(initial.z, increment.z)};
        applied.scale = {before.scale.x * requestedScale.x / initial.x,
                         before.scale.y * requestedScale.y / initial.y,
                         before.scale.z * requestedScale.z / initial.z};
        if (!math::IsFinite(applied.scale)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scale gizmo increment exceeds the finite scale range",
                                     ErrorSubsystem::Editor);
        }
    }
    const auto delta =
        math::float4x4::TRS(applied.position, applied.rotation, applied.scale) * inverse;
    const bool unchangedScale =
        gizmo_->operation == editor_widgets::GizmoOperation::Scale && scaleDelta == math::float3{};
    std::vector<editor_documents::TransformChange> changes;
    for (const auto& target : gizmo_->targets) {
        const auto entity = world.FindBySceneId(target.id);
        const bool probeBox =
            entity && world.GetWorld().HasComponent<scene::ReflectionProbe>(*entity);
        if (unchangedScale) {
            changes.push_back({target.id, target.beforeLocal, target.beforeLocal});
        } else if (gizmo_->operation == editor_widgets::GizmoOperation::Scale &&
                   (probeBox || (gizmo_->space == CoordinateSpace::Local &&
                                 target.id == gizmo_->identity.entityId))) {
            // Probe box lengths follow authored scale axes, not the entity's rotated basis.
            // Multiplying the world matrix would introduce shear into a world-aligned volume.
            auto after = target.beforeLocal;
            after.scale = probeBox ? math::float3{after.scale.x * applied.scale.x / before.scale.x,
                                                  after.scale.y * applied.scale.y / before.scale.y,
                                                  after.scale.z * applied.scale.z / before.scale.z}
                                   : math::float3{std::copysign(requestedScale.x, after.scale.x),
                                                  std::copysign(requestedScale.y, after.scale.y),
                                                  std::copysign(requestedScale.z, after.scale.z)};
            const auto origin = target.beforeWorld.GetTranslation();
            if (gizmo_->pivotPoint != PivotPoint::Individual && origin != before.position) {
                const auto offset =
                    before.rotation.Inverse().RotateVector(origin - before.position);
                const auto worldPosition =
                    before.position +
                    before.rotation.RotateVector({offset.x * applied.scale.x / before.scale.x,
                                                  offset.y * applied.scale.y / before.scale.y,
                                                  offset.z * applied.scale.z / before.scale.z});
                DUCT_TRY_ASSIGN(auto parentInverse, target.parentWorld.TryInverse());
                const auto localPosition =
                    parentInverse *
                    math::float4{worldPosition.x, worldPosition.y, worldPosition.z, 1.0F};
                after.position = {localPosition.x, localPosition.y, localPosition.z};
            }
            changes.push_back({target.id, target.beforeLocal, after});
        } else {
            DUCT_TRY_ASSIGN(auto transformed, editor_documents::TransformChangesFromWorldDelta(
                                                  std::span{&target, 1}, delta, before.position,
                                                  gizmo_->pivotPoint == PivotPoint::Individual));
            changes.push_back(transformed.front());
        }
    }
    DUCT_TRY_ASSIGN(auto command, editor_documents::CreateSetTransformsCommand(changes));
    auto previewed = gizmo_->transaction.Preview(
        std::make_unique<TransformPreviewMutation>(world, std::move(command)));
    if (previewed.IsErr()) {
        return previewed;
    }
    gizmo_->changes = std::move(changes);
    gizmo_->preview = candidate;
    gizmo_->changed = !unchangedScale;
    return Result<void>::Ok();
}

auto SceneInteractionSession::CommitGizmo() -> Result<void> {
    if (!gizmo_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SceneInteractionSession has no active gizmo to commit",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto command, editor_documents::CreateSetTransformsCommand(gizmo_->changes));
    auto committed = gizmo_->transaction.Commit(std::move(command));
    gizmo_.reset();
    awaitingPointerRelease_ = false;
    if (committed.IsErr()) {
        return Result<void>::Err(std::move(committed).TakeError().WithContext(
            "SceneInteractionSession failed to commit the gizmo transform"));
    }
    return Result<void>::Ok();
}

auto SceneInteractionSession::BeginInspector(InteractionIdentity identity, UiKey key,
                                             InspectorPropertyAddress address,
                                             editor_framework::IDocument& document)
    -> Result<void> {
    if (HasActiveGesture()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SceneInteractionSession already has an active interaction",
                                 ErrorSubsystem::Editor);
    }
    if (!key.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SceneInteractionSession cannot begin an Inspector edit "
                                 "without a property key",
                                 ErrorSubsystem::Editor);
    }
    if (identity.entityId.IsNull() || address.entity.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SceneInteractionSession cannot begin an Inspector edit "
                                 "without a SceneEntityId",
                                 ErrorSubsystem::Editor);
    }

    if (identity.leaseId == 0) {
        identity.leaseId = nextLeaseId_++;
    }
    if (nextMergeGestureId_ == 0) {
        nextMergeGestureId_ = 1;
    }
    const editor_framework::CommandMergeKey mergeKey{.gestureId = nextMergeGestureId_++};
    DUCT_TRY(document.CommandStack().BeginMergeGesture(mergeKey));

    inspector_ = InspectorInteractionState{
        .identity = identity,
        .key = key,
        .address = std::move(address),
        .mergeKey = mergeKey,
        .document = &document,
    };
    return Result<void>::Ok();
}

auto SceneInteractionSession::UpdateInspector(std::unique_ptr<editor_framework::ICommand> command)
    -> Result<void> {
    if (!inspector_.has_value() || inspector_->document == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SceneInteractionSession has no active Inspector edit",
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

auto SceneInteractionSession::CommitInspector() -> Result<void> {
    if (!inspector_.has_value() || inspector_->document == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SceneInteractionSession has no active Inspector edit to "
                                 "commit",
                                 ErrorSubsystem::Editor);
    }
    auto* document = inspector_->document;
    const auto mergeKey = inspector_->mergeKey;
    inspector_.reset();
    return document->CommandStack().CommitMergeGesture(mergeKey);
}

auto SceneInteractionSession::FinishWithoutCommand() -> Result<void> {
    if (inspector_.has_value()) {
        return CommitInspector();
    }
    awaitingPointerRelease_ = false;
    return ReleaseGizmo();
}

auto SceneInteractionSession::Cancel(InteractionCancelReason reason) -> Result<void> {
    if (inspector_.has_value()) {
        ++inspectorInputGeneration_;
        auto released = CancelInspector();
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

auto SceneInteractionSession::ReleaseGizmo() -> Result<void> {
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

auto SceneInteractionSession::CancelInspector() -> Result<void> {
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
