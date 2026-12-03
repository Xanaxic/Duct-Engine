#include "editor-app/app/product/composition/editor_product_dialogs.h"
#include "editor-app/app/product/editor_product_surface_internal.h"

#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/product/composition/editor_scene_product_units.h"
#include "editor-app/app/product/development/editor_asset_browser_visual_review.h"
#include "editor-app/app/product/development/editor_scene_visual_review.h"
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
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/render/editor_asset_thumbnails.h"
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
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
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
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_pane_tab_style.h"
#include "engine/ui/editor_widgets/duct_structured_modal.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

using product_surface_detail::BuildChromeGeometry;
using product_surface_detail::BuildContextToolbarStyle;
using product_surface_detail::BuildProductPalette;
using product_surface_detail::DrawAssetPathForm;
using product_surface_detail::DrawPlaySessionFailure;
using product_surface_detail::DrawProductChrome;
using product_surface_detail::DrawResetConfirmation;
using product_surface_detail::DrawStatusBar;
using product_surface_detail::kHierarchyCapabilities;
using product_surface_detail::PendingProductFrame;
using product_surface_detail::ProductUiState;
using product_surface_detail::ResolveChromeInteractions;
using product_surface_detail::SceneViewportDeviceCapabilities;
using product_surface_detail::SubmitChromeHitTest;
using product_surface_detail::ToDguiRect;

namespace product_surface_detail {

[[nodiscard]] auto SceneViewportDeviceCapabilities(const app::EngineContext& engine)
    -> SceneViewportCapabilities {
    return {.layoutControl = true,
            .wireframeShading = engine.rhiDevice->GetFeatureProfile().supportsWireframeFill};
}

} // namespace product_surface_detail

namespace {

[[nodiscard]] auto LayoutContainsPane(const workspace::Layout& layout, const PaneStableKey& pane)
    -> bool {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<workspace::PaneGroup>(&node.content);
        if (group == nullptr) {
            continue;
        }
        if (std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto RequestedContextDeckExpansion(const ToolboxIntent& intent) noexcept
    -> std::optional<bool> {
    if (const auto* open = std::get_if<SetToolboxContextDeckOpenIntent>(&intent)) {
        return open->open;
    }
    const auto* deck = std::get_if<SceneContextDeckIntent>(&intent);
    if (deck != nullptr && std::holds_alternative<CollapseSceneContextDeckIntent>(*deck)) {
        return false;
    }
    return std::nullopt;
}

[[nodiscard]] auto DrawUnavailable(dgui::Canvas& canvas, const dgui::Rect& rect,
                                   std::string_view reason, const ProductTypography& typography,
                                   const ProductPalette& palette,
                                   ui_runtime::LayoutScale layoutScale) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(rect)) {
        return Result<void>::Ok();
    }
    return DrawUnavailableSurface(
        canvas, {.rect = rect,
                 .availability = {.state = SurfaceAvailabilityState::Unavailable, .reason = reason},
                 .titleFont = typography.panelTitle,
                 .bodyFont = typography.body,
                 .background = palette.canvas,
                 .titleColor = palette.text,
                 .reasonColor = palette.textMuted,
                 .uiScale = layoutScale});
}

[[nodiscard]] auto UnavailablePageReason(WorkspacePage page) -> Result<std::string_view> {
    switch (page) {
    case WorkspacePage::Materials:
        return Result<std::string_view>::Ok(
            "Material document and graph services are not implemented on the product path.");
    case WorkspacePage::Animation:
        return Result<std::string_view>::Ok(
            "Animation clip and timeline services are not implemented on the product path.");
    case WorkspacePage::Profiler:
    case WorkspacePage::Scene:
        break;
    }
    return Result<std::string_view>::Err(
        ErrorCode::InvalidData, "Workspace has a live product surface", ErrorSubsystem::Editor);
}

} // namespace

ProductSurface::Impl::Impl(const FrozenPaneRegistry& paneRegistryValue,
                           workspace::Session& workspaceSessionValue,
                           ScenePaneFrameContext& paneFrameContextValue,
                           SceneWorkspacePaneKeys paneKeysValue)
    : paneRegistry(&paneRegistryValue), workspaceSession(&workspaceSessionValue),
      paneFrameContext(&paneFrameContextValue), paneKeys(std::move(paneKeysValue)) {}

auto ProductSurface::Impl::SyncAssetCatalog(const ProjectAssets& assets) -> Result<void> {
    assetUnavailableReason = std::string(assets.Diagnostic());
    if (assets.Snapshot() != assetSnapshot && !state.assetBrowserVisualReview.has_value()) {
        assetSnapshot = assets.Snapshot();
        assetCatalog.reset();
        if (assetSnapshot) {
            DUCT_TRY_ASSIGN(auto catalog,
                            AssetBrowserCatalog::FromCatalog(
                                assetSnapshot->catalog, assetSnapshot->projectId,
                                assetSnapshot->sessionEpoch, assetSnapshot->bakedLighting));
            assetCatalog.emplace(std::move(catalog));
            ReconcileAssetBrowserState(*assetCatalog, state.assetBrowser);
        }
    }
    if (!assetCatalog && assets.IsOpen() && !state.assetBrowserVisualReview) {
        asset_database::Catalog awaitingQuery;
        awaitingQuery.folders.emplace_back("");
        DUCT_TRY_ASSIGN(auto catalog, AssetBrowserCatalog::FromCatalog(awaitingQuery));
        assetCatalog.emplace(std::move(catalog));
        ReconcileAssetBrowserState(*assetCatalog, state.assetBrowser);
    }
    return Result<void>::Ok();
}

auto ProductSurface::Impl::CanImportAssets(const ProjectAssets& assets) const -> bool {
    if (!assetCatalog || state.assetBrowserVisualReview || !assets.CanImport() ||
        assetBrowserSession.NameEdit() || assetBrowserSession.HasModal())
        return false;
    const auto& folders = assetCatalog->Folders();
    const auto folder = std::ranges::find(folders, state.assetBrowser.currentFolderId,
                                          &ProjectContentFolder::stableId);
    return folder != folders.end() && folder->contentFolder;
}

auto ProductSurface::Impl::ProjectAssetBrowser(const DomainSession& domain)
    -> Result<AssetBrowserProjection> {
    core::AssetId activeScene;
    const auto* document = domain.Documents().GetActiveDocument();
    if (document && document->Type() == editor_framework::DocumentType::Scene)
        activeScene = static_cast<const SceneDocument*>(document)->Source().sourceAssetId.value_or(
            core::AssetId{});
    return AssetBrowserProjection::Project(*assetCatalog, state.assetBrowser, activeScene,
                                           domain.SceneWorld());
}

