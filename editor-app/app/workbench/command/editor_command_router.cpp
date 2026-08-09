#include "editor_command_router.h"

#include "editor-app/app/workbench/document/editor_document_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_menu_registry.h"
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
    if (desc_.menus == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRouter: menu registry is required",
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
    if (desc_.layout == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRouter: layout manager is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.tools == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRouter: tool manager is required",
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
    // boundary that turns an unavailable user action into a no-op.
    if (!desc_.editContext->commandStack.CanUndo()) {
        return Result<void>::Ok();
    }
    editor_documents::SceneCommandContext cmdCtx(*desc_.editContext->sceneWorld);
    return desc_.editContext->commandStack.Undo(cmdCtx);
}

auto EditorCommandRouter::RedoSceneEdit() -> Result<void> {
    if (desc_.editContext == nullptr || desc_.editContext->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "RedoSceneEdit: scene unavailable",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!desc_.editContext->commandStack.CanRedo()) {
        return Result<void>::Ok();
    }
    editor_documents::SceneCommandContext cmdCtx(*desc_.editContext->sceneWorld);
    return desc_.editContext->commandStack.Redo(cmdCtx);
}

auto EditorCommandRouter::RegisterBuiltinCommandsAndMenus() -> Result<void> {
    if (auto valid = Validate(); valid.IsErr()) {
        return valid;
    }

    const auto registerCommand =
        [this](editor_framework::EditorCommandDesc desc,
               std::unique_ptr<editor_framework::IEditorCommandHandler> handler)
        -> Result<editor_framework::EditorCommandId> {
        return desc_.commands->Register(desc, std::move(handler));
    };

    auto openScene = registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.file.open_scene",
                                            .displayName = "Open Scene",
                                            .defaultActionName = ""},
        std::make_unique<LambdaCommandHandler>(
            [this](editor_framework::EditorCommandInvokeContext& ctx) -> Result<void> {
                return desc_.documents->RequestOpenScene(
                    ctx.services != nullptr ? ctx.services->ownerWindow : nullptr);
            }));
    if (openScene.IsErr()) {
        return Result<void>::Err(std::move(openScene).TakeError());
    }

    auto save = registerCommand(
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
            }));
    if (save.IsErr()) {
        return Result<void>::Err(std::move(save).TakeError());
    }

    auto saveAs = registerCommand(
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
            }));
    if (saveAs.IsErr()) {
        return Result<void>::Err(std::move(saveAs).TakeError());
    }

    auto undo = registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.edit.undo",
                                            .displayName = "Undo",
                                            .defaultActionName = "duct.action.undo"},
        std::make_unique<LambdaCommandHandler>(
            [this](editor_framework::EditorCommandInvokeContext&) { return UndoSceneEdit(); }));
    if (undo.IsErr()) {
        return Result<void>::Err(std::move(undo).TakeError());
    }

    auto redo = registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.edit.redo",
                                            .displayName = "Redo",
                                            .defaultActionName = "duct.action.redo"},
        std::make_unique<LambdaCommandHandler>(
            [this](editor_framework::EditorCommandInvokeContext&) { return RedoSceneEdit(); }));
    if (redo.IsErr()) {
        return Result<void>::Err(std::move(redo).TakeError());
    }

    auto resetLayout = registerCommand(
        editor_framework::EditorCommandDesc{.stableName = "duct.command.view.reset_layout",
                                            .displayName = "Reset Layout",
                                            .defaultActionName = ""},
        std::make_unique<LambdaCommandHandler>(
            [this](editor_framework::EditorCommandInvokeContext&) {
                return desc_.layout->ResetToBuiltInDefault();
            }));
    if (resetLayout.IsErr()) {
        return Result<void>::Err(std::move(resetLayout).TakeError());
    }

    const auto registerToolCommand =
        [&](std::string_view stableName, std::string_view displayName, std::string_view actionName,
            std::string_view toolName) -> Result<editor_framework::EditorCommandId> {
        return registerCommand(editor_framework::EditorCommandDesc{.stableName = stableName,
                                                                   .displayName = displayName,
                                                                   .defaultActionName = actionName},
                               std::make_unique<LambdaCommandHandler>(
                                   [this, tool = std::string(toolName)](
                                       editor_framework::EditorCommandInvokeContext&) {
                                       return desc_.tools->Activate(tool);
                                   }));
    };

    auto select = registerToolCommand("duct.command.tool.select", "Select",
                                      "duct.action.tool.select", "select");
    if (select.IsErr()) {
        return Result<void>::Err(std::move(select).TakeError());
    }
    auto translate = registerToolCommand("duct.command.tool.translate", "Translate",
                                         "duct.action.tool.translate", "translate");
    if (translate.IsErr()) {
        return Result<void>::Err(std::move(translate).TakeError());
    }
    auto rotate = registerToolCommand("duct.command.tool.rotate", "Rotate",
                                      "duct.action.tool.rotate", "rotate");
    if (rotate.IsErr()) {
        return Result<void>::Err(std::move(rotate).TakeError());
    }
    auto scale =
        registerToolCommand("duct.command.tool.scale", "Scale", "duct.action.tool.scale", "scale");
    if (scale.IsErr()) {
        return Result<void>::Err(std::move(scale).TakeError());
    }

    if (auto result = desc_.menus->RegisterMenuItem(
            editor_framework::EditorMenuItemDesc{.command = openScene.Unwrap(),
                                                 .path = "File/Open Scene",
                                                 .label = "Open Scene",
                                                 .shortcut = "",
                                                 .order = 5});
        result.IsErr()) {
        return result;
    }
    if (auto result = desc_.menus->RegisterMenuItem(
            editor_framework::EditorMenuItemDesc{.command = save.Unwrap(),
                                                 .path = "File/Save",
                                                 .label = "Save",
                                                 .shortcut = "Ctrl+S",
                                                 .order = 10});
        result.IsErr()) {
        return result;
    }
    if (auto result = desc_.menus->RegisterMenuItem(
            editor_framework::EditorMenuItemDesc{.command = saveAs.Unwrap(),
                                                 .path = "File/Save As",
                                                 .label = "Save As",
                                                 .shortcut = "",
                                                 .order = 20});
        result.IsErr()) {
        return result;
    }
    if (auto result = desc_.menus->RegisterMenuItem(
            editor_framework::EditorMenuItemDesc{.command = undo.Unwrap(),
                                                 .path = "Edit/Undo",
                                                 .label = "Undo",
                                                 .shortcut = "Ctrl+Z",
                                                 .order = 10});
        result.IsErr()) {
        return result;
    }
    if (auto result = desc_.menus->RegisterMenuItem(
            editor_framework::EditorMenuItemDesc{.command = redo.Unwrap(),
                                                 .path = "Edit/Redo",
                                                 .label = "Redo",
                                                 .shortcut = "Ctrl+Y",
                                                 .order = 20});
        result.IsErr()) {
        return result;
    }
    if (auto result = desc_.menus->RegisterMenuItem(
            editor_framework::EditorMenuItemDesc{.command = resetLayout.Unwrap(),
                                                 .path = "View/Reset Layout",
                                                 .label = "Reset Layout",
                                                 .shortcut = "",
                                                 .order = 10});
        result.IsErr()) {
        return result;
    }
    if (auto result = desc_.menus->RegisterMenuItem(
            editor_framework::EditorMenuItemDesc{.command = select.Unwrap(),
                                                 .path = "Tools/Select",
                                                 .label = "Select",
                                                 .shortcut = "Q",
                                                 .order = 10});
        result.IsErr()) {
        return result;
    }
    if (auto result = desc_.menus->RegisterMenuItem(
            editor_framework::EditorMenuItemDesc{.command = translate.Unwrap(),
                                                 .path = "Tools/Translate",
                                                 .label = "Translate",
                                                 .shortcut = "W",
                                                 .order = 20});
        result.IsErr()) {
        return result;
    }
    if (auto result = desc_.menus->RegisterMenuItem(
            editor_framework::EditorMenuItemDesc{.command = rotate.Unwrap(),
                                                 .path = "Tools/Rotate",
                                                 .label = "Rotate",
                                                 .shortcut = "E",
                                                 .order = 30});
        result.IsErr()) {
        return result;
    }
    return desc_.menus->RegisterMenuItem(
        editor_framework::EditorMenuItemDesc{.command = scale.Unwrap(),
                                             .path = "Tools/Scale",
                                             .label = "Scale",
                                             .shortcut = "R",
                                             .order = 40});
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
