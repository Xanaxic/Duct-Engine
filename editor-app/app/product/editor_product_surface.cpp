#include "editor-app/app/product/editor_product_surface.h"
#include "editor_project_assets.h"

#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/product/composition/editor_scene_product_units.h"
#include "editor-app/app/product/development/editor_asset_browser_visual_review.h"
#include "editor-app/app/product/development/editor_console_visual_review.h"
#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/diagnostics/editor_output_log_store.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/dispatch/editor_output_log_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "editor-app/app/product/editor_asset_browser_folder_edit.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_workspace_composition.h"
#include "editor-app/app/workspace/editor_workspace_session.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"
#include "engine/platform/window.h"
#include "engine/ui/dgui/dgui_auxiliary_host_window.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_framework/edit_context.h"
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
#include "engine/ui/editor_widgets/duct_tool_window_chrome.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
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

namespace {

constexpr log::Category kLogCategory{"EditorProductSurface"};
constexpr float kPrimaryDividerX = 167.0F;
constexpr float kPrimaryContentX = 177.0F;

enum class ProductWindowAction : std::uint8_t {
    None,
    Minimize,
    MaximizeOrRestore,
    Close,
};

struct ProductPalette {
    dgui::DguiColor chrome = 0;
    dgui::DguiColor canvas = 0;
    dgui::DguiColor browser = 0;
    dgui::DguiColor panel = 0;
    dgui::DguiColor contextToolbar = 0;
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor raised = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor control = 0;
    dgui::DguiColor controlHover = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor thumbnail = 0;
    dgui::DguiColor popup = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor divider = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    dgui::DguiColor textOnAccent = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHigh = 0;
    dgui::DguiColor accentBorder = 0;
    dgui::DguiColor surfaceActive = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor shadow = 0;
    dgui::DguiColor success = 0;
    dgui::DguiColor warning = 0;
    dgui::DguiColor error = 0;
    dgui::DguiColor dangerHover = 0;
};

struct ProductChromeGeometry {
    dgui::DguiVec2 origin{};
    float primaryDividerX = 0.0F;
    float primaryContentX = 0.0F;
    dgui::DguiRect brand{};
    dgui::DguiRect menus{};
    dgui::DguiRect document{};
    dgui::DguiRect project{};
    dgui::DguiRect minimize{};
    dgui::DguiRect maximize{};
    dgui::DguiRect close{};
};

struct ProductChromeInteractions {
    dgui::DguiHitTargetResult project{};
    dgui::DguiHitTargetResult windowMenu{};
    dgui::DguiRect windowMenuRect{};
    dgui::DguiVec2 windowMenuPopupOrigin{};
};

struct ProductUiState {
    EditorWorkspacePage activePage = EditorWorkspacePage::Scene;
    EditorBuildConfiguration buildConfiguration = EditorBuildConfiguration::Debug;
    ui_runtime::UiUserScale uiScale = ui_runtime::UiUserScale::Percent100;
    EditorSceneControlsUiState sceneControls{};
    EditorSceneViewportUiState viewport{};
    EditorHierarchyUiState hierarchy{};
    EditorInspectorUiState inspector{};
    EditorAssetBrowserProductState assetBrowser{};
    EditorOutputLogUiState outputLog{};
    std::optional<EditorConsoleVisualReview> consoleVisualReview{};
    std::optional<EditorSceneVisualReview> sceneVisualReview{};
    std::optional<EditorAssetBrowserVisualReview> assetBrowserVisualReview{};
};

struct PendingWorkspaceGeometry {
    std::optional<EditorWorkspaceGeometry> geometry{};
    std::uint64_t generation = 0;
};

struct FloatingToolWindowRuntime {
    EditorFloatingWindowId window{};
    dgui::DguiPlatformViewportId viewport{};
    std::optional<platform::WindowId> platformWindow{};
    std::optional<EditorWorkspaceLogicalRect> contentRect{};
};

struct PendingProductFrame {
    std::uint64_t sceneDocumentGeneration = 0;
    std::optional<EditorSceneProjection> scene{};
    std::optional<EditorHierarchyProjection> hierarchy{};
    std::optional<EditorInspectorProjection> inspector{};
    std::optional<EditorAssetBrowserProjection> assetBrowser{};
    const EditorOutputLogProjection* outputLog = nullptr;
    std::vector<EditorProductMainMenuIntent> mainMenuIntents{};
    EditorWorkspacePage mainMenuPage = EditorWorkspacePage::Scene;
    std::vector<EditorGlobalToolbarIntent> globalIntents{};
    std::vector<EditorContextToolbarIntent> contextIntents{};
    std::optional<EditorSceneProductUnitsResult> sceneUnits{};
    EditorScenePaneIntentCollector paneIntents{};
    std::vector<EditorWorkspaceIntent> workspaceIntents{};
    std::vector<EditorFloatingWindowPlacement> floatingWindowPlacements{};
    std::vector<dgui::DguiPlatformViewportId> floatingWindowMaximizeRequests{};
    PendingWorkspaceGeometry workspaceGeometry{};
    EditorProductLayout productLayout{};
    ProductWindowAction windowAction = ProductWindowAction::None;
    bool resetConfirmed = false;
    bool resetCancelled = false;
    bool assetPathSubmitted = false;
    bool assetPathCancelled = false;
};

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto LayoutContainsPane(const EditorWorkspaceLayout& layout,
                                      const EditorPaneStableKey& pane) -> bool {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content);
        if (group == nullptr) {
            continue;
        }
        if (std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto FindFloatingToolWindow(std::vector<FloatingToolWindowRuntime>& runtimes,
                                          EditorFloatingWindowId window)
    -> FloatingToolWindowRuntime* {
    const auto found = std::ranges::find(runtimes, window, &FloatingToolWindowRuntime::window);
    return found == runtimes.end() ? nullptr : &*found;
}

[[nodiscard]] auto ResolvePointerHost(const dgui::DguiInputState& input,
                                      std::span<const FloatingToolWindowRuntime> runtimes)
    -> EditorWorkspaceHostId {
    if (!input.pointerViewport.IsValid()) {
        return EditorWorkspaceHostId::Outside();
    }
    const auto floating =
        std::ranges::find(runtimes, input.pointerViewport, &FloatingToolWindowRuntime::viewport);
    return floating == runtimes.end() ? EditorWorkspaceHostId::Primary()
                                      : EditorWorkspaceHostId::Floating(floating->window);
}

void ApplyFloatingRuntimeGeometry(EditorWorkspaceAcceptedState& state,
                                  std::span<const FloatingToolWindowRuntime> runtimes) {
    for (auto& floatingRoot : state.layout.floatingRoots) {
        const auto runtime =
            std::ranges::find(runtimes, floatingRoot.windowId, &FloatingToolWindowRuntime::window);
        if (runtime != runtimes.end() && runtime->contentRect.has_value()) {
            floatingRoot.logicalRect = *runtime->contentRect;
        }
    }
}

[[nodiscard]] auto ResolveFloatingTitle(const EditorWorkspaceLayout& layout,
                                        const FrozenEditorPaneRegistry& registry,
                                        EditorWorkspaceNodeId root) -> Result<std::string> {
    const auto node = std::ranges::find(layout.nodes.Nodes(), root, &EditorWorkspaceNode::id);
    if (node == layout.nodes.Nodes().end()) {
        return InvalidState<std::string>("Floating Tool Window root is missing");
    }
    if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node->content)) {
        DUCT_TRY_ASSIGN(auto descriptor, registry.Find(group->activePane));
        return Result<std::string>::Ok(descriptor.get().title);
    }
    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr) {
        return InvalidState<std::string>("Floating Tool Window cannot contain a Viewport");
    }
    return ResolveFloatingTitle(layout, registry, split->first);
}

[[nodiscard]] auto ResolveFloatingHostMinimumSize(const EditorWorkspaceGeometry& geometry,
                                                  EditorWorkspaceNodeId root, float chromeHeight)
    -> Result<dgui::DguiVec2> {
    const auto found = std::ranges::find(geometry.nodeSizeContracts, root,
                                         &EditorWorkspaceNodeSizeContract::nodeId);
    if (found == geometry.nodeSizeContracts.end()) {
        return InvalidState<dgui::DguiVec2>("Floating Tool Window size contract is missing");
    }
    return Result<dgui::DguiVec2>::Ok({
        .x = found->contract.emergencyMinimum.width,
        .y = found->contract.emergencyMinimum.height + chromeHeight,
    });
}

struct WorkspaceIntentAccumulator {
    std::vector<EditorWorkspaceIntent> intents;
    std::optional<EditorMovePaneTabIntent> paneTabMove;
    std::optional<EditorReleasePaneTabIntent> paneTabRelease;
    std::optional<EditorMovePaneGroupDragIntent> paneGroupMove;
    std::optional<EditorReleasePaneGroupDragIntent> paneGroupRelease;

    template <typename MoveIntent>
    static void KeepTargetedMove(std::optional<MoveIntent>& retained, MoveIntent incoming) {
        const bool retainedHasTarget =
            retained.has_value() && retained->destinationPaneGroup.has_value();
        if (!retainedHasTarget || incoming.destinationPaneGroup.has_value()) {
            retained = std::move(incoming);
        }
    }

    void Absorb(EditorWorkspaceFrameResult result) {
        for (auto& intent : result.intents) {
            if (auto* tabMove = std::get_if<EditorMovePaneTabIntent>(&intent)) {
                KeepTargetedMove(paneTabMove, std::move(*tabMove));
            } else if (auto* tabRelease = std::get_if<EditorReleasePaneTabIntent>(&intent)) {
                paneTabRelease = std::move(*tabRelease);
            } else if (auto* groupMove = std::get_if<EditorMovePaneGroupDragIntent>(&intent)) {
                KeepTargetedMove(paneGroupMove, std::move(*groupMove));
            } else if (auto* groupRelease =
                           std::get_if<EditorReleasePaneGroupDragIntent>(&intent)) {
                paneGroupRelease = std::move(*groupRelease);
            } else {
                intents.push_back(std::move(intent));
            }
        }
    }

    [[nodiscard]] auto Finish() -> std::vector<EditorWorkspaceIntent> {
        if (paneTabMove.has_value()) {
            intents.emplace_back(std::move(*paneTabMove));
        }
        if (paneGroupMove.has_value()) {
            intents.emplace_back(std::move(*paneGroupMove));
        }
        if (paneTabRelease.has_value()) {
            intents.emplace_back(std::move(*paneTabRelease));
        }
        if (paneGroupRelease.has_value()) {
            intents.emplace_back(std::move(*paneGroupRelease));
        }
        return std::move(intents);
    }
};