auto ProductSurface::Impl::BuildPendingFrame(const ProductSurfaceDrawDesc& desc)
    -> Result<std::pair<PendingProductFrame, SceneControlsProjection>> {
    PendingProductFrame next;
    auto& sceneEdit = desc.domain->SceneEdit();
    next.sceneDocumentGeneration = sceneEdit.DocumentGeneration();
    auto& tree = state.hierarchy;
    if (tree.gestureDocumentGeneration != next.sceneDocumentGeneration ||
        state.activePage != WorkspacePage::Scene || desc.engine->playWorld) {
        for (const auto row : tree.gesture.autoExpanded) {
            if (!row.entity.IsNull())
                tree.collapsedEntities.insert(row.entity);
        }
        tree.gesture = {};
        tree.gestureDocumentGeneration = next.sceneDocumentGeneration;
        tree.pulsingLock.reset();
    }
    next.sceneSelectionGeneration = desc.domain->SceneEdit().SelectionGeneration();
    next.propertyInputGeneration = desc.domain->SceneEdit().InspectorInputGeneration();
    // Import is global and Profiler still has a scene viewport.
    DUCT_TRY(SyncAssetCatalog(desc.domain->ProjectAssets()));
    std::array<scene_viewport::TextureSlot, kViewportSlotCount> textures{};
    for (std::size_t slot = 0; slot < textures.size(); ++slot) {
        textures[slot] =
            desc.viewportTextures[slot].IsValid() && !desc.sceneLoading
                ? scene_viewport::TextureSlot{.state = scene_viewport::TextureState::Valid,
                                              .texture = desc.viewportTextures[slot]}
                : scene_viewport::TextureSlot{.state = scene_viewport::TextureState::Unavailable,
                                              .unavailableReason =
                                                  desc.sceneLoading
                                                      ? "Loading scene…"
                                                      : "Scene preview texture is not ready."};
    }
    auto viewportCapabilities = SceneViewportDeviceCapabilities(*desc.engine);
    if (desc.domain->Viewport().PrimaryOnly())
        viewportCapabilities.splitLayoutControl = false;
    std::array<render::IndirectLightingView, kViewportSlotCount> indirectViews{};
    for (std::size_t slot = 0; slot < indirectViews.size(); ++slot) {
        indirectViews[slot] = desc.domain->Viewport().IndirectLightingView(
            slot, static_cast<bool>(desc.engine->playWorld));
    }
    DUCT_TRY_ASSIGN(auto scene,
                    SceneProjection::Project({.frame = desc.frame,
                                              .uiState = desc.domain->Viewport().DisplayState(),
                                              .capabilities = viewportCapabilities,
                                              .indirectLightingViews = indirectViews,
                                              .textures = textures}));
    next.scene.emplace(std::move(scene));
    if (state.activePage != WorkspacePage::Scene)
        return Result<std::pair<PendingProductFrame, SceneControlsProjection>>::Ok(
            {std::move(next), SceneControlsProjection{}});
    DUCT_PROFILE_SCOPE("Project Scene panes", duct::profiler::Owner::Editor);
    ReconcileHierarchyRename(state.hierarchy, *desc.engine->sceneWorld,
                             next.sceneDocumentGeneration);
    DUCT_TRY_ASSIGN(auto controls, ProjectSceneControls(
                                       desc.frame, workspaceSession->AcceptedState().toolStation,
                                       state.sceneControls, desc.domain->SceneEdit().ToolSettings(),
                                       desc.domain->Commands(), desc.domain->Bindings(),
                                       {.services = desc.services}));
    const auto* displayedWorld = desc.engine->playWorld ? &desc.engine->playWorld->sceneWorld.get()
                                                        : desc.engine->sceneWorld;
    const bool sceneReadOnly = !desc.domain->CommandRouter().CanExecute().executable;
    tree.pulseSeconds = std::max(0.0F, tree.pulseSeconds - desc.frameDeltaSeconds);
    if (auto source = sceneEdit.TakeLockPulse(); displayedWorld && source) {
        LocateHierarchyLock(tree, *displayedWorld, *source);
    }
    if (!state.sceneVisualReview.has_value()) {
        DUCT_TRY_ASSIGN(auto hierarchy, HierarchyProjection::Project(
                                            {.sceneWorld = displayedWorld,
                                             .frame = desc.frame,
                                             .uiState = &state.hierarchy,
                                             .capabilities = kHierarchyCapabilities,
                                             .hidden = &desc.domain->SceneEdit().HiddenSceneIds(),
                                             .locked = &desc.domain->SceneEdit().LockedSceneIds(),
                                             .readOnly = sceneReadOnly}));
        next.hierarchy.emplace(std::move(hierarchy));
    }
    std::optional<UiKey> editingProperty;
    if (const auto* key = desc.domain->SceneEdit().ActiveInspectorKey()) {
        editingProperty = *key;
    }
    const auto inspectorAssets = desc.domain->ProjectAssets().Snapshot();
    const auto lockSource = desc.frame.primarySelection
                                ? sceneEdit.FindLockSource(*desc.frame.primarySelection)
                                : std::nullopt;
    DUCT_TRY_ASSIGN(
        auto inspector,
        InspectorProjection::Project(
            {.sceneWorld = displayedWorld,
             .reflection = desc.domain->Reflection(),
             .frame = desc.frame,
             .uiState = &state.inspector,
             .editingProperty = editingProperty,
             .readOnly = sceneReadOnly || lockSource.has_value(),
             .lockSource = lockSource,
             .layerEditable = !sceneReadOnly,
             .reflectionStatus =
                 [domain = desc.domain](auto id) {
                     return domain->Lighting() ? domain->Lighting()->ProbeState(id)
                                               : LightingProbeState{};
                 },
             .lightingActivity =
                 desc.domain->Lighting() ? desc.domain->Lighting()->ActivityText() : std::string{},
             .irradianceStatus =
                 [domain = desc.domain](auto id) {
                     return domain->Lighting() ? domain->Lighting()->VolumeState(id)
                                               : LightingVolumeState{};
                 },
             .projectAssets = inspectorAssets.get(),
             .assetRegistry = desc.engine->assetRegistry}));
    next.inspector.emplace(std::move(inspector));
    if (assetCatalog && !state.assetBrowserVisualReview) {
        DUCT_TRY_ASSIGN(auto asset, ProjectAssetBrowser(*desc.domain));
        const auto* selected =
            asset_browser::FindAsset(asset.Model(), state.assetBrowser.selectedAssetId);
        if (selected && !selected->diagnostic.empty())
            assetUnavailableReason = selected->diagnostic;
        next.assetBrowser.emplace(std::move(asset));
    }
    const bool outputLogOpen =
        LayoutContainsPane(workspaceSession->AcceptedState().layout, paneKeys.output);
    DUCT_TRY(outputLogStore.Sync(state.outputLog, outputLogOpen));
    next.outputLog = &outputLogStore.Projection();
    return Result<std::pair<PendingProductFrame, SceneControlsProjection>>::Ok(
        {std::move(next), std::move(controls)});
}

