#include "editor_command_router.h"

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/delete_entity_command.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"

#include <functional>
#include <memory>
#include <string>

namespace duct::editor {

namespace {

class LambdaCommandHandler final : public editor_framework::IEditorCommandHandler {
  public:
    using CanExecuteFn =
        std::function<Result<bool>(const editor_framework::EditorCommandInvokeContext&)>;
    using ExecuteFn = std::function<Result<void>(editor_framework::EditorCommandInvokeContext&)>;

    LambdaCommandHandler(CanExecuteFn canExecute, ExecuteFn execute)
        : canExecute_(std::move(canExecute)), execute_(std::move(execute)) {}

    [[nodiscard]] auto CanExecute(const editor_framework::EditorCommandInvokeContext& ctx) const
        -> Result<bool> override {
        return canExecute_(ctx);
    }

    [[nodiscard]] auto Execute(editor_framework::EditorCommandInvokeContext& ctx)
        -> Result<void> override {
        return execute_(ctx);
    }

  private:
    CanExecuteFn canExecute_;
    ExecuteFn execute_;
};

[[nodiscard]] auto AlwaysExecutable(const editor_framework::EditorCommandInvokeContext&)
    -> Result<bool> {
    return Result<bool>::Ok(true);
}

} // namespace

auto EditorCommandRouter::Initialize(EditorCommandRouterDesc desc) -> Result<void> {
    desc_ = desc;
    return Validate();
}

auto EditorCommandRouter::Validate() const -> Result<void> {
    if (desc_.commands == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRouter: command registry is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRouter: edit context is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.documents == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRouter: document controller is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.tools == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRouter: tool manager is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.sceneEdit == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRouter: scene edit coordinator is required",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto EditorCommandRouter::UndoSceneEdit() -> Result<void> {
    if (desc_.editContext == nullptr || desc_.editContext->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "UndoSceneEdit: scene unavailable",
                                 duct::ErrorSubsystem::Editor);
    }
    // Command availability is product UI state, not an exceptional condition. The command stack
    // intentionally remains strict so direct misuse is still diagnosed; the router is the
    // boundary that turns an unavailable user action into a no-op. An active gesture must be
    // cancelled before that availability check so preview cannot outlive Ctrl+Z / Ctrl+Y.
    DUCT_TRY(desc_.sceneEdit->CancelActive(EditorInteractionCancelReason::DocumentChanging));
    if (!desc_.editContext->commandStack.CanUndo()) {
        return Result<void>::Ok();
    }
    editor_documents::SceneCommandContext cmdCtx(*desc_.editContext->sceneWorld);
    DUCT_TRY(desc_.editContext->commandStack.Undo(cmdCtx));
    return desc_.sceneEdit->ReconcileSelection();
}

auto EditorCommandRouter::CanDeleteSceneEdit() const noexcept -> bool {
    if (desc_.editContext == nullptr || desc_.editContext->sceneWorld == nullptr ||
        desc_.editContext->commandStack.IsMergeGestureActive() ||
        desc_.sceneEdit->HasActiveInteraction()) {
        return false;
    }
    const auto& selection = desc_.editContext->selection;
    if (!selection.primary.has_value()) {
        return false;
    }
    const auto entity = *selection.primary;
    return desc_.editContext->sceneWorld->GetWorld().IsEntityValid(entity) &&
           desc_.editContext->sceneWorld->GetSceneId(entity).has_value();
}

auto EditorCommandRouter::DeleteSceneEdit() -> Result<void> {
    if (desc_.editContext == nullptr || desc_.editContext->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DeleteSceneEdit: scene unavailable",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.editContext->commandStack.IsMergeGestureActive() ||
        desc_.sceneEdit->HasActiveInteraction()) {
        return Result<void>::Ok();
    }

    auto& selection = desc_.editContext->selection;
    if (!selection.primary.has_value()) {
        return Result<void>::Ok();
    }
    auto rootId = desc_.editContext->sceneWorld->GetSceneId(*selection.primary);
    if (!rootId.has_value() || !desc_.editContext->sceneWorld->FindBySceneId(*rootId).has_value()) {
        return Result<void>::Ok();
    }

    auto command =
        editor_documents::DeleteEntityCommand::Create(*desc_.editContext->sceneWorld, *rootId);
    if (command.IsErr()) {
        return Result<void>::Err(std::move(command).TakeError());
    }
    editor_documents::SceneCommandContext cmdCtx(*desc_.editContext->sceneWorld);
    auto executed = desc_.editContext->commandStack.Execute(std::move(command).Unwrap(), cmdCtx);
    if (executed.IsErr()) {
        return executed;
    }
    return desc_.sceneEdit->ReconcileSelection();
}

auto EditorCommandRouter::RedoSceneEdit() -> Result<void> {
    if (desc_.editContext == nullptr || desc_.editContext->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "RedoSceneEdit: scene unavailable",
                                 duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY(desc_.sceneEdit->CancelActive(EditorInteractionCancelReason::DocumentChanging));
    if (!desc_.editContext->commandStack.CanRedo()) {
        return Result<void>::Ok();
    }
    editor_documents::SceneCommandContext cmdCtx(*desc_.editContext->sceneWorld);
    DUCT_TRY(desc_.editContext->commandStack.Redo(cmdCtx));
    return desc_.sceneEdit->ReconcileSelection();
}

auto EditorCommandRouter::RegisterBuiltinCommands() -> Result<void> {
    if (auto valid = Validate(); valid.IsErr()) {
        return valid;
    }

    const auto registerCommand =
        [this](editor_framework::EditorCommandDesc desc,
               std::unique_ptr<editor_framework::IEditorCommandHandler> handler) -> Result<void> {
        auto registered = desc_.commands->Register(desc, std::move(handler));
        if (registered.IsErr()) {
            return Result<void>::Err(std::move(registered).TakeError());
        }
        return Result<void>::Ok();
    };

    DUCT_TRY(registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.file.open_scene",
                                            .displayName = "Open Scene",
                                            .defaultActionName = ""},
        std::make_unique<LambdaCommandHandler>(
            AlwaysExecutable,
            [this](editor_framework::EditorCommandInvokeContext& ctx) -> Result<void> {
                DUCT_TRY(desc_.sceneEdit->NotifyDocumentChanging());
                return desc_.documents->RequestOpenScene(
                    ctx.services != nullptr ? ctx.services->ownerWindow : nullptr);
            })));

