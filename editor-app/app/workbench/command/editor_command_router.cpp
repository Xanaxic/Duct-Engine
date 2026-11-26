#include "editor_command_router.h"

#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_lighting_bake.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor-app/app/workbench/viewport/editor_viewport_picker.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/delete_entity_command.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace duct::editor {

namespace {

using editor_framework::CommandAvailability;

class LambdaCommandHandler final : public editor_framework::ICommandHandler {
  public:
    using CanExecuteFn =
        std::function<Result<CommandAvailability>(const editor_framework::CommandInvokeContext&)>;
    using ExecuteFn = std::function<Result<void>(editor_framework::CommandInvokeContext&)>;

    LambdaCommandHandler(const CommandRouter& router, CanExecuteFn canExecute, ExecuteFn execute,
                         bool sceneEditRequired = true)
        : router_(router), canExecute_(std::move(canExecute)), execute_(std::move(execute)),
          sceneEditRequired_(sceneEditRequired) {}

    [[nodiscard]] auto CanExecute(const editor_framework::CommandInvokeContext& ctx) const
        -> Result<CommandAvailability> override {
        if (sceneEditRequired_) {
            const auto admission = router_.CanExecute();
            if (!admission.executable)
                return Result<CommandAvailability>::Ok(admission);
        }
        return canExecute_(ctx);
    }

    [[nodiscard]] auto Execute(editor_framework::CommandInvokeContext& ctx)
        -> Result<void> override {
        return execute_(ctx);
    }

  private:
    const CommandRouter& router_;
    CanExecuteFn canExecute_;
    ExecuteFn execute_;
    bool sceneEditRequired_;
};

[[nodiscard]] auto AlwaysExecutable(const editor_framework::CommandInvokeContext&)
    -> Result<CommandAvailability> {
    return Result<CommandAvailability>::Ok({.executable = true});
}

} // namespace

auto CommandRouter::Initialize(CommandRouterDesc desc) -> Result<void> {
    desc_ = desc;
    return Validate();
}

auto CommandRouter::CanExecute() const -> CommandAvailability {
    if ((desc_.playMode != nullptr && *desc_.playMode != PlayMode::Edit) ||
        (desc_.pendingPlayMode != nullptr && desc_.pendingPlayMode->has_value()))
        return {.executable = false,
                .reason = "Scene editing is unavailable during Play or Simulate"};
    return {.executable = true};
}

auto CommandRouter::Validate() const -> Result<void> {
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

auto CommandRouter::UndoSceneEdit() -> Result<void> {
    if (desc_.editContext == nullptr || desc_.editContext->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "UndoSceneEdit: scene unavailable",
                                 duct::ErrorSubsystem::Editor);
    }
    // Command availability is product UI state, not an exceptional condition. The command stack
    // intentionally remains strict so direct misuse is still diagnosed; the router is the
    // boundary that turns an unavailable user action into a no-op. An active gesture must be
    // cancelled before that availability check so preview cannot outlive Ctrl+Z / Ctrl+Y.
    DUCT_TRY(desc_.sceneEdit->CancelActive(InteractionCancelReason::DocumentChanging));
    if (!desc_.editContext->commandStack.CanUndo()) {
        return Result<void>::Ok();
    }
    editor_documents::SceneCommandContext cmdCtx(*desc_.editContext->sceneWorld);
    DUCT_TRY(desc_.editContext->commandStack.Undo(cmdCtx));
    return desc_.sceneEdit->ReconcileSelection();
}

auto CommandRouter::CanDeleteSceneEdit() const noexcept -> bool {
    if (desc_.editContext == nullptr || desc_.editContext->sceneWorld == nullptr ||
        desc_.editContext->commandStack.IsMergeGestureActive() ||
        desc_.sceneEdit->HasActiveInteraction()) {
        return false;
    }
    const auto& world = *desc_.editContext->sceneWorld;
    return std::any_of(desc_.editContext->selection.selected.begin(),
                       desc_.editContext->selection.selected.end(), [&](ecs::EntityHandle entity) {
                           return world.GetWorld().IsEntityValid(entity) &&
                                  world.GetSceneId(entity).has_value();
                       });
}

