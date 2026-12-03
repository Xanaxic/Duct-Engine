#include "editor-app/app/product/editor_product_surface_internal.h"

#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/product/diagnostics/editor_output_log_store.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_session.h"
#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_input_ownership.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/dispatch/editor_output_log_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "editor-app/app/product/editor_asset_browser_path_form.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/editor_product_floating_tool_windows.h"
#include "editor-app/app/product/editor_product_settings.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_workspace_composition.h"
#include "editor-app/app/workspace/editor_workspace_layout_ops.h"
#include "editor-app/app/workspace/editor_workspace_session.h"
#include "editor_project_assets.h"
#include "engine/application/engine_context.h"
#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

using product_surface_detail::kHierarchyCapabilities;
using product_surface_detail::ProductUiState;
using product_surface_detail::ProductWindowAction;
using product_surface_detail::SceneViewportDeviceCapabilities;

namespace {

constexpr log::Category kLogCategory{"EditorProductSurface"};

[[nodiscard]] auto
ExecuteGlobalCommand(GlobalCommand command, DomainSession& domain,
                     editor_framework::Services& services,
                     const std::function<Result<void>(PlayMode)>& requestPlayMode) -> Result<void> {
    switch (command) {
    case GlobalCommand::NewDocument:
        DUCT_LOG_WARN(kLogCategory,
                      "New document is unavailable until the product document service owns it");
        return Result<void>::Ok();
    case GlobalCommand::OpenDocument:
        return domain.CommandRouter().ExecuteByName("duct.command.file.open_scene", services);
    case GlobalCommand::SaveDocument:
        return domain.CommandRouter().ExecuteByName("duct.command.file.save", services);
    case GlobalCommand::Undo:
        return domain.CommandRouter().ExecuteByName("duct.command.edit.undo", services);
    case GlobalCommand::Redo:
        return domain.CommandRouter().ExecuteByName("duct.command.edit.redo", services);
    case GlobalCommand::Play:
    case GlobalCommand::Simulate:
    case GlobalCommand::Stop: {
        const auto mode = command == GlobalCommand::Play       ? PlayMode::Play
                          : command == GlobalCommand::Simulate ? PlayMode::Simulate
                                                               : PlayMode::Edit;
        if (!requestPlayMode) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Session controls require the Workbench owner",
                                     ErrorSubsystem::Editor);
        }
        auto request = requestPlayMode(mode);
        if (request.IsErr()) {
            domain.ReportPlaySessionError(std::move(request).TakeError(), mode);
        }
        return Result<void>::Ok();
    }
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Global Editor command is invalid",
                             ErrorSubsystem::Editor);
}

} // namespace