    DUCT_TRY(registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.file.save",
                                            .displayName = "Save",
                                            .defaultActionName = "duct.action.save"},
        std::make_unique<LambdaCommandHandler>(
            [this](const editor_framework::EditorCommandInvokeContext&) {
                return Result<bool>::Ok(desc_.documents->CanSaveSceneNow());
            },
            [this](editor_framework::EditorCommandInvokeContext& ctx) -> Result<void> {
                auto saved = desc_.documents->SaveSceneNow(
                    ctx.services != nullptr ? ctx.services->ownerWindow : nullptr);
                if (saved.IsErr()) {
                    return Result<void>::Err(std::move(saved).TakeError());
                }
                return Result<void>::Ok();
            })));

    DUCT_TRY(registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.file.save_as",
                                            .displayName = "Save As",
                                            .defaultActionName = ""},
        std::make_unique<LambdaCommandHandler>(
            AlwaysExecutable,
            [this](editor_framework::EditorCommandInvokeContext& ctx) -> Result<void> {
                auto saved = desc_.documents->SaveSceneAsWithDialog(
                    ctx.services != nullptr ? ctx.services->ownerWindow : nullptr);
                if (saved.IsErr()) {
                    return Result<void>::Err(std::move(saved).TakeError());
                }
                return Result<void>::Ok();
            })));

    DUCT_TRY(registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.edit.undo",
                                            .displayName = "Undo",
                                            .defaultActionName = "duct.action.undo"},
        std::make_unique<LambdaCommandHandler>(
            [this](const editor_framework::EditorCommandInvokeContext&) {
                return Result<bool>::Ok(desc_.editContext->commandStack.CanUndo() ||
                                        desc_.sceneEdit->HasActiveInteraction());
            },
            [this](editor_framework::EditorCommandInvokeContext&) { return UndoSceneEdit(); })));

    DUCT_TRY(registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.edit.redo",
                                            .displayName = "Redo",
                                            .defaultActionName = "duct.action.redo"},
        std::make_unique<LambdaCommandHandler>(
            [this](const editor_framework::EditorCommandInvokeContext&) {
                return Result<bool>::Ok(desc_.editContext->commandStack.CanRedo() ||
                                        desc_.sceneEdit->HasActiveInteraction());
            },
            [this](editor_framework::EditorCommandInvokeContext&) { return RedoSceneEdit(); })));

    DUCT_TRY(registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.edit.delete",
                                            .displayName = "Delete",
                                            .defaultActionName = "duct.action.edit.delete"},
        std::make_unique<LambdaCommandHandler>(
            [this](const editor_framework::EditorCommandInvokeContext&) {
                return Result<bool>::Ok(CanDeleteSceneEdit());
            },
            [this](editor_framework::EditorCommandInvokeContext&) { return DeleteSceneEdit(); })));

    const auto registerToolCommand = [&](std::string_view stableName, std::string_view displayName,
                                         std::string_view actionName,
                                         EditorToolId tool) -> Result<void> {
        return registerCommand(
            editor_framework::EditorCommandDesc{.stableName = stableName,
                                                .displayName = displayName,
                                                .defaultActionName = actionName},
            std::make_unique<LambdaCommandHandler>(
                AlwaysExecutable, [this, tool](editor_framework::EditorCommandInvokeContext&) {
                    return desc_.sceneEdit->RequestTool(tool);
                }));
    };

    DUCT_TRY(registerToolCommand("duct.command.tool.select", "Select", "duct.action.tool.select",
                                 EditorToolId::Select));
    DUCT_TRY(registerToolCommand("duct.command.tool.create", "Create", "duct.action.tool.create",
                                 EditorToolId::Create));
    DUCT_TRY(registerToolCommand("duct.command.tool.translate", "Translate",
                                 "duct.action.tool.translate", EditorToolId::Move));
    DUCT_TRY(registerToolCommand("duct.command.tool.rotate", "Rotate", "duct.action.tool.rotate",
                                 EditorToolId::Rotate));
    DUCT_TRY(registerToolCommand("duct.command.tool.scale", "Scale", "duct.action.tool.scale",
                                 EditorToolId::Scale));

    return Result<void>::Ok();
}

