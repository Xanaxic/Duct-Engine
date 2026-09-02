#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"

#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto ToolName(EditorToolId tool) -> std::string_view {
    switch (tool) {
    case EditorToolId::Select:
        return "select";
    case EditorToolId::Move:
        return "translate";
    case EditorToolId::Rotate:
        return "rotate";
    case EditorToolId::Scale:
        return "scale";
    case EditorToolId::Create:
        return "create";
    }
    return {};
}

[[nodiscard]] auto TransformIsFinite(const scene::Transform& transform) noexcept -> bool {
    return math::IsFinite(transform.position) && math::IsFinite(transform.rotation) &&
           math::IsFinite(transform.scale);
}

[[nodiscard]] auto TransformsNearlyEqual(const scene::Transform& left,
                                         const scene::Transform& right) noexcept -> bool {
    return math::NearlyEqual(left.position, right.position) &&
           math::NearlyEqual(left.rotation, right.rotation) &&
           math::NearlyEqual(left.scale, right.scale);
}

[[nodiscard]] auto ObservationCanBegin(const EditorGizmoObservation& observation) noexcept -> bool {
    return observation.started && observation.usingGizmo && observation.available &&
           !observation.entityId.IsNull() && TransformIsFinite(observation.source) &&
           TransformIsFinite(observation.candidate);
}

} // namespace

EditorSceneEditCoordinator::EditorSceneEditCoordinator(
    editor_framework::EditContext& editContext, EditorSceneInteractionSession& interaction,
    EditorSelectionController& selection) noexcept
    : editContext_(&editContext), interaction_(&interaction), selection_(&selection) {}

void EditorSceneEditCoordinator::SetToolManager(EditorToolManager* tools) noexcept {
    tools_ = tools;
}

void EditorSceneEditCoordinator::SetActiveDocument(
    editor_framework::IEditorDocument* document) noexcept {
    activeDocument_ = document;
}

auto EditorSceneEditCoordinator::DocumentGeneration() const noexcept -> std::uint64_t {
    return documentGeneration_;
}

auto EditorSceneEditCoordinator::SelectionGeneration() const noexcept -> std::uint64_t {
    return selection_->Generation();
}

auto EditorSceneEditCoordinator::HasActiveInteraction() const noexcept -> bool {
    return interaction_->IsActive();
}

auto EditorSceneEditCoordinator::CancelActive(EditorInteractionCancelReason reason)
    -> Result<void> {
    return interaction_->Cancel(reason);
}

auto EditorSceneEditCoordinator::BeginFrame() -> Result<void> {
    interaction_->ResetHeartbeat();
    ownerFactsObserved_ = false;
    lastOwnerFacts_ = {};
    return Result<void>::Ok();
}

auto EditorSceneEditCoordinator::EndFrame() -> Result<void> {
    if (!interaction_->IsActive()) {
        return Result<void>::Ok();
    }
    const auto* identity = interaction_->Identity();
    if (identity != nullptr && identity->documentGeneration != documentGeneration_) {
        return CancelActive(EditorInteractionCancelReason::DocumentChanging);
    }
    if (identity != nullptr && identity->selectionGeneration != selection_->Generation()) {
        return CancelActive(EditorInteractionCancelReason::SelectionChanging);
    }
    if (!interaction_->OwnerObservedThisFrame()) {
        return CancelActive(EditorInteractionCancelReason::OwnerNotObserved);
    }
    if (ownerFactsObserved_ && lastOwnerFacts_.navigationCaptured) {
        return CancelActive(EditorInteractionCancelReason::PointerCaptureLost);
    }
    if (ownerFactsObserved_ && !lastOwnerFacts_.imageFocused) {
        return CancelActive(EditorInteractionCancelReason::ViewportFocusLost);
    }
    return Result<void>::Ok();
}

auto EditorSceneEditCoordinator::AbortFrame(EditorInteractionCancelReason reason) -> Result<void> {
    return CancelActive(reason);
}

auto EditorSceneEditCoordinator::RequestSelection(const EditorSelectionRequest& request)
    -> Result<void> {
    if (request.target.has_value() && editContext_->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneEditCoordinator selection requires a SceneWorld",
                                 ErrorSubsystem::Editor);
    }
    return selection_->Apply(request, editContext_->sceneWorld, *editContext_, *interaction_);
}

auto EditorSceneEditCoordinator::RequestTool(EditorToolId tool) -> Result<void> {
    if (tools_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneEditCoordinator has no tool manager",
                                 ErrorSubsystem::Editor);
    }
    const auto name = ToolName(tool);
    if (name.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneEditCoordinator received an unknown tool",
                                 ErrorSubsystem::Editor);
    }
    if (tools_->ActiveToolName() == name) {
        return Result<void>::Ok();
    }
    DUCT_TRY(CancelActive(EditorInteractionCancelReason::ToolChanging));
    return tools_->Activate(name);
}