auto ProductSurface::Commit(const ProductSurfaceCommitDesc& desc) -> Result<void> {
    if (!impl_ || !impl_->pending.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor product surface has no frame to commit",
                                 ErrorSubsystem::Editor);
    }
    auto pending = std::move(*impl_->pending);
    impl_->pending.reset();
    if (desc.engine == nullptr || desc.engine->window == nullptr ||
        desc.engine->sceneWorld == nullptr || desc.domain == nullptr || desc.chrome == nullptr ||
        desc.services == nullptr || desc.settings == nullptr ||
        desc.domain->Reflection() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product commit requires live product services",
                                 ErrorSubsystem::Editor);
    }
    AssetBrowserServices assetServices{
        .assets = &desc.domain->ProjectAssets(),
        .catalog = impl_->assetCatalog ? &*impl_->assetCatalog : nullptr,
        .dialogOwner = desc.engine->window,
        .scene = desc.engine->sceneWorld,
        .types = &desc.domain->Reflection()->Types(),
    };
    if (const auto* document = desc.domain->Documents().GetActiveDocument();
        document != nullptr && document->SourcePath())
        assetServices.activeSceneSource = *document->SourcePath();
    impl_->assetBrowserSession.CommitPathForm(pending.assetPathSubmitted,
                                              pending.assetPathCancelled, assetServices);

    bool showAssetBrowser = false;
    const bool locateRequested =
        std::ranges::any_of(pending.paneIntents.inspector, [](const auto& intent) {
            return std::holds_alternative<inspector::LocateAssetIntent>(intent);
        });
    const bool workspaceGeometryRequired =
        locateRequested || !pending.workspaceIntents.empty() || pending.resetConfirmed ||
        pending.openConsole || std::ranges::any_of(pending.menuIntents, [](const auto& intent) {
            return std::holds_alternative<ShowWorkspacePaneIntent>(intent) ||
                   std::holds_alternative<HideWorkspacePaneIntent>(intent);
        });
    if (workspaceGeometryRequired && !pending.workspaceGeometry.geometry.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace intents require solved frame geometry",
                                 ErrorSubsystem::Editor);
    }
    ProductUiState next = impl_->state;
    if (pending.profiler) {
        impl_->profilerState = std::move(pending.profiler->state);
        if (pending.profiler->togglePause)
            impl_->profilerModel.TogglePause();
    }
    if (pending.sceneUnits && pending.sceneUnits->viewportContextMenuAt) {
        next.viewportPastePosition = pending.sceneUnits->viewportContextSelection.pastePosition;
        next.viewportLightPlacement = pending.sceneUnits->viewportContextSelection.lightPlacement;
    }
    next.hierarchy.revealEntity.reset();
    if (next.hierarchy.nameEdit) {
        next.hierarchy.nameEdit->focusRequested = false;
    }
    for (const auto& intent : pending.globalIntents) {
        if (const auto* page = std::get_if<SelectWorkspacePageIntent>(&intent)) {
            next.activePage = page->page;
        } else if (const auto* command = std::get_if<GlobalCommandIntent>(&intent)) {
            DUCT_TRY(ExecuteGlobalCommand(command->command, *desc.domain, *desc.services,
                                          desc.requestPlayMode));
        } else if (std::holds_alternative<OpenSettingsIntent>(intent)) {
            impl_->settings.Open();
        }
    }
    if (pending.openPreferences)
        impl_->settings.Open(settings::Page::General);
    if (pending.settings) {
        auto* document = desc.domain->Documents().GetActiveDocument();
        auto* sceneDocument =
            document && document->Type() == editor_framework::DocumentType::Scene &&
                    desc.domain->CurrentPlayMode() == PlayMode::Edit &&
                    pending.sceneDocumentGeneration == desc.domain->SceneEdit().DocumentGeneration()
                ? static_cast<SceneDocument*>(document)
                : nullptr;
        auto applied = impl_->settings.Commit(std::move(*pending.settings), *desc.settings,
                                              desc.domain->CameraTuning(), sceneDocument);
        if (applied.IsErr())
            DUCT_LOG_ERROR_OBJECT(kLogCategory, applied.GetError());
    }
    next.console.focusPane = false;
    next.console.toastSeconds =
        std::max(0.0F, next.console.toastSeconds - pending.consoleDeltaSeconds);
    const bool sceneEditing = desc.domain->CommandRouter().CanExecute().executable;
    if (pending.dismissPlayError) {
        desc.domain->DismissPlaySessionError();
    }
    if (sceneEditing) {
        DUCT_TRY(DispatchContextToolbarIntents(pending.contextIntents, desc.domain->SceneEdit()));
    } else {
        next.hierarchy.nameEdit.reset();
    }

    if (pending.sceneUnits.has_value()) {
        auto& units = *pending.sceneUnits;
        if (sceneEditing) {
            DUCT_TRY(DispatchToolboxIntents(next.sceneControls, units.toolboxIntents,
                                            desc.domain->SceneEdit(), units.contextDeckTool));
        }
        next.sceneControls.toolRailScrollOffset = units.nextToolRailScrollOffset;
        auto viewportIntents = units.viewportIntents;
        std::erase_if(viewportIntents, [&](const auto& intent) {
            const auto* drop = std::get_if<scene_viewport::DropAssetIntoSceneIntent>(&intent);
            if (!drop)
                return false;
            if (!sceneEditing)
                return true;
            auto placed =
                pending.sceneDocumentGeneration == desc.domain->SceneEdit().DocumentGeneration()
                    ? desc.domain->PlaceAssetAtViewport(*drop)
                    : Result<void>::Err(ErrorCode::InvalidState,
                                        "Scene document changed before asset drop",
                                        ErrorSubsystem::Editor);
            impl_->assetBrowserSession.Feedback() = placed.IsErr()
                                                        ? std::string(placed.GetError().Message())
                                                        : "Asset placed in Scene.";
            return true;
        });
        DUCT_TRY(DispatchSceneViewportIntents(
            desc.domain->Viewport(), viewportIntents,
            {.capabilities = SceneViewportDeviceCapabilities(*desc.engine),
             .playWorld = static_cast<bool>(desc.engine->playWorld)}));
        if (!sceneEditing) {
            std::erase_if(pending.paneIntents.hierarchy, [](const auto& intent) {
                return !std::holds_alternative<hierarchy::SelectTabIntent>(intent) &&
                       !std::holds_alternative<hierarchy::SetFilterIntent>(intent) &&
                       !std::holds_alternative<hierarchy::SetScrollIntent>(intent) &&
                       !std::holds_alternative<hierarchy::SetRowExpandedIntent>(intent);
            });
            std::erase_if(pending.paneIntents.inspector, [](const auto& intent) {
                return std::holds_alternative<inspector::EditPropertyIntent>(intent) ||
                       std::holds_alternative<inspector::InvokeActionIntent>(intent) ||
                       std::holds_alternative<inspector::SetEntityLayerIntent>(intent);
            });
        }
        if (!pending.paneIntents.hierarchy.empty()) {
            if (next.sceneVisualReview.has_value()) {
                DUCT_TRY(next.sceneVisualReview->Apply(pending.paneIntents.hierarchy));
            } else {
                if (!pending.hierarchy.has_value()) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Hierarchy intents lost their product projection",
                                             ErrorSubsystem::Editor);
                }
                DUCT_TRY(DispatchHierarchyIntents(
                    next.hierarchy, *pending.hierarchy, pending.paneIntents.hierarchy,
                    desc.domain->SceneEdit(),
                    desc.engine->playWorld ? desc.engine->playWorld->sceneWorld.get()
                                           : *desc.engine->sceneWorld,
                    kHierarchyCapabilities));
                if (sceneEditing &&
                    std::ranges::any_of(pending.paneIntents.hierarchy, [](const auto& intent) {
                        return std::holds_alternative<hierarchy::FrameRowIntent>(intent);
                    })) {
                    DUCT_TRY(desc.domain->CommandRouter().ExecuteByName(
                        "duct.command.view.frame_selected", *desc.services));
                }
            }
        }
        auto& sceneEdit = desc.domain->SceneEdit();
        sceneEdit.SetActiveDocument(desc.domain->Documents().GetActiveDocument());
        const bool quickCurrent =
            sceneEditing && next.activePage == WorkspacePage::Scene &&
            sceneEdit.DocumentGeneration() == pending.sceneDocumentGeneration &&
            sceneEdit.SelectionGeneration() == pending.sceneSelectionGeneration &&
            sceneEdit.InspectorInputGeneration() == pending.propertyInputGeneration;
        if (!pending.paneIntents.inspector.empty() ||
            (sceneEditing && pending.paneIntents.inspectorOwner.paneDrawn) ||
            (quickCurrent && pending.quickProperties.owner.paneDrawn)) {
            DUCT_TRY(RouteInspectorIntents(
                {.visualReview =
                     next.sceneVisualReview.has_value() ? &*next.sceneVisualReview : nullptr,
                 .dispatcher = &impl_->inspectorDispatcher,
                 .state = &next.inspector,
                 .projection = pending.inspector.has_value() ? &*pending.inspector : nullptr,
                 .sceneEdit = sceneEditing ? &sceneEdit : nullptr,
                 .intents = pending.paneIntents.inspector,
                 .owner = sceneEditing ? &pending.paneIntents.inspectorOwner : nullptr,
                 .quickIntents =
                     quickCurrent
                         ? std::span<const inspector::Intent>{pending.quickProperties.intents}
                         : std::span<const inspector::Intent>{},
                 .quickOwner = quickCurrent ? &pending.quickProperties.owner : nullptr,
                 .reflection = desc.domain->Reflection(),
                 .domain = sceneEditing ? desc.domain : nullptr,
                 .locateAsset = [&](core::AssetId asset) -> Result<void> {
                     if (!assetServices.catalog)
                         return Result<void>::Err(ErrorCode::InvalidState,
                                                  "Asset Browser has no project catalog",
                                                  ErrorSubsystem::Editor);
                     DUCT_TRY(impl_->assetBrowserSession.Locate(next.assetBrowser,
                                                                *assetServices.catalog, asset));
                     showAssetBrowser = true;
                     return Result<void>::Ok();
                 }}));
        }
        if (!pending.paneIntents.assetBrowser.empty()) {
            impl_->assetBrowserSession.Feedback().clear();
            if (next.assetBrowserVisualReview.has_value()) {
                DUCT_TRY(next.assetBrowserVisualReview->Apply(pending.paneIntents.assetBrowser));
            } else {
                if (!pending.assetBrowser.has_value()) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Asset Browser intents lost their projection",
                                             ErrorSubsystem::Editor);
                }
                auto assetCapabilities = OverlayAssetBrowserSessionCapabilities(
                    pending.assetBrowser->Capabilities(),
                    !desc.domain->ProjectAssets().IsScanning(),
                    desc.domain->ProjectAssets().CanImport(),
                    impl_->assetBrowserSession.NameEdit().has_value());
                const bool hadModal = impl_->assetBrowserSession.HasModal();
                DUCT_TRY(impl_->assetBrowserSession.Apply(next.assetBrowser, *pending.assetBrowser,
                                                          pending.paneIntents.assetBrowser,
                                                          assetCapabilities, assetServices));
                if (!hadModal && impl_->assetBrowserSession.HasModal())
                    DUCT_TRY(desc.domain->SceneEdit().NotifyModalOpening());
                if (desc.domain->ProjectAssets().HasPendingNativeDialog())
                    DUCT_TRY(desc.domain->SceneEdit().NotifyModalOpening());
            }
        }
        if (!pending.paneIntents.outputLog.empty()) {
            if (pending.outputLog == nullptr) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Output Log intents lost their product projection",
                                         ErrorSubsystem::Editor);
            }
            DUCT_TRY_ASSIGN(const auto clipboard,
                            DispatchOutputLogIntents(next.outputLog, *pending.outputLog,
                                                     pending.paneIntents.outputLog));
            if (clipboard) {
                auto copied = desc.engine->platform
                                  ? desc.engine->platform->SetClipboardText(*clipboard)
                                  : Result<void>::Err(ErrorCode::NotInitialized,
                                                      "Editor platform is unavailable",
                                                      ErrorSubsystem::Editor);
                if (copied.IsErr())
                    log::WriteErrorAt(log::Level::Warn, {"OutputLog"}, __FILE__, __LINE__,
                                      std::move(copied).TakeError().WithContext(
                                          "Copying Output Log to the clipboard"));
            }
        }
        ApplyConsoleIntents(
            next.console, impl_->consoleService,
            {desc.domain, desc.engine->rhiDevice, desc.services, &next.statsOverlay},
            desc.engine->platform, pending.paneIntents.console);
    }

    const workspace::Session::ApplyIntentDesc workspaceApply{
        .geometry = pending.workspaceGeometry.geometry.has_value()
                        ? &*pending.workspaceGeometry.geometry
                        : nullptr,
        .paneKeys = &impl_->paneKeys,
        .metrics = &pending.productLayout.workspaceMetrics,
    };
    const auto previousFloatingRoots =
        impl_->workspaceSession->AcceptedState().layout.floatingRoots;
    DUCT_TRY(impl_->workspaceSession->Apply(pending.workspaceIntents, workspaceApply));
    impl_->floatingToolWindows.RequestPlacements(
        previousFloatingRoots, impl_->workspaceSession->AcceptedState().layout.floatingRoots);

    if (!pending.floatingWindowMaximizeRequests.empty() && desc.managedWindows == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Floating Tool Window actions require a managed window platform",
                                 ErrorSubsystem::Editor);
    }
    for (const auto viewport : pending.floatingWindowMaximizeRequests) {
        DUCT_TRY(desc.managedWindows->ToggleMaximize(viewport));
    }

    if (!impl_->workspaceSession->Feedback().IsWorkspaceGestureActive()) {
        const auto& floatingRoots = impl_->workspaceSession->AcceptedState().layout.floatingRoots;
        DUCT_TRY(impl_->workspaceSession->UpdateFloatingWindowPlacements(
            impl_->floatingToolWindows.FilterLivePlacements(floatingRoots,
                                                            pending.floatingWindowPlacements)));
    }

    const auto workspaceSizeTier = pending.workspaceGeometry.geometry.has_value()
                                       ? pending.workspaceGeometry.geometry->sizeTier
                                       : workspace::SizeTier::UsableMinimum;
    if (pending.resetConfirmed) {
        DUCT_TRY(impl_->workspaceSession->Apply(
            workspace::ResetLayoutIntent{
                .baseRevision = impl_->workspaceSession->Revision(),
                .geometryGeneration = pending.workspaceGeometry.generation,
                .sizeTier = workspaceSizeTier,
            },
            workspaceApply));
        impl_->resetConfirmationOpen = false;
    } else if (pending.resetCancelled) {
        impl_->resetConfirmationOpen = false;
    }

    const bool mainMenuOwnerRemainsActive = next.activePage == pending.mainMenuPage;
    const auto showWorkspaceTab = [&](const PaneStableKey& pane) -> Result<void> {
        const auto& accepted = impl_->workspaceSession->AcceptedState();
        const auto nodes = accepted.layout.nodes.Nodes();
        const auto group = std::ranges::find_if(nodes, [&](const auto& node) {
            const auto* panes = std::get_if<workspace::PaneGroup>(&node.content);
            return panes && std::ranges::find(panes->tabs, pane) != panes->tabs.end();
        });
        if (group == nodes.end()) {
            DUCT_TRY(impl_->workspaceSession->Apply(
                workspace::ShowPaneIntent{.pane = pane,
                                          .baseRevision = impl_->workspaceSession->Revision(),
                                          .geometryGeneration =
                                              pending.workspaceGeometry.generation,
                                          .sizeTier = workspaceSizeTier},
                workspaceApply));
        } else {
            const auto& strip = accepted.anchors.bottomStrip;
            const auto groupId = group->id;
            const bool activate = std::get<workspace::PaneGroup>(group->content).activePane != pane;
            if (strip.collapsed && strip.root) {
                DUCT_TRY_ASSIGN(const bool inStrip, workspace::SubtreeContainsNode(
                                                        accepted.layout, *strip.root, groupId));
                if (inStrip) {
                    DUCT_TRY(impl_->workspaceSession->Apply(
                        workspace::SetBottomStripCollapsedIntent{
                            .collapsed = false,
                            .baseRevision = impl_->workspaceSession->Revision(),
                            .geometryGeneration = pending.workspaceGeometry.generation,
                            .sizeTier = workspaceSizeTier},
                        workspaceApply));
                }
            }
            if (activate) {
                DUCT_TRY(impl_->workspaceSession->Apply(
                    workspace::ActivatePaneTabIntent{.paneGroup = groupId,
                                                     .pane = pane,
                                                     .baseRevision =
                                                         impl_->workspaceSession->Revision()},
                    workspaceApply));
            }
        }
        return Result<void>::Ok();
    };
    if (mainMenuOwnerRemainsActive && next.activePage == WorkspacePage::Scene &&
        pending.openConsole) {
        DUCT_TRY(showWorkspaceTab(impl_->paneKeys.console));
        next.console.focusInputRequested = true;
        next.console.focusPane = true;
    }
    if (showAssetBrowser)
        DUCT_TRY(showWorkspaceTab(impl_->paneKeys.assetBrowser));
    for (const auto& intent : pending.menuIntents) {
        if (!mainMenuOwnerRemainsActive) {
            break;
        }
        if (const auto* show = std::get_if<ShowWorkspacePaneIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->Apply(
                workspace::ShowPaneIntent{
                    .pane = show->pane,
                    .baseRevision = impl_->workspaceSession->Revision(),
                    .geometryGeneration = pending.workspaceGeometry.generation,
                    .sizeTier = workspaceSizeTier,
                },
                workspaceApply));
        } else if (const auto* hide = std::get_if<HideWorkspacePaneIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->Apply(
                workspace::ClosePaneIntent{
                    .pane = hide->pane,
                    .baseRevision = impl_->workspaceSession->Revision(),
                    .geometryGeneration = pending.workspaceGeometry.generation,
                    .sizeTier = workspaceSizeTier,
                },
                workspaceApply));
        } else if (std::holds_alternative<ResetWorkspaceIntent>(intent)) {
            impl_->resetConfirmationOpen = true;
        } else if (const auto* command = std::get_if<ExecuteMenuCommandIntent>(&intent)) {
            if (const auto page = SettingsPageForCommand(command->stableName))
                impl_->settings.Open(page);
            else if (command->stableName == "duct.command.debug.profiler")
                next.activePage = WorkspacePage::Profiler;
            else if (command->stableName == "duct.command.debug.stats")
                next.statsOverlay = !next.statsOverlay;
            else
                DUCT_TRY(desc.domain->CommandRouter().ExecuteByName(command->stableName,
                                                                    *desc.services));
        } else if (const auto* paste = std::get_if<PasteIntent>(&intent)) {
            if (!desc.domain->SceneEdit().PasteAvailability().executable) {
                continue;
            }
            DUCT_TRY(paste->worldPosition ? desc.domain->SceneEdit().Paste(*paste->worldPosition)
                                          : desc.domain->SceneEdit().Paste());
        } else if (const auto* light = std::get_if<PlaceLocalLightIntent>(&intent)) {
            DUCT_TRY(desc.domain->PlaceLocalLight(light->kind, next.viewportLightPlacement));
        }
    }

    Result<void> windowAction = Result<void>::Ok();
    if (pending.windowAction == ProductWindowAction::Minimize) {
        windowAction = desc.chrome->Minimize(*desc.engine->window);
    } else if (pending.windowAction == ProductWindowAction::ToggleMaximize) {
        windowAction = desc.chrome->ToggleMaximize(*desc.engine->window);
    } else if (pending.windowAction == ProductWindowAction::Close) {
        windowAction = desc.chrome->RequestClose(*desc.engine->window);
    }
    DUCT_TRY(std::move(windowAction));
    impl_->state = std::move(next);
    if (desc.engine->applicationControl)
        desc.engine->applicationControl->SetCpuScopeRecordingEnabled(
            impl_->state.activePage == WorkspacePage::Profiler || impl_->state.statsOverlay);

    return Result<void>::Ok();
}

