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
    using Fn = std::function<Result<void>(editor_framework::EditorCommandInvokeContext&)>;

    explicit LambdaCommandHandler(Fn fn) : fn_(std::move(fn)) {}

    [[nodiscard]] auto Execute(editor_framework::EditorCommandInvokeContext& ctx)
        -> Result<void> override {
        return fn_(ctx);
    }

  private:
    Fn fn_;
};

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
            [this](editor_framework::EditorCommandInvokeContext&) { return UndoSceneEdit(); })));

    DUCT_TRY(registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.edit.redo",
                                            .displayName = "Redo",
                                            .defaultActionName = "duct.action.redo"},
        std::make_unique<LambdaCommandHandler>(
            [this](editor_framework::EditorCommandInvokeContext&) { return RedoSceneEdit(); })));

    DUCT_TRY(registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.edit.delete",
                                            .displayName = "Delete",
                                            .defaultActionName = ""},
        std::make_unique<LambdaCommandHandler>(
            [this](editor_framework::EditorCommandInvokeContext&) { return DeleteSceneEdit(); })));

    const auto registerToolCommand = [&](std::string_view stableName, std::string_view displayName,
                                         std::string_view actionName,
                                         EditorToolId tool) -> Result<void> {
        return registerCommand(editor_framework::EditorCommandDesc{.stableName = stableName,
                                                                   .displayName = displayName,
                                                                   .defaultActionName = actionName},
                               std::make_unique<LambdaCommandHandler>(
                                   [this, tool](editor_framework::EditorCommandInvokeContext&) {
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
    editor_framework::EditorCommandInvokeContext invokeCtx{.services = &services};
    return desc_.commands->Execute(id.Unwrap(), invokeCtx);
}

} // namespace duct::editor