auto EditorCommandRouter::ResolveDefaultCommand(std::string_view actionName) const
    -> Result<std::optional<editor_framework::EditorCommandId>> {
    if (auto valid = Validate(); valid.IsErr()) {
        return Result<std::optional<editor_framework::EditorCommandId>>::Err(
            std::move(valid).TakeError());
    }
    return desc_.commands->FindByDefaultActionName(actionName);
}

auto EditorCommandRouter::Execute(editor_framework::EditorCommandId command,
                                  editor_framework::EditorServices& services) -> Result<void> {
    if (auto valid = Validate(); valid.IsErr()) {
        return valid;
    }
    editor_framework::EditorCommandInvokeContext invokeCtx{.services = &services};
    DUCT_TRY_ASSIGN(const bool canExecute, desc_.commands->CanExecute(command, invokeCtx));
    if (!canExecute) {
        return Result<void>::Ok();
    }
    return desc_.commands->Execute(command, invokeCtx);
}

auto EditorCommandRouter::ExecuteByName(std::string_view stableName,
                                        editor_framework::EditorServices& services)
    -> Result<void> {
    if (auto valid = Validate(); valid.IsErr()) {
        return valid;
    }
    auto id = desc_.commands->Find(stableName);
    if (id.IsErr()) {
        return Result<void>::Err(std::move(id).TakeError());
    }
    return Execute(id.Unwrap(), services);
}

} // namespace duct::editor