auto ProductSurface::PublishInputFocus(InputSession& session,
                                       std::span<const dgui::InputObservation> observations,
                                       IManagedWindowPlatform& windows,
                                       platform::WindowId primaryWindow) const -> Result<void> {
    std::vector<FocusLocation> locations;
    std::vector<FocusRequest> requests;
    const auto& accepted = impl_->workspaceSession->AcceptedState();
    for (const auto& observation : observations) {
        DUCT_TRY_ASSIGN(const auto host, windows.QueryPlatformViewport(observation.viewport));
        if (!host.active)
            continue;
        FocusLocation location{.target = ViewportFocus{}, .window = host.windowId};
        if (observation.scope == "editor.profiler") {
            location.target = ProfilerFocus{};
            location.active = impl_->state.activePage == WorkspacePage::Profiler;
        } else if (observation.scope != "editor.viewport") {
            const PaneStableKey key{observation.scope};
            const auto group =
                std::ranges::find_if(accepted.layout.nodes.Nodes(), [&](const auto& node) {
                    const auto* panes = std::get_if<workspace::PaneGroup>(&node.content);
                    return panes && std::ranges::find(panes->tabs, key) != panes->tabs.end();
                });
            if (group == accepted.layout.nodes.Nodes().end())
                continue;
            const auto& panes = std::get<workspace::PaneGroup>(group->content);
            location.target = key;
            location.tabs = panes.tabs;
            location.active = panes.activePane == key;
            // Resolve the accepted destination independently of where the previous frame drew it.
            location.window = primaryWindow;
            for (const auto& root : accepted.layout.floatingRoots) {
                DUCT_TRY_ASSIGN(const bool contains, workspace::SubtreeContainsNode(
                                                         accepted.layout, root.root, group->id));
                if (!contains)
                    continue;
                const auto* runtime = impl_->floatingToolWindows.Find(root.windowId);
                location.window = runtime ? runtime->platformWindow.value_or(platform::WindowId{})
                                          : platform::WindowId{};
                break;
            }
            if (accepted.anchors.bottomStrip.collapsed && accepted.anchors.bottomStrip.root) {
                DUCT_TRY_ASSIGN(const bool collapsed,
                                workspace::SubtreeContainsNode(accepted.layout,
                                                               *accepted.anchors.bottomStrip.root,
                                                               group->id));
                location.active = location.active && !collapsed;
            }
        }
        const auto* pane = std::get_if<PaneStableKey>(&location.target);
        const bool consoleFocus = impl_->state.console.focusPane && location.active && pane &&
                                  *pane == impl_->paneKeys.console;
        if ((observation.focusRequested || consoleFocus) && location.window == host.windowId)
            requests.push_back({location.target, location.window});
        if (std::ranges::find(locations, location.target, &FocusLocation::target) ==
            locations.end())
            locations.push_back(std::move(location));
        if (host.focused)
            session.InitializeWindowFocus(host.windowId);
    }
    session.Publish(std::move(locations), requests);
    return Result<void>::Ok();
}

