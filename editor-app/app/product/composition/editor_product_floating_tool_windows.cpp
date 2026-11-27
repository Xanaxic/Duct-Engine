#include "editor-app/app/product/editor_product_floating_tool_windows.h"
#include "editor-app/app/product/dispatch/editor_input_ownership.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/dgui/dgui_auxiliary_host_window.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_widgets/duct_tool_window_chrome.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <variant>

namespace duct::editor {
namespace {

[[nodiscard]] auto ResolveFloatingTitle(const workspace::Layout& layout,
                                        const FrozenPaneRegistry& registry, workspace::NodeId root)
    -> Result<std::string> {
    const auto node = std::ranges::find(layout.nodes.Nodes(), root, &workspace::Node::id);
    if (node == layout.nodes.Nodes().end()) {
        return Result<std::string>::Err(ErrorCode::InvalidState,
                                        "Floating Tool Window root is missing",
                                        ErrorSubsystem::Editor);
    }
    if (const auto* group = std::get_if<workspace::PaneGroup>(&node->content)) {
        DUCT_TRY_ASSIGN(auto descriptor, registry.Find(group->activePane));
        return Result<std::string>::Ok(descriptor.get().title);
    }
    const auto* split = std::get_if<workspace::BinarySplit>(&node->content);
    if (split == nullptr) {
        return Result<std::string>::Err(ErrorCode::InvalidState,
                                        "Floating Tool Window cannot contain a Viewport",
                                        ErrorSubsystem::Editor);
    }
    return ResolveFloatingTitle(layout, registry, split->first);
}

[[nodiscard]] auto ResolveFloatingHostMinimumSize(const workspace::Geometry& geometry,
                                                  workspace::NodeId root, float chromeHeight)
    -> Result<dgui::Vec2> {
    const auto found =
        std::ranges::find(geometry.nodeSizeContracts, root, &workspace::NodeSizeContract::nodeId);
    if (found == geometry.nodeSizeContracts.end()) {
        return Result<dgui::Vec2>::Err(ErrorCode::InvalidState,
                                       "Floating Tool Window size contract is missing",
                                       ErrorSubsystem::Editor);
    }
    return Result<dgui::Vec2>::Ok({
        .x = std::ceil(found->contract.emergencyMinimum.width),
        .y = std::ceil(found->contract.emergencyMinimum.height + chromeHeight),
    });
}

struct FloatingToolWindowChromeFrame {
    ChromeController& chrome;
    IManagedWindowPlatform& managedWindows;
    const dgui::Context& context;
    dgui::Canvas& canvas;
    const dgui::AuxiliaryHostWindowResult& host;
    FloatingToolWindowRuntime& runtime;
    std::vector<dgui::PlatformViewportId>& maximizeRequests;
    WorkspaceIntentAccumulator& workspaceIntents;
    workspace::FloatingWindowId window;
    std::uint64_t revision = 0;
    std::string_view stableId;
    std::string_view title;
    dgui::Vec2 minimumSize{};
};

[[nodiscard]] auto DrawFloatingToolWindowChrome(const FloatingToolWindowChromeFrame& frame)
    -> Result<void> {
    if (!frame.host.platformWindowReady) {
        return Result<void>::Ok();
    }
    constexpr auto chromeHeight = editor_widgets::kToolWindowChromeHeight;
    constexpr auto controlWidth = editor_widgets::kToolWindowControlWidth;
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

    DUCT_TRY_ASSIGN(auto toolChrome, editor_widgets::ToolWindowChrome(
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
    if (toolChrome.action == editor_widgets::ToolWindowChromeAction::Close) {
        frame.workspaceIntents.intents.emplace_back(workspace::CloseFloatingWindowIntent{
            .window = frame.window,
            .baseRevision = frame.revision,
        });
    } else if (toolChrome.action == editor_widgets::ToolWindowChromeAction::ToggleMaximize) {
        frame.maximizeRequests.push_back(frame.host.platformViewport);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto
ComposeFloatingToolWindowContent(FloatingToolWindowFrame& frame, workspace::FloatingWindowId window,
                                 workspace::NodeId root, platform::WindowId platformWindow)
    -> Result<void> {
    const std::array floatingRoots{root};
    DUCT_TRY_ASSIGN(const auto input, dgui::QueryInputState(frame.frame.Context()));
    DUCT_TRY_ASSIGN(
        auto floatingWorkspace,
        workspace::ComposeFrame({
            .paneRegistry = frame.paneRegistry,
            .acceptedState = frame.presentation,
            .geometry = frame.geometry,
            .roots = floatingRoots,
            .frame = frame.frame,
            .input = input,
            .feedback = frame.workspaceSession.Feedback(),
            .host = workspace::HostId::Floating(window),
            .pointerHost = frame.pointerHost,
            .revision = frame.workspaceSession.Revision(),
            .geometryGeneration = frame.geometryGeneration,
            .frameDeltaSeconds = frame.frameDeltaSeconds,
            .sizeTier = frame.geometry.sizeTier,
            .uiScale = frame.uiScale,
            .interactionEnabled = frame.interactionEnabled,
            .focusedPane =
                frame.inputSession ? frame.inputSession->FocusedPane(platformWindow) : std::nullopt,
        }));
    frame.workspaceIntents.Absorb(std::move(floatingWorkspace));
    return Result<void>::Ok();
}

} // namespace

auto SolvePresentationGeometry(const workspace::AcceptedState& state,
                               const FrozenPaneRegistry& paneRegistry,
                               const ProductLayout& productLayout, ui_runtime::LayoutScale uiScale,
                               float paneTabHeight) -> Result<workspace::Geometry> {
    const auto solve = [&](workspace::SizeTier sizeTier) {
        return workspace::SolveCandidateGeometry({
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
    for (const auto tier :
         {workspace::SizeTier::UsableMinimum, workspace::SizeTier::EmergencyMinimum}) {
        DUCT_TRY_ASSIGN(auto candidate, solve(tier));
        if (auto* geometry = std::get_if<workspace::Geometry>(&candidate)) {
            return Result<workspace::Geometry>::Ok(std::move(*geometry));
        }
    }
    return Result<workspace::Geometry>::Err(ErrorCode::InvalidData,
                                            "Workspace cannot satisfy its compact minimum size",
                                            ErrorSubsystem::Editor);
}

auto FloatingToolWindows::Find(workspace::FloatingWindowId window) -> FloatingToolWindowRuntime* {
    const auto found = std::ranges::find(runtimes_, window, &FloatingToolWindowRuntime::window);
    return found == runtimes_.end() ? nullptr : &*found;
}

auto FloatingToolWindows::Find(workspace::FloatingWindowId window) const
    -> const FloatingToolWindowRuntime* {
    const auto found = std::ranges::find(runtimes_, window, &FloatingToolWindowRuntime::window);
    return found == runtimes_.end() ? nullptr : &*found;
}

auto FloatingToolWindows::ResolvePointerHost(dgui::PlatformViewportId pointerViewport) const
    -> workspace::HostId {
    if (!pointerViewport.IsValid()) {
        return workspace::HostId::Outside();
    }
    const auto floating =
        std::ranges::find(runtimes_, pointerViewport, &FloatingToolWindowRuntime::viewport);
    return floating == runtimes_.end() ? workspace::HostId::Primary()
                                       : workspace::HostId::Floating(floating->window);
}

void FloatingToolWindows::ApplyRuntimeGeometry(workspace::AcceptedState& state) const {
    for (auto& floatingRoot : state.layout.floatingRoots) {
        const auto* runtime = Find(floatingRoot.windowId);
        if (runtime != nullptr && runtime->contentRect.has_value()) {
            floatingRoot.logicalRect = runtime->placementRequest.value_or(*runtime->contentRect);
        }
    }
}

void FloatingToolWindows::ObserveHostBounds(workspace::Geometry& geometry) const {
    for (auto& host : geometry.floatingHosts) {
        if (const auto* runtime = Find(host.window)) {
            host.contentWorkArea = runtime->contentWorkArea;
        }
    }
}

void FloatingToolWindows::RequestPlacements(std::span<const workspace::FloatingRoot> before,
                                            std::span<const workspace::FloatingRoot> after) {
    for (const auto& root : after) {
        const auto previous =
            std::ranges::find(before, root.windowId, &workspace::FloatingRoot::windowId);
        auto* runtime = Find(root.windowId);
        if (previous == before.end() || runtime == nullptr) {
            continue;
        }
        const auto& oldRect = previous->logicalRect;
        const auto& rect = root.logicalRect;
        if (oldRect.x != rect.x || oldRect.y != rect.y || oldRect.width != rect.width ||
            oldRect.height != rect.height) {
            runtime->placementRequest = rect;
            runtime->placementSubmitted = false;
        }
    }
}

auto FloatingToolWindows::Reconcile(std::span<const workspace::FloatingRoot> acceptedRoots,
                                    ChromeController& chrome) -> Result<void> {
    for (auto runtime = runtimes_.begin(); runtime != runtimes_.end();) {
        const bool stillVisible =
            std::ranges::find(acceptedRoots, runtime->window, &workspace::FloatingRoot::windowId) !=
            acceptedRoots.end();
        if (stillVisible) {
            ++runtime;
            continue;
        }
        if (runtime->platformWindow.has_value()) {
            DUCT_TRY(chrome.UnregisterManagedWindow(*runtime->platformWindow));
        }
        runtime = runtimes_.erase(runtime);
    }
    for (const auto& acceptedRoot : acceptedRoots) {
        if (Find(acceptedRoot.windowId) == nullptr) {
            runtimes_.push_back({.window = acceptedRoot.windowId});
        }
    }
    return Result<void>::Ok();
}

auto FloatingToolWindows::Compose(const workspace::FloatingRoot& acceptedRoot,
                                  FloatingToolWindowFrame& frame) -> Result<void> {
    auto* runtime = Find(acceptedRoot.windowId);
    if (runtime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Floating Tool Window runtime identity is missing",
                                 ErrorSubsystem::Editor);
    }
    auto presentationRoot =
        std::ranges::find(frame.presentation.layout.floatingRoots, acceptedRoot.windowId,
                          &workspace::FloatingRoot::windowId);
    if (presentationRoot == frame.presentation.layout.floatingRoots.end()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Floating Tool Window presentation root is missing",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto title, ResolveFloatingTitle(frame.presentation.layout, frame.paneRegistry,
                                                     presentationRoot->root));
    const std::string stableId =
        "duct.editor.tool_window." + std::to_string(acceptedRoot.windowId.Value());
    constexpr float chromeHeight = static_cast<float>(editor_widgets::kToolWindowChromeHeight);
    DUCT_TRY_ASSIGN(
        auto minimumHostSize,
        ResolveFloatingHostMinimumSize(frame.geometry, presentationRoot->root, chromeHeight));
    std::optional<dgui::Rect> requestedPlacement;
    if (runtime->placementRequest.has_value() && !runtime->placementSubmitted) {
        const auto& rect = *runtime->placementRequest;
        requestedPlacement = dgui::Rect{.min = {rect.x, rect.y - chromeHeight},
                                        .max = {rect.x + rect.width, rect.y + rect.height}};
    }
    DUCT_TRY_ASSIGN(auto host,
                    dgui::AuxiliaryHostWindowScope::Begin(
                        frame.frame.Context(),
                        {.stableId = stableId,
                         .title = title,
                         .initialPosition = {.x = presentationRoot->logicalRect.x,
                                             .y = presentationRoot->logicalRect.y - chromeHeight},
                         .initialSize = {.x = presentationRoot->logicalRect.width,
                                         .y = presentationRoot->logicalRect.height + chromeHeight},
                         .minimumSize = minimumHostSize,
                         .chromeInset = chromeHeight,
                         .requestedPlacement = requestedPlacement}));
    const auto hostFrame = host.FrameResult();
    if (runtime->placementSubmitted && hostFrame.platformPlacementSynchronized) {
        runtime->placementRequest.reset();
        runtime->placementSubmitted = false;
    }
    if (requestedPlacement.has_value()) {
        runtime->placementSubmitted = true;
    }
    runtime->contentWorkArea.reset();
    if (hostFrame.monitorWorkArea.has_value()) {
        const auto& work = *hostFrame.monitorWorkArea;
        runtime->contentWorkArea = workspace::LogicalRect{.x = work.min.x,
                                                          .y = work.min.y + chromeHeight,
                                                          .width = work.Width(),
                                                          .height = work.Height() - chromeHeight};
    }
    runtime->viewport = hostFrame.platformViewport;
    runtime->contentRect = workspace::LogicalRect{
        .x = hostFrame.contentRect.min.x,
        .y = hostFrame.contentRect.min.y,
        .width = hostFrame.contentRect.Width(),
        .height = hostFrame.contentRect.Height(),
    };
    frame.placements.push_back(
        {.window = acceptedRoot.windowId, .logicalRect = *runtime->contentRect});
    presentationRoot->logicalRect = *runtime->contentRect;
    if (frame.input.pointerViewport == hostFrame.platformViewport) {
        frame.pointerHost = workspace::HostId::Floating(acceptedRoot.windowId);
    }

    DUCT_TRY_ASSIGN(frame.geometry, SolvePresentationGeometry(
                                        frame.presentation, frame.paneRegistry, frame.productLayout,
                                        frame.uiScale, frame.paneTabHeight));
    ObserveHostBounds(frame.geometry);
    DUCT_TRY_ASSIGN(auto hostCanvas, dgui::Canvas::Create(frame.frame));
    DUCT_TRY(DrawFloatingToolWindowChrome({
        .chrome = frame.chrome,
        .managedWindows = frame.managedWindows,
        .context = frame.frame.Context(),
        .canvas = hostCanvas,
        .host = hostFrame,
        .runtime = *runtime,
        .maximizeRequests = frame.maximizeRequests,
        .workspaceIntents = frame.workspaceIntents,
        .window = acceptedRoot.windowId,
        .revision = frame.workspaceSession.Revision(),
        .stableId = stableId,
        .title = title,
        .minimumSize = minimumHostSize,
    }));
    if (hostFrame.closeRequested) {
        const bool alreadyQueued = std::ranges::any_of(
            frame.workspaceIntents.intents, [&](const workspace::Intent& intent) {
                const auto* close = std::get_if<workspace::CloseFloatingWindowIntent>(&intent);
                return close != nullptr && close->window == acceptedRoot.windowId;
            });
        if (!alreadyQueued) {
            frame.workspaceIntents.intents.emplace_back(workspace::CloseFloatingWindowIntent{
                .window = acceptedRoot.windowId,
                .baseRevision = frame.workspaceSession.Revision(),
            });
        }
    }
    if (hostFrame.visible) {
        DUCT_TRY(ComposeFloatingToolWindowContent(
            frame, acceptedRoot.windowId, presentationRoot->root,
            runtime->platformWindow.value_or(platform::WindowId{})));
    }
    DUCT_TRY_ASSIGN([[maybe_unused]] auto endedHost, host.End());
    return Result<void>::Ok();
}

auto FloatingToolWindows::FilterLivePlacements(
    std::span<const workspace::FloatingRoot> acceptedRoots,
    std::span<const workspace::FloatingWindowPlacement> pending) const
    -> std::vector<workspace::FloatingWindowPlacement> {
    std::vector<workspace::FloatingWindowPlacement> livePlacements;
    livePlacements.reserve(pending.size());
    for (const auto& placement : pending) {
        const auto* runtime = Find(placement.window);
        if (runtime != nullptr && runtime->placementRequest.has_value()) {
            continue;
        }
        if (std::ranges::find(acceptedRoots, placement.window,
                              &workspace::FloatingRoot::windowId) != acceptedRoots.end()) {
            livePlacements.push_back(placement);
        }
    }
    return livePlacements;
}

} // namespace duct::editor