[[nodiscard]] auto
ReconcileFloatingToolWindows(std::vector<FloatingToolWindowRuntime>& runtimes,
                             std::span<const EditorWorkspaceFloatingRoot> acceptedRoots,
                             EditorChromeController& chrome) -> Result<void> {
    for (auto runtime = runtimes.begin(); runtime != runtimes.end();) {
        const bool stillVisible =
            std::ranges::find(acceptedRoots, runtime->window,
                              &EditorWorkspaceFloatingRoot::windowId) != acceptedRoots.end();
        if (stillVisible) {
            ++runtime;
            continue;
        }
        if (runtime->platformWindow.has_value()) {
            DUCT_TRY(chrome.UnregisterManagedWindow(*runtime->platformWindow));
        }
        runtime = runtimes.erase(runtime);
    }
    for (const auto& acceptedRoot : acceptedRoots) {
        if (FindFloatingToolWindow(runtimes, acceptedRoot.windowId) == nullptr) {
            runtimes.push_back({.window = acceptedRoot.windowId});
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SolvePresentationGeometry(const EditorWorkspaceAcceptedState& state,
                                             const FrozenEditorPaneRegistry& paneRegistry,
                                             const EditorProductLayout& productLayout,
                                             ui_runtime::UiLayoutScale uiScale, float paneTabHeight)
    -> Result<EditorWorkspaceGeometry> {
    const auto solve = [&](EditorWorkspaceSizeTier sizeTier) {
        return SolveWorkspaceGeometry({
            .layout = state.layout,
            .paneRegistry = paneRegistry,
            .anchors = state.anchors,
            .toolStation = state.toolStation,
            .workspaceRect = productLayout.workspace,
            .viewportSizeContract = productLayout.viewportSizeContract,
            .splitterThickness = productLayout.workspaceMetrics.splitterThickness,
            .uiScale = uiScale,
            .sizeTier = sizeTier,
            .paneTabHeight = paneTabHeight,
        });
    };
    auto geometry = solve(EditorWorkspaceSizeTier::UsableMinimum);
    if (geometry.IsErr()) {
        geometry = solve(EditorWorkspaceSizeTier::EmergencyMinimum);
    }
    return geometry;
}

struct FloatingToolWindowChromeFrame {
    EditorChromeController& chrome;
    IEditorManagedWindowPlatform& managedWindows;
    const dgui::DguiContext& context;
    dgui::DguiCanvas& canvas;
    const dgui::DguiAuxiliaryHostWindowResult& host;
    FloatingToolWindowRuntime& runtime;
    PendingProductFrame& pending;
    WorkspaceIntentAccumulator& workspaceIntents;
    EditorFloatingWindowId window;
    std::uint64_t revision = 0;
    std::string_view stableId;
    std::string_view title;
    dgui::DguiVec2 minimumSize{};
};

[[nodiscard]] auto DrawFloatingToolWindowChrome(const FloatingToolWindowChromeFrame& frame)
    -> Result<void> {
    if (!frame.host.platformWindowReady) {
        return Result<void>::Ok();
    }
    constexpr auto chromeHeight = editor_widgets::kDuctToolWindowChromeHeight;
    constexpr auto controlWidth = editor_widgets::kDuctToolWindowControlWidth;
    DUCT_TRY_ASSIGN(auto platformInfo,
                    frame.managedWindows.QueryPlatformViewport(frame.host.platformViewport));
    DUCT_TRY_ASSIGN(
        auto chromeCapabilities,
        frame.managedWindows.ConfigureToolWindow(
            frame.host.platformViewport,
            {.minimumWidth = static_cast<std::uint32_t>(std::ceil(frame.minimumSize.x)),
             .minimumHeight = static_cast<std::uint32_t>(std::ceil(frame.minimumSize.y)),
             .workAreaPolicy = platform::WindowWorkAreaPolicy::KeepAccessible,
             .accessibleTitleBarHeight = static_cast<std::uint32_t>(chromeHeight),
             .accessibleHorizontalSpan = static_cast<std::uint32_t>(controlWidth * 2)}));
    if (frame.runtime.platformWindow.has_value() &&
        *frame.runtime.platformWindow != platformInfo.windowId) {
        DUCT_TRY(frame.chrome.UnregisterManagedWindow(*frame.runtime.platformWindow));
    }
    DUCT_TRY(frame.chrome.RegisterManagedWindow({
        .windowId = platformInfo.windowId,
        .mode = platform::WindowChromeMode::CustomEditorChrome,
        .capabilities = chromeCapabilities,
    }));
    frame.runtime.platformWindow = platformInfo.windowId;

    DUCT_TRY_ASSIGN(auto toolChrome, editor_widgets::DuctToolWindowChrome(
                                         frame.context, frame.canvas,
                                         {.id = {.value = std::string(frame.stableId) + ".chrome"},
                                          .rect = frame.host.chromeRect,
                                          .layout = {.logicalWidth = platformInfo.logicalWidth,
                                                     .titleBarHeight = chromeHeight,
                                                     .buttonWidth = controlWidth},
                                          .title = frame.title,
                                          .active = platformInfo.focused,
                                          .maximized = platformInfo.maximized}));
    DUCT_TRY_ASSIGN(auto hitTest, frame.chrome.BuildHitTestProvider(platformInfo.logicalWidth,
                                                                    platformInfo.logicalHeight,
                                                                    toolChrome.layout));
    DUCT_TRY(frame.managedWindows.SubmitHitTestProvider(frame.host.platformViewport,
                                                        std::move(hitTest)));
    if (toolChrome.action == editor_widgets::DuctToolWindowChromeAction::Close) {
        frame.workspaceIntents.intents.emplace_back(EditorCloseFloatingWindowIntent{
            .window = frame.window,
            .baseRevision = frame.revision,
        });
    } else if (toolChrome.action == editor_widgets::DuctToolWindowChromeAction::MaximizeOrRestore) {
        frame.pending.floatingWindowMaximizeRequests.push_back(frame.host.platformViewport);
    }
    return Result<void>::Ok();
}

struct FloatingToolWindowFrame {
    dgui::DguiFrame& frame;
    EditorChromeController& chrome;
    IEditorManagedWindowPlatform& managedWindows;
    const FrozenEditorPaneRegistry& paneRegistry;
    EditorWorkspaceSession& workspaceSession;
    const EditorProductLayout& productLayout;
    const dgui::DguiInputState& input;
    ui_runtime::UiLayoutScale uiScale;
    float paneTabHeight = 0.0F;
    float frameDeltaSeconds = 0.0F;
    bool interactionEnabled = false;
    std::uint64_t geometryGeneration = 0;
    EditorWorkspaceAcceptedState& presentation;
    EditorWorkspaceGeometry& geometry;
    PendingProductFrame& pending;
    WorkspaceIntentAccumulator& workspaceIntents;
    EditorWorkspaceHostId& pointerHost;
};

[[nodiscard]] auto ComposeFloatingToolWindowContent(FloatingToolWindowFrame& frame,
                                                    EditorFloatingWindowId window,
                                                    EditorWorkspaceNodeId root) -> Result<void> {
    const std::array floatingRoots{root};
    DUCT_TRY_ASSIGN(auto floatingWorkspace, ComposeEditorWorkspaceFrame({
                                                .paneRegistry = frame.paneRegistry,
                                                .acceptedState = frame.presentation,
                                                .geometry = frame.geometry,
                                                .roots = floatingRoots,
                                                .frame = frame.frame,
                                                .feedback = frame.workspaceSession.Feedback(),
                                                .host = EditorWorkspaceHostId::Floating(window),
                                                .pointerHost = frame.pointerHost,
                                                .revision = frame.workspaceSession.Revision(),
                                                .geometryGeneration = frame.geometryGeneration,
                                                .frameDeltaSeconds = frame.frameDeltaSeconds,
                                                .sizeTier = frame.geometry.sizeTier,
                                                .uiScale = frame.uiScale,
                                                .interactionEnabled = frame.interactionEnabled,
                                            }));
    frame.workspaceIntents.Absorb(std::move(floatingWorkspace));
    return Result<void>::Ok();
}

[[nodiscard]] auto ComposeFloatingToolWindow(const EditorWorkspaceFloatingRoot& acceptedRoot,
                                             FloatingToolWindowRuntime& runtime,
                                             FloatingToolWindowFrame& frame) -> Result<void> {
    auto presentationRoot =
        std::ranges::find(frame.presentation.layout.floatingRoots, acceptedRoot.windowId,
                          &EditorWorkspaceFloatingRoot::windowId);
    if (presentationRoot == frame.presentation.layout.floatingRoots.end()) {
        return InvalidState<void>("Floating Tool Window presentation root is missing");
    }
    DUCT_TRY_ASSIGN(auto title, ResolveFloatingTitle(frame.presentation.layout, frame.paneRegistry,
                                                     presentationRoot->root));
    const std::string stableId =
        "duct.editor.tool_window." + std::to_string(acceptedRoot.windowId.Value());
    constexpr float chromeHeight = static_cast<float>(editor_widgets::kDuctToolWindowChromeHeight);
    DUCT_TRY_ASSIGN(
        auto minimumHostSize,
        ResolveFloatingHostMinimumSize(frame.geometry, presentationRoot->root, chromeHeight));
    DUCT_TRY_ASSIGN(auto host,
                    dgui::DguiAuxiliaryHostWindowScope::Begin(
                        frame.frame.Context(),
                        {.stableId = stableId,
                         .title = title,
                         .initialPosition = {.x = presentationRoot->logicalRect.x,
                                             .y = presentationRoot->logicalRect.y - chromeHeight},
                         .initialSize = {.x = presentationRoot->logicalRect.width,
                                         .y = presentationRoot->logicalRect.height + chromeHeight},
                         .minimumSize = minimumHostSize,
                         .chromeInset = chromeHeight}));
    const auto hostFrame = host.FrameResult();
    runtime.viewport = hostFrame.platformViewport;
    runtime.contentRect = EditorWorkspaceLogicalRect{
        .x = hostFrame.contentRect.min.x,
        .y = hostFrame.contentRect.min.y,
        .width = hostFrame.contentRect.Width(),
        .height = hostFrame.contentRect.Height(),
    };
    frame.pending.floatingWindowPlacements.push_back(
        {.window = acceptedRoot.windowId, .logicalRect = *runtime.contentRect});
    presentationRoot->logicalRect = *runtime.contentRect;
    if (frame.input.pointerViewport == hostFrame.platformViewport) {
        frame.pointerHost = EditorWorkspaceHostId::Floating(acceptedRoot.windowId);
    }

    DUCT_TRY_ASSIGN(frame.geometry, SolvePresentationGeometry(
                                        frame.presentation, frame.paneRegistry, frame.productLayout,
                                        frame.uiScale, frame.paneTabHeight));
    DUCT_TRY_ASSIGN(auto hostCanvas, dgui::DguiCanvas::Create(frame.frame));
    DUCT_TRY(DrawFloatingToolWindowChrome({
        .chrome = frame.chrome,
        .managedWindows = frame.managedWindows,
        .context = frame.frame.Context(),
        .canvas = hostCanvas,
        .host = hostFrame,
        .runtime = runtime,
        .pending = frame.pending,
        .workspaceIntents = frame.workspaceIntents,
        .window = acceptedRoot.windowId,
        .revision = frame.workspaceSession.Revision(),
        .stableId = stableId,
        .title = title,
        .minimumSize = minimumHostSize,
    }));
    if (hostFrame.closeRequested) {
        const bool alreadyQueued = std::ranges::any_of(
            frame.workspaceIntents.intents, [&](const EditorWorkspaceIntent& intent) {
                const auto* close = std::get_if<EditorCloseFloatingWindowIntent>(&intent);
                return close != nullptr && close->window == acceptedRoot.windowId;
            });
        if (!alreadyQueued) {
            frame.workspaceIntents.intents.emplace_back(EditorCloseFloatingWindowIntent{
                .window = acceptedRoot.windowId,
                .baseRevision = frame.workspaceSession.Revision(),
            });
        }
    }
    if (hostFrame.visible) {
        DUCT_TRY(
            ComposeFloatingToolWindowContent(frame, acceptedRoot.windowId, presentationRoot->root));
    }
    DUCT_TRY_ASSIGN([[maybe_unused]] auto endedHost, host.End());
    return Result<void>::Ok();
}

[[nodiscard]] auto RequestedContextDeckExpansion(const EditorToolboxIntent& intent) noexcept
    -> std::optional<bool> {
    if (const auto* open = std::get_if<EditorSetToolboxContextDeckOpenIntent>(&intent)) {
        return open->open;
    }
    const auto* deck = std::get_if<EditorSceneContextDeckIntent>(&intent);
    if (deck != nullptr && std::holds_alternative<EditorCollapseSceneContextDeckIntent>(*deck)) {
        return false;
    }
    return std::nullopt;
}

[[nodiscard]] auto Srgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                        std::uint8_t alpha = 255) noexcept -> dgui::DguiColor {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto BuildProductPalette(const EditorProductResolvedStyle& style)
    -> Result<ProductPalette> {
    ProductPalette palette{};
    const auto assign = [&](dgui::DguiColor& target, ui_theme::UiColorRole role) -> Result<void> {
        DUCT_TRY_ASSIGN(target, style.Color(role));
        return Result<void>::Ok();
    };
    DUCT_TRY(assign(palette.chrome, ui_theme::UiColorRole::SurfaceChrome));
    DUCT_TRY(assign(palette.canvas, ui_theme::UiColorRole::SurfaceCanvas));
    DUCT_TRY(assign(palette.browser, ui_theme::UiColorRole::SurfacePreview));
    DUCT_TRY(assign(palette.panel, ui_theme::UiColorRole::SurfacePanel));
    DUCT_TRY(assign(palette.contextToolbar, ui_theme::UiColorRole::SurfaceMetadata));
    DUCT_TRY(assign(palette.toolbar, ui_theme::UiColorRole::SurfaceToolbar));
    DUCT_TRY(assign(palette.raised, ui_theme::UiColorRole::SurfaceRaised));
    DUCT_TRY(assign(palette.raisedHover, ui_theme::UiColorRole::SurfaceRaisedHover));
    DUCT_TRY(assign(palette.control, ui_theme::UiColorRole::SurfaceControl));
    DUCT_TRY(assign(palette.controlHover, ui_theme::UiColorRole::SurfaceControlHover));
    DUCT_TRY(assign(palette.inset, ui_theme::UiColorRole::SurfaceInset));
    DUCT_TRY(assign(palette.thumbnail, ui_theme::UiColorRole::SurfaceThumbnail));
    DUCT_TRY(assign(palette.popup, ui_theme::UiColorRole::SurfacePopup));
    DUCT_TRY(assign(palette.border, ui_theme::UiColorRole::Border));
    DUCT_TRY(assign(palette.borderStrong, ui_theme::UiColorRole::BorderStrong));
    DUCT_TRY(assign(palette.divider, ui_theme::UiColorRole::Divider));
    DUCT_TRY(assign(palette.text, ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY(assign(palette.textSecondary, ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY(assign(palette.textMuted, ui_theme::UiColorRole::TextDisabled));
    DUCT_TRY(assign(palette.textOnAccent, ui_theme::UiColorRole::TextOnAccent));
    DUCT_TRY(assign(palette.accent, ui_theme::UiColorRole::Accent));
    DUCT_TRY(assign(palette.accentHigh, ui_theme::UiColorRole::AccentHovered));
    DUCT_TRY(assign(palette.accentBorder, ui_theme::UiColorRole::AccentActive));
    DUCT_TRY(assign(palette.surfaceActive, ui_theme::UiColorRole::SurfaceActive));
    DUCT_TRY(assign(palette.surfaceSelected, ui_theme::UiColorRole::SurfaceSelected));
    DUCT_TRY(assign(palette.shadow, ui_theme::UiColorRole::NavigationShadow));
    DUCT_TRY(assign(palette.success, ui_theme::UiColorRole::Success));
    DUCT_TRY(assign(palette.warning, ui_theme::UiColorRole::Warning));
    DUCT_TRY(assign(palette.error, ui_theme::UiColorRole::Error));
    DUCT_TRY(assign(palette.dangerHover, ui_theme::UiColorRole::DangerHovered));
    return Result<ProductPalette>::Ok(palette);
}

[[nodiscard]] auto ToDguiRect(const EditorWorkspaceLogicalRect& rect) noexcept -> dgui::DguiRect {
    return {
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

[[nodiscard]] auto BuildContextToolbarStyle(const ProductPalette& palette) noexcept
    -> EditorContextToolbarStyle {
    return {.background = palette.contextToolbar,
            .dividerBase = palette.toolbar,
            .raised = palette.raised,
            .raisedHover = palette.raisedHover,
            .inset = palette.inset,
            .border = palette.border,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .surfaceSelected = palette.surfaceSelected};
}

[[nodiscard]] auto BuildToolboxStyle(const ProductPalette& palette) noexcept -> EditorToolboxStyle {
    return {.toolRail = {.surface = palette.toolbar,
                         .selectedSurface = palette.surfaceSelected,
                         .accent = palette.accent,
                         .primaryText = palette.text,
                         .secondaryText = palette.textSecondary,
                         .mutedText = palette.textMuted,
                         .tooltipSurface = dgui::WithAlpha(palette.popup, 248),
                         .tooltipBorder = dgui::WithAlpha(palette.borderStrong, 210),
                         .tooltipShortcut = palette.accentHigh},
            .contextDeck = {.panel = palette.panel,
                            .header = palette.toolbar,
                            .headerShadow = palette.shadow,
                            .raised = palette.raised,
                            .raisedHover = palette.raisedHover,
                            .surfaceSelected = palette.surfaceSelected,
                            .control = palette.control,
                            .controlHover = palette.controlHover,
                            .inset = palette.inset,
                            .border = palette.border,
                            .borderStrong = palette.borderStrong,
                            .accent = palette.accent,
                            .accentHigh = palette.accentHigh,
                            .accentBorder = palette.accentBorder,
                            .axisText = {palette.accent, Srgb(104, 160, 108), Srgb(98, 130, 186)},
                            .text = palette.text,
                            .textSecondary = palette.textSecondary,
                            .textMuted = palette.textMuted,
                            .textOnAccent = palette.textOnAccent}};
}

[[nodiscard]] auto BuildViewportStyle(const ProductPalette& palette) noexcept
    -> EditorSceneViewportStyle {
    return {.canvas = palette.canvas,
            .borderStrong = palette.borderStrong,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .shadow = palette.shadow,
            .success = palette.success,
            .warning = palette.warning,
            .error = palette.error};
}

[[nodiscard]] auto BuildHierarchyStyle(const ProductPalette& palette) noexcept
    -> EditorSceneHierarchyStyle {
    return {.panel = palette.browser,
            .header = palette.toolbar,
            .headerShadow = palette.shadow,
            .border = palette.border,
            .raisedHover = palette.raisedHover,
            .tabSelected = palette.surfaceActive,
            .surfaceSelected = palette.surfaceSelected,
            .accent = palette.accent,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted};
}

[[nodiscard]] auto BuildInspectorStyle(const ProductPalette& palette) noexcept
    -> EditorInspectorStyle {
    return {
        .panel = palette.panel,
        .toolbar = palette.toolbar,
        .border = palette.border,
        .borderStrong = palette.borderStrong,
        .surfaceActive = palette.surfaceActive,
        .raised = palette.raised,
        .headerShadow = palette.shadow,
        .sectionShadow = Srgb(0, 0, 0),
        .accent = palette.accent,
        .accentHigh = palette.accentHigh,
        .text = palette.text,
        .textSecondary = palette.textSecondary,
        .textMuted = palette.textMuted,
        .axisColors = {palette.accent, Srgb(104, 160, 108), Srgb(98, 130, 186)},
        .meshGradient = {Srgb(101, 112, 113), Srgb(48, 55, 56), Srgb(25, 29, 30), Srgb(62, 70, 71)},
        .materialBase = Srgb(53, 51, 47),
        .materialMid = Srgb(91, 87, 78),
        .materialHighlight = Srgb(145, 140, 125),
        .materialOutline = Srgb(118, 115, 105)};
}

[[nodiscard]] auto BuildAssetBrowserStyle(const ProductPalette& palette) noexcept
    -> EditorAssetBrowserStyle {
    return {.canvas = palette.canvas,
            .browser = palette.browser,
            .toolbar = palette.toolbar,
            .raised = palette.raised,
            .raisedHover = palette.raisedHover,
            .control = palette.control,
            .thumbnail = palette.thumbnail,
            .popup = palette.popup,
            .border = palette.border,
            .borderStrong = palette.borderStrong,
            .divider = palette.divider,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .surfaceSelected = palette.surfaceSelected,
            .folder = Srgb(201, 164, 73),
            .meshStrip = Srgb(91, 132, 172, 200),
            .prefabStrip = Srgb(79, 163, 160, 200),
            .materialBase = Srgb(25, 25, 23),
            .materialMid = Srgb(58, 58, 54),
            .materialHighlight = Srgb(112, 112, 105),
            .textureNeutral = Srgb(66, 61, 53)};
}

[[nodiscard]] auto BuildWorkTrayStyle(const ProductPalette& palette) noexcept
    -> EditorWorkTrayStyle {
    return {.canvas = palette.canvas,
            .browser = palette.browser,
            .panel = palette.panel,
            .toolbar = palette.toolbar,
            .raised = palette.raised,
            .raisedHover = palette.raisedHover,
            .inset = palette.inset,
            .border = palette.border,
            .borderStrong = palette.borderStrong,
            .divider = palette.divider,
            .shadow = palette.shadow,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .surfaceSelected = palette.surfaceSelected,
            .warning = palette.warning,
            .error = palette.error,
            .success = palette.success};
}

[[nodiscard]] auto BuildSceneProductUnitsStyle(const ProductPalette& palette)
    -> EditorSceneProductUnitsStyle {
    return {.toolbox = BuildToolboxStyle(palette),
            .viewport = BuildViewportStyle(palette),
            .hierarchy = BuildHierarchyStyle(palette),
            .inspector = BuildInspectorStyle(palette),
            .assetBrowser = BuildAssetBrowserStyle(palette),
            .workTray = BuildWorkTrayStyle(palette)};
}

[[nodiscard]] auto BuildStatusBarStyle(const ProductPalette& palette) noexcept
    -> EditorStatusBarStyle {
    return {.chrome = palette.chrome,
            .borderStrong = palette.borderStrong,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .textSubdued = Srgb(130, 138, 140),
            .textStandard = Srgb(170, 177, 179),
            .textStrong = Srgb(190, 197, 199),
            .success = palette.success,
            .warning = palette.warning,
            .error = palette.error};
}

[[nodiscard]] auto BuildChromeGeometry(float width, float titleBarHeight, float uiScale,
                                       dgui::DguiVec2 origin) noexcept -> ProductChromeGeometry {
    const float primaryDividerX = origin.x + kPrimaryDividerX * uiScale;
    const float primaryContentX = origin.x + kPrimaryContentX * uiScale;
    const float buttonWidth = 46.0F * uiScale;
    const float right = origin.x + width;
    const float bottom = origin.y + titleBarHeight;
    const float closeX = right - buttonWidth;
    const float maximizeX = closeX - buttonWidth;
    const float minimizeX = maximizeX - buttonWidth;
    const float projectX = minimizeX - 168.0F * uiScale;
    const float documentWidth = 360.0F * uiScale;
    const float documentX = origin.x + (width - documentWidth) * 0.5F;
    return {
        .origin = origin,
        .primaryDividerX = primaryDividerX,
        .primaryContentX = primaryContentX,
        .brand = {.min = origin, .max = {primaryDividerX, bottom}},
        .menus = {.min = {primaryDividerX, origin.y},
                  .max = {primaryDividerX + 324.0F * uiScale, bottom}},
        .document = {.min = {documentX, origin.y}, .max = {documentX + documentWidth, bottom}},
        .project = {.min = {projectX, origin.y + 6.0F * uiScale},
                    .max = {projectX + 160.0F * uiScale, origin.y + 38.0F * uiScale}},
        .minimize = {.min = {minimizeX, origin.y}, .max = {maximizeX, bottom}},
        .maximize = {.min = {maximizeX, origin.y}, .max = {closeX, bottom}},
        .close = {.min = {closeX, origin.y}, .max = {right, bottom}},
    };
}

[[nodiscard]] auto ToChromeRect(const dgui::DguiRect& rect) noexcept -> platform::WindowChromeRect {
    return {.x = static_cast<std::int32_t>(rect.min.x),
            .y = static_cast<std::int32_t>(rect.min.y),
            .width = static_cast<std::int32_t>(rect.Width()),
            .height = static_cast<std::int32_t>(rect.Height())};
}

void AddHitRegion(platform::WindowHitTestProvider& provider, platform::WindowHitTestRegion region,
                  const dgui::DguiRect& rect) {
    if (dgui::IsFiniteNonEmptyRect(rect)) {
        provider.regions.push_back({.region = region, .rect = ToChromeRect(rect)});
    }
}

[[nodiscard]] auto SubmitChromeHitTest(platform::Window& window, EditorChromeController& chrome,
                                       float width, const ProductChromeGeometry& geometry,
                                       float uiScale) -> Result<void> {
    if (chrome.ChromeMode() != platform::WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Ok();
    }
    const float resize = 6.0F * uiScale;
    platform::WindowHitTestProvider provider;
    provider.fallbackTitleBarHeight = static_cast<std::int32_t>(std::round(geometry.close.max.y));
    provider.fallbackResizeBorder = static_cast<std::int32_t>(resize);
    provider.maximizeButtonPaintPolicy = platform::WindowMaximizeButtonPaintPolicy::ClientDrawn;
    provider.regions.reserve(12);
    AddHitRegion(provider, platform::WindowHitTestRegion::ResizeTopLeft,
                 {.min = {0.0F, 0.0F}, .max = {resize, resize}});
    AddHitRegion(provider, platform::WindowHitTestRegion::ResizeTopRight,
                 {.min = {width - resize, 0.0F}, .max = {width, resize}});
    AddHitRegion(provider, platform::WindowHitTestRegion::ResizeTop,
                 {.min = {resize, 0.0F}, .max = {width - resize, resize}});
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.brand);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.menus);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.project);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.minimize);
    AddHitRegion(provider, platform::WindowHitTestRegion::MaximizeButton, geometry.maximize);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.close);
    AddHitRegion(provider, platform::WindowHitTestRegion::Caption,
                 {.min = {0.0F, resize}, .max = {width, geometry.close.max.y}});
    return chrome.SubmitHitTestProvider(window, std::move(provider));
}

[[nodiscard]] auto DrawCenteredText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                                    const dgui::DguiRect& rect, std::string_view text,
                                    dgui::DguiColor color) -> Result<void> {
    DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, font.sizePx, text));
    return canvas.AddText(font, font.sizePx,
                          {.x = rect.min.x + (rect.Width() - size.x) * 0.5F,
                           .y = rect.min.y + (rect.Height() - size.y) * 0.5F},
                          color, text);
}

[[nodiscard]] auto DrawLeftText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                                const dgui::DguiRect& rect, std::string_view text,
                                dgui::DguiColor color, float inset) -> Result<void> {
    DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, font.sizePx, text));
    return canvas.AddText(
        font, font.sizePx,
        {.x = rect.min.x + inset, .y = rect.min.y + (rect.Height() - size.y) * 0.5F}, color, text);
}