auto ProductSurface::QueuePaneAction(const PaneStableKey& pane, std::string_view action,
                                     const DomainSession& domain) -> Result<void> {
    if (pane == impl_->paneKeys.hierarchy) {
        if (!domain.CommandRouter().CanExecute().executable)
            return Result<void>::Ok();
        if (!impl_->pending || !impl_->pending->hierarchy || HasModal() ||
            impl_->state.sceneVisualReview || impl_->state.hierarchy.nameEdit) {
            return Result<void>::Ok();
        }
        if (IsGroupedHierarchy()) {
            if (action != editor_framework::kRenameAction &&
                action != editor_framework::kDeleteAction)
                return Result<void>::Ok();
            auto& pending = *impl_->pending;
            const auto& model = pending.hierarchy->Model();
            if (model.activeTab == hierarchy::Tab::Scene ||
                std::ranges::any_of(pending.paneIntents.hierarchy, [](const auto& intent) {
                    return std::holds_alternative<hierarchy::SelectTabIntent>(intent);
                }))
                return Result<void>::Ok();
            auto focused = std::ranges::find(model.rows, true, &hierarchy::RowModel::focused);
            // A native press and key may be delivered in the same accepted frame.
            for (const auto& intent : pending.paneIntents.hierarchy) {
                if (const auto* focus = std::get_if<hierarchy::FocusRowIntent>(&intent))
                    focused = std::ranges::find(model.rows, focus->key, &hierarchy::RowModel::key);
                if (const auto* select = std::get_if<hierarchy::SelectRowIntent>(&intent))
                    focused = std::ranges::find(model.rows, select->key, &hierarchy::RowModel::key);
            }
            if (focused == model.rows.end())
                return Result<void>::Ok();
            DUCT_TRY_ASSIGN(auto visible, hierarchy::ProjectRows(model));
            const auto index = static_cast<std::size_t>(focused - model.rows.begin());
            if (std::ranges::find(visible, index) == visible.end())
                return Result<void>::Ok();
            if (action == editor_framework::kDeleteAction) {
                if (focused->removable || (focused->group && focused->group->editable))
                    pending.paneIntents.hierarchy.emplace_back(
                        hierarchy::GroupActionIntent{focused->key, hierarchy::GroupAction::Delete});
            } else if (focused->group ? focused->group->editable : !focused->locked) {
                pending.paneIntents.hierarchy.emplace_back(
                    hierarchy::BeginRenameIntent{focused->key});
            }
            return Result<void>::Ok();
        }
        if (action != editor_framework::kRenameAction)
            return Result<void>::Ok();
        const auto primary = domain.SceneEdit().PrimarySceneEntity();
        if (!primary) {
            return Result<void>::Ok();
        }
        for (const auto& row : impl_->pending->hierarchy->Model().rows) {
            DUCT_TRY_ASSIGN(auto address, impl_->pending->hierarchy->Resolve(row.key));
            if (address.kind == HierarchyAddressKind::Entity && address.entity == *primary) {
                impl_->pending->paneIntents.hierarchy.emplace_back(
                    hierarchy::BeginRenameIntent{.key = row.key});
                break;
            }
        }
        return Result<void>::Ok();
    }
    if (pane != impl_->paneKeys.assetBrowser || !impl_->pending ||
        impl_->assetBrowserSession.NameEdit() || HasModal())
        return Result<void>::Ok();
    if (!impl_->pending->assetBrowser) {
        if (action != editor_framework::kImportAssetAction ||
            !impl_->CanImportAssets(domain.ProjectAssets()))
            return Result<void>::Ok();
        DUCT_TRY_ASSIGN(auto projection, impl_->ProjectAssetBrowser(domain));
        impl_->pending->assetBrowser.emplace(std::move(projection));
    }
    const auto capabilities = OverlayAssetBrowserSessionCapabilities(
        impl_->pending->assetBrowser->Capabilities(), !domain.ProjectAssets().IsScanning(),
        domain.ProjectAssets().CanImport(), false);
    impl_->assetBrowserSession.QueuePaneAction(action, *impl_->pending->assetBrowser, capabilities,
                                               impl_->pending->paneIntents.assetBrowser);
    return Result<void>::Ok();
}

auto ProductSurface::IsGroupedHierarchy() const noexcept -> bool {
    return impl_->state.hierarchy.activeTab != hierarchy::Tab::Scene ||
           (impl_->pending &&
            std::ranges::any_of(impl_->pending->paneIntents.hierarchy, [](const auto& intent) {
                const auto* tab = std::get_if<hierarchy::SelectTabIntent>(&intent);
                return tab && tab->tab != hierarchy::Tab::Scene;
            }));
}

auto ProductSurface::HasPendingInputActivation() const -> bool {
    return impl_->state.console.focusInputRequested ||
           (impl_->state.hierarchy.nameEdit && impl_->state.hierarchy.nameEdit->focusRequested) ||
           (impl_->assetBrowserSession.NameEdit() &&
            impl_->assetBrowserSession.NameEdit()->focusRequested);
}

void ProductSurface::QueuePreferences() {
    if (impl_->pending)
        impl_->pending->openPreferences = true;
}

} // namespace duct::editor
