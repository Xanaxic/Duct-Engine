#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_framework/edit_context.h"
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

} // namespace

EditorSceneEditCoordinator::EditorSceneEditCoordinator(
    editor_framework::EditContext& editContext, EditorSceneInteractionSession& interaction,
    EditorSelectionController& selection) noexcept
    : editContext_(&editContext), interaction_(&interaction), selection_(&selection) {}

void EditorSceneEditCoordinator::SetToolManager(EditorToolManager* tools) noexcept {
    tools_ = tools;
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

auto EditorSceneEditCoordinator::CombineCancelResults(Result<void> sessionResult,
                                                      Result<void> toolsResult, const char* context)
    -> Result<void> {
    if (sessionResult.IsOk() && toolsResult.IsOk()) {
        return Result<void>::Ok();
    }
    if (sessionResult.IsErr() && toolsResult.IsOk()) {
        return Result<void>::Err(std::move(sessionResult).TakeError().WithContext(context));
    }
    if (sessionResult.IsOk() && toolsResult.IsErr()) {
        return Result<void>::Err(std::move(toolsResult).TakeError().WithContext(context));
    }
    return Result<void>::Err(std::move(sessionResult)
                                 .TakeError()
                                 .WithContext(context)
                                 .WithRelated(std::move(toolsResult).TakeError()));
}

auto EditorSceneEditCoordinator::CancelActive(EditorInteractionCancelReason reason)
    -> Result<void> {
    auto sessionResult = interaction_->Cancel(reason);
    Result<void> toolsResult = Result<void>::Ok();
    if (tools_ != nullptr && tools_->Transaction().IsActive()) {
        toolsResult = tools_->Transaction().Cancel();
    }
    return CombineCancelResults(std::move(sessionResult), std::move(toolsResult),
                                "EditorSceneEditCoordinator failed to cancel the active gesture");
}

auto EditorSceneEditCoordinator::BeginFrame() -> Result<void> {
    interaction_->ResetHeartbeat();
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

} // namespace duct::editor
