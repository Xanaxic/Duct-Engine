#include "editor_scene_workspace_composer.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/platform/window.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <ranges>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto HasArea(const dgui::DguiRect& rect) noexcept -> bool {
    return rect.Width() > 0.0F && rect.Height() > 0.0F;
}

[[nodiscard]] constexpr auto OwnsPaneContentScrolling(EditorPaneKind kind) noexcept -> bool {
    return kind == EditorPaneKind::SceneViewport || kind == EditorPaneKind::Hierarchy ||
           kind == EditorPaneKind::Inspector || kind == EditorPaneKind::AssetBrowser ||
           kind == EditorPaneKind::Console || kind == EditorPaneKind::OutputLog;
}

[[nodiscard]] auto CollapsedUtilityHeight(const EditorProductResolvedStyle& style,
                                          const EditorProductTypography& typography, float uiScale)
    -> Result<float> {
    DUCT_TRY_ASSIGN(const float padding, style.Metric(ui_theme::UiMetricRole::DockTabPadding));
    const float height = typography.body.sizePx + std::max(2.0F * uiScale, padding * 0.5F) * 2.0F;
    if (!std::isfinite(height) || height <= 0.0F) {
        return InvalidState<float>("Utilities collapse requires resolved dock chrome metrics");
    }
    return Result<float>::Ok(height);
}

[[nodiscard]] auto DrawUnavailable(dgui::DguiCanvas& canvas, const dgui::DguiRect& rect,
                                   std::string_view reason,
                                   const EditorSceneWorkspaceCompositionDesc& desc)
    -> Result<void> {
    return DrawEditorUnavailableSurface(
        canvas,
        {.rect = rect,
         .availability = {.state = EditorSurfaceAvailabilityState::Unavailable, .reason = reason},
         .titleFont = desc.typography->panelTitle,
         .bodyFont = desc.typography->body,
         .background = desc.style.unavailableBackground,
         .titleColor = desc.style.unavailableTitle,
         .reasonColor = desc.style.unavailableReason,
         .uiScale = desc.uiScale});
}