[[nodiscard]] auto LayoutChromeMenuLabels(dgui::DguiCanvas& canvas,
                                          const ProductChromeGeometry& geometry,
                                          const EditorProductTypography& typography,
                                          ui_runtime::UiLayoutScale layoutScale)
    -> Result<std::vector<std::pair<std::string_view, dgui::DguiRect>>> {
    constexpr std::array kLabels{"File",  "Edit",  "Create", "Scene", "Build",
                                 "Debug", "Tools", "Window", "Help"};
    const float uiScale = layoutScale.Value();
    const float gap = 8.0F * uiScale;
    const float chipHeight = 24.0F * uiScale;
    const float chipPadX = 6.0F * uiScale;
    const float chipY = geometry.menus.min.y + (geometry.menus.Height() - chipHeight) * 0.5F;
    std::vector<std::pair<std::string_view, dgui::DguiRect>> labels;
    labels.reserve(kLabels.size());
    float x = geometry.primaryContentX;
    for (const auto label : kLabels) {
        DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(typography.panelTitle,
                                                      typography.panelTitle.sizePx, label));
        dgui::DguiRect rect;
        if (label == std::string_view{"Window"}) {
            rect = {
                .min = {.x = x, .y = chipY},
                .max = {.x = x + size.x + chipPadX * 2.0F, .y = chipY + chipHeight},
            };
        } else {
            rect = {
                .min = {.x = x, .y = geometry.menus.min.y},
                .max = {.x = x + size.x, .y = geometry.menus.max.y},
            };
        }
        labels.emplace_back(label, rect);
        x = rect.max.x + gap;
    }
    return Result<std::vector<std::pair<std::string_view, dgui::DguiRect>>>::Ok(std::move(labels));
}

[[nodiscard]] auto
ResolveChromeInteractions(dgui::DguiCanvas& canvas, const ProductChromeGeometry& geometry,
                          const EditorProductTypography& typography,
                          ui_runtime::UiLayoutScale layoutScale, bool interactionEnabled)
    -> Result<ProductChromeInteractions> {
    ProductChromeInteractions result{};
    DUCT_TRY_ASSIGN(result.project, canvas.HitTarget({.id = {.value = "editor.chrome.project"},
                                                      .rect = geometry.project,
                                                      .disabled = !interactionEnabled}));
    DUCT_TRY_ASSIGN(auto labels, LayoutChromeMenuLabels(canvas, geometry, typography, layoutScale));
    for (const auto& [label, rect] : labels) {
        if (label != "Window") {
            continue;
        }
        result.windowMenuRect = rect;
        result.windowMenuPopupOrigin = {.x = rect.min.x, .y = rect.max.y};
        DUCT_TRY_ASSIGN(result.windowMenu,
                        canvas.HitTarget({.id = {.value = "editor.chrome.menu.window"},
                                          .rect = rect,
                                          .disabled = !interactionEnabled}));
        break;
    }
    return Result<ProductChromeInteractions>::Ok(result);
}

[[nodiscard]] auto DrawProductChrome(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                     const ProductChromeGeometry& geometry,
                                     const ProductChromeInteractions& interaction,
                                     const ProductPalette& palette,
                                     const EditorProductTypography& typography,
                                     std::string_view documentLabel, std::string_view projectLabel,
                                     bool maximized, ui_runtime::UiLayoutScale layoutScale,
                                     bool interactionEnabled) -> Result<ProductWindowAction> {
    const float uiScale = layoutScale.Value();
    DUCT_TRY(canvas.AddRectFilled(geometry.origin, geometry.close.max, palette.chrome));
    if (interaction.project.hovered) {
        DUCT_TRY(canvas.AddRectFilled(geometry.project.min, geometry.project.max,
                                      palette.controlHover, 1.5F * uiScale));
    } else {
        DUCT_TRY(canvas.AddRectFilled(geometry.project.min, geometry.project.max, palette.control,
                                      1.5F * uiScale));
    }
    DUCT_TRY(canvas.AddRect(geometry.project.min, geometry.project.max,
                            dgui::WithAlpha(palette.border, 170), 1.5F * uiScale));

    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::DuctLogo,
        {geometry.origin.x + 7.0F * uiScale, geometry.origin.y + 10.0F * uiScale},
        {geometry.origin.x + 31.0F * uiScale, geometry.origin.y + 34.0F * uiScale}, 0xFFFFFFFFU));
    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::DuctEditorWordmark,
        {geometry.origin.x + 38.0F * uiScale, geometry.origin.y + 13.0F * uiScale},
        {geometry.origin.x + 158.0F * uiScale, geometry.origin.y + 31.0F * uiScale}, 0xFFFFFFFFU));
    DUCT_TRY(editor_widgets::DrawDuctCompactDivider(
        canvas, {.orientation = editor_widgets::DuctCompactDividerOrientation::Vertical,
                 .position = geometry.primaryDividerX,
                 .start = geometry.origin.y,
                 .end = geometry.close.max.y,
                 .baseColor = palette.chrome}));
    DUCT_TRY_ASSIGN(const bool windowMenuOpen,
                    dgui::IsPopupOpen(context, kEditorProductWindowMenuPopupId));
    DUCT_TRY_ASSIGN(auto menuLabels,
                    LayoutChromeMenuLabels(canvas, geometry, typography, layoutScale));
    const float chipRadius = 3.0F * uiScale;
    for (const auto& [label, rect] : menuLabels) {
        if (label == "Window") {
            const bool open =
                windowMenuOpen || interaction.windowMenu.pressed || interaction.windowMenu.active;
            if (open) {
                DUCT_TRY(
                    canvas.AddRectFilled(rect.min, rect.max, palette.surfaceActive, chipRadius));
            } else if (interaction.windowMenu.hovered) {
                DUCT_TRY(
                    canvas.AddRectFilled(rect.min, rect.max, palette.controlHover, chipRadius));
            }
            DUCT_TRY(DrawCenteredText(canvas, typography.panelTitle, rect, label,
                                      palette.textSecondary));
        } else {
            DUCT_TRY(DrawLeftText(canvas, typography.panelTitle, rect, label, palette.textSecondary,
                                  0.0F));
        }
    }
    DUCT_TRY(DrawCenteredText(canvas, typography.chromeTitle, geometry.document, documentLabel,
                              palette.textSecondary));
    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::EditorProject,
        {geometry.project.min.x + 9.0F * uiScale, geometry.project.min.y + 8.0F * uiScale},
        {geometry.project.min.x + 25.0F * uiScale, geometry.project.min.y + 24.0F * uiScale},
        interaction.project.hovered ? palette.accentHigh : palette.accent));
    DUCT_TRY(DrawLeftText(canvas, typography.panelTitle, geometry.project, projectLabel,
                          palette.text, 31.0F * uiScale));
    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::EditorChevronDown,
        {geometry.project.max.x - 20.0F * uiScale, geometry.project.min.y + 10.0F * uiScale},
        {geometry.project.max.x - 8.0F * uiScale, geometry.project.min.y + 22.0F * uiScale},
        interaction.project.hovered ? palette.text : palette.textSecondary));

    const auto drawWindowButton =
        [&](std::string_view id, const dgui::DguiRect& rect,
            editor_widgets::DuctWindowChromeButtonRole role) -> Result<bool> {
        DUCT_TRY_ASSIGN(auto button,
                        editor_widgets::DuctWindowChromeButton(
                            context, canvas,
                            {.id = {.value = id},
                             .rect = rect,
                             .kind = editor_widgets::DuctWindowChromeButtonKind::MainWindow,
                             .role = role,
                             .maximized = maximized,
                             .interactionEnabled = interactionEnabled,
                             .scale = layoutScale}));
        return Result<bool>::Ok(button.pressed);
    };
    DUCT_TRY_ASSIGN(const bool minimize,
                    drawWindowButton("editor.chrome.minimize", geometry.minimize,
                                     editor_widgets::DuctWindowChromeButtonRole::Minimize));
    DUCT_TRY_ASSIGN(
        const bool maximize,
        drawWindowButton("editor.chrome.maximize", geometry.maximize,
                         editor_widgets::DuctWindowChromeButtonRole::MaximizeOrRestore));
    DUCT_TRY_ASSIGN(const bool close,
                    drawWindowButton("editor.chrome.close", geometry.close,
                                     editor_widgets::DuctWindowChromeButtonRole::Close));

    if (minimize) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::Minimize);
    }
    if (maximize) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::MaximizeOrRestore);
    }
    if (close) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::Close);
    }
    return Result<ProductWindowAction>::Ok(ProductWindowAction::None);
}