auto CommandRouter::DeleteSceneEdit() -> Result<void> {
    if (desc_.editContext == nullptr || desc_.editContext->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DeleteSceneEdit: scene unavailable",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.editContext->commandStack.IsMergeGestureActive() ||
        desc_.sceneEdit->HasActiveInteraction()) {
        return Result<void>::Ok();
    }

    auto& world = *desc_.editContext->sceneWorld;
    std::vector<core::SceneEntityId> selected;
    for (const auto entity : desc_.editContext->selection.selected) {
        if (const auto id = world.GetSceneId(entity);
            world.GetWorld().IsEntityValid(entity) && id.has_value()) {
            selected.push_back(*id);
        }
    }
    if (selected.empty()) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto command, editor_documents::CreateDeleteEntitiesCommand(world, selected));
    editor_documents::SceneCommandContext cmdCtx(*desc_.editContext->sceneWorld);
    auto executed = desc_.editContext->commandStack.Execute(std::move(command), cmdCtx);
    if (executed.IsErr()) {
        return executed;
    }
    return desc_.sceneEdit->ReconcileSelection();
}

auto CommandRouter::RedoSceneEdit() -> Result<void> {
    if (desc_.editContext == nullptr || desc_.editContext->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "RedoSceneEdit: scene unavailable",
                                 duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY(desc_.sceneEdit->CancelActive(InteractionCancelReason::DocumentChanging));
    if (!desc_.editContext->commandStack.CanRedo()) {
        return Result<void>::Ok();
    }
    editor_documents::SceneCommandContext cmdCtx(*desc_.editContext->sceneWorld);
    DUCT_TRY(desc_.editContext->commandStack.Redo(cmdCtx));
    return desc_.sceneEdit->ReconcileSelection();
}

auto CommandRouter::RegisterBuiltinCommands() -> Result<void> {
    if (auto valid = Validate(); valid.IsErr()) {
        return valid;
    }

    const auto registerCommand =
        [this](editor_framework::CommandDesc desc,
               std::unique_ptr<editor_framework::ICommandHandler> handler) -> Result<void> {
        auto registered = desc_.commands->Register(desc, std::move(handler));
        if (registered.IsErr()) {
            return Result<void>::Err(std::move(registered).TakeError());
        }
        return Result<void>::Ok();
    };

    DUCT_TRY(
        registerCommand(editor_framework::CommandDesc{.stableName = "duct.command.file.open_scene",
                                                      .displayName = "Open Scene",
                                                      .defaultActionName = ""},
                        std::make_unique<LambdaCommandHandler>(
                            *this, AlwaysExecutable,
                            [this](editor_framework::CommandInvokeContext& ctx) -> Result<void> {
                                DUCT_TRY(desc_.sceneEdit->NotifyDocumentChanging());
                                return desc_.documents->RequestOpenScene(
                                    ctx.services != nullptr ? ctx.services->ownerWindow : nullptr);
                            })));

    DUCT_TRY(registerCommand(
        editor_framework::CommandDesc{.stableName = "duct.command.file.save",
                                      .displayName = "Save",
                                      .defaultActionName = "duct.action.save"},
        std::make_unique<LambdaCommandHandler>(
            *this,
            [this](const editor_framework::CommandInvokeContext&) {
                const bool executable = desc_.documents->CanSaveSceneNow();
                return Result<CommandAvailability>::Ok(
                    {.executable = executable, .reason = executable ? "" : "No unsaved changes"});
            },
            [this](editor_framework::CommandInvokeContext& ctx) -> Result<void> {
                auto saved = desc_.documents->SaveSceneNow(
                    ctx.services != nullptr ? ctx.services->ownerWindow : nullptr);
                if (saved.IsErr()) {
                    return Result<void>::Err(std::move(saved).TakeError());
                }
                return Result<void>::Ok();
            })));

    DUCT_TRY(
        registerCommand(editor_framework::CommandDesc{.stableName = "duct.command.file.save_as",
                                                      .displayName = "Save As",
                                                      .defaultActionName = ""},
                        std::make_unique<LambdaCommandHandler>(
                            *this, AlwaysExecutable,
                            [this](editor_framework::CommandInvokeContext& ctx) -> Result<void> {
                                auto saved = desc_.documents->SaveSceneAsWithDialog(
                                    ctx.services != nullptr ? ctx.services->ownerWindow : nullptr);
                                if (saved.IsErr()) {
                                    return Result<void>::Err(std::move(saved).TakeError());
                                }
                                return Result<void>::Ok();
                            })));

    DUCT_TRY(registerCommand(
        editor_framework::CommandDesc{.stableName = "duct.command.edit.undo",
                                      .displayName = "Undo",
                                      .defaultActionName = "duct.action.undo"},
        std::make_unique<LambdaCommandHandler>(
            *this,
            [this](const editor_framework::CommandInvokeContext&) {
                const bool executable = desc_.editContext->commandStack.CanUndo() ||
                                        desc_.sceneEdit->HasActiveInteraction();
                return Result<CommandAvailability>::Ok(
                    {.executable = executable, .reason = executable ? "" : "Nothing to undo"});
            },
            [this](editor_framework::CommandInvokeContext&) { return UndoSceneEdit(); })));

    DUCT_TRY(registerCommand(
        editor_framework::CommandDesc{.stableName = "duct.command.edit.redo",
                                      .displayName = "Redo",
                                      .defaultActionName = "duct.action.redo"},
        std::make_unique<LambdaCommandHandler>(
            *this,
            [this](const editor_framework::CommandInvokeContext&) {
                const bool executable = desc_.editContext->commandStack.CanRedo() ||
                                        desc_.sceneEdit->HasActiveInteraction();
                return Result<CommandAvailability>::Ok(
                    {.executable = executable, .reason = executable ? "" : "Nothing to redo"});
            },
            [this](editor_framework::CommandInvokeContext&) { return RedoSceneEdit(); })));

    DUCT_TRY(registerCommand(
        editor_framework::CommandDesc{.stableName = "duct.command.edit.delete",
                                      .displayName = "Delete",
                                      .defaultActionName = editor_framework::kDeleteAction},
        std::make_unique<LambdaCommandHandler>(
            *this,
            [this](const editor_framework::CommandInvokeContext&) {
                const bool executable = CanDeleteSceneEdit();
                return Result<CommandAvailability>::Ok(
                    {.executable = executable, .reason = executable ? "" : "Select an object"});
            },
            [this](editor_framework::CommandInvokeContext&) { return DeleteSceneEdit(); })));

    struct SelectionCommand {
        std::string_view stableName;
        std::string_view displayName;
        std::string_view actionName;
        bool (SceneEditCoordinator::*available)() const;
        Result<void> (SceneEditCoordinator::*execute)();
        std::string_view unavailableReason;
        CommandAvailability (SceneEditCoordinator::*availability)() const = nullptr;
    };
    const SelectionCommand selectionCommands[]{
        {"duct.command.edit.copy", "Copy", editor_framework::kCopyAction, nullptr,
         &SceneEditCoordinator::Copy, "", &SceneEditCoordinator::CopyAvailability},
        {"duct.command.edit.cut", "Cut", editor_framework::kCutAction, nullptr,
         &SceneEditCoordinator::Cut, "", &SceneEditCoordinator::SelectedSceneEditAvailability},
        {"duct.command.edit.paste", "Paste", editor_framework::kPasteAction, nullptr,
         &SceneEditCoordinator::Paste, "", &SceneEditCoordinator::PasteAvailability},
        {"duct.command.edit.duplicate", "Duplicate", editor_framework::kDuplicateAction, nullptr,
         &SceneEditCoordinator::Duplicate, "",
         &SceneEditCoordinator::SelectedSceneEditAvailability},
        {"duct.command.object.hide", "Hide", "duct.action.object.hide",
         &SceneEditCoordinator::HasSelectedSceneEntities, &SceneEditCoordinator::Hide,
         "Select an object"},
        {"duct.command.object.unhide_all", "Unhide All", "duct.action.object.unhide_all",
         &SceneEditCoordinator::CanUnhideAll, &SceneEditCoordinator::UnhideAll, "Nothing hidden"},
        {"duct.command.object.isolate", "Isolate", "duct.action.object.isolate",
         &SceneEditCoordinator::HasSelectedSceneEntities, &SceneEditCoordinator::Isolate,
         "Select an object"},
        {"duct.command.object.lock", "Lock", "", &SceneEditCoordinator::HasSelectedSceneEntities,
         &SceneEditCoordinator::ToggleLock, "Select an object"},
        {"duct.command.edit.select_all", "Select All", "duct.action.edit.select_all",
         &SceneEditCoordinator::CanSelectSceneEntities, &SceneEditCoordinator::SelectAll,
         "Scene is empty"},
        {"duct.command.edit.deselect_all", "Deselect All", "duct.action.edit.deselect_all",
         &SceneEditCoordinator::CanDeselectAll, &SceneEditCoordinator::DeselectAll,
         "Nothing selected"},
        {"duct.command.edit.invert_selection", "Invert Selection",
         "duct.action.edit.invert_selection", &SceneEditCoordinator::CanSelectSceneEntities,
         &SceneEditCoordinator::InvertSelection, "Scene is empty"},
        {"duct.command.object.reset_position", "Reset Position",
         "duct.action.object.reset_position", &SceneEditCoordinator::CanResetTransform,
         &SceneEditCoordinator::ResetPosition, "Scene action is unavailable"},
        {"duct.command.object.reset_rotation", "Reset Rotation",
         "duct.action.object.reset_rotation", &SceneEditCoordinator::CanResetTransform,
         &SceneEditCoordinator::ResetRotation, "Scene action is unavailable"},
        {"duct.command.object.reset_scale", "Reset Scale", "duct.action.object.reset_scale",
         &SceneEditCoordinator::CanResetTransform, &SceneEditCoordinator::ResetScale,
         "Scene action is unavailable"},
        {"duct.command.object.set_parent", "Set Parent", "duct.action.object.set_parent",
         &SceneEditCoordinator::CanSetParent, &SceneEditCoordinator::SetParent,
         "Scene action is unavailable"},
        {"duct.command.object.clear_parent", "Clear Parent", "duct.action.object.clear_parent",
         &SceneEditCoordinator::CanClearParent, &SceneEditCoordinator::ClearParent,
         "Scene action is unavailable"},
        {"duct.command.create.empty", "Empty Entity", "duct.action.create.empty",
         &SceneEditCoordinator::CanCreateEmpty, &SceneEditCoordinator::CreateEmpty,
         "Scene action is unavailable"},
        {"duct.command.create.empty_child", "Empty Child", "duct.action.create.empty_child",
         &SceneEditCoordinator::CanCreateEmptyChild, &SceneEditCoordinator::CreateEmptyChild,
         "Scene action is unavailable"},
        {"duct.command.create.mesh.box", "Box", "", &SceneEditCoordinator::CanCreateBox,
         &SceneEditCoordinator::CreateBox, "Scene action is unavailable"},
        {"duct.command.create.environment.environment", "Environment", "",
         &SceneEditCoordinator::CanCreateEmpty, &SceneEditCoordinator::CreateEnvironment,
         "Scene action is unavailable"},
        {"duct.command.scene.environment", "Environment…", "",
         &SceneEditCoordinator::CanCreateEmpty, &SceneEditCoordinator::SelectOrCreateEnvironment,
         "Scene action is unavailable"},
    };
    for (const auto& command : selectionCommands) {
        DUCT_TRY(registerCommand(
            {.stableName = command.stableName,
             .displayName = command.displayName,
             .defaultActionName = command.actionName},
            std::make_unique<LambdaCommandHandler>(
                *this,
                [this, command](const editor_framework::CommandInvokeContext&) {
                    if (command.availability != nullptr) {
                        return Result<CommandAvailability>::Ok(
                            (desc_.sceneEdit->*command.availability)());
                    }
                    const bool executable = (desc_.sceneEdit->*command.available)();
                    return Result<CommandAvailability>::Ok(
                        {.executable = executable,
                         .reason = std::string(executable ? "" : command.unavailableReason)});
                },
                [this, command](editor_framework::CommandInvokeContext&) {
                    return (desc_.sceneEdit->*command.execute)();
                })));
    }

    for (const bool selectedOnly : {true, false}) {
        DUCT_TRY(registerCommand(
            {.stableName =
                 selectedOnly ? "duct.command.view.frame_selected" : "duct.command.view.frame_all",
             .displayName = selectedOnly ? "Frame Selected" : "Frame All",
             .defaultActionName =
                 selectedOnly ? "duct.action.view.frame_selected" : "duct.action.view.frame_all"},
            std::make_unique<LambdaCommandHandler>(
                *this,
                [this, selectedOnly](const editor_framework::CommandInvokeContext&) {
                    return Result<CommandAvailability>::Ok(CanFrameScene(selectedOnly));
                },
                [this, selectedOnly](editor_framework::CommandInvokeContext&) {
                    return FrameScene(selectedOnly);
                },
                false)));
    }

    DUCT_TRY(registerCommand(
        {.stableName = "duct.command.create.light.directional", .displayName = "Directional"},
        std::make_unique<LambdaCommandHandler>(
            *this,
            [this](const editor_framework::CommandInvokeContext&) {
                return Result<CommandAvailability>::Ok(
                    {.executable = desc_.sceneEdit->CanCreateEmpty()});
            },
            [this](editor_framework::CommandInvokeContext&) -> Result<void> {
                DUCT_TRY(desc_.sceneEdit->CreateDirectionalLight({}));
                return CanFrameScene(true).executable ? FrameScene(true) : Result<void>::Ok();
            })));
    using LightKind = editor_documents::LocalLightKind;
    const struct {
        LightKind kind;
        const char* name;
        const char* label;
    } localLights[] = {
        {LightKind::Point, "duct.command.create.light.point", "Point"},
        {LightKind::Spot, "duct.command.create.light.spot", "Spot"},
        {LightKind::Rectangle, "duct.command.create.light.rectangle", "Rectangle"},
    };
    for (const auto& [kind, name, label] : localLights) {
        DUCT_TRY(registerCommand(
            {.stableName = name, .displayName = label},
            std::make_unique<LambdaCommandHandler>(
                *this,
                [this](const editor_framework::CommandInvokeContext&) {
                    const bool executable = desc_.sceneEdit->CanCreateEmpty();
                    return Result<CommandAvailability>::Ok(
                        {.executable = executable,
                         .reason = executable ? "" : "Scene action is unavailable"});
                },
                [this, kind](editor_framework::CommandInvokeContext&) -> Result<void> {
                    DUCT_TRY(desc_.sceneEdit->CreateLocalLight(kind));
                    return CanFrameScene(true).executable ? FrameScene(true) : Result<void>::Ok();
                })));
    }
    DUCT_TRY(registerCommand({.stableName = "duct.command.create.environment.reflection_probe",
                              .displayName = "Reflection Probe"},
                             std::make_unique<LambdaCommandHandler>(
                                 *this,
                                 [this](const editor_framework::CommandInvokeContext&) {
                                     return Result<CommandAvailability>::Ok(
                                         {.executable = desc_.sceneEdit->CanCreateEmpty()});
                                 },
                                 [this](editor_framework::CommandInvokeContext&) -> Result<void> {
                                     DUCT_TRY(desc_.sceneEdit->CreateReflectionProbe());
                                     return CanFrameScene(true).executable ? FrameScene(true)
                                                                           : Result<void>::Ok();
                                 })));
    DUCT_TRY(registerCommand({.stableName = "duct.command.create.environment.irradiance_volume",
                              .displayName = "Irradiance Volume"},
                             std::make_unique<LambdaCommandHandler>(
                                 *this,
                                 [this](const editor_framework::CommandInvokeContext&) {
                                     return Result<CommandAvailability>::Ok(
                                         {.executable = desc_.sceneEdit->CanCreateEmpty()});
                                 },
                                 [this](editor_framework::CommandInvokeContext&) -> Result<void> {
                                     DUCT_TRY(desc_.sceneEdit->CreateIrradianceVolume());
                                     return CanFrameScene(true).executable ? FrameScene(true)
                                                                           : Result<void>::Ok();
                                 })));
    const auto registerLighting = [&](std::string_view name, std::string_view label,
                                      auto availability, auto action) {
        return registerCommand(
            {.stableName = name, .displayName = label},
            std::make_unique<LambdaCommandHandler>(
                *this,
                [this, availability](const editor_framework::CommandInvokeContext&) {
                    return Result<CommandAvailability>::Ok(
                        desc_.lighting ? (desc_.lighting->*availability)()
                                       : CommandAvailability{.reason = "No active scene"});
                },
                [this, action](editor_framework::CommandInvokeContext&) {
                    if (desc_.lighting && desc_.lighting->Lighting())
                        (desc_.lighting->Lighting()->*action)();
                    return Result<void>::Ok();
                },
                false));
    };
    DUCT_TRY(registerLighting("duct.command.scene.lighting.bake", "Bake",
                              &DomainSession::BakeAvailability, &LightingBake::Bake));
    DUCT_TRY(registerLighting("duct.command.scene.lighting.bake_irradiance", "Bake Irradiance Only",
                              &DomainSession::BakeIrradianceAvailability,
                              &LightingBake::BakeIrradianceOnly));
    DUCT_TRY(registerLighting("duct.command.scene.lighting.bake_lightmaps", "Bake Lightmaps Only",
                              &DomainSession::BakeLightmapsAvailability,
                              &LightingBake::BakeLightmapsOnly));
    DUCT_TRY(registerLighting("duct.command.scene.lighting.rebuild_all", "Rebuild All",
                              &DomainSession::BakeAvailability, &LightingBake::RebuildAll));
    DUCT_TRY(registerLighting("duct.command.scene.lighting.preview", "Preview",
                              &DomainSession::PreviewAvailability, &LightingBake::Preview));
    DUCT_TRY(registerCommand(
        {.stableName = "duct.command.scene.lighting.cancel", .displayName = "Cancel Bake"},
        std::make_unique<LambdaCommandHandler>(
            *this,
            [this](const editor_framework::CommandInvokeContext&) {
                const bool active = desc_.lighting && desc_.lighting->Lighting() &&
                                    desc_.lighting->Lighting()->HasWork();
                return Result<CommandAvailability>::Ok(
                    {.executable = active, .reason = active ? "" : "No bake running"});
            },
            [this](editor_framework::CommandInvokeContext&) {
                if (desc_.lighting && desc_.lighting->Lighting())
                    desc_.lighting->Lighting()->Cancel();
                return Result<void>::Ok();
            },
            false)));
    DUCT_TRY(registerCommand(
        {.stableName = "duct.command.scene.lighting.auto", .displayName = "Auto Preview"},
        std::make_unique<LambdaCommandHandler>(
            *this,
            [this](const editor_framework::CommandInvokeContext&) {
                const auto* document =
                    desc_.lighting ? desc_.lighting->Documents().GetActiveDocument() : nullptr;
                return Result<CommandAvailability>::Ok(
                    {.executable =
                         document && document->Type() == editor_framework::DocumentType::Scene});
            },
            [this](editor_framework::CommandInvokeContext&) {
                if (desc_.lighting && desc_.lighting->Lighting()) {
                    auto& bake = *desc_.lighting->Lighting();
                    bake.SetAutoPreview(!bake.AutoPreview());
                }
                return Result<void>::Ok();
            },
            false)));
    DUCT_TRY(registerCommand(
        {.stableName = "duct.command.scene.lighting.clear", .displayName = "Clear Baked"},
        std::make_unique<LambdaCommandHandler>(
            *this,
            [this](const editor_framework::CommandInvokeContext&) {
                return Result<CommandAvailability>::Ok(
                    desc_.lighting
                        ? desc_.lighting->ClearBakedAvailability()
                        : CommandAvailability{.executable = false,
                                              .reason = "No baked lighting in this scene"});
            },
            [this](editor_framework::CommandInvokeContext&) {
                return desc_.lighting->ClearBakedLighting();
            },
            false)));
    const auto registerShowCommand = [&](std::string_view name, std::string_view label, auto read,
                                         auto write, bool availableInProfiler) {
        return registerCommand(
            {.stableName = name, .displayName = label},
            std::make_unique<LambdaCommandHandler>(
                *this,
                [this, availableInProfiler](const editor_framework::CommandInvokeContext&) {
                    const bool profiler = desc_.viewport && desc_.viewport->PrimaryOnly();
                    return Result<CommandAvailability>::Ok(
                        {.executable = desc_.viewport && (!profiler || availableInProfiler),
                         .reason =
                             profiler && !availableInProfiler ? "Not available in Profiler" : ""});
                },
                [this, read, write](editor_framework::CommandInvokeContext&) {
                    const auto slot = desc_.viewport->DisplayActiveSlot();
                    (desc_.viewport->*write)(slot, !(desc_.viewport->*read)(slot));
                    return Result<void>::Ok();
                },
                true));
    };
    DUCT_TRY(registerShowCommand("duct.command.view.show.grid", "Grid",
                                 &ViewportController::GridVisible,
                                 &ViewportController::SetGridVisible, true));
    DUCT_TRY(registerShowCommand("duct.command.view.show.icons", "Icons",
                                 &ViewportController::IconsVisible,
                                 &ViewportController::SetIconsVisible, false));
    DUCT_TRY(registerShowCommand("duct.command.view.show.reflection_probes", "Reflection Probes",
                                 &ViewportController::ReflectionProbesVisible,
                                 &ViewportController::SetReflectionProbesVisible, true));
    DUCT_TRY(registerShowCommand("duct.command.view.show.irradiance_volumes", "Irradiance Volumes",
                                 &ViewportController::IrradianceVolumesVisible,
                                 &ViewportController::SetIrradianceVolumesVisible, true));
    DUCT_TRY(registerShowCommand("duct.command.view.show.bounds", "Bounds",
                                 &ViewportController::BoundsVisible,
                                 &ViewportController::SetBoundsVisible, false));
    DUCT_TRY(registerShowCommand("duct.command.view.show.volume_bounds", "Volume Bounds",
                                 &ViewportController::VolumeBoundsVisible,
                                 &ViewportController::SetVolumeBoundsVisible, false));

    const auto registerToolCommand = [&](std::string_view stableName, std::string_view displayName,
                                         std::string_view actionName, ToolId tool) -> Result<void> {
        return registerCommand(
            editor_framework::CommandDesc{.stableName = stableName,
                                          .displayName = displayName,
                                          .defaultActionName = actionName},
            std::make_unique<LambdaCommandHandler>(
                *this, AlwaysExecutable, [this, tool](editor_framework::CommandInvokeContext&) {
                    return desc_.sceneEdit->RequestTool(tool);
                }));
    };

    DUCT_TRY(registerToolCommand("duct.command.tool.select", "Select", "duct.action.tool.select",
                                 ToolId::Select));
    DUCT_TRY(registerToolCommand("duct.command.tool.create", "Create", "duct.action.tool.create",
                                 ToolId::Create));
    DUCT_TRY(registerToolCommand("duct.command.tool.translate", "Translate",
                                 "duct.action.tool.translate", ToolId::Move));
    DUCT_TRY(registerToolCommand("duct.command.tool.rotate", "Rotate", "duct.action.tool.rotate",
                                 ToolId::Rotate));
    DUCT_TRY(registerToolCommand("duct.command.tool.scale", "Scale", "duct.action.tool.scale",
                                 ToolId::Scale));

    return Result<void>::Ok();
}

auto CommandRouter::CanFrameScene(bool selectedOnly) const -> CommandAvailability {
    if (desc_.pendingPlayMode != nullptr && desc_.pendingPlayMode->has_value())
        return {.executable = false, .reason = "Wait for the session request"};
    if (desc_.playMode != nullptr && *desc_.playMode == PlayMode::Play)
        return {.executable = false, .reason = "The active view uses the game camera"};
    if (selectedOnly && desc_.sceneEdit->SelectedSceneIds().empty()) {
        return {.executable = false, .reason = "Select an object"};
    }
    if (!selectedOnly && !desc_.sceneEdit->CanSelectSceneEntities()) {
        return {.executable = false, .reason = "Scene is empty"};
    }
    if (desc_.navigationCaptured != nullptr && *desc_.navigationCaptured) {
        return {.executable = false, .reason = "Finish viewport navigation first"};
    }
    if (desc_.viewport == nullptr || desc_.assets == nullptr || desc_.resources == nullptr ||
        !desc_.viewport->ActiveCameraSize().has_value() ||
        (desc_.frameWorld != nullptr && *desc_.frameWorld == nullptr)) {
        return {.executable = false, .reason = "Viewport is unavailable"};
    }
    return {.executable = true};
}

auto CommandRouter::FrameScene(bool selectedOnly) -> Result<void> {
    if (desc_.playMode == nullptr || *desc_.playMode == PlayMode::Edit) {
        scene::ComputeWorldTransforms(desc_.editContext->sceneWorld->GetWorld()).OnUpdate();
    }
    const auto scope = selectedOnly ? ViewportFrameScope::Selected : ViewportFrameScope::All;
    const auto selected =
        selectedOnly ? desc_.sceneEdit->SelectedSceneIds() : std::vector<core::SceneEntityId>{};
    const auto& world =
        desc_.frameWorld != nullptr ? **desc_.frameWorld : *desc_.editContext->sceneWorld;
    return FrameViewportScene(*desc_.viewport, world, *desc_.assets, *desc_.resources, scope,
                              selected);
}

auto CommandRouter::ResolveDefaultCommand(std::string_view actionName) const
    -> Result<std::optional<editor_framework::CommandId>> {
    if (auto valid = Validate(); valid.IsErr()) {
        return Result<std::optional<editor_framework::CommandId>>::Err(
            std::move(valid).TakeError());
    }
    return desc_.commands->FindByDefaultActionName(actionName);
}

auto CommandRouter::Execute(editor_framework::CommandId command,
                            editor_framework::Services& services) -> Result<void> {
    if (auto valid = Validate(); valid.IsErr()) {
        return valid;
    }
    editor_framework::CommandInvokeContext invokeCtx{.services = &services};
    DUCT_TRY_ASSIGN(const auto availability, desc_.commands->CanExecute(command, invokeCtx));
    if (!availability.executable) {
        return Result<void>::Ok();
    }
    return desc_.commands->Execute(command, invokeCtx);
}

auto CommandRouter::ExecuteByName(std::string_view stableName, editor_framework::Services& services)
    -> Result<void> {
    if (auto valid = Validate(); valid.IsErr()) {
        return valid;
    }
    return desc_.commands->Find(stableName).AndThen([&](auto id) { return Execute(id, services); });
}

} // namespace duct::editor