[[nodiscard]] auto DrawPaneContent(dgui::DguiCanvas& canvas, const EditorPaneInstanceState& pane,
                                   const dgui::DguiDockPaneResult& paneFrame,
                                   dgui::DguiDockHostId host,
                                   const EditorSceneWorkspaceCompositionDesc& desc,
                                   EditorSceneWorkspaceCompositionResult& result) -> Result<void> {
    DUCT_TRY_ASSIGN(auto availability,
                    desc.services->SurfaceAvailability(EditorWorkspaceKind::Scene, pane.kind));
    if (pane.kind == EditorPaneKind::Console && desc.console != nullptr) {
        availability = {.state = EditorSurfaceAvailabilityState::Ready};
    }
    if (pane.kind == EditorPaneKind::AssetBrowser && desc.assetBrowserVisualReview != nullptr) {
        availability = {.state = EditorSurfaceAvailabilityState::Ready};
    }
    if (availability.state == EditorSurfaceAvailabilityState::Unavailable) {
        return DrawUnavailable(canvas, paneFrame.contentRect, availability.reason, desc);
    }

    switch (pane.kind) {
    case EditorPaneKind::SceneViewport: {
        const auto view = desc.scene->View();
        DUCT_TRY_ASSIGN(
            auto surface,
            DrawEditorSceneViewportPane(
                canvas, {.contentRect = paneFrame.contentRect,
                         .mode = EditorSceneViewportPaneMode::Product,
                         .host = EditorSceneViewportPaneHostContext{.dockHost = host,
                                                                    .dockPane = pane.dockPane,
                                                                    .platformViewport =
                                                                        paneFrame.platformViewport,
                                                                    .dpiScale = paneFrame.dpiScale,
                                                                    .visible = paneFrame.visible,
                                                                    .focused = paneFrame.focused,
                                                                    .hovered = paneFrame.hovered},
                         .metrics = {.quadCellGap = 2.0F},
                         .model = view.viewport,
                         .fonts = {.body = desc.typography->body},
                         .style = desc.style.viewport,
                         .texture = view.texture,
                         .uiScale = desc.uiScale,
                         .interactionEnabled = desc.interactionEnabled}));
        result.viewportIntents = std::move(surface.intents);
        if (desc.engine->window != nullptr && surface.geometry.visible &&
            surface.geometry.imageRect.Width() > 0.0F &&
            surface.geometry.imageRect.Height() > 0.0F) {
            DUCT_TRY(desc.domain->Viewport().ObserveViewportPane(pane.id, desc.engine->window->Id(),
                                                                 surface.geometry));
        }
        return Result<void>::Ok();
    }
    case EditorPaneKind::Hierarchy: {
        if (desc.sceneVisualReview == nullptr && desc.hierarchy == nullptr) {
            return InvalidState<void>(
                "Hierarchy surface requires a product projection or review fixture");
        }
        const auto model = desc.sceneVisualReview != nullptr ? desc.sceneVisualReview->Model()
                                                             : desc.hierarchy->Model();
        DUCT_TRY_ASSIGN(auto surface, DrawEditorSceneHierarchy(
                                          canvas, desc.frame->Context(),
                                          {.rect = paneFrame.contentRect,
                                           .model = model,
                                           .fonts = {.body = desc.typography->body,
                                                     .annotation = desc.typography->annotation},
                                           .style = desc.style.hierarchy,
                                           .input = desc.input,
                                           .uiScale = desc.uiScale,
                                           .interactionEnabled = desc.interactionEnabled}));
        result.hierarchyIntents = std::move(surface.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::Inspector: {
        const auto model = desc.sceneVisualReview != nullptr
                               ? desc.sceneVisualReview->InspectorModel()
                               : desc.inspector->Model();
        DUCT_TRY_ASSIGN(auto surface,
                        DrawEditorInspector(canvas, desc.frame->Context(),
                                            {.rect = paneFrame.contentRect,
                                             .model = model,
                                             .fonts = {.body = desc.typography->body,
                                                       .panelTitle = desc.typography->panelTitle},
                                             .style = desc.style.inspector,
                                             .input = desc.input,
                                             .uiScale = desc.uiScale,
                                             .interactionEnabled = desc.interactionEnabled}));
        result.inspectorIntents = std::move(surface.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::AssetBrowser: {
        if (desc.assetBrowser == nullptr && desc.assetBrowserVisualReview == nullptr) {
            return InvalidState<void>("Ready Asset Browser has no product projection");
        }
        const auto model = desc.assetBrowserVisualReview != nullptr
                               ? desc.assetBrowserVisualReview->Model()
                               : desc.assetBrowser->Model();
        const auto uiState = desc.assetBrowserVisualReview != nullptr
                                 ? desc.assetBrowserVisualReview->UiState()
                                 : desc.assetBrowserState->surface;
        const auto capabilities = desc.assetBrowserVisualReview != nullptr
                                      ? desc.assetBrowserVisualReview->Capabilities()
                                      : desc.assetBrowser->Capabilities();
        DUCT_TRY_ASSIGN(auto surface, DrawEditorAssetBrowser(
                                          canvas, desc.frame->Context(),
                                          {.rect = paneFrame.contentRect,
                                           .model = model,
                                           .uiState = uiState,
                                           .fonts = {.body = desc.typography->body,
                                                     .annotation = desc.typography->annotation},
                                           .style = desc.style.assetBrowser,
                                           .availability = availability,
                                           .capabilities = capabilities,
                                           .input = desc.input,
                                           .uiScale = desc.uiScale,
                                           .interactionEnabled = desc.interactionEnabled}));
        result.assetBrowserIntents = std::move(surface.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::OutputLog: {
        DUCT_TRY_ASSIGN(auto surface,
                        DrawEditorOutputLog(canvas, desc.frame->Context(),
                                            {.rect = paneFrame.contentRect,
                                             .model = desc.outputLog->Model(),
                                             .fonts = {.body = desc.typography->body,
                                                       .annotation = desc.typography->annotation},
                                             .style = desc.style.workTray,
                                             .availability = availability,
                                             .input = desc.input,
                                             .uiScale = desc.uiScale,
                                             .interactionEnabled = desc.interactionEnabled}));
        result.outputLogIntents = std::move(surface.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::Console: {
        if (desc.console == nullptr) {
            return InvalidState<void>("Ready Console has no visual-review state");
        }
        auto transcript = desc.console->BuildTranscriptModel();
        DUCT_TRY_ASSIGN(auto surface,
                        DrawEditorConsole(canvas, desc.frame->Context(),
                                          {.rect = paneFrame.contentRect,
                                           .model = desc.console->Model(transcript),
                                           .fonts = {.body = desc.typography->body,
                                                     .annotation = desc.typography->annotation},
                                           .style = desc.style.workTray,
                                           .availability = availability,
                                           .input = desc.input,
                                           .uiScale = desc.uiScale,
                                           .interactionEnabled = desc.interactionEnabled}));
        result.consoleIntents = std::move(surface.intents);
        return Result<void>::Ok();
    }
    default:
        return InvalidState<void>("Scene dock region received a pane from another workspace");
    }
}

[[nodiscard]] auto DrawUtilityAccessory(const EditorSceneWorkspaceCompositionDesc& desc,
                                        const EditorWorkspaceShellState& shellState,
                                        dgui::DguiDockHostId host,
                                        EditorSceneWorkspaceCompositionResult& result)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto accessory,
                    desc.docking->Runtime().SubmitTabWellAccessory(
                        desc.frame->Context(), {.host = host,
                                                .semanticNode = scene_preset_nodes::Utilities,
                                                .id = {.value = "editor.scene.utilities.toggle"},
                                                .width = 22.0F * desc.uiScale,
                                                .rightInset = 3.0F * desc.uiScale,
                                                .disabled = !desc.interactionEnabled}));
    if (accessory.visible) {
        DUCT_TRY_ASSIGN(auto canvas,
                        dgui::DguiCanvas::Create(*desc.frame, dgui::DguiCanvasLayer::Foreground));
        if (accessory.interaction.hovered) {
            DUCT_TRY(canvas.AddRectFilled(accessory.accessoryRect.min, accessory.accessoryRect.max,
                                          desc.style.accessoryHover, 1.5F * desc.uiScale));
        }
        const float centerX =
            (accessory.accessoryRect.min.x + accessory.accessoryRect.max.x) * 0.5F;
        const float centerY =
            (accessory.accessoryRect.min.y + accessory.accessoryRect.max.y) * 0.5F;
        const float tipY = centerY + (shellState.utilitiesOpen ? 2.5F : -2.5F) * desc.uiScale;
        const float edgeY = centerY + (shellState.utilitiesOpen ? -2.5F : 2.5F) * desc.uiScale;
        const auto color = accessory.interaction.hovered ? desc.style.accessoryText
                                                         : desc.style.accessoryTextMuted;
        DUCT_TRY(canvas.AddLine({centerX - 4.0F * desc.uiScale, edgeY}, {centerX, tipY}, color,
                                1.5F * desc.uiScale));
        DUCT_TRY(canvas.AddLine({centerX, tipY}, {centerX + 4.0F * desc.uiScale, edgeY}, color,
                                1.5F * desc.uiScale));
    }
    if (accessory.interaction.pressed && desc.interactionEnabled) {
        result.shellState.utilitiesOpen = !shellState.utilitiesOpen;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ComposeRegion(EditorDockRegion region, const dgui::DguiRect& rect,
                                 const EditorSceneWorkspaceCompositionDesc& desc,
                                 EditorSceneWorkspaceCompositionResult& result) -> Result<void> {
    if (!HasArea(rect)) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(const auto hostId, desc.docking->Host(region));
    DUCT_TRY_ASSIGN(const auto stableId, desc.docking->HostStableId(region));
    DUCT_TRY_ASSIGN(const auto topology, desc.docking->Topology(region));
    DUCT_TRY_ASSIGN(const auto revision, desc.docking->TopologyRevision(region));
    DUCT_TRY(dgui::SetCursorScreenPosition(desc.frame->Context(), rect.min));
    DUCT_TRY_ASSIGN(auto host,
                    desc.docking->Runtime().BeginHost(
                        desc.frame->Context(), {.id = hostId,
                                                .stableId = stableId,
                                                .size = {.x = rect.Width(), .y = rect.Height()},
                                                .topology = topology.get(),
                                                .tabFont = desc.typography->body,
                                                .topologyRevision = revision,
                                                .initializeNativeTopology = true,
                                                .captureTopology = true}));

    std::optional<dgui::DguiDockPaneId> requestedUtilityTab;
    struct PendingFocusObservation {
        EditorPaneInstanceId pane;
        dgui::DguiDockPaneId dockPane;
        bool focused = false;
    };
    std::optional<PendingFocusObservation> pendingFocusObservation;
    DUCT_TRY_ASSIGN(auto panes, desc.docking->Panes(region));
    for (const auto paneRef : panes) {
        const auto& pane = paneRef.get();
        const bool requestFocus = desc.docking->PendingPaneFocus() == pane.id;
        DUCT_TRY_ASSIGN(auto definitionRef, desc.docking->Catalog().Definition(pane.kind));
        const auto& definition = definitionRef.get();
        const auto topologyPane =
            std::ranges::find(topology.get().panes, pane.dockPane, &dgui::DguiDockPaneTopology::id);
        const std::optional<dgui::DguiDockSemanticNodeId> semanticNode =
            topologyPane == topology.get().panes.end() ? std::nullopt : topologyPane->semanticNode;
        const std::string stableWindowId =
            definition.stableName + "." + std::to_string(pane.dockPane.Value());
        DUCT_TRY_ASSIGN(auto paneScope,
                        desc.docking->Runtime().BeginPane(
                            desc.frame->Context(),
                            {.host = hostId,
                             .id = pane.dockPane,
                             .semanticNode = semanticNode,
                             .title = definition.title,
                             .stableWindowId = stableWindowId,
                             .iconRole = definition.icon,
                             .scrollOwner = OwnsPaneContentScrolling(pane.kind)
                                                ? dgui::DguiDockPaneScrollOwner::PaneContent
                                                : dgui::DguiDockPaneScrollOwner::NativeWindow,
                             .floatingCloseButton = false,
                             .requestFocus = requestFocus,
                             .open = nullptr}));
        const bool collapsedUtility =
            region == EditorDockRegion::Utilities && !result.shellState.utilitiesOpen;
        if (collapsedUtility && paneScope.FrameResult().tabPressed && desc.interactionEnabled) {
            result.shellState.utilitiesOpen = true;
            requestedUtilityTab = pane.dockPane;
        }
        if (paneScope.FrameResult().presentation == dgui::DguiDockPanePresentationState::Ready &&
            !collapsedUtility) {
            DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(*desc.frame));
            DUCT_TRY(DrawPaneContent(canvas, pane, paneScope.FrameResult(), hostId, desc, result));
        }
        DUCT_TRY_ASSIGN(auto paneResult, paneScope.End());
        if (requestFocus) {
            pendingFocusObservation = {
                .pane = pane.id,
                .dockPane = pane.dockPane,
                .focused = paneResult.focused,
            };
        }
        if (paneResult.closeRequested) {
            if (result.closeRequested.has_value()) {
                return InvalidState<void>("One frame requested multiple pane close transactions");
            }
            result.closeRequested = pane.id;
        }
    }

    for (const auto& node : topology.get().nodes) {
        const auto* leaf = std::get_if<dgui::DguiDockLeafNode>(&node.content);
        if (leaf == nullptr || leaf->tabs.size() < 2) {
            continue;
        }
        const std::string accessoryId =
            "editor.scene.tab_group.leading_accessory." + std::to_string(node.id.Value());
        DUCT_TRY_ASSIGN(auto accessory, desc.docking->Runtime().SubmitTabWellLeadingAccessory(
                                            desc.frame->Context(),
                                            {.host = hostId,
                                             .semanticNode = node.id,
                                             .id = {.value = accessoryId},
                                             .icon = ui_theme::EditorIconRole::EditorDockGroupDrag,
                                             .width = 22.0F * desc.uiScale,
                                             .iconSize = 16.0F * desc.uiScale,
                                             .disabled = !desc.interactionEnabled}));
        static_cast<void>(accessory);
    }

    if (region == EditorDockRegion::Utilities) {
        DUCT_TRY(DrawUtilityAccessory(desc, result.shellState, hostId, result));
    }
    DUCT_TRY(host.End());
    DUCT_TRY_ASSIGN(auto observed, desc.docking->Runtime().Topology(hostId));
    if (requestedUtilityTab.has_value()) {
        const auto node = std::ranges::find(observed.nodes, scene_preset_nodes::Utilities,
                                            &dgui::DguiDockSemanticNode::id);
        auto* leaf = node == observed.nodes.end()
                         ? nullptr
                         : std::get_if<dgui::DguiDockLeafNode>(&node->content);
        if (leaf == nullptr ||
            std::ranges::find(leaf->tabs, *requestedUtilityTab) == leaf->tabs.end()) {
            return InvalidState<void>("Collapsed Utilities tab selection lost its tab target");
        }
        leaf->activeTab = *requestedUtilityTab;
    }
    if (pendingFocusObservation.has_value()) {
        const bool activeTab = std::ranges::any_of(observed.nodes, [&](const auto& node) {
            const auto* leaf = std::get_if<dgui::DguiDockLeafNode>(&node.content);
            return leaf != nullptr && leaf->activeTab == pendingFocusObservation->dockPane;
        });
        if (result.focusObservation.has_value()) {
            return InvalidState<void>("One frame observed multiple pending pane focus requests");
        }
        result.focusObservation = EditorPaneFocusObservation{
            .pane = pendingFocusObservation->pane,
            .focused = pendingFocusObservation->focused,
            .activeTab = activeTab,
        };
    }
    result.observedTopologies.push_back({.region = region, .topology = std::move(observed)});
    result.materializedRegions.push_back({.region = region, .topologyRevision = revision});
    DUCT_TRY_ASSIGN(auto events, desc.docking->Runtime().ConsumeTopologyEvents(hostId));
    static_cast<void>(events);
    return Result<void>::Ok();
}

} // namespace

auto ComposeEditorSceneWorkspace(const EditorSceneWorkspaceCompositionDesc& desc)
    -> Result<EditorSceneWorkspaceCompositionResult> {
    if (desc.engine == nullptr || desc.domain == nullptr || desc.frame == nullptr ||
        desc.resolvedStyle == nullptr || desc.typography == nullptr || desc.services == nullptr ||
        desc.docking == nullptr || desc.scene == nullptr ||
        (desc.hierarchy == nullptr && desc.sceneVisualReview == nullptr) ||
        desc.inspector == nullptr || desc.outputLog == nullptr ||
        desc.assetBrowserState == nullptr || !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F) {
        return Result<EditorSceneWorkspaceCompositionResult>::Err(
            ErrorCode::InvalidData, "Scene Workspace composer requires complete product state",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(desc.docking->EnsurePresets());
    DUCT_TRY_ASSIGN(auto panelPanes, desc.docking->Panes(EditorDockRegion::Panels));
    DUCT_TRY_ASSIGN(auto utilityPanes, desc.docking->Panes(EditorDockRegion::Utilities));
    DUCT_TRY_ASSIGN(const float collapsedHeight,
                    CollapsedUtilityHeight(*desc.resolvedStyle, *desc.typography, desc.uiScale));

    EditorSceneWorkspaceCompositionResult result{
        .shellState = desc.docking->ShellState(),
        .shellInteraction = desc.shellInteraction,
        .nextToolRailScrollOffset = desc.toolRailScrollOffset,
    };
    const EditorWorkspaceShellPolicy shellPolicy{};
    const auto resolveLayout = [&](const EditorWorkspaceShellState& state) {
        return ResolveEditorWorkspaceShellLayout({.rect = desc.workspaceRect,
                                                  .policy = shellPolicy,
                                                  .state = state,
                                                  .uiScale = desc.uiScale,
                                                  .hasPanelPanes = !panelPanes.empty(),
                                                  .hasUtilityPanes = !utilityPanes.empty(),
                                                  .collapsedUtilityHeight = collapsedHeight});
    };
    DUCT_TRY_ASSIGN(auto layout, resolveLayout(result.shellState));
    auto splitterPresentation = ResolveEditorWorkspaceShellSplitterPresentation(
        layout, result.shellInteraction, desc.input.pointerPosition, desc.interactionEnabled);

    if (desc.interactionEnabled && desc.input.primaryPointerPressed) {
        if (splitterPresentation == EditorWorkspaceShellSplitterPresentation::PanelsHovered) {
            result.shellInteraction.activeSplitter = EditorWorkspaceShellSplitter::Panels;
        } else if (splitterPresentation ==
                   EditorWorkspaceShellSplitterPresentation::UtilitiesHovered) {
            result.shellInteraction.activeSplitter = EditorWorkspaceShellSplitter::Utilities;
        }
    }
    if (desc.interactionEnabled &&
        (desc.input.primaryPointerDown || desc.input.primaryPointerReleased)) {
        if (result.shellInteraction.activeSplitter == EditorWorkspaceShellSplitter::Panels) {
            DUCT_TRY_ASSIGN(result.shellState.panelWidthLogical,
                            ResolveEditorWorkspaceShellPanelDragWidth(desc.workspaceRect,
                                                                      desc.input.pointerPosition.x,
                                                                      desc.uiScale, shellPolicy));
        } else if (result.shellInteraction.activeSplitter ==
                   EditorWorkspaceShellSplitter::Utilities) {
            result.shellState.utilityHeightLogical = std::max(
                1.0F, (desc.workspaceRect.max.y - desc.input.pointerPosition.y) / desc.uiScale);
        }
        DUCT_TRY_ASSIGN(layout, resolveLayout(result.shellState));
    }
    if (desc.input.primaryPointerReleased) {
        result.shellInteraction.activeSplitter = EditorWorkspaceShellSplitter::None;
    }
    splitterPresentation = ResolveEditorWorkspaceShellSplitterPresentation(
        layout, result.shellInteraction, desc.input.pointerPosition, desc.interactionEnabled);

    DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(*desc.frame));
    const auto drawPanelSplitter = [&](dgui::DguiColor color, float thickness) -> Result<void> {
        const float centerX = (layout.panelSplitter.min.x + layout.panelSplitter.max.x) * 0.5F;
        return canvas.AddLine({.x = centerX, .y = layout.panelSplitter.min.y},
                              {.x = centerX, .y = layout.panelSplitter.max.y}, color, thickness);
    };
    const auto drawUtilitySplitter = [&](dgui::DguiColor color, float thickness) -> Result<void> {
        const float centerY = (layout.utilitySplitter.min.y + layout.utilitySplitter.max.y) * 0.5F;
        return canvas.AddLine({.x = layout.utilitySplitter.min.x, .y = centerY},
                              {.x = layout.utilitySplitter.max.x, .y = centerY}, color, thickness);
    };
    switch (splitterPresentation) {
    case EditorWorkspaceShellSplitterPresentation::None:
        break;
    case EditorWorkspaceShellSplitterPresentation::PanelsHovered:
        DUCT_TRY(dgui::SetPointerCursorShape(desc.frame->Context(),
                                             dgui::DguiPointerCursorShape::ResizeEastWest));
        DUCT_TRY(drawPanelSplitter(desc.style.splitterHover, 1.0F * desc.uiScale));
        break;
    case EditorWorkspaceShellSplitterPresentation::PanelsActive:
        DUCT_TRY(dgui::SetPointerCursorShape(desc.frame->Context(),
                                             dgui::DguiPointerCursorShape::ResizeEastWest));
        DUCT_TRY(drawPanelSplitter(desc.style.splitterActive, 2.0F * desc.uiScale));
        break;
    case EditorWorkspaceShellSplitterPresentation::UtilitiesHovered:
        DUCT_TRY(dgui::SetPointerCursorShape(desc.frame->Context(),
                                             dgui::DguiPointerCursorShape::ResizeNorthSouth));
        DUCT_TRY(drawUtilitySplitter(desc.style.splitterHover, 1.0F * desc.uiScale));
        break;
    case EditorWorkspaceShellSplitterPresentation::UtilitiesActive:
        DUCT_TRY(dgui::SetPointerCursorShape(desc.frame->Context(),
                                             dgui::DguiPointerCursorShape::ResizeNorthSouth));
        DUCT_TRY(drawUtilitySplitter(desc.style.splitterActive, 2.0F * desc.uiScale));
        break;
    }
    if (HasArea(layout.toolRail)) {
        DUCT_TRY_ASSIGN(auto foreground,
                        dgui::DguiCanvas::Create(*desc.frame, dgui::DguiCanvasLayer::Foreground));
        DUCT_TRY_ASSIGN(
            auto toolbox,
            DrawEditorToolbox(canvas, foreground, desc.frame->Context(),
                              {.contentRect = layout.toolRail,
                               .model = desc.controls.toolbox,
                               .fonts = {.panelTitle = desc.typography->panelTitle,
                                         .deckSectionTitle = desc.typography->deckSectionTitle,
                                         .body = desc.typography->body,
                                         .annotation = desc.typography->annotation},
                               .style = desc.style.toolbox,
                               .input = desc.input,
                               .uiScale = desc.uiScale,
                               .toolRailScrollOffset = desc.toolRailScrollOffset,
                               .interactionEnabled = desc.interactionEnabled}));
        result.toolboxIntents = std::move(toolbox.intents);
        result.nextToolRailScrollOffset = toolbox.nextToolRailScrollOffset;
    }

    DUCT_TRY(ComposeRegion(EditorDockRegion::Documents, layout.documents, desc, result));
    DUCT_TRY(ComposeRegion(EditorDockRegion::Panels, layout.panels, desc, result));
    DUCT_TRY(ComposeRegion(EditorDockRegion::Utilities, layout.utilities, desc, result));
    return Result<EditorSceneWorkspaceCompositionResult>::Ok(std::move(result));
}

} // namespace duct::editor