auto EditorSceneEditCoordinator::ReconcileSelection() -> Result<void> {
    if (editContext_->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneEditCoordinator reconcile requires a SceneWorld",
                                 ErrorSubsystem::Editor);
    }
    return selection_->Reconcile(*editContext_->sceneWorld, *editContext_, *interaction_);
}

auto EditorSceneEditCoordinator::NotifyDocumentChanging() -> Result<void> {
    DUCT_TRY(CancelActive(EditorInteractionCancelReason::DocumentChanging));
    ++documentGeneration_;
    return Result<void>::Ok();
}

auto EditorSceneEditCoordinator::NotifyModalOpening() -> Result<void> {
    return CancelActive(EditorInteractionCancelReason::ModalOpening);
}

auto EditorSceneEditCoordinator::ObserveGizmo(const EditorGizmoObservation& observation,
                                              EditorGizmoOwnerFacts ownerFacts) -> Result<void> {
    lastOwnerFacts_ = ownerFacts;
    ownerFactsObserved_ = true;

    const auto cancelObserved = [&](EditorInteractionCancelReason reason) -> Result<void> {
        auto cancelled = CancelActive(reason);
        if (!observation.usingGizmo) {
            interaction_->NotePointerReleased();
        }
        return cancelled;
    };

    if (!observation.usingGizmo) {
        interaction_->NotePointerReleased();
    }

    if (!interaction_->IsActive()) {
        if (ownerFacts.navigationCaptured || !ownerFacts.imageFocused) {
            return Result<void>::Ok();
        }
        if (interaction_->AwaitingPointerRelease() || !ObservationCanBegin(observation)) {
            return Result<void>::Ok();
        }
        if (editContext_->sceneWorld == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "EditorSceneEditCoordinator gizmo begin requires a SceneWorld",
                                     ErrorSubsystem::Editor);
        }
        if (activeDocument_ == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "EditorSceneEditCoordinator gizmo begin requires an active document",
                ErrorSubsystem::Editor);
        }

        EditorInteractionIdentity identity{
            .documentGeneration = documentGeneration_,
            .selectionGeneration = selection_->Generation(),
            .entityId = observation.entityId,
        };
        DUCT_TRY(interaction_->BeginGizmo(identity, observation.operation, observation.source,
                                          *activeDocument_));
        interaction_->ObserveOwner();
        if (observation.changed) {
            auto previewed =
                interaction_->PreviewGizmo(*editContext_->sceneWorld, observation.candidate);
            if (previewed.IsErr()) {
                auto cancelled = cancelObserved(EditorInteractionCancelReason::PreviewFailed);
                if (cancelled.IsErr()) {
                    return Result<void>::Err(std::move(previewed).TakeError().WithRelated(
                        std::move(cancelled).TakeError()));
                }
                return previewed;
            }
        }
        return Result<void>::Ok();
    }

    interaction_->ObserveOwner();
    if (ownerFacts.navigationCaptured) {
        return cancelObserved(EditorInteractionCancelReason::PointerCaptureLost);
    }
    if (!ownerFacts.imageFocused) {
        return cancelObserved(EditorInteractionCancelReason::ViewportFocusLost);
    }
    const auto* identity = interaction_->Identity();
    if (identity == nullptr) {
        return cancelObserved(EditorInteractionCancelReason::TargetInvalidated);
    }
    const auto* frozenOperation = interaction_->GizmoOperation();
    if (frozenOperation != nullptr && observation.available &&
        observation.operation != *frozenOperation) {
        return cancelObserved(EditorInteractionCancelReason::ToolChanging);
    }
    if (!observation.available || observation.entityId.IsNull() ||
        observation.entityId != identity->entityId) {
        return cancelObserved(EditorInteractionCancelReason::TargetInvalidated);
    }
    if (!TransformIsFinite(observation.source) || !TransformIsFinite(observation.candidate)) {
        return cancelObserved(EditorInteractionCancelReason::PreviewFailed);
    }
    if (editContext_->sceneWorld == nullptr) {
        return cancelObserved(EditorInteractionCancelReason::TargetInvalidated);
    }

    if (observation.usingGizmo) {
        if (!observation.changed) {
            return Result<void>::Ok();
        }
        auto previewed =
            interaction_->PreviewGizmo(*editContext_->sceneWorld, observation.candidate);
        if (previewed.IsErr()) {
            auto cancelled = cancelObserved(EditorInteractionCancelReason::PreviewFailed);
            if (cancelled.IsErr()) {
                return Result<void>::Err(
                    std::move(previewed).TakeError().WithRelated(std::move(cancelled).TakeError()));
            }
            return previewed;
        }
        return Result<void>::Ok();
    }

    if (!observation.ended) {
        return cancelObserved(EditorInteractionCancelReason::PointerCaptureLost);
    }

    const auto* before = interaction_->GizmoBefore();
    if (before == nullptr) {
        return cancelObserved(EditorInteractionCancelReason::TargetInvalidated);
    }
    if (TransformsNearlyEqual(*before, observation.candidate)) {
        return interaction_->FinishWithoutCommand();
    }
    return interaction_->CommitGizmo(observation.candidate);
}

} // namespace duct::editor