[[nodiscard]] auto DrawUnavailable(dgui::DguiCanvas& canvas, const dgui::DguiRect& rect,
                                   std::string_view reason,
                                   const EditorProductTypography& typography,
                                   const ProductPalette& palette,
                                   ui_runtime::UiLayoutScale layoutScale) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(rect)) {
        return Result<void>::Ok();
    }
    return DrawEditorUnavailableSurface(
        canvas,
        {.rect = rect,
         .availability = {.state = EditorSurfaceAvailabilityState::Unavailable, .reason = reason},
         .titleFont = typography.panelTitle,
         .bodyFont = typography.body,
         .background = palette.canvas,
         .titleColor = palette.text,
         .reasonColor = palette.textMuted,
         .uiScale = layoutScale});
}

[[nodiscard]] auto UnavailablePageReason(EditorWorkspacePage page) -> Result<std::string_view> {
    switch (page) {
    case EditorWorkspacePage::Materials:
        return Result<std::string_view>::Ok(
            "Material document and graph services are not implemented on the product path.");
    case EditorWorkspacePage::Animation:
        return Result<std::string_view>::Ok(
            "Animation clip and timeline services are not implemented on the product path.");
    case EditorWorkspacePage::Profiler:
        return Result<std::string_view>::Ok(
            "Profiler capture and sample-query services are not implemented on the product path.");
    case EditorWorkspacePage::Scene:
        break;
    }
    return Result<std::string_view>::Err(
        ErrorCode::InvalidData, "Scene is not an unavailable workspace", ErrorSubsystem::Editor);
}

[[nodiscard]] auto DrawStatusBar(dgui::DguiCanvas& canvas, const dgui::DguiRect& rect,
                                 const EditorProductFrameView& frame,
                                 EditorWorkspacePage activePage,
                                 const EditorProductTypography& typography,
                                 const ProductPalette& palette,
                                 ui_runtime::UiLayoutScale layoutScale) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(rect)) {
        return Result<void>::Ok();
    }
    const std::string selected =
        std::to_string(frame.selectedEntities.size()) +
        (frame.selectedEntities.size() == 1 ? " Object Selected" : " Objects Selected");
    const std::string tool = "Tool: " + std::string(frame.activeToolName);
    std::string workspace = "Workspace: Scene";
    if (activePage == EditorWorkspacePage::Materials) {
        workspace = "Workspace: Materials";
    } else if (activePage == EditorWorkspacePage::Animation) {
        workspace = "Workspace: Animation";
    } else if (activePage == EditorWorkspacePage::Profiler) {
        workspace = "Workspace: Profiler";
    }
    const std::array left{EditorStatusBarSegmentModel{.stableId = "status.selection",
                                                      .label = selected,
                                                      .tone = EditorStatusBarTextTone::Secondary},
                          EditorStatusBarSegmentModel{.stableId = "status.tool",
                                                      .label = tool,
                                                      .tone = EditorStatusBarTextTone::Muted}};
    const std::array right{EditorStatusBarSegmentModel{.stableId = "status.document",
                                                       .label = frame.activeDocumentName,
                                                       .tone = EditorStatusBarTextTone::Standard},
                           EditorStatusBarSegmentModel{.stableId = "status.workspace",
                                                       .label = workspace,
                                                       .tone = EditorStatusBarTextTone::Muted}};
    const bool ready = frame.viewportDiagnostic == EditorViewportPreviewDiagnosticState::Ready;
    const std::string_view readiness =
        ready ? std::string_view{"Editor Ready"}
              : (frame.viewportDiagnosticMessage.empty() ? std::string_view{"Viewport unavailable"}
                                                         : frame.viewportDiagnosticMessage);
    return DrawEditorStatusBar(
        canvas, {.layout = {.rect = rect, .topBorderY = std::floor(rect.min.y)},
                 .model = {.leftSegments = left,
                           .rightSegments = right,
                           .readinessLabel = readiness,
                           .readinessTone = ready ? EditorStatusBarReadinessTone::Ready
                                                  : EditorStatusBarReadinessTone::Error},
                 .fonts = {.body = typography.body, .annotation = typography.annotation},
                 .style = BuildStatusBarStyle(palette),
                 .uiScale = layoutScale});
}

struct AssetPathForm {
    EditorAssetBrowserAction action = EditorAssetBrowserAction::Rename;
    std::string assetId{};
    std::string value{};
    std::string parentFolderId{};
    EditorAssetPathDialogStatus dialog{};
    std::uint64_t revision = 0;
    bool folderTrash = false;
};

struct AssetPathFormResult {
    bool submitted = false;
    bool cancelled = false;
};

[[nodiscard]] auto DrawAssetPathForm(dgui::DguiFrame& frame, AssetPathForm& form,
                                     const EditorProductTypography& typography,
                                     const ProductPalette& palette, ui_runtime::UiLayoutScale scale)
    -> Result<AssetPathFormResult> {
    constexpr std::string_view id = "editor.asset_browser.path_form";
    const std::string_view title =
        form.folderTrash                               ? "Delete Folder"
        : form.action == EditorAssetBrowserAction::Rename  ? "Rename Asset"
        : form.action == EditorAssetBrowserAction::Trash   ? "Delete Asset"
        : form.action == EditorAssetBrowserAction::Restore ? "Restore Asset"
                                                           : "Move Asset";
    const bool confirmation = form.action == EditorAssetBrowserAction::Trash ||
                              form.action == EditorAssetBrowserAction::Restore;
    const float modalHeight = form.folderTrash ? 360.0F : 260.0F;
    DUCT_TRY(dgui::OpenPopup(frame.Context(), id));
    DUCT_TRY_ASSIGN(auto popup, dgui::DguiPopupScope::BeginModal(
                                    frame.Context(), {.stableId = id,
                                                      .title = title,
                                                      .initialSize = {480.0F * scale.Value(),
                                                                      modalHeight * scale.Value()},
                                                      .noResize = true,
                                                      .noScrollbar = true,
                                                      .closeOnEscape = true}));
    AssetPathFormResult result;
    if (!popup.IsVisible())
        return Result<AssetPathFormResult>::Ok(result);
    if (form.dialog.phase == EditorAssetPathDialogPhase::Completed) {
        DUCT_TRY(dgui::CloseCurrentPopup(frame.Context()));
        DUCT_TRY(popup.End());
        result.cancelled = true;
        return Result<AssetPathFormResult>::Ok(result);
    }
    DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(frame));
    const auto origin = canvas.WindowPosition();
    const float unit = scale.Value();
    const dgui::DguiRect rect{origin, {origin.x + 480.0F * unit, origin.y + modalHeight * unit}};
    DUCT_TRY_ASSIGN(auto regions, editor_widgets::ResolveDuctStructuredModalRegions(
                                      rect, 52.0F * unit, 60.0F * unit));
    DUCT_TRY_ASSIGN(auto shell,
                    editor_widgets::DuctStructuredModal(frame.Context(), canvas,
                                                        {.id = {.value = id},
                                                         .title = title,
                                                         .modalRect = rect,
                                                         .headerRect = regions.headerRect,
                                                         .bodyRect = regions.bodyRect,
                                                         .footerRect = regions.footerRect}));
    const auto& dialog = form.dialog;
    const bool busy = AssetPathDialogBusy(dialog);
    const std::string_view listing =
        form.folderTrash ? std::string_view{dialog.listing} : std::string_view{form.value};
    const std::string_view status =
        dialog.status.empty() && dialog.phase == EditorAssetPathDialogPhase::Executing
            ? kEditorAssetBrowserApplyingAssetOperation
            : std::string_view{dialog.status};
    if (form.folderTrash) {
        DUCT_TRY(dgui::SetCursorScreenPosition(frame.Context(),
                                               {regions.bodyRect.min.x + 16.0F * unit,
                                                regions.bodyRect.min.y + 8.0F * unit}));
        DUCT_TRY_ASSIGN(auto body, dgui::DguiChildScope::Begin(frame.Context(), {
            .stableId = "editor.asset_browser.trash_listing",
            .size = {regions.bodyRect.max.x - regions.bodyRect.min.x - 32.0F * unit,
                     regions.bodyRect.max.y - regions.bodyRect.min.y - 16.0F * unit},
            .verticalScrollbarSemanticTarget = "editor.asset_browser.trash_listing.scrollbar",
        }));
        if (!status.empty())
            DUCT_TRY(dgui::TextWrapped(frame.Context(), status, ui_theme::UiFontRole::Body));
        if (!dialog.error.empty())
            DUCT_TRY(dgui::TextWrapped(frame.Context(), dialog.error, ui_theme::UiFontRole::Body));
        if (!listing.empty())
            DUCT_TRY(dgui::TextWrapped(frame.Context(), listing, ui_theme::UiFontRole::Body));
        DUCT_TRY(body.End());
    } else {
        DUCT_TRY(canvas.AddText(
            typography.body, {origin.x + 20.0F * unit, origin.y + 68.0F * unit}, palette.text,
            form.action == EditorAssetBrowserAction::Move ? "Destination path relative to Content"
            : confirmation                                ? std::string_view{form.value}
                                                          : std::string_view{"Name"}));
        DUCT_TRY(dgui::SetCursorScreenPosition(frame.Context(),
                                               {origin.x + 20.0F * unit, origin.y + 96.0F * unit}));
        if (!busy && !confirmation) {
            DUCT_TRY_ASSIGN(auto input,
                            dgui::TextInput(frame.Context(),
                                            dgui::DguiDynamicTextInputDesc{
                                                .id = {.value = "editor.asset_browser.folder_name"},
                                                .value = &form.value,
                                                .font = ui_theme::UiFontRole::Body,
                                                .width = 440.0F * unit}));
            (void)input;
        }
        if (confirmation)
            DUCT_TRY(canvas.AddText(typography.body,
                                    {origin.x + 20.0F * unit, origin.y + 102.0F * unit},
                                    palette.textSecondary,
                                    form.action == EditorAssetBrowserAction::Trash
                                        ? "Check references and move this source to Trash?"
                                        : "Restore this source to its original location?"));
        DUCT_TRY_ASSIGN(auto clip, canvas.BeginClipScope(
                                       {.min = regions.bodyRect.min, .max = regions.bodyRect.max}));
        if (!status.empty())
            DUCT_TRY(canvas.AddText(typography.annotation,
                                    {origin.x + 20.0F * unit, origin.y + 142.0F * unit},
                                    palette.textSecondary, status));
        if (!dialog.error.empty())
            DUCT_TRY(canvas.AddText(typography.annotation,
                                    {origin.x + 20.0F * unit,
                                     origin.y + (status.empty() ? 142.0F : 166.0F) * unit},
                                    palette.textSecondary, dialog.error));
        DUCT_TRY(clip.End());
    }
    const float buttonTop = modalHeight - 46.0F;
    const float buttonBottom = modalHeight - 14.0F;
    auto button =
        [&](std::string_view buttonId, std::string_view label, float x,
            editor_widgets::DuctActionRole role) -> Result<editor_widgets::DuctButtonResult> {
        return editor_widgets::DuctButton(
            frame.Context(), canvas,
            {.id = {.value = buttonId},
             .rect = {{origin.x + x * unit, origin.y + buttonTop * unit},
                      {origin.x + (x + 88.0F) * unit, origin.y + buttonBottom * unit}},
             .kind = editor_widgets::DuctButtonKind::Dialog,
             .semantics = {.role = role,
                           .effect = form.action == EditorAssetBrowserAction::Trash &&
                                             role == editor_widgets::DuctActionRole::Primary &&
                                             !dialog.refreshOnly
                                         ? editor_widgets::DuctActionEffect::DestructiveCommit
                                         : editor_widgets::DuctActionEffect::Normal},
             .label = label,
             .fontRole = ui_theme::UiFontRole::Body,
             .disabled = (role == editor_widgets::DuctActionRole::Primary &&
                          (busy || !dialog.canCommit)) ||
                         (role == editor_widgets::DuctActionRole::Secondary &&
                          dialog.phase == EditorAssetPathDialogPhase::Executing),
             .scale = scale});
    };
    DUCT_TRY_ASSIGN(auto cancel, button("editor.asset_browser.folder_cancel", "Cancel", 276.0F,
                                        editor_widgets::DuctActionRole::Secondary));
    DUCT_TRY_ASSIGN(auto create,
                    button("editor.asset_browser.path_apply",
                           AssetPathDialogPrimaryLabel(form.action, dialog), 372.0F,
                           editor_widgets::DuctActionRole::Primary));
    result.submitted = create.clicked;
    result.cancelled = dialog.phase != EditorAssetPathDialogPhase::Executing &&
                       (cancel.clicked || shell.closeClicked || popup.Interaction().escapePressed);
    if (result.cancelled)
        DUCT_TRY(dgui::CloseCurrentPopup(frame.Context()));
    DUCT_TRY(popup.End());
    return Result<AssetPathFormResult>::Ok(result);
}

struct ResetConfirmationResult {
    bool confirmed = false;
    bool cancelled = false;
};