ProductSurface::ProductSurface(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

ProductSurface::~ProductSurface() = default;
ProductSurface::ProductSurface(ProductSurface&&) noexcept = default;
auto ProductSurface::operator=(ProductSurface&&) noexcept -> ProductSurface& = default;

auto ProductSurface::Create(ProductSurfaceCreateDesc desc) -> Result<ProductSurface> {
    if (desc.paneRegistry == nullptr || desc.workspaceSession == nullptr ||
        desc.paneFrameContext == nullptr) {
        return Result<ProductSurface>::Err(
            ErrorCode::InvalidData,
            "Editor product surface requires the frozen Pane Registry and Workspace Session",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(workspace::ValidateAcceptedState(desc.workspaceSession->AcceptedState(),
                                              *desc.paneRegistry));
    auto impl = std::make_unique<Impl>(*desc.paneRegistry, *desc.workspaceSession,
                                       *desc.paneFrameContext, desc.paneKeys);
    impl->settings = std::move(desc.settings);
    if (desc.sceneVisualReview) {
        DUCT_TRY_ASSIGN(auto review, SceneVisualReview::Create());
        impl->state.sceneVisualReview.emplace(std::move(review));
    }
    if (desc.assetBrowserVisualReview) {
        DUCT_TRY_ASSIGN(auto review, AssetBrowserVisualReview::Create());
        impl->state.assetBrowserVisualReview.emplace(std::move(review));
    }
    return Result<ProductSurface>::Ok(ProductSurface{std::move(impl)});
}

namespace {

auto DrawSceneContextMenus(const ProductSurfaceDrawDesc& desc, dgui::Canvas& canvas,
                           const ProductMenuModel& menuModel, ProductUiState& state,
                           PendingProductFrame& next, ui_runtime::LayoutScale layoutScale,
                           bool productInteractionEnabled) -> Result<void> {
    std::optional<dgui::Vec2> hierarchyMenuAt;
    bool hierarchyRowMenu = false;
    std::vector<hierarchy::Intent> remainingHierarchyIntents;
    for (const auto& intent : next.paneIntents.hierarchy) {
        const auto* row = std::get_if<hierarchy::OpenRowContextMenuIntent>(&intent);
        const auto* empty = std::get_if<hierarchy::OpenEmptyContextMenuIntent>(&intent);
        if (!row && !empty) {
            remainingHierarchyIntents.push_back(intent);
            continue;
        }
        if (!productInteractionEnabled || !desc.domain->CommandRouter().CanExecute().executable ||
            desc.domain->SceneEdit().HasActiveInteraction() || !next.hierarchy ||
            state.sceneVisualReview)
            continue;
        DUCT_TRY(DispatchHierarchyIntents(state.hierarchy, *next.hierarchy, std::span{&intent, 1},
                                          desc.domain->SceneEdit(), *desc.engine->sceneWorld));
        hierarchyMenuAt = row ? row->position : empty->position;
        hierarchyRowMenu = row != nullptr;
    }
    next.paneIntents.hierarchy = std::move(remainingHierarchyIntents);
    const auto& selection = desc.domain->EditContext().selection;
    struct ContextMenu {
        std::string_view popupId;
        const CommandMenuDescription& description;
        std::optional<dgui::Vec2> origin;
    };
    constexpr std::string_view kViewportPopupId = "editor.product.viewport.context_menu";
    constexpr std::string_view kHierarchyPopupId = "editor.product.hierarchy.context_menu";
    // Row and empty menus use distinct popup IDs, so their identity survives later frames.
    constexpr std::string_view kHierarchyEmptyPopupId =
        "editor.product.hierarchy.empty_context_menu";
    const ContextMenu contextMenus[]{
        {kViewportPopupId, selection.HasSelection() ? kViewportSelectedMenu : kViewportEmptyMenu,
         next.sceneUnits->viewportContextMenuAt},
        {kHierarchyPopupId, kHierarchyRowMenu, hierarchyRowMenu ? hierarchyMenuAt : std::nullopt},
        {kHierarchyEmptyPopupId, kHierarchyEmptyMenu,
         !hierarchyRowMenu ? hierarchyMenuAt : std::nullopt},
    };
    for (const auto& menu : contextMenus) {
        std::string contextTitle;
        if (&menu.description == &kViewportSelectedMenu ||
            &menu.description == &kHierarchyRowMenu) {
            DUCT_TRY_ASSIGN(const bool open,
                            dgui::IsPopupOpen(desc.dguiFrame->Context(), menu.popupId));
            if (open || menu.origin) {
                if (selection.selected.size() > 1)
                    contextTitle = std::to_string(selection.selected.size()) + " objects";
                else if (const auto primary = desc.domain->SceneEdit().PrimarySceneEntity();
                         primary && next.hierarchy) {
                    for (const auto& row : next.hierarchy->Model().rows) {
                        DUCT_TRY_ASSIGN(auto address, next.hierarchy->Resolve(row.key));
                        if (address.kind == HierarchyAddressKind::Entity &&
                            address.entity == *primary) {
                            contextTitle = row.label;
                            break;
                        }
                    }
                }
            }
        }
        DUCT_TRY_ASSIGN(auto drawn,
                        DrawProductCommandMenu(desc.dguiFrame->Context(), canvas, menuModel,
                                               {.menu = &menu.description,
                                                .commands = &desc.domain->Commands(),
                                                .bindings = &desc.domain->Bindings(),
                                                .invokeContext = {.services = desc.services},
                                                .popupId = menu.popupId,
                                                .title = contextTitle,
                                                .popupOrigin = menu.origin.value_or(dgui::Vec2{}),
                                                .uiScale = layoutScale,
                                                .openRequested = menu.origin.has_value(),
                                                .interactionEnabled = productInteractionEnabled}));
        for (auto& intent : drawn.intents)
            next.menuIntents.push_back(std::move(intent));
    }
    return Result<void>::Ok();
}

} // namespace

auto ProductSurface::Draw(const ProductSurfaceDrawDesc& desc) -> Result<void> {
    DUCT_PROFILE_SCOPE("Product surface", duct::profiler::Owner::Editor);
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Editor product surface is not initialized",
                                 ErrorSubsystem::Editor);
    }
    if (impl_->pending.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor product surface already has a pending frame",
                                 ErrorSubsystem::Editor);
    }
    if (desc.engine == nullptr || desc.engine->window == nullptr ||
        desc.engine->sceneWorld == nullptr || desc.domain == nullptr || desc.services == nullptr ||
        desc.chrome == nullptr || desc.dguiFrame == nullptr || desc.style == nullptr ||
        desc.settings == nullptr || desc.frame.frameSerial == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product surface requires live frame dependencies",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.frameDeltaSeconds) || desc.frameDeltaSeconds <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product surface requires finite frame timing",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto logicalSize, desc.engine->window->GetLogicalSize());
    const float width = static_cast<float>(logicalSize.first);
    const float height = static_cast<float>(logicalSize.second);
    DUCT_TRY_ASSIGN(const auto layoutScale, desc.dguiFrame->Context().LayoutScale());
    if (desc.style->scale.userScale != layoutScale.Value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor product style scale must match the active DGUI frame",
                                 ErrorSubsystem::Editor);
    }
    const float uiScale = layoutScale.Value();
    DUCT_TRY(
        impl_->assetBrowserSession.Poll(impl_->state.assetBrowser, desc.domain->ProjectAssets()));
    const bool productInteractionEnabled = desc.interactionEnabled && !HasModal();
    DUCT_TRY_ASSIGN(auto clientLayout, ResolveProductLayout(width, height, layoutScale));
    DUCT_TRY_ASSIGN(auto palette, BuildProductPalette(*desc.style));
    const auto mode = desc.domain->CurrentPlayMode();
    const auto modeName = mode == PlayMode::Edit   ? "Edit"
                          : mode == PlayMode::Play ? "Play"
                                                   : "Simulate";
    if (desc.engine->applicationControl) {
        impl_->profilerModel.Observe(desc.engine->applicationControl->GetFrameTiming(),
                                     desc.engine->applicationControl->GetGpuFrameTiming(), modeName,
                                     desc.engine->applicationControl->GetCpuScopeTiming());
    }
    if (impl_->state.activePage == WorkspacePage::Profiler) {
        impl_->profilerModel.ObserveMaterialStreaming(
            desc.profilerStreaming ? *desc.profilerStreaming : render::MaterialStreamingMetrics{});
        impl_->profilerModel.RefreshView(desc.frameDeltaSeconds, impl_->profilerState);
    }
    impl_->overlaySeconds += desc.frameDeltaSeconds;
    if (impl_->state.statsOverlay && impl_->overlaySeconds >= .25F) {
        impl_->overlay = impl_->profilerModel.RecentStats();
        impl_->overlaySeconds = 0;
    }
    DUCT_TRY_ASSIGN(auto frameData, impl_->BuildPendingFrame(desc));
    auto next = std::move(frameData.first);
    auto controls = std::move(frameData.second);
    DUCT_TRY_ASSIGN(auto input, dgui::QueryInputState(desc.dguiFrame->Context()));
    next.consoleDeltaSeconds = desc.frameDeltaSeconds;
    if (productInteractionEnabled && impl_->state.activePage == WorkspacePage::Scene &&
        input.applicationFocused && !input.textInputActive && !input.popupOpen) {
        DUCT_TRY_ASSIGN(const auto grave,
                        dgui::KeyPressed(desc.dguiFrame->Context(), dgui::Key::GraveAccent, false));
        next.openConsole = grave.pressed;
    }
    // Native cancellation produces no button-up to commit. End the product gesture before
    // taking feedback for either the main window or any floating window.
    if (!input.applicationFocused || !input.pointerPositionValid ||
        (!input.primaryPointerDown && !input.primaryPointerReleased)) {
        impl_->workspaceSession->CancelWorkspaceGesture();
    }

    DUCT_TRY_ASSIGN(auto root,
                    dgui::WindowScope::Begin(
                        *desc.dguiFrame, {.stableId = "duct.editor.product.surface",
                                          .title = "Duct Editor",
                                          .placement = dgui::WindowPlacement::MainViewportOverlay,
                                          .overlayHeight = height,
                                          .noSavedState = true,
                                          .noBackground = true,
                                          .noTitleBar = true,
                                          .noCollapse = true,
                                          .noResize = true,
                                          .noMove = true,
                                          .noBringToFront = true,
                                          .noNavigation = true,
                                          .noScrollbar = true,
                                          .noScrollWithMouse = true,
                                          .noWindowPadding = true,
                                          .noWindowBorder = true}));
    if (!root.IsVisible()) {
        DUCT_TRY(root.End());
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Primary Editor product surface is not visible",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(*desc.dguiFrame));
    const auto rootOrigin = canvas.WindowPosition();
    DUCT_TRY_ASSIGN(auto layout, PlaceProductLayout(std::move(clientLayout),
                                                    {.x = rootOrigin.x, .y = rootOrigin.y}));
    next.productLayout = layout;
    const auto chromeGeometry =
        BuildChromeGeometry(width, layout.titleBar.height, uiScale, rootOrigin);
    if (width > 0.0F && height > 0.0F) {
        DUCT_TRY(canvas.AddRectFilled(rootOrigin, {rootOrigin.x + width, rootOrigin.y + height},
                                      palette.chrome));
    }
    DUCT_TRY_ASSIGN(const bool maximized, desc.engine->window->IsMaximized());
    std::string documentLabel{desc.frame.activeDocumentName};
    if (desc.frame.activeDocumentDirty) {
        documentLabel += "  *";
    }
    const auto name = impl_->settings.ProjectName();
    const std::string_view projectLabel = !name.empty() ? name
                                          : desc.engine->project
                                              ? std::string_view{desc.engine->project->name}
                                              : "No Project";
    DUCT_TRY_ASSIGN(auto chromeInteractions,
                    ResolveChromeInteractions(desc.dguiFrame->Context(), canvas, chromeGeometry,
                                              desc.style->typography, layoutScale,
                                              productInteractionEnabled));
    auto clientChromeGeometry = BuildChromeGeometry(width, layout.titleBar.height, uiScale, {});
    clientChromeGeometry.menus.max.x = chromeInteractions.menus.back().rect.max.x - rootOrigin.x;
    DUCT_TRY(SubmitChromeHitTest(*desc.engine->window, *desc.chrome, width, clientChromeGeometry,
                                 uiScale));
    DUCT_TRY_ASSIGN(next.windowAction,
                    DrawProductChrome(desc.dguiFrame->Context(), canvas, chromeGeometry,
                                      chromeInteractions, palette, desc.style->typography,
                                      documentLabel, projectLabel, maximized, layoutScale,
                                      productInteractionEnabled));
    ProductMenuModel menuModel;
    if (impl_->state.activePage == WorkspacePage::Scene) {
        DUCT_TRY_ASSIGN(menuModel,
                        BuildProductMenuModel(*impl_->paneRegistry,
                                              impl_->workspaceSession->AcceptedState(),
                                              desc.domain->SceneEdit().SelectedSceneIds()));
    }
    if (!HasModal() && productInteractionEnabled &&
        impl_->CanImportAssets(desc.domain->ProjectAssets()))
        menuModel.importAsset = {.executable = true};
    menuModel.statsOverlay = impl_->state.statsOverlay;
    menuModel.autoPreview = desc.domain->Lighting() && desc.domain->Lighting()->AutoPreview();
    menuModel.reflectionProbes = desc.domain->Viewport().ReflectionProbesVisible(
        desc.domain->Viewport().DisplayActiveSlot());
    menuModel.irradianceVolumes = desc.domain->Viewport().IrradianceVolumesVisible(
        desc.domain->Viewport().DisplayActiveSlot());
    menuModel.viewportGrid =
        desc.domain->Viewport().GridVisible(desc.domain->Viewport().DisplayActiveSlot());
    menuModel.viewportBounds =
        desc.domain->Viewport().BoundsVisible(desc.domain->Viewport().DisplayActiveSlot());
    menuModel.volumeBounds =
        desc.domain->Viewport().VolumeBoundsVisible(desc.domain->Viewport().DisplayActiveSlot());
    menuModel.viewportIcons =
        desc.domain->Viewport().IconsVisible(desc.domain->Viewport().DisplayActiveSlot());
    for (const auto& chip : chromeInteractions.menus) {
        DUCT_TRY_ASSIGN(auto mainMenu,
                        DrawProductCommandMenu(desc.dguiFrame->Context(), canvas, menuModel,
                                               {.menu = chip.menu,
                                                .commands = &desc.domain->Commands(),
                                                .bindings = &desc.domain->Bindings(),
                                                .invokeContext = {.services = desc.services},
                                                .popupId = chip.popupId,
                                                .triggerRect = chip.rect,
                                                .popupOrigin = {chip.rect.min.x, chip.rect.max.y},
                                                .uiScale = layoutScale,
                                                .openRequested = chip.openRequested,
                                                .interactionEnabled = productInteractionEnabled}));
        for (auto& intent : mainMenu.intents) {
            next.menuIntents.push_back(std::move(intent));
        }
    }
    next.mainMenuPage = impl_->state.activePage;

    const auto globalToolbarRect = ToDguiRect(layout.globalToolbar);
    if (dgui::IsFiniteNonEmptyRect(globalToolbarRect)) {
        const auto playMode = desc.domain->CurrentPlayMode();
        constexpr std::array<std::string_view, 5> actions{
            "duct.action.save", "duct.action.undo", "duct.action.redo", kStartPlaySessionAction,
            kStartSimulateSessionAction};
        std::array<std::string, actions.size()> shortcuts;
        for (std::size_t i = 0; i < actions.size(); ++i) {
            DUCT_TRY_ASSIGN(const auto chord, desc.domain->Bindings().FindChord(actions[i]));
            if (chord) {
                DUCT_TRY_ASSIGN(shortcuts[i], editor_framework::FormatChord(*chord));
            }
        }
        DUCT_TRY_ASSIGN(
            auto global,
            DrawGlobalToolbar(
                *desc.dguiFrame, canvas,
                {.rect = globalToolbarRect,
                 .shellAnchors = {.primaryDividerX = chromeGeometry.primaryDividerX,
                                  .primaryContentX = chromeGeometry.primaryContentX},
                 .model =
                     {.activePage = impl_->state.activePage,
                      .settingsOpen = impl_->settings.IsOpen(),
                      .runningMode = playMode == PlayMode::Edit
                                         ? std::nullopt
                                         : std::optional{playMode == PlayMode::Play
                                                             ? global_toolbar::PlayMode::Play
                                                             : global_toolbar::PlayMode::Simulate},
                      .startSessionAvailable = desc.domain->CanRequestPlayMode(PlayMode::Play),
                      .stopSessionAvailable = desc.domain->CanRequestPlayMode(PlayMode::Edit),
                      .sceneEditAvailable = desc.domain->CommandRouter().CanExecute().executable,
                      .saveDocumentAvailable = desc.domain->DocumentController().CanSaveSceneNow(),
                      .undoAvailable = desc.domain->EditContext().commandStack.CanUndo(),
                      .redoAvailable = desc.domain->EditContext().commandStack.CanRedo()},
                 .fonts = {.label = desc.style->typography.panelTitle,
                           .body = desc.style->typography.body},
                 .shortcuts = {.save = shortcuts[0],
                               .undo = shortcuts[1],
                               .redo = shortcuts[2],
                               .play = shortcuts[3],
                               .simulate = shortcuts[4]},
                 .style = {.background = palette.panel,
                           .raised = palette.raised,
                           .raisedHover = palette.raisedHover,
                           .inset = palette.inset,
                           .border = palette.border,
                           .text = palette.text,
                           .secondary = palette.textSecondary,
                           .accent = palette.accent,
                           .surfaceSelected = palette.surfaceSelected},
                 .uiScale = layoutScale,
                 .interactionEnabled = productInteractionEnabled}));
        next.globalIntents = std::move(global.intents);
    }
    const auto workspaceBackgroundRect = ToDguiRect(layout.workspaceBackground);
    if (dgui::IsFiniteNonEmptyRect(workspaceBackgroundRect)) {
        DUCT_TRY(canvas.AddRectFilled(workspaceBackgroundRect.min, workspaceBackgroundRect.max,
                                      palette.canvas));
    }

    if (impl_->state.activePage != WorkspacePage::Scene && desc.assetThumbnails)
        DUCT_TRY(desc.assetThumbnails->ObserveVisible({}));
    if (impl_->state.activePage != WorkspacePage::Scene &&
        !impl_->state.quickPropertyColor.popupId.empty()) {
        DUCT_TRY(
            dgui::ClosePopup(desc.dguiFrame->Context(), impl_->state.quickPropertyColor.popupId));
        impl_->state.quickPropertyColor.popupId.clear();
    }
    if (impl_->state.activePage == WorkspacePage::Scene) {
        const auto productUnitsStyle = BuildSceneProductUnitsStyle(palette);
        const auto contextToolbarRect = ToDguiRect(layout.contextToolbar);
        if (dgui::IsFiniteNonEmptyRect(contextToolbarRect)) {
            DUCT_TRY_ASSIGN(auto tooltipCanvas,
                            dgui::Canvas::Create(*desc.dguiFrame, dgui::CanvasLayer::Foreground));
            DUCT_TRY_ASSIGN(
                auto context,
                DrawSceneContextToolbar(canvas, desc.dguiFrame->Context(),
                                        {.rect = contextToolbarRect,
                                         .model = controls.contextToolbar,
                                         .fonts = {.body = desc.style->typography.body,
                                                   .annotation = desc.style->typography.annotation},
                                         .style = BuildContextToolbarStyle(palette),
                                         .tooltipCanvas = &tooltipCanvas,
                                         .uiScale = layoutScale,
                                         .interactionEnabled = productInteractionEnabled}));
            next.contextIntents = std::move(context.intents);
            const auto quick = impl_->state.sceneVisualReview.has_value()
                                   ? std::span<const inspector::QuickProperty>{}
                                   : next.inspector->QuickProperties();
            DUCT_TRY_ASSIGN(
                next.quickProperties,
                inspector::DrawQuickProperties(canvas, desc.dguiFrame->Context(),
                                               {.rect = context.quickPropertiesRect,
                                                .entityName = next.inspector->Model().identity.name,
                                                .entityIcon = next.inspector->QuickPropertiesIcon(),
                                                .properties = quick,
                                                .font = desc.style->typography.body,
                                                .style = productUnitsStyle.inspector,
                                                .tooltipCanvas = &tooltipCanvas,
                                                .colorPicker = &impl_->state.quickPropertyColor,
                                                .inputGeneration = next.propertyInputGeneration,
                                                .interactionEnabled = productInteractionEnabled}));
            if (next.quickProperties.owner.paneDrawn)
                DUCT_TRY(
                    editor_widgets::DrawCompactDivider(canvas, context.quickPropertiesDivider));
        }
        const auto& accepted = impl_->workspaceSession->AcceptedState();
        if (!accepted.layout.floatingRoots.empty() && desc.managedWindows == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Floating Tool Windows require a managed window platform",
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY(impl_->floatingToolWindows.Reconcile(accepted.layout.floatingRoots, *desc.chrome));
        workspace::AcceptedState presentation = accepted;
        impl_->floatingToolWindows.ApplyRuntimeGeometry(presentation);
        DUCT_TRY_ASSIGN(auto tabStyle,
                        editor_widgets::ResolvePaneTabStyle(desc.dguiFrame->Context()));
        const float paneTabHeight = tabStyle.tabHeight;
        DUCT_TRY_ASSIGN(auto geometry,
                        SolvePresentationGeometry(presentation, *impl_->paneRegistry, layout,
                                                  layoutScale, paneTabHeight));
        impl_->floatingToolWindows.ObserveHostBounds(geometry);
        next.workspaceGeometry.geometry.emplace(std::move(geometry));
        auto& workspaceGeometry = *next.workspaceGeometry.geometry;
        if (impl_->geometryGeneration == std::numeric_limits<std::uint64_t>::max()) {
            impl_->geometryGeneration = 1;
        } else {
            ++impl_->geometryGeneration;
        }
        next.workspaceGeometry.generation = impl_->geometryGeneration;
        workspace::HostId pointerHost =
            impl_->floatingToolWindows.ResolvePointerHost(input.pointerViewport);
        WorkspaceIntentAccumulator workspaceIntents;

        std::vector<asset_browser::AssetModel> thumbnailModels;
        if (desc.assetThumbnails) {
            DUCT_TRY(desc.assetThumbnails->Prepare(desc.domain->ProjectAssets().Snapshot()));
        }
        const auto ready = SurfaceAvailability{.state = SurfaceAvailabilityState::Ready};
        const auto unavailable = [](std::string_view reason) {
            return SurfaceAvailability{
                .state = SurfaceAvailabilityState::Unavailable,
                .reason = reason,
            };
        };
        const std::uint64_t paneFrameSerial = desc.dguiFrame->HostToken().Serial();
        ScenePaneFrame paneFrame{.frameSerial = paneFrameSerial, .intents = next.paneIntents};
        if (impl_->state.sceneVisualReview.has_value()) {
            paneFrame.hierarchy = SceneHierarchyPaneFrame{
                .availability = ready,
                .surface = {.model = impl_->state.sceneVisualReview->Model(),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.hierarchy,
                            .input = input}};
        } else if (next.hierarchy.has_value()) {
            paneFrame.hierarchy = SceneHierarchyPaneFrame{
                .availability = ready,
                .surface = {.model = next.hierarchy->Model(),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.hierarchy,
                            .input = input,
                            .interactionEnabled =
                                desc.domain->CommandRouter().CanExecute().executable,
                            .gesture = &impl_->state.hierarchy.gesture}};
        }
        paneFrame.inspector = InspectorPaneFrame{
            .availability = ready,
            .surface = {.model = impl_->state.sceneVisualReview.has_value()
                                     ? impl_->state.sceneVisualReview->InspectorModel()
                                     : next.inspector->Model(),
                        .fonts = {.body = desc.style->typography.body,
                                  .panelTitle = desc.style->typography.panelTitle},
                        .style = productUnitsStyle.inspector,
                        .input = input,
                        .colorPicker = &impl_->state.inspector.colorPicker,
                        .rotationEdit = &impl_->state.inspector.rotationEdit,
                        .inputGeneration = desc.domain->SceneEdit().InspectorInputGeneration()}};
        if (desc.assetThumbnails) {
            paneFrame.inspector->surface.assetPreview =
                [&](core::AssetId asset) -> std::optional<inspector::AssetPreview> {
                const auto id = std::string(kAssetBrowserAssetKeyPrefix) + core::FormatGuid(asset);
                next.paneIntents.visibleAssetIds.push_back(id);
                const auto thumbnail = desc.assetThumbnails->Lookup(id);
                if (thumbnail.state == asset_browser::ThumbnailState::Ready)
                    return inspector::AssetPreview{thumbnail.texture, thumbnail.uv};
                return std::nullopt;
            };
        }
        if (impl_->state.assetBrowserVisualReview.has_value()) {
            paneFrame.assetBrowser = AssetBrowserPaneFrame{
                .availability = ready,
                .surface = {.model = impl_->state.assetBrowserVisualReview->Model(),
                            .uiState = impl_->state.assetBrowserVisualReview->UiState(),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.assetBrowser,
                            .availability = ready,
                            .capabilities = impl_->state.assetBrowserVisualReview->Capabilities(),
                            .input = input}};
        } else if (next.assetBrowser.has_value()) {
            auto browserModel = next.assetBrowser->Model();
            if (desc.assetThumbnails) {
                thumbnailModels.assign(browserModel.assets.begin(), browserModel.assets.end());
                for (auto& asset : thumbnailModels) {
                    if (asset.preview == asset_browser::PreviewKind::Texture ||
                        asset.preview == asset_browser::PreviewKind::Mesh ||
                        asset.preview == asset_browser::PreviewKind::Material) {
                        asset.thumbnail = desc.assetThumbnails->Lookup(asset.stableId);
                    }
                }
                browserModel.assets = thumbnailModels;
            }
            if (impl_->assetBrowserSession.NameEdit() &&
                !impl_->assetBrowserSession.NameEdit()->awaitingCatalog) {
                browserModel.editingItemId = impl_->assetBrowserSession.NameEdit()->itemId;
                browserModel.editingItemName = impl_->assetBrowserSession.NameEdit()->draft;
                browserModel.editingItemFocus =
                    impl_->assetBrowserSession.NameEdit()->focusRequested;
                browserModel.editingItemPresentation =
                    impl_->assetBrowserSession.NameEdit()->presentation;
            }
            paneFrame.assetBrowser = AssetBrowserPaneFrame{
                .availability = ready,
                .surface = {.model = browserModel,
                            .uiState = impl_->state.assetBrowser.surface,
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.assetBrowser,
                            .availability = ready,
                            .capabilities = OverlayAssetBrowserSessionCapabilities(
                                next.assetBrowser->Capabilities(),
                                !desc.domain->ProjectAssets().IsScanning(),
                                desc.domain->ProjectAssets().CanImport(),
                                impl_->assetBrowserSession.NameEdit().has_value()),
                            .input = input}};
        } else {
            const std::string_view reason = impl_->assetUnavailableReason.empty()
                                                ? std::string_view{"Asset Browser is unavailable."}
                                                : std::string_view{impl_->assetUnavailableReason};
            paneFrame.assetBrowser =
                AssetBrowserPaneFrame{.availability = unavailable(reason),
                                      .surface = {.availability = unavailable(reason)}};
        }
        ConsolePaneProjection consoleProjection;
        bool consoleStats = impl_->state.statsOverlay;
        paneFrame.console = ConsolePaneFrame{
            .availability = ready,
            .surface = {.model = consoleProjection.Build(
                            impl_->state.console, impl_->consoleService,
                            {desc.domain, desc.engine->rhiDevice, desc.services, &consoleStats}),
                        .fonts = {.body = desc.style->typography.body,
                                  .annotation = desc.style->typography.annotation,
                                  .mono = desc.style->typography.mono},
                        .style = productUnitsStyle.workTray,
                        .availability = ready,
                        .input = input}};
        if (next.outputLog == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState, "Output Log projection is missing",
                                     ErrorSubsystem::Editor);
        }
        paneFrame.outputLog = OutputLogPaneFrame{
            .availability = ready,
            .surface = {.model = next.outputLog->Model(),
                        .fonts = {.body = desc.style->typography.body,
                                  .annotation = desc.style->typography.annotation,
                                  .mono = desc.style->typography.mono},
                        .style = productUnitsStyle.workTray,
                        .availability = ready,
                        .input = input}};

        DUCT_TRY(impl_->paneFrameContext->BeginFrame(paneFrame));
        std::optional<SceneProductUnitsResult> composedUnits;
        auto composeScene = [&]() -> Result<void> {
            const auto primaryRoots = SceneWorkspaceProductRoots(presentation.anchors);
            DUCT_TRY_ASSIGN(auto primaryWorkspace,
                            workspace::ComposeFrame(
                                {.paneRegistry = *impl_->paneRegistry,
                                 .acceptedState = presentation,
                                 .geometry = workspaceGeometry,
                                 .roots = primaryRoots,
                                 .frame = *desc.dguiFrame,
                                 .input = input,
                                 .feedback = impl_->workspaceSession->Feedback(),
                                 .host = workspace::HostId::Primary(),
                                 .pointerHost = pointerHost,
                                 .revision = impl_->workspaceSession->Revision(),
                                 .geometryGeneration = next.workspaceGeometry.generation,
                                 .frameDeltaSeconds = desc.frameDeltaSeconds,
                                 .sizeTier = workspaceGeometry.sizeTier,
                                 .uiScale = layoutScale,
                                 .interactionEnabled = productInteractionEnabled,
                                 .productShell = true,
                                 .focusedPane = desc.inputSession ? desc.inputSession->FocusedPane(
                                                                        desc.engine->window->Id())
                                                                  : std::nullopt}));
            workspaceIntents.Absorb(std::move(primaryWorkspace));

            if (!accepted.layout.floatingRoots.empty()) {
                FloatingToolWindowFrame floatingFrame{
                    .frame = *desc.dguiFrame,
                    .chrome = *desc.chrome,
                    .managedWindows = *desc.managedWindows,
                    .paneRegistry = *impl_->paneRegistry,
                    .workspaceSession = *impl_->workspaceSession,
                    .productLayout = layout,
                    .input = input,
                    .uiScale = layoutScale,
                    .paneTabHeight = paneTabHeight,
                    .frameDeltaSeconds = desc.frameDeltaSeconds,
                    .interactionEnabled = productInteractionEnabled,
                    .geometryGeneration = next.workspaceGeometry.generation,
                    .presentation = presentation,
                    .geometry = workspaceGeometry,
                    .placements = next.floatingWindowPlacements,
                    .maximizeRequests = next.floatingWindowMaximizeRequests,
                    .workspaceIntents = workspaceIntents,
                    .pointerHost = pointerHost,
                    .inputSession = desc.inputSession,
                };
                for (const auto& acceptedRoot : accepted.layout.floatingRoots) {
                    DUCT_TRY(impl_->floatingToolWindows.Compose(acceptedRoot, floatingFrame));
                }
            }

            DUCT_TRY_ASSIGN(
                auto units,
                ComposeSceneProductUnits(
                    {.engine = desc.engine,
                     .domain = desc.domain,
                     .frame = desc.dguiFrame,
                     .typography = &desc.style->typography,
                     .geometry = &workspaceGeometry,
                     .scene = &*next.scene,
                     .controls = std::move(controls),
                     .style = productUnitsStyle,
                     .input = input,
                     .toolRailScrollOffset = impl_->state.sceneControls.toolRailScrollOffset,
                     .frameDeltaSeconds = desc.frameDeltaSeconds,
                     .uiScale = layoutScale,
                     .statsOverlay = impl_->state.statsOverlay ? &impl_->overlay : nullptr,
                     .interactionEnabled = productInteractionEnabled,
                     .viewportFocused =
                         desc.inputSession &&
                         desc.inputSession->Owns(ViewportFocus{}, desc.engine->window->Id()),
                     .viewportContextMenuAt =
                         desc.viewportContextMenu && productInteractionEnabled &&
                                 !desc.domain->SceneEdit().HasActiveInteraction() &&
                                 desc.viewportContextMenu->window == desc.engine->window->Id() &&
                                 std::ranges::none_of(chromeInteractions.menus,
                                                      [](const auto& chip) { return chip.open; })
                             ? std::optional<dgui::Vec2>{{rootOrigin.x +
                                                              desc.viewportContextMenu->position.x,
                                                          rootOrigin.y +
                                                              desc.viewportContextMenu->position.y}}
                             : std::nullopt}));
            composedUnits.emplace(std::move(units));
            return Result<void>::Ok();
        }();
        if (composeScene.IsErr()) {
            DUCT_TRY(impl_->paneFrameContext->AbortFrame(paneFrameSerial));
            return Result<void>::Err(std::move(composeScene).TakeError());
        }
        DUCT_TRY(impl_->paneFrameContext->FinishFrame(paneFrameSerial));
        if (desc.assetThumbnails) {
            DUCT_TRY(desc.assetThumbnails->ObserveVisible(next.paneIntents.visibleAssetIds));
        }
        auto unitsResult = std::move(*composedUnits);
        std::vector<ToolboxIntent> remainingToolboxIntents;
        remainingToolboxIntents.reserve(unitsResult.toolboxIntents.size());
        for (auto& intent : unitsResult.toolboxIntents) {
            if (const auto expanded = RequestedContextDeckExpansion(intent); expanded.has_value()) {
                workspaceIntents.intents.push_back(workspace::SetContextDeckExpandedIntent{
                    .expanded = *expanded,
                    .baseRevision = impl_->workspaceSession->Revision(),
                    .geometryGeneration = next.workspaceGeometry.generation,
                    .sizeTier = workspaceGeometry.sizeTier,
                });
                continue;
            }
            remainingToolboxIntents.push_back(std::move(intent));
        }
        unitsResult.toolboxIntents = std::move(remainingToolboxIntents);
        next.workspaceIntents = workspaceIntents.Finish();
        next.sceneUnits.emplace(std::move(unitsResult));
        const ProductMenuModel contextMenuModel{
            .renameEntity = menuModel.renameEntity,
            .paste = desc.domain->SceneEdit().PasteAvailability(),
            .pastePosition = next.sceneUnits->viewportContextMenuAt
                                 ? next.sceneUnits->viewportContextSelection.pastePosition
                                 : impl_->state.viewportPastePosition,
            .placeLocalLight = desc.domain->LocalLightPlacementAvailability(
                next.sceneUnits->viewportContextMenuAt
                    ? next.sceneUnits->viewportContextSelection.lightPlacement
                    : impl_->state.viewportLightPlacement),
        };
        DUCT_TRY(DrawSceneContextMenus(desc, canvas, contextMenuModel, impl_->state, next,
                                       layoutScale, productInteractionEnabled));
    } else if (impl_->state.activePage == WorkspacePage::Profiler) {
        const auto backend =
            desc.engine->rhiDevice && desc.engine->rhiDevice->GetBackend() == rhi::Backend::D3D12
                ? "D3D12"
                : "Vulkan";
        const auto& model = impl_->profilerModel.Project(impl_->profilerState, backend);
        DUCT_TRY_ASSIGN(auto foreground,
                        dgui::Canvas::Create(*desc.dguiFrame, dgui::CanvasLayer::Foreground));
        DUCT_TRY_ASSIGN(
            auto profiler,
            profiler::Draw(canvas, desc.dguiFrame->Context(),
                           {.rect = ToDguiRect(layout.workspaceBackground),
                            .model = &model,
                            .state = impl_->profilerState,
                            .input = input,
                            .deltaSeconds = desc.frameDeltaSeconds,
                            .scale = layoutScale,
                            .interactionEnabled = productInteractionEnabled,
                            .keyboardFocused =
                                desc.inputSession &&
                                desc.inputSession->Owns(ProfilerFocus{}, desc.engine->window->Id()),
                            .tooltipCanvas = &foreground}));
        SceneProductUnitsResult viewport;
        const auto styles = BuildSceneProductUnitsStyle(palette);
        DUCT_TRY(ComposeSceneViewport(
            {.engine = desc.engine,
             .domain = desc.domain,
             .frame = desc.dguiFrame,
             .typography = &desc.style->typography,
             .scene = &*next.scene,
             .style = styles,
             .input = input,
             .frameDeltaSeconds = desc.frameDeltaSeconds,
             .uiScale = layoutScale,
             .interactionEnabled = productInteractionEnabled,
             .viewportFocused =
                 desc.inputSession &&
                 desc.inputSession->Owns(ViewportFocus{}, desc.engine->window->Id())},
            profiler.geometry.viewport, viewport));
        next.sceneUnits.emplace(std::move(viewport));
        next.profiler.emplace(std::move(profiler));
    } else {
        DUCT_TRY_ASSIGN(auto reason, UnavailablePageReason(impl_->state.activePage));
        DUCT_TRY(DrawUnavailable(canvas, ToDguiRect(layout.workspace), reason,
                                 desc.style->typography, palette, layoutScale));
    }
    if (auto* lighting = desc.domain->Lighting()) {
        auto feedback = lighting->TakeFeedback();
        if (!feedback.empty())
            impl_->assetBrowserSession.Feedback() = std::move(feedback);
    }
    DUCT_TRY(DrawStatusBar(canvas, ToDguiRect(layout.statusBar), desc.frame,
                           impl_->state.activePage, desc.style->typography, palette, layoutScale,
                           impl_->assetBrowserSession.Feedback(), impl_->assetUnavailableReason,
                           desc.domain->Lighting()));
    if (width >= 1.0F && height >= 1.0F) {
        DUCT_TRY(canvas.AddRect({rootOrigin.x + 0.5F, rootOrigin.y + 0.5F},
                                {rootOrigin.x + width - 0.5F, rootOrigin.y + height - 0.5F},
                                dgui::WithAlpha(palette.border, 180),
                                maximized ? 0.0F : 8.0F * uiScale, 0.5F * uiScale));
    }
    if (impl_->assetBrowserSession.PathForm()) {
        DUCT_TRY_ASSIGN(auto form,
                        DrawAssetPathForm(*desc.dguiFrame, *impl_->assetBrowserSession.PathForm(),
                                          desc.style->typography, palette, layoutScale));
        next.assetPathSubmitted = form.submitted;
        next.assetPathCancelled = form.cancelled;
    }
    if (impl_->resetConfirmationOpen) {
        DUCT_TRY_ASSIGN(auto confirmation,
                        DrawResetConfirmation(*desc.dguiFrame, desc.style->typography, palette,
                                              layoutScale, desc.interactionEnabled));
        next.resetConfirmed = confirmation.confirmed;
        next.resetCancelled = confirmation.cancelled;
    }
    if (impl_->settings.IsOpen() && desc.interactionEnabled && !desc.domain->PlaySessionError()) {
        const auto& camera = desc.domain->CameraTuning();
        auto* document = desc.domain->Documents().GetActiveDocument();
        auto* sceneDocument = document &&
                                      document->Type() == editor_framework::DocumentType::Scene &&
                                      desc.domain->CurrentPlayMode() == PlayMode::Edit
                                  ? static_cast<SceneDocument*>(document)
                                  : nullptr;
        const auto fields = impl_->settings.ProjectFields(*desc.settings, camera, sceneDocument);
        DUCT_TRY_ASSIGN(auto settingsResult,
                        settings::Draw(*desc.dguiFrame,
                                       {{rootOrigin.x, rootOrigin.y},
                                        {rootOrigin.x + width, rootOrigin.y + height}},
                                       impl_->settings.Model(fields, *desc.settings, camera),
                                       impl_->settings.View(), desc.style->modalDim));
        next.settings = std::move(settingsResult);
    }
    if (desc.domain->PlaySessionError()) {
        DUCT_TRY_ASSIGN(next.dismissPlayError,
                        DrawPlaySessionFailure(*desc.dguiFrame, *desc.domain, layoutScale));
    }
    DUCT_TRY(root.End());
    impl_->pending.emplace(std::move(next));
    for (const auto& intent : impl_->pending->menuIntents) {
        if (std::holds_alternative<ImportAssetIntent>(intent)) {
            DUCT_TRY(QueuePaneAction(impl_->paneKeys.assetBrowser,
                                     editor_framework::kImportAssetAction, *desc.domain));
        } else if (std::holds_alternative<RenameEntityIntent>(intent)) {
            DUCT_TRY(QueuePaneAction(impl_->paneKeys.hierarchy, editor_framework::kRenameAction,
                                     *desc.domain));
        }
    }
    return Result<void>::Ok();
}

auto ProductSurface::ActivePage() const noexcept -> WorkspacePage {
    return impl_->state.activePage;
}

void ProductSurface::AbortFrame() noexcept {
    // Discards this-frame pending only; cross-frame waits and ProductUiState stay.
    if (impl_) {
        impl_->pending.reset();
    }
}

auto ProductSurface::HasPendingFrame() const noexcept -> bool {
    return impl_ != nullptr && impl_->pending.has_value();
}

auto ProductSurface::HasModal() const -> bool {
    return impl_->settings.IsOpen() || (impl_->pending && impl_->pending->openPreferences) ||
           impl_->resetConfirmationOpen || impl_->assetBrowserSession.PathForm().has_value();
}

} // namespace duct::editor