[[nodiscard]] auto
DrawResetConfirmation(dgui::DguiFrame& frame, const EditorProductTypography& typography,
                      const ProductPalette& palette, ui_runtime::UiLayoutScale layoutScale,
                      bool interactionEnabled) -> Result<ResetConfirmationResult> {
    constexpr std::string_view kPopupId = "editor.workspace.reset_confirmation";
    const float uiScale = layoutScale.Value();
    DUCT_TRY_ASSIGN(const auto initialLayout,
                    ResolveEditorResetConfirmationLayout(0.0F, 0.0F, layoutScale));
    DUCT_TRY(dgui::OpenPopup(frame.Context(), kPopupId));
    DUCT_TRY_ASSIGN(auto popup,
                    dgui::DguiPopupScope::BeginModal(
                        frame.Context(), {.stableId = kPopupId,
                                          .title = "Reset Workspace",
                                          .initialSize = {.x = initialLayout.modal.width,
                                                          .y = initialLayout.modal.height},
                                          .noResize = true,
                                          .noMove = false,
                                          .noScrollbar = true,
                                          .noScrollWithMouse = true,
                                          .autoResize = false,
                                          .closeOnEscape = true,
                                          .activateDefaultActionOnEnter = false}));
    ResetConfirmationResult result;
    if (!popup.IsVisible()) {
        return Result<ResetConfirmationResult>::Ok(result);
    }

    DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(frame));
    const auto min = canvas.WindowPosition();
    DUCT_TRY_ASSIGN(const auto layout,
                    ResolveEditorResetConfirmationLayout(min.x, min.y, layoutScale));
    const dgui::DguiRect modalRect = ToDguiRect(layout.modal);
    const dgui::DguiRect headerRect = ToDguiRect(layout.header);
    const dgui::DguiRect bodyRect = ToDguiRect(layout.body);
    const dgui::DguiRect footerRect = ToDguiRect(layout.footer);
    DUCT_TRY_ASSIGN(auto shell, editor_widgets::DuctStructuredModal(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.workspace.reset_confirmation.shell"},
                                     .title = "Reset Workspace",
                                     .titleFontRole = ui_theme::UiFontRole::PanelTitleStrong,
                                     .modalRect = modalRect,
                                     .headerRect = headerRect,
                                     .bodyRect = bodyRect,
                                     .footerRect = footerRect}));
    DUCT_TRY(canvas.AddText(
        typography.body,
        {.x = bodyRect.min.x + 20.0F * uiScale, .y = bodyRect.min.y + 24.0F * uiScale},
        palette.text, "Reset the current workspace layout?"));

    const float buttonWidth = 88.0F * uiScale;
    const float buttonHeight = 32.0F * uiScale;
    const float buttonGap = 8.0F * uiScale;
    const float buttonY = footerRect.min.y + (footerRect.Height() - buttonHeight) * 0.5F;
    const dgui::DguiRect resetRect{
        .min = {.x = footerRect.max.x - 20.0F * uiScale - buttonWidth, .y = buttonY},
        .max = {.x = footerRect.max.x - 20.0F * uiScale, .y = buttonY + buttonHeight}};
    const dgui::DguiRect cancelRect{
        .min = {.x = resetRect.min.x - buttonGap - buttonWidth, .y = buttonY},
        .max = {.x = resetRect.min.x - buttonGap, .y = buttonY + buttonHeight}};
    DUCT_TRY_ASSIGN(auto cancel,
                    editor_widgets::DuctButton(
                        frame.Context(), canvas,
                        {.id = {.value = "editor.workspace.reset_confirmation.cancel"},
                         .rect = cancelRect,
                         .kind = editor_widgets::DuctButtonKind::Dialog,
                         .semantics = {.role = editor_widgets::DuctActionRole::Secondary},
                         .label = "Cancel",
                         .fontRole = ui_theme::UiFontRole::Body,
                         .disabled = !interactionEnabled,
                         .scale = layoutScale}));
    DUCT_TRY_ASSIGN(auto reset, editor_widgets::DuctButton(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.workspace.reset_confirmation.reset"},
                                     .rect = resetRect,
                                     .kind = editor_widgets::DuctButtonKind::Dialog,
                                     .semantics = {.role = editor_widgets::DuctActionRole::Primary},
                                     .label = "Reset",
                                     .fontRole = ui_theme::UiFontRole::Body,
                                     .disabled = !interactionEnabled,
                                     .scale = layoutScale}));
    result.confirmed = reset.clicked;
    result.cancelled = cancel.clicked || shell.closeClicked || popup.Interaction().escapePressed;
    if (result.confirmed || result.cancelled) {
        DUCT_TRY(dgui::CloseCurrentPopup(frame.Context()));
    }
    DUCT_TRY(popup.End());
    return Result<ResetConfirmationResult>::Ok(result);
}

[[nodiscard]] auto ExecuteGlobalCommand(EditorGlobalCommand command, EditorDomainSession& domain,
                                        editor_framework::EditorServices& services)
    -> Result<void> {
    switch (command) {
    case EditorGlobalCommand::NewDocument:
        DUCT_LOG_WARN(kLogCategory,
                      "New document is unavailable until the product document service owns it");
        return Result<void>::Ok();
    case EditorGlobalCommand::OpenDocument:
        return domain.CommandRouter().ExecuteByName("duct.command.file.open_scene", services);
    case EditorGlobalCommand::SaveDocument:
        return domain.CommandRouter().ExecuteByName("duct.command.file.save", services);
    case EditorGlobalCommand::Undo:
        return domain.CommandRouter().ExecuteByName("duct.command.edit.undo", services);
    case EditorGlobalCommand::Redo:
        return domain.CommandRouter().ExecuteByName("duct.command.edit.redo", services);
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Global Editor command is invalid",
                             ErrorSubsystem::Editor);
}

} // namespace

struct EditorProductSurface::Impl {
    ProductUiState state{};
    const FrozenEditorPaneRegistry* paneRegistry = nullptr;
    EditorWorkspaceSession* workspaceSession = nullptr;
    EditorScenePaneFrameContext* paneFrameContext = nullptr;
    SceneWorkspacePaneKeys paneKeys{};
    std::optional<EditorAssetBrowserCatalog> assetCatalog{};
    std::shared_ptr<const EditorProjectAssetSnapshot> assetSnapshot{};
    std::string assetUnavailableReason{};
    std::string assetPlacementFeedback;
    EditorInspectorIntentDispatcher inspectorDispatcher{};
    EditorOutputLogStore outputLogStore{};
    std::vector<FloatingToolWindowRuntime> floatingToolWindows{};
    std::optional<PendingProductFrame> pending{};
    std::uint64_t geometryGeneration = 0;
    bool resetConfirmationOpen = false;
    std::optional<AssetPathForm> assetPathForm;
    std::optional<EditorAssetBrowserFolderEdit> folderEdit;

    Impl(const FrozenEditorPaneRegistry& paneRegistryValue,
         EditorWorkspaceSession& workspaceSessionValue,
         EditorScenePaneFrameContext& paneFrameContextValue, SceneWorkspacePaneKeys paneKeysValue)
        : paneRegistry(&paneRegistryValue), workspaceSession(&workspaceSessionValue),
          paneFrameContext(&paneFrameContextValue), paneKeys(std::move(paneKeysValue)) {}

    [[nodiscard]] auto BuildPendingFrame(const EditorProductSurfaceDrawDesc& desc)
        -> Result<std::pair<PendingProductFrame, EditorSceneControlsProjection>> {
        PendingProductFrame next;
        next.sceneDocumentGeneration = desc.domain->SceneEdit().DocumentGeneration();
        EditorSceneViewportTextureSlot texture;
        if (desc.viewportTextureAvailable && desc.viewportTexture.IsValid()) {
            texture.state = EditorSceneViewportTextureState::Valid;
            texture.texture = desc.viewportTexture;
        } else {
            texture.state = EditorSceneViewportTextureState::Unavailable;
            texture.unavailableReason = "Scene preview texture is not ready.";
        }
        DUCT_TRY_ASSIGN(auto scene, EditorSceneProjection::Project({.frame = desc.frame,
                                                                    .uiState = state.viewport,
                                                                    .capabilities = {},
                                                                    .texture = texture}));
        next.scene.emplace(std::move(scene));
        DUCT_TRY_ASSIGN(auto controls,
                        ProjectEditorSceneControls(desc.frame,
                                                   workspaceSession->AcceptedState().toolStation,
                                                   state.sceneControls));
        if (!state.sceneVisualReview.has_value()) {
            DUCT_TRY_ASSIGN(auto hierarchy, EditorHierarchyProjection::Project(
                                                {.sceneWorld = desc.engine->sceneWorld,
                                                 .frame = desc.frame,
                                                 .uiState = &state.hierarchy,
                                                 .capabilities = {}}));
            next.hierarchy.emplace(std::move(hierarchy));
        }
        std::optional<EditorUiKey> editingProperty;
        if (const auto* key = desc.domain->SceneEdit().ActiveInspectorKey()) {
            editingProperty = *key;
        }
        DUCT_TRY_ASSIGN(auto inspector,
                        EditorInspectorProjection::Project({.sceneWorld = desc.engine->sceneWorld,
                                                            .reflection = desc.domain->Reflection(),
                                                            .frame = desc.frame,
                                                            .uiState = &state.inspector,
                                                            .editingProperty = editingProperty}));
        next.inspector.emplace(std::move(inspector));
        const auto& assets = desc.domain->ProjectAssets();
        assetUnavailableReason = std::string(assets.Diagnostic());
        if (assets.Snapshot() != assetSnapshot && !state.assetBrowserVisualReview.has_value()) {
            assetSnapshot = assets.Snapshot();
            assetCatalog.reset();
            if (assetSnapshot) {
                DUCT_TRY_ASSIGN(auto catalog,
                                EditorAssetBrowserCatalog::FromCatalog(
                                    assetSnapshot->catalog, assetSnapshot->reloadRequired,
                                    assetSnapshot->projectId, assetSnapshot->sessionEpoch));
                assetCatalog.emplace(std::move(catalog));
                ReconcileEditorAssetBrowserState(*assetCatalog, state.assetBrowser);
            }
        }
        if (!assetCatalog && assets.IsOpen() && !state.assetBrowserVisualReview) {
            asset_database::ProjectAssetCatalog awaitingQuery;
            awaitingQuery.folders.emplace_back("");
            DUCT_TRY_ASSIGN(auto catalog, EditorAssetBrowserCatalog::FromCatalog(awaitingQuery));
            assetCatalog.emplace(std::move(catalog));
            ReconcileEditorAssetBrowserState(*assetCatalog, state.assetBrowser);
        }
        if (assetCatalog.has_value() && !state.assetBrowserVisualReview.has_value()) {
            DUCT_TRY_ASSIGN(auto asset, EditorAssetBrowserProjection::Project(*assetCatalog,
                                                                              state.assetBrowser));
            next.assetBrowser.emplace(std::move(asset));
        }
        const bool outputLogOpen =
            LayoutContainsPane(workspaceSession->AcceptedState().layout, paneKeys.output);
        DUCT_TRY(outputLogStore.Sync(state.outputLog, outputLogOpen));
        next.outputLog = &outputLogStore.Projection();
        return Result<std::pair<PendingProductFrame, EditorSceneControlsProjection>>::Ok(
            {std::move(next), std::move(controls)});
    }
};

EditorProductSurface::EditorProductSurface(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

EditorProductSurface::~EditorProductSurface() = default;
EditorProductSurface::EditorProductSurface(EditorProductSurface&&) noexcept = default;
auto EditorProductSurface::operator=(EditorProductSurface&&) noexcept
    -> EditorProductSurface& = default;

auto EditorProductSurface::Create(const EditorProductSurfaceCreateDesc& desc)
    -> Result<EditorProductSurface> {
    if (desc.paneRegistry == nullptr || desc.workspaceSession == nullptr ||
        desc.paneFrameContext == nullptr) {
        return Result<EditorProductSurface>::Err(
            ErrorCode::InvalidData,
            "Editor product surface requires the frozen Pane Registry and Workspace Session",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(const float initialScale,
                    ui_runtime::ResolveUiUserScaleMultiplier(desc.initialUiScale));
    static_cast<void>(initialScale);
    DUCT_TRY(ValidateEditorWorkspaceAcceptedState(desc.workspaceSession->AcceptedState(),
                                                  *desc.paneRegistry));
    auto impl = std::make_unique<Impl>(*desc.paneRegistry, *desc.workspaceSession,
                                       *desc.paneFrameContext, desc.paneKeys);
    impl->state.uiScale = desc.initialUiScale;
    if (desc.consoleVisualReview) {
        DUCT_TRY_ASSIGN(auto review, EditorConsoleVisualReview::Create());
        impl->state.consoleVisualReview.emplace(std::move(review));
    }
    if (desc.sceneVisualReview) {
        DUCT_TRY_ASSIGN(auto review, EditorSceneVisualReview::Create());
        impl->state.sceneVisualReview.emplace(std::move(review));
    }
    if (desc.assetBrowserVisualReview) {
        DUCT_TRY_ASSIGN(auto review, EditorAssetBrowserVisualReview::Create());
        impl->state.assetBrowserVisualReview.emplace(std::move(review));
    }
    return Result<EditorProductSurface>::Ok(EditorProductSurface{std::move(impl)});
}

auto EditorProductSurface::Draw(const EditorProductSurfaceDrawDesc& desc) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Editor product surface is not initialized",
                                 ErrorSubsystem::Editor);
    }
    if (impl_->pending.has_value()) {
        return InvalidState<void>("Editor product surface already has a pending frame");
    }
    if (desc.engine == nullptr || desc.engine->window == nullptr ||
        desc.engine->sceneWorld == nullptr || desc.domain == nullptr || desc.chrome == nullptr ||
        desc.dguiFrame == nullptr || desc.style == nullptr || desc.frame.frameSerial == 0) {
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
    if (impl_->assetPathForm &&
        impl_->assetPathForm->dialog.phase == EditorAssetPathDialogPhase::Preparing) {
        if (PublishFolderTrashPreview(impl_->assetPathForm->dialog,
                                      desc.domain->ProjectAssets().TrashPreview()) &&
            impl_->assetPathForm->folderTrash)
            impl_->assetPathForm->value = impl_->assetPathForm->dialog.listing;
    }
    if (impl_->assetPathForm &&
        impl_->assetPathForm->dialog.phase == EditorAssetPathDialogPhase::Executing &&
        !desc.domain->ProjectAssets().IsScanning()) {
        auto& form = *impl_->assetPathForm;
        const auto& receipt = desc.domain->ProjectAssets().OperationReceipt();
        if (form.dialog.refreshOnly) {
            const auto& snapshot = desc.domain->ProjectAssets().Snapshot();
            if (snapshot && snapshot->sessionEpoch == form.dialog.sessionEpoch &&
                snapshot->revision > form.revision) {
                form.dialog.phase = EditorAssetPathDialogPhase::Completed;
                form.dialog.status.clear();
            } else {
                form.dialog.phase = EditorAssetPathDialogPhase::CatalogRefreshFailed;
                form.dialog.status.clear();
                form.dialog.error = FormatCatalogRefreshFailed(receipt);
                form.dialog.canCommit = true;
            }
        } else {
            ApplyAssetOperationReceipt(form.dialog, receipt,
                                       desc.domain->ProjectAssets().Diagnostic());
        }
    }
    if (impl_->folderEdit && impl_->folderEdit->awaitingCatalog &&
        !desc.domain->ProjectAssets().IsScanning()) {
        const auto& snapshot = desc.domain->ProjectAssets().Snapshot();
        auto& edit = *impl_->folderEdit;
        if (!snapshot || snapshot->sessionEpoch != edit.sessionEpoch) {
            impl_->assetPlacementFeedback = "Asset project session changed";
            impl_->folderEdit.reset();
        } else if (const auto& receipt = desc.domain->ProjectAssets().OperationReceipt();
                   receipt.terminal && receipt.operationId == edit.operationId &&
                   receipt.commitState == EditorAssetCommitState::Committed) {
            if (receipt.catalogState == EditorAssetCatalogState::Failed) {
                impl_->assetPlacementFeedback = FormatCatalogRefreshFailed(receipt);
                impl_->folderEdit.reset();
            } else {
            DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(edit.folderId));
            DUCT_TRY_ASSIGN(auto path, io::PathToGenericUtf8(relative));
            const bool found =
                std::ranges::find(snapshot->catalog.folders, path) != snapshot->catalog.folders.end();
            if (edit.kind == EditorAssetBrowserFolderEditKind::Created && found) {
                edit.awaitingCatalog = false;
                edit.focusRequested = true;
                impl_->state.assetBrowser.selectedFolderId = edit.folderId;
                impl_->state.assetBrowser.selectedAssetId.clear();
            } else if (edit.kind == EditorAssetBrowserFolderEditKind::Created) {
                impl_->assetPlacementFeedback =
                    std::string(desc.domain->ProjectAssets().Diagnostic());
                impl_->folderEdit.reset();
            } else {
                const auto nextId = MakeContentFolderStableId(edit.parentFolderId, edit.draft);
                DUCT_TRY_ASSIGN(auto nextRelative, ContentRelativeFolderPath(nextId));
                DUCT_TRY_ASSIGN(auto nextPath, io::PathToGenericUtf8(nextRelative));
                if (std::ranges::find(snapshot->catalog.folders, nextPath) !=
                    snapshot->catalog.folders.end()) {
                    impl_->state.assetBrowser.selectedFolderId = nextId;
                    impl_->state.assetBrowser.selectedAssetId.clear();
                }
                impl_->folderEdit.reset();
            }
            }
        } else if (edit.kind == EditorAssetBrowserFolderEditKind::Created) {
            impl_->assetPlacementFeedback = std::string(desc.domain->ProjectAssets().Diagnostic());
            impl_->folderEdit.reset();
        } else {
            edit.awaitingCatalog = false;
            edit.focusRequested = true;
            impl_->assetPlacementFeedback = std::string(desc.domain->ProjectAssets().Diagnostic());
        }
    }
    const bool productInteractionEnabled =
        desc.interactionEnabled && !impl_->resetConfirmationOpen && !impl_->assetPathForm;
    DUCT_TRY_ASSIGN(auto clientLayout, ResolveEditorProductLayout(width, height, layoutScale));
    DUCT_TRY_ASSIGN(auto palette, BuildProductPalette(*desc.style));
    DUCT_TRY_ASSIGN(auto frameData, impl_->BuildPendingFrame(desc));
    auto next = std::move(frameData.first);
    auto controls = std::move(frameData.second);
    DUCT_TRY_ASSIGN(auto input, dgui::QueryInputState(desc.dguiFrame->Context()));
    const auto clientChromeGeometry =
        BuildChromeGeometry(width, clientLayout.titleBar.height, uiScale, {});
    DUCT_TRY(SubmitChromeHitTest(*desc.engine->window, *desc.chrome, width, clientChromeGeometry,
                                 uiScale));

    DUCT_TRY_ASSIGN(auto root, dgui::DguiWindowScope::Begin(
                                   *desc.dguiFrame,
                                   {.stableId = "duct.editor.product.surface",
                                    .title = "Duct Editor",
                                    .placement = dgui::DguiWindowPlacement::MainViewportOverlay,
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
        return InvalidState<void>("Primary Editor product surface is not visible");
    }
    DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(*desc.dguiFrame));
    const auto rootOrigin = canvas.WindowPosition();
    DUCT_TRY_ASSIGN(auto layout, PlaceEditorProductLayout(std::move(clientLayout),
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
    const std::string_view projectLabel =
        desc.engine->project != nullptr && !desc.engine->project->name.empty()
            ? std::string_view{desc.engine->project->name}
            : std::string_view{"No Project"};
    DUCT_TRY_ASSIGN(auto chromeInteractions,
                    ResolveChromeInteractions(canvas, chromeGeometry, desc.style->typography,
                                              layoutScale, productInteractionEnabled));
    DUCT_TRY_ASSIGN(next.windowAction,
                    DrawProductChrome(desc.dguiFrame->Context(), canvas, chromeGeometry,
                                      chromeInteractions, palette, desc.style->typography,
                                      documentLabel, projectLabel, maximized, layoutScale,
                                      productInteractionEnabled));
    EditorProductMainMenuModel mainMenuModel;
    if (impl_->state.activePage == EditorWorkspacePage::Scene) {
        DUCT_TRY_ASSIGN(mainMenuModel,
                        ProjectEditorProductMainMenu(*impl_->paneRegistry,
                                                     impl_->workspaceSession->AcceptedState()));
    }
    DUCT_TRY_ASSIGN(auto mainMenu, DrawEditorProductMainMenu(
                                       desc.dguiFrame->Context(), canvas, mainMenuModel,
                                       {.triggerRect = chromeInteractions.windowMenuRect,
                                        .popupOrigin = chromeInteractions.windowMenuPopupOrigin,
                                        .uiScale = layoutScale,
                                        .openRequested = chromeInteractions.windowMenu.pressed,
                                        .interactionEnabled = productInteractionEnabled}));
    next.mainMenuIntents = std::move(mainMenu.intents);
    next.mainMenuPage = impl_->state.activePage;

    const auto globalToolbarRect = ToDguiRect(layout.globalToolbar);
    if (dgui::IsFiniteNonEmptyRect(globalToolbarRect)) {
        DUCT_TRY_ASSIGN(
            auto global,
            DrawEditorGlobalToolbar(
                *desc.dguiFrame, canvas,
                {.rect = globalToolbarRect,
                 .shellAnchors = {.primaryDividerX = chromeGeometry.primaryDividerX,
                                  .primaryContentX = chromeGeometry.primaryContentX},
                 .model = {.activePage = impl_->state.activePage,
                           .buildConfiguration = impl_->state.buildConfiguration,
                           .uiScale = impl_->state.uiScale,
                           .debugSessionActive = false,
                           .saveDocumentAvailable =
                               desc.domain->DocumentController().CanSaveSceneNow(),
                           .undoAvailable = desc.domain->EditContext().commandStack.CanUndo(),
                           .redoAvailable = desc.domain->EditContext().commandStack.CanRedo()},
                 .fonts = {.label = desc.style->typography.panelTitle,
                           .body = desc.style->typography.body},
                 .style = {.background = palette.panel,
                           .raised = palette.raised,
                           .raisedHover = palette.raisedHover,
                           .inset = palette.inset,
                           .border = palette.border,
                           .text = palette.text,
                           .secondary = palette.textSecondary,
                           .accent = palette.accent,
                           .surfaceSelected = palette.surfaceSelected,
                           .success = palette.success,
                           .error = palette.error},
                 .uiScale = layoutScale,
                 .interactionEnabled = productInteractionEnabled}));
        next.globalIntents = std::move(global.intents);
    }
    const auto workspaceBackgroundRect = ToDguiRect(layout.workspaceBackground);
    if (dgui::IsFiniteNonEmptyRect(workspaceBackgroundRect)) {
        DUCT_TRY(canvas.AddRectFilled(workspaceBackgroundRect.min, workspaceBackgroundRect.max,
                                      palette.canvas));
    }

    if (impl_->state.activePage == EditorWorkspacePage::Scene) {
        const auto contextToolbarRect = ToDguiRect(layout.contextToolbar);
        if (dgui::IsFiniteNonEmptyRect(contextToolbarRect)) {
            DUCT_TRY_ASSIGN(auto context,
                            DrawEditorSceneContextToolbar(
                                canvas, desc.dguiFrame->Context(),
                                {.rect = contextToolbarRect,
                                 .model = controls.contextToolbar,
                                 .fonts = {.body = desc.style->typography.body,
                                           .annotation = desc.style->typography.annotation},
                                 .style = BuildContextToolbarStyle(palette),
                                 .uiScale = layoutScale,
                                 .interactionEnabled = productInteractionEnabled}));
            next.contextIntents = std::move(context.intents);
        }
        const auto& accepted = impl_->workspaceSession->AcceptedState();
        if (!accepted.layout.floatingRoots.empty() && desc.managedWindows == nullptr) {
            return InvalidState<void>("Floating Tool Windows require a managed window platform");
        }
        DUCT_TRY(ReconcileFloatingToolWindows(impl_->floatingToolWindows,
                                              accepted.layout.floatingRoots, *desc.chrome));
        EditorWorkspaceAcceptedState presentation = accepted;
        ApplyFloatingRuntimeGeometry(presentation, impl_->floatingToolWindows);
        DUCT_TRY_ASSIGN(auto tabStyle,
                        editor_widgets::ResolveDuctPaneTabStyle(desc.dguiFrame->Context()));
        const float paneTabHeight = tabStyle.tabHeight;
        DUCT_TRY_ASSIGN(auto geometry,
                        SolvePresentationGeometry(presentation, *impl_->paneRegistry, layout,
                                                  layoutScale, paneTabHeight));
        next.workspaceGeometry.geometry.emplace(std::move(geometry));
        auto& workspaceGeometry = *next.workspaceGeometry.geometry;
        if (impl_->geometryGeneration == std::numeric_limits<std::uint64_t>::max()) {
            impl_->geometryGeneration = 1;
        } else {
            ++impl_->geometryGeneration;
        }
        next.workspaceGeometry.generation = impl_->geometryGeneration;
        EditorWorkspaceHostId pointerHost = ResolvePointerHost(input, impl_->floatingToolWindows);
        WorkspaceIntentAccumulator workspaceIntents;

        const auto productUnitsStyle = BuildSceneProductUnitsStyle(palette);
        const auto ready =
            EditorSurfaceAvailability{.state = EditorSurfaceAvailabilityState::Ready};
        const auto unavailable = [](std::string_view reason) {
            return EditorSurfaceAvailability{
                .state = EditorSurfaceAvailabilityState::Unavailable,
                .reason = reason,
            };
        };
        const std::uint64_t paneFrameSerial = desc.dguiFrame->HostToken().Serial();
        EditorScenePaneFrame paneFrame{.frameSerial = paneFrameSerial, .intents = next.paneIntents};
        if (impl_->state.sceneVisualReview.has_value()) {
            paneFrame.hierarchy = EditorSceneHierarchyPaneFrame{
                .availability = ready,
                .surface = {.model = impl_->state.sceneVisualReview->Model(),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.hierarchy,
                            .input = input}};
        } else if (next.hierarchy.has_value()) {
            paneFrame.hierarchy = EditorSceneHierarchyPaneFrame{
                .availability = ready,
                .surface = {.model = next.hierarchy->Model(),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.hierarchy,
                            .input = input}};
        }
        paneFrame.inspector = EditorInspectorPaneFrame{
            .availability = ready,
            .surface = {.model = impl_->state.sceneVisualReview.has_value()
                                     ? impl_->state.sceneVisualReview->InspectorModel()
                                     : next.inspector->Model(),
                        .fonts = {.body = desc.style->typography.body,
                                  .panelTitle = desc.style->typography.panelTitle},
                        .style = productUnitsStyle.inspector,
                        .input = input}};
        if (impl_->state.assetBrowserVisualReview.has_value()) {
            paneFrame.assetBrowser = EditorAssetBrowserPaneFrame{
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
            if (impl_->folderEdit && !impl_->folderEdit->awaitingCatalog) {
                browserModel.editingFolderId = impl_->folderEdit->folderId;
                browserModel.editingFolderName = impl_->folderEdit->draft;
                browserModel.editingFolderFocus = impl_->folderEdit->focusRequested;
            }
            paneFrame.assetBrowser = EditorAssetBrowserPaneFrame{
                .availability = ready,
                .surface = {.model = browserModel,
                            .uiState = impl_->state.assetBrowser.surface,
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.assetBrowser,
                            .availability = ready,
                            .feedback = impl_->assetPlacementFeedback.empty()
                                            ? std::string_view{impl_->assetUnavailableReason}
                                            : std::string_view{impl_->assetPlacementFeedback},
                            .capabilities =
                                OverlayEditorAssetBrowserSessionCapabilities(
                                    next.assetBrowser->Capabilities(),
                                    !desc.domain->ProjectAssets().IsScanning(),
                                    desc.domain->ProjectAssets().CanImport(),
                                    impl_->folderEdit.has_value()),
                            .input = input}};
        } else {
            const std::string_view reason = impl_->assetUnavailableReason.empty()
                                                ? std::string_view{"Asset Browser is unavailable."}
                                                : std::string_view{impl_->assetUnavailableReason};
            paneFrame.assetBrowser =
                EditorAssetBrowserPaneFrame{.availability = unavailable(reason),
                                            .surface = {.availability = unavailable(reason)}};
        }
        std::vector<EditorConsoleTranscriptEntryModel> consoleTranscript;
        if (impl_->state.consoleVisualReview.has_value()) {
            consoleTranscript = impl_->state.consoleVisualReview->BuildTranscriptModel();
            paneFrame.console = EditorConsolePaneFrame{
                .availability = ready,
                .surface = {.model = impl_->state.consoleVisualReview->Model(consoleTranscript),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.workTray,
                            .availability = ready,
                            .input = input}};
        } else {
            const auto availability = unavailable("Console requires a product command service.");
            paneFrame.console = EditorConsolePaneFrame{.availability = availability,
                                                       .surface = {.availability = availability}};
        }
        if (next.outputLog == nullptr) {
            return InvalidState<void>("Output Log projection is missing");
        }
        paneFrame.outputLog = EditorOutputLogPaneFrame{
            .availability = ready,
            .surface = {.model = next.outputLog->Model(),
                        .fonts = {.body = desc.style->typography.body,
                                  .annotation = desc.style->typography.annotation},
                        .style = productUnitsStyle.workTray,
                        .availability = ready,
                        .input = input}};

        DUCT_TRY(impl_->paneFrameContext->BeginFrame(paneFrame));
        std::optional<EditorSceneProductUnitsResult> composedUnits;
        auto composeScene = [&]() -> Result<void> {
            const auto primaryRoots = SceneWorkspaceProductRoots(presentation.anchors);
            DUCT_TRY_ASSIGN(auto primaryWorkspace,
                            ComposeEditorWorkspaceFrame(
                                {.paneRegistry = *impl_->paneRegistry,
                                 .acceptedState = presentation,
                                 .geometry = workspaceGeometry,
                                 .roots = primaryRoots,
                                 .frame = *desc.dguiFrame,
                                 .feedback = impl_->workspaceSession->Feedback(),
                                 .host = EditorWorkspaceHostId::Primary(),
                                 .pointerHost = pointerHost,
                                 .revision = impl_->workspaceSession->Revision(),
                                 .geometryGeneration = next.workspaceGeometry.generation,
                                 .frameDeltaSeconds = desc.frameDeltaSeconds,
                                 .sizeTier = workspaceGeometry.sizeTier,
                                 .uiScale = layoutScale,
                                 .interactionEnabled = productInteractionEnabled,
                                 .productShell = true}));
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
                    .pending = next,
                    .workspaceIntents = workspaceIntents,
                    .pointerHost = pointerHost,
                };
                for (const auto& acceptedRoot : accepted.layout.floatingRoots) {
                    auto* runtime =
                        FindFloatingToolWindow(impl_->floatingToolWindows, acceptedRoot.windowId);
                    if (runtime == nullptr) {
                        return InvalidState<void>(
                            "Floating Tool Window runtime identity is missing");
                    }
                    DUCT_TRY(ComposeFloatingToolWindow(acceptedRoot, *runtime, floatingFrame));
                }
            }

            DUCT_TRY_ASSIGN(auto units, ComposeEditorSceneProductUnits(
                                            {.engine = desc.engine,
                                             .domain = desc.domain,
                                             .frame = desc.dguiFrame,
                                             .typography = &desc.style->typography,
                                             .geometry = &workspaceGeometry,
                                             .scene = &*next.scene,
                                             .controls = std::move(controls),
                                             .style = productUnitsStyle,
                                             .input = input,
                                             .toolRailScrollOffset =
                                                 impl_->state.sceneControls.toolRailScrollOffset,
                                             .frameDeltaSeconds = desc.frameDeltaSeconds,
                                             .uiScale = layoutScale,
                                             .interactionEnabled = productInteractionEnabled}));
            composedUnits.emplace(std::move(units));
            return Result<void>::Ok();
        }();
        if (composeScene.IsErr()) {
            auto aborted = impl_->paneFrameContext->AbortFrame(paneFrameSerial);
            if (aborted.IsErr()) {
                return Result<void>::Err(std::move(aborted).TakeError());
            }
            return Result<void>::Err(std::move(composeScene).TakeError());
        }
        DUCT_TRY(impl_->paneFrameContext->FinishFrame(paneFrameSerial));
        auto unitsResult = std::move(*composedUnits);
        std::vector<EditorToolboxIntent> remainingToolboxIntents;
        remainingToolboxIntents.reserve(unitsResult.toolboxIntents.size());
        for (auto& intent : unitsResult.toolboxIntents) {
            if (const auto expanded = RequestedContextDeckExpansion(intent); expanded.has_value()) {
                workspaceIntents.intents.push_back(EditorSetContextDeckExpandedIntent{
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
    } else {
        DUCT_TRY_ASSIGN(auto reason, UnavailablePageReason(impl_->state.activePage));
        DUCT_TRY(DrawUnavailable(canvas, ToDguiRect(layout.workspace), reason,
                                 desc.style->typography, palette, layoutScale));
    }
    DUCT_TRY(DrawStatusBar(canvas, ToDguiRect(layout.statusBar), desc.frame,
                           impl_->state.activePage, desc.style->typography, palette, layoutScale));
    if (width >= 1.0F && height >= 1.0F) {
        DUCT_TRY(canvas.AddRect({rootOrigin.x + 0.5F, rootOrigin.y + 0.5F},
                                {rootOrigin.x + width - 0.5F, rootOrigin.y + height - 0.5F},
                                dgui::WithAlpha(palette.border, 180),
                                maximized ? 0.0F : 8.0F * uiScale, 0.5F * uiScale));
    }
    if (impl_->assetPathForm) {
        DUCT_TRY_ASSIGN(auto form, DrawAssetPathForm(*desc.dguiFrame, *impl_->assetPathForm,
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
    DUCT_TRY(root.End());
    impl_->pending.emplace(std::move(next));
    return Result<void>::Ok();
}

auto EditorProductSurface::Commit(const EditorProductSurfaceCommitDesc& desc) -> Result<void> {
    if (!impl_ || !impl_->pending.has_value()) {
        return InvalidState<void>("Editor product surface has no frame to commit");
    }
    if (desc.engine == nullptr || desc.engine->window == nullptr ||
        desc.engine->sceneWorld == nullptr || desc.domain == nullptr || desc.chrome == nullptr ||
        desc.services == nullptr || desc.settings == nullptr ||
        desc.domain->Reflection() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product commit requires live product services",
                                 ErrorSubsystem::Editor);
    }
    auto& pending = *impl_->pending;
    if (impl_->folderEdit)
        impl_->folderEdit->focusRequested = false;
    if (impl_->assetPathForm && pending.assetPathCancelled) {
        desc.domain->ProjectAssets().CancelTrashPreview(
            impl_->assetPathForm->dialog.previewRequestId);
        impl_->assetPathForm.reset();
    }
    if (impl_->assetPathForm && pending.assetPathSubmitted) {
        auto& form = *impl_->assetPathForm;
        const auto& snapshot = desc.domain->ProjectAssets().Snapshot();
        auto created = [&]() -> Result<void> {
            if (!snapshot || snapshot->sessionEpoch != form.dialog.sessionEpoch)
                return InvalidState<void>("Asset project session changed");
            if (form.dialog.refreshOnly)
                return desc.domain->ProjectAssets().Refresh();
            if (form.action == EditorAssetBrowserAction::Trash) {
                if (form.folderTrash) {
                    if (!form.dialog.canCommit)
                        return InvalidState<void>("Folder cannot be moved to Trash");
                    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(form.parentFolderId));
                    std::filesystem::path activeSceneSource;
                    if (const auto* document = desc.domain->Documents().GetActiveDocument();
                        document != nullptr && document->SourcePath()) {
                        activeSceneSource = *document->SourcePath();
                    }
                    return desc.domain->ProjectAssets().TrashFolder(
                        relative, *desc.engine->sceneWorld, desc.domain->Reflection()->Types(),
                        activeSceneSource);
                }
                return desc.domain->ProjectAssets().Trash(form.assetId, *desc.engine->sceneWorld,
                                                          desc.domain->Reflection()->Types());
            }
            if (form.action == EditorAssetBrowserAction::Restore)
                return desc.domain->ProjectAssets().Restore(form.assetId);
            DUCT_TRY_ASSIGN(auto name, io::PathFromUtf8(form.value));
            if (name.empty() ||
                (form.action != EditorAssetBrowserAction::Move && name.has_parent_path()) ||
                name == "." || name == "..")
                return InvalidState<void>("Enter one folder name");
            if (!form.parentFolderId.starts_with(kEditorProjectContentRootId))
                return InvalidState<void>("Folder is outside Content");
            DUCT_TRY_ASSIGN(auto parent,
                            io::PathFromUtf8(std::string_view(form.parentFolderId)
                                                 .substr(kEditorProjectContentRootId.size())));
            if (form.action == EditorAssetBrowserAction::NewFolder)
                return InvalidState<void>("Asset dialog does not create folders");
            return desc.domain->ProjectAssets().Move(
                form.assetId,
                form.action == EditorAssetBrowserAction::Rename ? parent / name : name);
        }();
        if (created.IsErr())
            ApplyAssetOperationFailure(form.dialog, created.GetError());
        else {
            form.dialog.phase = EditorAssetPathDialogPhase::Executing;
            form.dialog.status = std::string(kEditorAssetBrowserApplyingAssetOperation);
            form.dialog.error.clear();
            form.revision = snapshot->revision;
            form.dialog.operationId = desc.domain->ProjectAssets().OperationReceipt().operationId;
        }
    }

    const bool workspaceGeometryRequired =
        !pending.workspaceIntents.empty() || pending.resetConfirmed ||
        std::ranges::any_of(pending.mainMenuIntents, [](const auto& intent) {
            return std::holds_alternative<EditorShowWorkspacePaneMenuIntent>(intent) ||
                   std::holds_alternative<EditorHideWorkspacePaneMenuIntent>(intent);
        });
    if (workspaceGeometryRequired && !pending.workspaceGeometry.geometry.has_value()) {
        return InvalidState<void>("Workspace intents require solved frame geometry");
    }
    ProductUiState next = impl_->state;
    for (const auto& intent : pending.globalIntents) {
        if (const auto* page = std::get_if<EditorSelectWorkspacePageIntent>(&intent)) {
            next.activePage = page->page;
        } else if (const auto* command = std::get_if<EditorGlobalCommandIntent>(&intent)) {
            DUCT_TRY(ExecuteGlobalCommand(command->command, *desc.domain, *desc.services));
        } else if (std::holds_alternative<EditorToggleDebugSessionIntent>(intent)) {
            DUCT_LOG_WARN(kLogCategory,
                          "Debug session controls are unavailable on the product path");
        } else if (std::holds_alternative<EditorSelectBuildConfigurationIntent>(intent)) {
            DUCT_LOG_WARN(kLogCategory,
                          "Build configuration controls are unavailable on the product path");
        } else if (const auto* scale = std::get_if<EditorSelectUiScaleIntent>(&intent)) {
            DUCT_TRY_ASSIGN(const float selectedScale,
                            ui_runtime::ResolveUiUserScaleMultiplier(scale->scale));
            static_cast<void>(selectedScale);
            desc.settings->SetUiScale(scale->scale);
            next.uiScale = scale->scale;
        }
    }
    DUCT_TRY(DispatchEditorSceneContextToolbarIntents(pending.contextIntents));

    if (pending.sceneUnits.has_value()) {
        auto& units = *pending.sceneUnits;
        DUCT_TRY(DispatchEditorToolboxIntents(next.sceneControls, units.toolboxIntents,
                                              desc.domain->SceneEdit(), units.contextDeckTool));
        next.sceneControls.toolRailScrollOffset = units.nextToolRailScrollOffset;
        auto viewportIntents = units.viewportIntents;
        std::erase_if(viewportIntents, [&](const auto& intent) {
            const auto* drop = std::get_if<EditorDropAssetIntoSceneIntent>(&intent);
            if (!drop)
                return false;
            auto placed =
                pending.sceneDocumentGeneration == desc.domain->SceneEdit().DocumentGeneration()
                    ? desc.domain->PlaceAssetAtViewport(*drop)
                    : InvalidState<void>("Scene document changed before asset drop");
            impl_->assetPlacementFeedback = placed.IsErr()
                                                ? std::string(placed.GetError().Message())
                                                : "Asset placed in Scene.";
            return true;
        });
        DUCT_TRY(DispatchEditorSceneViewportIntents(next.viewport, viewportIntents, {}));
        if (!pending.paneIntents.hierarchy.empty()) {
            if (next.sceneVisualReview.has_value()) {
                DUCT_TRY(next.sceneVisualReview->Apply(pending.paneIntents.hierarchy));
            } else {
                if (!pending.hierarchy.has_value()) {
                    return InvalidState<void>("Hierarchy intents lost their product projection");
                }
                DUCT_TRY(DispatchEditorHierarchyIntents(next.hierarchy, *pending.hierarchy,
                                                        pending.paneIntents.hierarchy,
                                                        desc.domain->SceneEdit()));
            }
        }
        if (!pending.paneIntents.inspector.empty() ||
            pending.paneIntents.inspectorOwner.paneDrawn) {
            desc.domain->SceneEdit().SetActiveDocument(
                desc.domain->Documents().GetActiveDocument());
            DUCT_TRY(RouteEditorInspectorIntents(
                {.visualReview =
                     next.sceneVisualReview.has_value() ? &*next.sceneVisualReview : nullptr,
                 .dispatcher = &impl_->inspectorDispatcher,
                 .state = &next.inspector,
                 .projection = pending.inspector.has_value() ? &*pending.inspector : nullptr,
                 .sceneEdit = &desc.domain->SceneEdit(),
                 .intents = pending.paneIntents.inspector,
                 .owner = &pending.paneIntents.inspectorOwner,
                 .reflection = desc.domain->Reflection()}));
        }
        if (!pending.paneIntents.assetBrowser.empty()) {
            impl_->assetPlacementFeedback.clear();
            if (next.assetBrowserVisualReview.has_value()) {
                DUCT_TRY(next.assetBrowserVisualReview->Apply(pending.paneIntents.assetBrowser));
            } else {
                if (!pending.assetBrowser.has_value()) {
                    return InvalidState<void>("Asset Browser intents lost their projection");
                }
                auto assetCapabilities = OverlayEditorAssetBrowserSessionCapabilities(
                    pending.assetBrowser->Capabilities(),
                    !desc.domain->ProjectAssets().IsScanning(),
                    desc.domain->ProjectAssets().CanImport(), impl_->folderEdit.has_value());
                EditorAssetBrowserDispatchResult dispatchedBrowser;
                DUCT_TRY(DispatchEditorAssetBrowserIntents(
                    next.assetBrowser, *pending.assetBrowser, pending.paneIntents.assetBrowser,
                    assetCapabilities, &desc.domain->ProjectAssets(), desc.engine->window,
                    &dispatchedBrowser));
                std::optional<EditorAssetBrowserAction> pathAction;
                std::optional<std::string> newFolderParent;
                std::optional<std::string> beginRenameId;
                std::optional<std::string> trashFolderId;
                std::optional<std::string> renameDraft;
                bool commitRename = false;
                bool cancelRename = false;
                for (const auto& command : dispatchedBrowser.composition) {
                    switch (command.kind) {
                    case EditorAssetBrowserCompositionKind::CreateFolder:
                        newFolderParent = command.folderId;
                        break;
                    case EditorAssetBrowserCompositionKind::BeginFolderRename:
                        beginRenameId = command.folderId;
                        break;
                    case EditorAssetBrowserCompositionKind::SetFolderRenameDraft:
                        renameDraft = command.name;
                        break;
                    case EditorAssetBrowserCompositionKind::CommitFolderRename:
                        commitRename = true;
                        break;
                    case EditorAssetBrowserCompositionKind::CancelFolderRename:
                        cancelRename = true;
                        break;
                    case EditorAssetBrowserCompositionKind::TrashFolder:
                        trashFolderId = command.folderId;
                        break;
                    case EditorAssetBrowserCompositionKind::OpenAssetPathForm:
                        pathAction = command.action;
                        break;
                    }
                }
                if (pathAction && desc.domain->ProjectAssets().IsScanning())
                    return InvalidState<void>("Asset operation requires an idle project");
                if (renameDraft && impl_->folderEdit && !impl_->folderEdit->awaitingCatalog)
                    impl_->folderEdit->draft = std::move(*renameDraft);
                if (cancelRename)
                    impl_->folderEdit.reset();
                const auto rejectFolderCommand = [&](std::string message) {
                    impl_->assetPlacementFeedback = std::move(message);
                    return Result<void>::Ok();
                };
                if (newFolderParent) {
                    if (desc.domain->ProjectAssets().IsScanning() || impl_->folderEdit)
                        DUCT_TRY(rejectFolderCommand("Folder creation requires an idle project"));
                    else if (!impl_->assetCatalog)
                        DUCT_TRY(rejectFolderCommand("Folder creation requires a catalog"));
                    else {
                        auto parentId = newFolderParent->empty()
                                            ? next.assetBrowser.currentFolderId
                                            : *newFolderParent;
                        if (!impl_->assetCatalog->Folders().empty() &&
                            !CatalogHasFolder(*impl_->assetCatalog, parentId))
                            DUCT_TRY(rejectFolderCommand("Folder creation target does not exist"));
                        else {
                            if (parentId != next.assetBrowser.currentFolderId) {
                                next.assetBrowser.history.resize(next.assetBrowser.historyIndex + 1);
                                next.assetBrowser.history.push_back(parentId);
                                ++next.assetBrowser.historyIndex;
                                next.assetBrowser.currentFolderId = parentId;
                                next.assetBrowser.selectedAssetId.clear();
                                next.assetBrowser.surface.contentScroll = 0.0F;
                            }
                            next.assetBrowser.collapsedFolderIds.erase(parentId);
                            const auto siblings =
                                SiblingFolderLabels(*impl_->assetCatalog, parentId);
                            const auto label = NextNewFolderLabel(siblings);
                            const auto folderId = MakeContentFolderStableId(parentId, label);
                            DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(folderId));
                            const auto& snapshot = desc.domain->ProjectAssets().Snapshot();
                            if (!snapshot)
                                DUCT_TRY(rejectFolderCommand("Folder creation requires a catalog"));
                            else {
                                auto created = desc.domain->ProjectAssets().CreateFolder(relative);
                                if (created.IsErr())
                                    impl_->assetPlacementFeedback =
                                        FormatError(created.GetError());
                                else {
                                    impl_->folderEdit = EditorAssetBrowserFolderEdit{
                                        .folderId = folderId,
                                        .parentFolderId = std::move(parentId),
                                        .previousName = label,
                                        .draft = label,
                                        .kind = EditorAssetBrowserFolderEditKind::Created,
                                        .awaitingCatalog = true,
                                        .sessionEpoch = snapshot->sessionEpoch,
                                        .operationId = desc.domain->ProjectAssets()
                                                           .OperationReceipt()
                                                           .operationId,
                                    };
                                }
                            }
                        }
                    }
                }
                if (beginRenameId) {
                    if (desc.domain->ProjectAssets().IsScanning() || impl_->folderEdit)
                        DUCT_TRY(rejectFolderCommand("Folder rename requires an idle project"));
                    else if (!impl_->assetCatalog)
                        DUCT_TRY(rejectFolderCommand("Folder rename requires a catalog"));
                    else if (!CatalogHasFolder(*impl_->assetCatalog, *beginRenameId))
                        DUCT_TRY(rejectFolderCommand("Folder rename target does not exist"));
                    else {
                        const auto folder = std::ranges::find(impl_->assetCatalog->Folders(),
                                                              *beginRenameId,
                                                              &EditorProjectContentFolder::stableId);
                        if (folder->parentIndex == kEditorAssetBrowserNoFolder)
                            DUCT_TRY(rejectFolderCommand("Content root cannot be renamed"));
                        else {
                            impl_->folderEdit = EditorAssetBrowserFolderEdit{
                                .folderId = *beginRenameId,
                                .parentFolderId =
                                    impl_->assetCatalog->Folders()[folder->parentIndex].stableId,
                                .previousName = std::string(folder->label),
                                .draft = std::string(folder->label),
                                .kind = EditorAssetBrowserFolderEditKind::Existing,
                                .focusRequested = true,
                            };
                            next.assetBrowser.selectedFolderId = *beginRenameId;
                            next.assetBrowser.selectedAssetId.clear();
                        }
                    }
                }
                if (commitRename) {
                    if (!impl_->folderEdit || impl_->folderEdit->awaitingCatalog)
                        return InvalidState<void>(
                            "Folder rename commit requires an active folder rename");
                    if (desc.domain->ProjectAssets().IsScanning())
                        return InvalidState<void>("Folder rename requires an idle project");
                    auto& edit = *impl_->folderEdit;
                    if (edit.draft == edit.previousName)
                        impl_->folderEdit.reset();
                    else if (auto name = asset_database::ValidateContentName(edit.draft);
                             name.IsErr()) {
                        impl_->assetPlacementFeedback = FormatError(name.GetError());
                        edit.focusRequested = true;
                    } else {
                        const auto& snapshot = desc.domain->ProjectAssets().Snapshot();
                        if (!snapshot) {
                            impl_->assetPlacementFeedback = "Folder rename requires a catalog";
                            edit.focusRequested = true;
                        } else {
                            DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(edit.folderId));
                            auto renamed =
                                desc.domain->ProjectAssets().RenameFolder(relative, edit.draft);
                            if (renamed.IsErr()) {
                                impl_->assetPlacementFeedback =
                                    FormatError(renamed.GetError());
                                edit.focusRequested = true;
                            } else {
                                edit.kind = EditorAssetBrowserFolderEditKind::Existing;
                                edit.awaitingCatalog = true;
                                edit.sessionEpoch = snapshot->sessionEpoch;
                                edit.operationId = desc.domain->ProjectAssets().OperationReceipt().operationId;
                            }
                        }
                    }
                }
                if (trashFolderId) {
                    if (desc.domain->ProjectAssets().IsScanning() || impl_->folderEdit)
                        DUCT_TRY(rejectFolderCommand("Folder deletion requires an idle project"));
                    else if (!impl_->assetCatalog)
                        DUCT_TRY(rejectFolderCommand("Folder deletion requires a catalog"));
                    else if (!CatalogHasFolder(*impl_->assetCatalog, *trashFolderId))
                        DUCT_TRY(rejectFolderCommand("Folder deletion target does not exist"));
                    else {
                        const auto folder = std::ranges::find(impl_->assetCatalog->Folders(),
                                                              *trashFolderId,
                                                              &EditorProjectContentFolder::stableId);
                        if (!folder->contentFolder ||
                            folder->parentIndex == kEditorAssetBrowserNoFolder)
                            DUCT_TRY(rejectFolderCommand("Content root cannot be deleted"));
                        else {
                            std::filesystem::path activeSceneSource;
                            if (const auto* document =
                                    desc.domain->Documents().GetActiveDocument();
                                document != nullptr && document->SourcePath()) {
                                activeSceneSource = *document->SourcePath();
                            }
                            auto prepared = PrepareFolderTrashConfirmation(
                                desc.domain->ProjectAssets(), *trashFolderId,
                                *desc.engine->sceneWorld, desc.domain->Reflection()->Types(),
                                activeSceneSource);
                            if (prepared.IsErr())
                                impl_->assetPlacementFeedback =
                                    FormatError(prepared.GetError());
                            else {
                                const auto& snapshot = desc.domain->ProjectAssets().Snapshot();
                                if (!snapshot)
                                    DUCT_TRY(rejectFolderCommand(
                                        "Folder deletion requires a catalog"));
                                else {
                                    auto confirmation = std::move(prepared).Unwrap();
                                    confirmation.dialog.sessionEpoch = snapshot->sessionEpoch;
                                    impl_->assetPathForm = AssetPathForm{
                                        .action = EditorAssetBrowserAction::Trash,
                                        .value = confirmation.dialog.listing,
                                        .parentFolderId = std::move(confirmation.folderId),
                                        .dialog = std::move(confirmation.dialog),
                                        .revision = snapshot->revision,
                                        .folderTrash = true,
                                    };
                                    DUCT_TRY(desc.domain->SceneEdit().NotifyModalOpening());
                                }
                            }
                        }
                    }
                }
                if (pathAction) {
                    const auto& snapshot = desc.domain->ProjectAssets().Snapshot();
                    if (!snapshot)
                        return InvalidState<void>("Asset operation requires a catalog");
                    impl_->assetPathForm =
                        AssetPathForm{.action = *pathAction,
                                      .assetId = next.assetBrowser.selectedAssetId,
                                      .parentFolderId = next.assetBrowser.currentFolderId,
                                      .dialog = {.sessionEpoch = snapshot->sessionEpoch},
                                      .revision = snapshot->revision};
                    if (*pathAction != EditorAssetBrowserAction::NewFolder) {
                        const auto selected =
                            std::ranges::find_if(snapshot->catalog.assets, [&](const auto& record) {
                                return record.assetId &&
                                       "asset:" + core::FormatGuid(*record.assetId) ==
                                           next.assetBrowser.selectedAssetId;
                            });
                        if (selected == snapshot->catalog.assets.end())
                            return InvalidState<void>("Asset selection is stale");
                        DUCT_TRY_ASSIGN(auto sourcePath, io::PathFromUtf8(selected->sourcePath));
                        DUCT_TRY_ASSIGN(
                            impl_->assetPathForm->value,
                            io::PathToGenericUtf8(
                                *pathAction == EditorAssetBrowserAction::Rename
                                    ? sourcePath.filename()
                                    : (snapshot->catalog.projectRoot / sourcePath)
                                          .lexically_relative(snapshot->catalog.contentRoot)));
                    }
                    DUCT_TRY(desc.domain->SceneEdit().NotifyModalOpening());
                }
                if (desc.domain->ProjectAssets().HasPendingNativeDialog())
                    DUCT_TRY(desc.domain->SceneEdit().NotifyModalOpening());
            }
        }
        if (!pending.paneIntents.outputLog.empty()) {
            if (pending.outputLog == nullptr) {
                return InvalidState<void>("Output Log intents lost their product projection");
            }
            DUCT_TRY(DispatchEditorOutputLogIntents(next.outputLog, *pending.outputLog,
                                                    pending.paneIntents.outputLog));
        }
        if (!pending.paneIntents.console.empty()) {
            if (!next.consoleVisualReview.has_value()) {
                return InvalidState<void>("Console intents have no visual-review owner");
            }
            DUCT_TRY(next.consoleVisualReview->Apply(pending.paneIntents.console));
        }
    }

    for (const auto& intent : pending.workspaceIntents) {
        if (const auto* activate = std::get_if<EditorActivatePaneTabIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ActivatePaneTab(*activate));
        } else if (const auto* close = std::get_if<EditorClosePaneIntent>(&intent)) {
            DUCT_TRY(
                impl_->workspaceSession->ClosePane(*close, *pending.workspaceGeometry.geometry));
        } else if (const auto* show = std::get_if<EditorShowPaneIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ShowPane(*show, *pending.workspaceGeometry.geometry,
                                                       impl_->paneKeys));
        } else if (const auto* reset = std::get_if<EditorResetWorkspaceIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ResetWorkspace(
                *reset, *pending.workspaceGeometry.geometry, impl_->paneKeys,
                pending.productLayout.workspaceMetrics));
        } else if (const auto* resizePress =
                       std::get_if<EditorPressWorkspaceResizeIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->PressResize(*resizePress,
                                                          *pending.workspaceGeometry.geometry));
        } else if (const auto* resizeMove = std::get_if<EditorMoveWorkspaceResizeIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->MoveResize(*resizeMove));
        } else if (const auto* resizeRelease =
                       std::get_if<EditorReleaseWorkspaceResizeIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ReleaseResize(*resizeRelease));
        } else if (const auto* press = std::get_if<EditorPressPaneTabIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->PressPaneTab(*press));
        } else if (const auto* move = std::get_if<EditorMovePaneTabIntent>(&intent)) {
            const EditorWorkspaceGeometry* geometry = pending.workspaceGeometry.geometry.has_value()
                                                          ? &*pending.workspaceGeometry.geometry
                                                          : nullptr;
            DUCT_TRY(impl_->workspaceSession->MovePaneTab(*move, geometry));
        } else if (const auto* release = std::get_if<EditorReleasePaneTabIntent>(&intent)) {
            const EditorWorkspaceGeometry* geometry = pending.workspaceGeometry.geometry.has_value()
                                                          ? &*pending.workspaceGeometry.geometry
                                                          : nullptr;
            DUCT_TRY(impl_->workspaceSession->ReleasePaneTab(*release, geometry));
        } else if (const auto* spanPress =
                       std::get_if<EditorPressBottomStripSpanGripIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->PressBottomStripSpanGrip(*spanPress));
        } else if (const auto* spanMove =
                       std::get_if<EditorMoveBottomStripSpanGripIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->MoveBottomStripSpanGrip(
                *spanMove, *pending.workspaceGeometry.geometry));
        } else if (const auto* spanRelease =
                       std::get_if<EditorReleaseBottomStripSpanGripIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ReleaseBottomStripSpanGrip(*spanRelease));
        } else if (const auto* groupPress = std::get_if<EditorPressPaneGroupDragIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->PressPaneGroupDrag(*groupPress));
        } else if (const auto* groupMove = std::get_if<EditorMovePaneGroupDragIntent>(&intent)) {
            const EditorWorkspaceGeometry* geometry = pending.workspaceGeometry.geometry.has_value()
                                                          ? &*pending.workspaceGeometry.geometry
                                                          : nullptr;
            DUCT_TRY(impl_->workspaceSession->MovePaneGroupDrag(*groupMove, geometry));
        } else if (const auto* groupRelease =
                       std::get_if<EditorReleasePaneGroupDragIntent>(&intent)) {
            const EditorWorkspaceGeometry* geometry = pending.workspaceGeometry.geometry.has_value()
                                                          ? &*pending.workspaceGeometry.geometry
                                                          : nullptr;
            DUCT_TRY(impl_->workspaceSession->ReleasePaneGroupDrag(*groupRelease, geometry));
        } else if (const auto* closeFloating =
                       std::get_if<EditorCloseFloatingWindowIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->CloseFloatingWindow(*closeFloating));
        } else if (const auto* deck = std::get_if<EditorSetContextDeckExpandedIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->SetContextDeckExpanded(
                *deck, *pending.workspaceGeometry.geometry));
        } else if (const auto* collapse =
                       std::get_if<EditorSetBottomStripCollapsedIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->SetBottomStripCollapsed(
                *collapse, *pending.workspaceGeometry.geometry));
        }
    }

    if (!pending.floatingWindowMaximizeRequests.empty() && desc.managedWindows == nullptr) {
        return InvalidState<void>("Floating Tool Window actions require a managed window platform");
    }
    for (const auto viewport : pending.floatingWindowMaximizeRequests) {
        DUCT_TRY(desc.managedWindows->MaximizeOrRestore(viewport));
    }

    if (!impl_->workspaceSession->Feedback().IsWorkspaceGestureActive()) {
        std::vector<EditorFloatingWindowPlacement> livePlacements;
        livePlacements.reserve(pending.floatingWindowPlacements.size());
        const auto& floatingRoots = impl_->workspaceSession->AcceptedState().layout.floatingRoots;
        for (const auto& placement : pending.floatingWindowPlacements) {
            if (std::ranges::find(floatingRoots, placement.window,
                                  &EditorWorkspaceFloatingRoot::windowId) != floatingRoots.end()) {
                livePlacements.push_back(placement);
            }
        }
        DUCT_TRY(impl_->workspaceSession->UpdateFloatingWindowPlacements(livePlacements));
    }

    if (pending.resetConfirmed) {
        DUCT_TRY(impl_->workspaceSession->ResetWorkspace(
            {.baseRevision = impl_->workspaceSession->Revision(),
             .geometryGeneration = pending.workspaceGeometry.generation,
             .sizeTier = pending.workspaceGeometry.geometry->sizeTier},
            *pending.workspaceGeometry.geometry, impl_->paneKeys,
            pending.productLayout.workspaceMetrics));
        impl_->resetConfirmationOpen = false;
    } else if (pending.resetCancelled) {
        impl_->resetConfirmationOpen = false;
    }

    const bool mainMenuOwnerRemainsActive = next.activePage == pending.mainMenuPage;
    for (const auto& intent : pending.mainMenuIntents) {
        if (!mainMenuOwnerRemainsActive) {
            break;
        }
        if (const auto* show = std::get_if<EditorShowWorkspacePaneMenuIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ShowPane(
                {.pane = show->pane,
                 .baseRevision = impl_->workspaceSession->Revision(),
                 .geometryGeneration = pending.workspaceGeometry.generation,
                 .sizeTier = pending.workspaceGeometry.geometry->sizeTier},
                *pending.workspaceGeometry.geometry, impl_->paneKeys));
        } else if (const auto* hide = std::get_if<EditorHideWorkspacePaneMenuIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ClosePane(
                {.pane = hide->pane,
                 .baseRevision = impl_->workspaceSession->Revision(),
                 .geometryGeneration = pending.workspaceGeometry.generation,
                 .sizeTier = pending.workspaceGeometry.geometry->sizeTier},
                *pending.workspaceGeometry.geometry));
        } else if (std::holds_alternative<EditorResetWorkspaceMenuIntent>(intent)) {
            impl_->resetConfirmationOpen = true;
        }
    }

    Result<void> windowAction = Result<void>::Ok();
    if (pending.windowAction == ProductWindowAction::Minimize) {
        windowAction = desc.chrome->Minimize(*desc.engine->window);
    } else if (pending.windowAction == ProductWindowAction::MaximizeOrRestore) {
        windowAction = desc.chrome->MaximizeOrRestore(*desc.engine->window);
    } else if (pending.windowAction == ProductWindowAction::Close) {
        windowAction = desc.chrome->RequestClose(*desc.engine->window);
    }
    DUCT_TRY(std::move(windowAction));
    impl_->state = std::move(next);
    impl_->pending.reset();
    return Result<void>::Ok();
}

void EditorProductSurface::AbortFrame() noexcept {
    if (impl_) {
        impl_->pending.reset();
    }
}

auto EditorProductSurface::HasPendingFrame() const noexcept -> bool {
    return impl_ != nullptr && impl_->pending.has_value();
}

} // namespace duct::editor
