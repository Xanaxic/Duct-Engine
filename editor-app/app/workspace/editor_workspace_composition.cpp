#include "editor_workspace_composition.h"

#include "editor_pane_context.h"
#include "editor_scene_workspace_policy.h"
#include "editor_workspace_layout_ops.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/editor_widgets/duct_pane_tab_strip.h"
#include "engine/ui/editor_widgets/duct_pane_tab_style.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace duct::editor::workspace {

namespace {

constexpr float kSplitterHoverThickness = 1.0F;
constexpr float kSplitterActiveThickness = 2.0F;
constexpr float kPaneTabContentJoinOverlap = 1.0F;
constexpr float kDockTargetRounding = 5.0F;
constexpr float kDockTargetInnerInset = 7.0F;
constexpr float kLocalDockDirectionBar = 3.0F;
constexpr float kOuterDockDirectionBar = 7.0F;
constexpr std::uint8_t kDockPreviewFillAlpha = 48;
constexpr std::uint8_t kDisabledDockTargetAlpha = 140;
constexpr float kBottomStripControlRounding = 3.0F;
constexpr float kBottomStripControlIconCanvas = 16.0F;

[[nodiscard]] auto ToDguiRect(const LogicalRect& rect) noexcept -> dgui::Rect {
    return {
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

[[nodiscard]] auto IsFiniteNonEmptyRect(const LogicalRect& rect) noexcept -> bool {
    return dgui::IsFiniteNonEmptyRect(ToDguiRect(rect));
}

[[nodiscard]] constexpr auto HasCapability(PaneCapabilities capabilities,
                                           PaneCapabilities required) noexcept -> bool {
    return (static_cast<std::uint8_t>(capabilities) & static_cast<std::uint8_t>(required)) != 0U;
}

[[nodiscard]] auto BottomStripIsCollapsed(const AcceptedState& state) noexcept -> bool {
    return state.anchors.bottomStrip.root.has_value() && state.anchors.bottomStrip.collapsed;
}

[[nodiscard]] auto NodeIsInBottomStrip(const AcceptedState& state, NodeId nodeId) -> Result<bool> {
    if (!state.anchors.bottomStrip.root.has_value()) {
        return Result<bool>::Ok(false);
    }
    return SubtreeContainsNode(state.layout, *state.anchors.bottomStrip.root, nodeId);
}

struct CompositionContext {
    const FrameDesc& desc;
    dgui::Canvas& canvas;
    dgui::Canvas& foregroundCanvas;
    const dgui::Context& dguiContext;
    const dgui::InputState& input;
    FrameResult& result;
    dgui::Color workspaceBackdrop = 0;
    std::optional<MovePaneTabIntent> paneTabMove{};
    std::optional<ReleasePaneTabIntent> paneTabRelease{};
    std::optional<MovePaneGroupDragIntent> paneGroupDragMove{};
    std::optional<ReleasePaneGroupDragIntent> paneGroupDragRelease{};
    std::optional<MoveBottomStripSpanGripIntent> bottomStripSpanMove{};
    std::optional<ReleaseBottomStripSpanGripIntent> bottomStripSpanRelease{};
};

[[nodiscard]] auto NodeBelongsToHost(const CompositionContext& context, NodeId node)
    -> Result<bool> {
    for (const auto root : context.desc.roots) {
        DUCT_TRY_ASSIGN(const auto contains,
                        SubtreeContainsNode(context.desc.acceptedState.layout, root, node));
        if (contains) {
            return Result<bool>::Ok(true);
        }
    }
    return Result<bool>::Ok(false);
}

template <typename MoveIntent>
void KeepTargetedMove(std::optional<MoveIntent>& retained, MoveIntent incoming) {
    const bool retainedHasTarget =
        retained.has_value() && retained->destinationPaneGroup.has_value();
    if (!retainedHasTarget || incoming.destinationPaneGroup.has_value()) {
        retained = std::move(incoming);
    }
}

struct ResolvedPaneTab {
    const PaneDescriptor* descriptor = nullptr;
    SurfaceAvailability availability{};
    std::string controlId{};
};

[[nodiscard]] auto ResolvePaneTabs(const CompositionContext& context, NodeId nodeId,
                                   const PaneGroup& group) -> Result<std::vector<ResolvedPaneTab>> {
    std::vector<ResolvedPaneTab> tabs;
    tabs.reserve(group.tabs.size());
    for (const auto& pane : group.tabs) {
        DUCT_TRY_ASSIGN(auto descriptorResult, context.desc.paneRegistry.Find(pane));
        const auto& descriptor = descriptorResult.get();
        DUCT_TRY_ASSIGN(auto availability,
                        descriptor.provider->EvaluateAvailability(
                            {.frameSerial = context.desc.frame.HostToken().Serial()}));
        DUCT_TRY(ValidateSurfaceAvailability(availability));
        tabs.push_back({
            .descriptor = &descriptor,
            .availability = availability,
            .controlId = "editor.workspace.pane_tab." + std::to_string(nodeId.Value()) + "." +
                         descriptor.stableKey.value,
        });
    }
    return Result<std::vector<ResolvedPaneTab>>::Ok(std::move(tabs));
}

[[nodiscard]] auto DrawUnavailablePane(const CompositionContext& context,
                                       const LogicalRect& contentRect,
                                       SurfaceAvailability availability) -> Result<void> {
    DUCT_TRY_ASSIGN(auto titleFont,
                    context.dguiContext.ResolveFont(ui_theme::FontRole::PanelTitle));
    DUCT_TRY_ASSIGN(auto bodyFont, context.dguiContext.ResolveFont(ui_theme::FontRole::Body));
    DUCT_TRY_ASSIGN(auto background,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::SurfaceInset));
    DUCT_TRY_ASSIGN(auto titleColor,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto reasonColor,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::TextSecondary));
    return DrawUnavailableSurface(context.canvas, {.rect = ToDguiRect(contentRect),
                                                   .availability = availability,
                                                   .titleFont = titleFont,
                                                   .bodyFont = bodyFont,
                                                   .background = background,
                                                   .titleColor = titleColor,
                                                   .reasonColor = reasonColor,
                                                   .uiScale = context.desc.uiScale});
}

[[nodiscard]] auto DrawPaneContent(const CompositionContext& context,
                                   const PaneDescriptor& descriptor, const LogicalRect& contentRect,
                                   SurfaceAvailability availability) -> Result<void> {
    if (availability.state == SurfaceAvailabilityState::Unavailable) {
        return DrawUnavailablePane(context, contentRect, availability);
    }

    const auto dguiRect = ToDguiRect(contentRect);
    DUCT_TRY_ASSIGN(auto canvasClip,
                    context.canvas.BeginClipScope({.min = dguiRect.min, .max = dguiRect.max}));
    DUCT_TRY_ASSIGN(auto foregroundClip, context.foregroundCanvas.BeginClipScope(
                                             {.min = dguiRect.min, .max = dguiRect.max}));
    auto drawn = descriptor.provider->Draw({
        .canvas = context.canvas,
        .foregroundCanvas = context.foregroundCanvas,
        .dguiContext = context.desc.frame.Context(),
        .contentRect = contentRect,
        .presentation = {.focused = context.desc.focusedPane == descriptor.stableKey},
        .uiScale = context.desc.uiScale,
        .interactionEnabled = context.desc.interactionEnabled,
    });
    auto foregroundEnded = foregroundClip.End();
    auto canvasEnded = canvasClip.End();
    if (drawn.IsErr()) {
        return Result<void>::Err(std::move(drawn).TakeError());
    }
    if (foregroundEnded.IsErr()) {
        return Result<void>::Err(std::move(foregroundEnded).TakeError());
    }
    if (canvasEnded.IsErr()) {
        return Result<void>::Err(std::move(canvasEnded).TakeError());
    }
    DUCT_TRY(
        dgui::ObserveInputScope(context.dguiContext, {.id = {descriptor.stableKey.value},
                                                      .rect = dguiRect,
                                                      .enabled = context.desc.interactionEnabled}));
    return Result<void>::Ok();
}

// Fills `incomingTabIds` (which the caller must keep alive as long as the drop visual is used)
// and `dropVisual`; returns whether the pointer is over this group's tab strip.
[[nodiscard]] auto ResolveTabStripDrop(
    const CompositionContext& context, NodeId nodeId, const LogicalRect& groupRect, float tabHeight,
    std::span<const PaneStableKey> movingPanes, const std::optional<NodeId>& destinationPaneGroup,
    const std::optional<std::size_t>& destinationIndex,
    const std::optional<PaneStableKey>& activePane, std::vector<std::string>& incomingTabIds,
    std::optional<editor_widgets::PaneTabDropVisual>& dropVisual) -> Result<bool> {
    const dgui::Rect stripRect{
        .min = {.x = groupRect.x, .y = groupRect.y},
        .max = {.x = groupRect.x + groupRect.width, .y = groupRect.y + tabHeight},
    };
    const bool pointerOverDestinationTabStrip =
        dgui::ContainsPoint(stripRect, context.input.pointerPosition);
    const bool insertDestination =
        destinationPaneGroup.has_value() && *destinationPaneGroup == nodeId;
    const SceneDockTarget tabTarget{SceneDockPaneTarget{
        .paneGroup = nodeId,
        .placement = SceneDockPlacement::Tab,
    }};
    bool targetAvailable = false;
    if (pointerOverDestinationTabStrip || insertDestination) {
        DUCT_TRY_ASSIGN(const auto availability,
                        EvaluateSceneDockPolicy(context.desc.acceptedState.layout,
                                                context.desc.acceptedState.anchors,
                                                context.desc.paneRegistry,
                                                {.movingPanes = movingPanes, .target = tabTarget}));
        targetAvailable = availability == SceneDockAvailability::Available;
    }
    if (targetAvailable) {
        std::vector<editor_widgets::PaneTabDesc> incomingTabs;
        incomingTabs.reserve(movingPanes.size());
        incomingTabIds.reserve(movingPanes.size());
        for (const auto& pane : movingPanes) {
            auto incoming = context.desc.paneRegistry.Find(pane);
            if (incoming.IsErr()) {
                continue;
            }
            incomingTabIds.push_back("editor.workspace.incoming_tab." + pane.value);
            incomingTabs.push_back({
                .id = {.value = incomingTabIds.back()},
                .label = incoming.Unwrap().get().title,
                .icon = incoming.Unwrap().get().icon,
                .selected = activePane.has_value() && pane == *activePane,
            });
        }
        dropVisual = editor_widgets::PaneTabDropVisual{
            .pointer = context.input.pointerPosition,
            .insertionIndex = insertDestination ? destinationIndex : std::nullopt,
            .incomingTabs = std::move(incomingTabs),
        };
    }
    return Result<bool>::Ok(pointerOverDestinationTabStrip);
}

[[nodiscard]] auto DrawPaneGroup(CompositionContext& context, NodeId nodeId, const PaneGroup& group,
                                 const LogicalRect& groupRect) -> Result<void> {
    if (group.tabs.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace Pane group requires at least one Pane tab",
                                 ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto resolvedTabs, ResolvePaneTabs(context, nodeId, group));
    std::vector<editor_widgets::PaneTabDesc> tabDescs;
    tabDescs.reserve(resolvedTabs.size());
    SurfaceAvailability activeAvailability{};
    const PaneDescriptor* activeDescriptor = nullptr;
    for (std::size_t index = 0; index < resolvedTabs.size(); ++index) {
        const auto& pane = group.tabs[index];
        const auto& resolved = resolvedTabs[index];
        const bool active = pane == group.activePane;
        if (active) {
            activeDescriptor = resolved.descriptor;
            activeAvailability = resolved.availability;
        }
        tabDescs.push_back({
            .id = {.value = resolved.controlId},
            .label = resolved.descriptor->title,
            .icon = resolved.descriptor->icon,
            .selected = active,
        });
    }
    if (activeDescriptor == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace Pane group has no active Pane descriptor",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(const auto tabStyle, editor_widgets::ResolvePaneTabStyle(context.dguiContext));
    DUCT_TRY_ASSIGN(const bool nodeInBottomStrip,
                    NodeIsInBottomStrip(context.desc.acceptedState, nodeId));
    const bool collapsedBottomStripGroup =
        BottomStripIsCollapsed(context.desc.acceptedState) && nodeInBottomStrip;
    if (!collapsedBottomStripGroup && groupRect.height <= tabStyle.tabHeight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Workspace Pane group requires room below the strip for Pane content",
            ErrorSubsystem::Editor);
    }
    if (collapsedBottomStripGroup && groupRect.height < tabStyle.tabHeight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Collapsed Bottom Strip requires a Tab-row height for each visible group",
            ErrorSubsystem::Editor);
    }
    if (!collapsedBottomStripGroup) {
        const float joinOverlap =
            std::min(tabStyle.tabHeight, kPaneTabContentJoinOverlap * context.desc.uiScale.Value());
        const LogicalRect contentRect{
            .x = groupRect.x,
            .y = groupRect.y + tabStyle.tabHeight - joinOverlap,
            .width = groupRect.width,
            .height = groupRect.height - tabStyle.tabHeight + joinOverlap,
        };
        DUCT_TRY(DrawPaneContent(context, *activeDescriptor, contentRect, activeAvailability));
    }

    std::optional<editor_widgets::PaneTabDragVisual> dragVisual;
    std::optional<editor_widgets::PaneTabDropVisual> dropVisual;
    // Owns the ids referenced by dropVisual; both stay alive through PaneTabStrip.
    std::vector<std::string> incomingTabIds;
    std::optional<editor_widgets::PaneGroupDragVisual> groupDragVisual;
    std::optional<std::size_t> gestureSourceIndex;
    bool pointerOverDestinationTabStrip = false;
    bool groupDragSource = false;
    const auto* groupGesture = context.desc.feedback.PaneGroupDragGesture();
    if (groupGesture != nullptr && groupGesture->sourcePaneGroup == nodeId) {
        groupDragSource = true;
        if (groupGesture->state == GestureState::Dragging) {
            groupDragVisual = editor_widgets::PaneGroupDragVisual{
                .pointer = context.input.pointerPosition,
            };
        }
    }
    if (const auto* gesture = context.desc.feedback.PaneTabGesture(); gesture != nullptr) {
        if (gesture->sourcePaneGroup == nodeId) {
            const auto source = std::ranges::find(group.tabs, gesture->pane);
            if (source == group.tabs.end()) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Pane Tab gesture source is not in its source group",
                                         ErrorSubsystem::Editor);
            }
            gestureSourceIndex = static_cast<std::size_t>(source - group.tabs.begin());
            if (gesture->state == GestureState::Dragging) {
                dragVisual = editor_widgets::PaneTabDragVisual{
                    .sourceIndex = *gestureSourceIndex,
                    .pointer = context.input.pointerPosition,
                };
            }
        } else if (gesture->state == GestureState::Dragging) {
            const std::array movingPanes{gesture->pane};
            DUCT_TRY_ASSIGN(pointerOverDestinationTabStrip,
                            ResolveTabStripDrop(context, nodeId, groupRect, tabStyle.tabHeight,
                                                movingPanes, gesture->destinationPaneGroup,
                                                gesture->destinationIndex, gesture->pane,
                                                incomingTabIds, dropVisual));
        }
    }
    if (groupGesture != nullptr && !groupDragSource &&
        groupGesture->state == GestureState::Dragging) {
        const auto* sourceNode =
            FindNode(context.desc.acceptedState.layout, groupGesture->sourcePaneGroup);
        const auto* sourceGroup =
            sourceNode == nullptr ? nullptr : std::get_if<PaneGroup>(&sourceNode->content);
        if (sourceGroup != nullptr) {
            DUCT_TRY_ASSIGN(pointerOverDestinationTabStrip,
                            ResolveTabStripDrop(
                                context, nodeId, groupRect, tabStyle.tabHeight, sourceGroup->tabs,
                                groupGesture->destinationPaneGroup, groupGesture->destinationIndex,
                                sourceGroup->activePane, incomingTabIds, dropVisual));
        }
    }

    const bool otherWorkspaceGesture =
        context.desc.feedback.IsBottomStripSpanGestureActive() ||
        (context.desc.feedback.IsPaneTabGestureActive() && !gestureSourceIndex.has_value()) ||
        (context.desc.feedback.IsPaneGroupDragGestureActive() && !groupDragSource);
    const std::string groupDragHandleId =
        "editor.workspace.tab_group_drag." + std::to_string(nodeId.Value());
    dgui::Rect tabAvailable = ToDguiRect(groupRect);
    if (context.desc.geometry.scopes.bottomStrip.has_value() &&
        context.desc.geometry.scopes.bottomStripSpanGrip.has_value() && nodeInBottomStrip) {
        const auto& strip = *context.desc.geometry.scopes.bottomStrip;
        const auto& grip = *context.desc.geometry.scopes.bottomStripSpanGrip;
        if (std::abs((groupRect.x + groupRect.width) - (strip.x + strip.width)) <= 0.5F) {
            tabAvailable.max.x = std::min(tabAvailable.max.x, grip.x);
        }
    }
    DUCT_TRY_ASSIGN(auto tabStrip, editor_widgets::PaneTabStrip(
                                       context.desc.frame, context.canvas,
                                       {.availableRect = tabAvailable,
                                        .tabs = tabDescs,
                                        .drag = dragVisual,
                                        .drop = dropVisual,
                                        .groupDrag = groupDragVisual,
                                        .input = context.input,
                                        .interactionEnabled = context.desc.interactionEnabled &&
                                                              !otherWorkspaceGesture,
                                        .groupDragHandlePressed = groupDragSource,
                                        .hideGroupDragHandle = collapsedBottomStripGroup,
                                        .groupDragHandleId = {.value = groupDragHandleId},
                                        .scale = context.desc.uiScale}));
    for (const auto& tab : tabStrip.layout.tabs) {
        const auto& resolved = resolvedTabs[tab.sourceIndex];
        if (resolved.availability.state == SurfaceAvailabilityState::Unavailable)
            continue;
        DUCT_TRY(dgui::ObserveInputScope(context.dguiContext,
                                         {.id = {resolved.descriptor->stableKey.value},
                                          .rect = tab.rect,
                                          .enabled = context.desc.interactionEnabled,
                                          .focusOnRelease = true}));
    }
    if (tabStrip.pressedGroupDragHandle && group.tabs.size() >= 2U) {
        context.result.intents.emplace_back(PressPaneGroupDragIntent{
            .sourcePaneGroup = nodeId,
            .pointer = {.x = context.input.pointerPosition.x, .y = context.input.pointerPosition.y},
            .dragThreshold = 6.0F * context.desc.uiScale.Value(),
            .baseRevision = context.desc.revision,
        });
        KeepTargetedMove(context.paneGroupDragMove,
                         MovePaneGroupDragIntent{
                             .pointer = {.x = context.input.pointerPosition.x,
                                         .y = context.input.pointerPosition.y},
                             .pointerHost = context.desc.pointerHost,
                             .acceptedRevision = context.desc.revision,
                         });
    }
    if (groupDragSource &&
        (context.input.primaryPointerDown || context.input.primaryPointerReleased)) {
        KeepTargetedMove(context.paneGroupDragMove,
                         MovePaneGroupDragIntent{
                             .pointer = {.x = context.input.pointerPosition.x,
                                         .y = context.input.pointerPosition.y},
                             .pointerHost = context.desc.pointerHost,
                             .destinationIndex = tabStrip.layout.insertionIndex,
                             .acceptedRevision = context.desc.revision,
                         });
    }
    if (pointerOverDestinationTabStrip && dropVisual.has_value() &&
        tabStrip.layout.insertionIndex.has_value() && groupGesture != nullptr &&
        (context.input.primaryPointerDown || context.input.primaryPointerReleased)) {
        KeepTargetedMove(context.paneGroupDragMove,
                         MovePaneGroupDragIntent{
                             .pointer = {.x = context.input.pointerPosition.x,
                                         .y = context.input.pointerPosition.y},
                             .pointerHost = context.desc.pointerHost,
                             .destinationIndex = tabStrip.layout.insertionIndex,
                             .destinationPaneGroup = nodeId,
                             .acceptedRevision = context.desc.revision,
                         });
    }
    if (groupDragSource && context.input.primaryPointerReleased) {
        context.paneGroupDragRelease = ReleasePaneGroupDragIntent{
            .pointer = {.x = context.input.pointerPosition.x, .y = context.input.pointerPosition.y},
            .pointerHost = context.desc.pointerHost,
            .baseRevision = context.desc.revision,
        };
    }
    if (tabStrip.pressedTabIndex.has_value()) {
        const std::size_t index = *tabStrip.pressedTabIndex;
        if (index >= group.tabs.size()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Pane Tab strip returned an invalid item index",
                                     ErrorSubsystem::Editor);
        }
        const auto& pane = group.tabs[index];
        const auto& descriptor = *resolvedTabs[index].descriptor;
        if (HasCapability(descriptor.capabilities, PaneCapabilities::Tab)) {
            context.result.intents.emplace_back(PressPaneTabIntent{
                .pane = pane,
                .sourcePaneGroup = nodeId,
                .pointer = {.x = context.input.pointerPosition.x,
                            .y = context.input.pointerPosition.y},
                .dragThreshold = 6.0F * context.desc.uiScale.Value(),
                .baseRevision = context.desc.revision,
            });
            KeepTargetedMove(context.paneTabMove,
                             MovePaneTabIntent{
                                 .pointer = {.x = context.input.pointerPosition.x,
                                             .y = context.input.pointerPosition.y},
                                 .pointerHost = context.desc.pointerHost,
                                 .acceptedRevision = context.desc.revision,
                             });
        }
    }
    if (gestureSourceIndex.has_value() &&
        (context.input.primaryPointerDown || context.input.primaryPointerReleased)) {
        KeepTargetedMove(context.paneTabMove,
                         MovePaneTabIntent{
                             .pointer = {.x = context.input.pointerPosition.x,
                                         .y = context.input.pointerPosition.y},
                             .pointerHost = context.desc.pointerHost,
                             .destinationIndex = tabStrip.layout.insertionIndex,
                             .acceptedRevision = context.desc.revision,
                         });
    }
    if (pointerOverDestinationTabStrip && dropVisual.has_value() &&
        tabStrip.layout.insertionIndex.has_value() &&
        context.desc.feedback.IsPaneTabGestureActive() &&
        (context.input.primaryPointerDown || context.input.primaryPointerReleased)) {
        KeepTargetedMove(context.paneTabMove,
                         MovePaneTabIntent{
                             .pointer = {.x = context.input.pointerPosition.x,
                                         .y = context.input.pointerPosition.y},
                             .pointerHost = context.desc.pointerHost,
                             .destinationIndex = tabStrip.layout.insertionIndex,
                             .destinationPaneGroup = nodeId,
                             .acceptedRevision = context.desc.revision,
                         });
    }
    if (gestureSourceIndex.has_value() && context.input.primaryPointerReleased) {
        const auto& sourceRect = tabStrip.layout.tabs[*gestureSourceIndex].rect;
        const bool releasedOverSource = context.input.pointerPosition.x >= sourceRect.min.x &&
                                        context.input.pointerPosition.x <= sourceRect.max.x &&
                                        context.input.pointerPosition.y >= sourceRect.min.y &&
                                        context.input.pointerPosition.y <= sourceRect.max.y;
        context.paneTabRelease = ReleasePaneTabIntent{
            .releasedOverSourceTab = releasedOverSource,
            .pointer = {.x = context.input.pointerPosition.x, .y = context.input.pointerPosition.y},
            .pointerHost = context.desc.pointerHost,
            .baseRevision = context.desc.revision,
        };
    }
    if (collapsedBottomStripGroup && tabStrip.layout.unusedBackdropRect.has_value() &&
        !context.desc.feedback.IsWorkspaceGestureActive()) {
        DUCT_TRY_ASSIGN(auto emptyInteraction,
                        context.canvas.HitTarget({
                            .id = {.value = "editor.workspace.bottom_strip.recovery." +
                                            std::to_string(nodeId.Value())},
                            .rect = *tabStrip.layout.unusedBackdropRect,
                            .disabled = !context.desc.interactionEnabled,
                        }));
        if (emptyInteraction.active && context.input.primaryPointerPressed) {
            context.result.intents.emplace_back(SetBottomStripCollapsedIntent{
                .collapsed = false,
                .baseRevision = context.desc.revision,
                .geometryGeneration = context.desc.geometryGeneration,
                .sizeTier = context.desc.sizeTier,
            });
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawNode(CompositionContext& context, NodeId nodeId) -> Result<void> {
    const auto* node = FindNode(context.desc.acceptedState.layout, nodeId);
    const auto* geometry = FindNodeGeometry(context.desc.geometry, nodeId);
    if (node == nullptr || geometry == nullptr || !IsFiniteNonEmptyRect(geometry->rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace composition requires solved geometry for each node",
                                 ErrorSubsystem::Editor);
    }
    if (std::holds_alternative<ViewportLeaf>(node->content)) {
        return Result<void>::Ok();
    }
    if (const auto* group = std::get_if<PaneGroup>(&node->content)) {
        return DrawPaneGroup(context, nodeId, *group, geometry->rect);
    }
    const auto* split = std::get_if<BinarySplit>(&node->content);
    if (split == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Workspace node content is invalid",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(DrawNode(context, split->first));
    return DrawNode(context, split->second);
}

[[nodiscard]] auto DrawSplitterHit(const CompositionContext& context, const dgui::Rect& rect,
                                   std::string_view controlId, bool isLeftRight, bool disabled,
                                   const ResizeTarget& target, dgui::Color hoverColor,
                                   dgui::Color activeColor) -> Result<void> {
    DUCT_TRY(context.canvas.AddRectFilled(rect.min, rect.max, context.workspaceBackdrop));
    DUCT_TRY_ASSIGN(auto interaction, context.canvas.HitTarget({
                                          .id = {.value = controlId},
                                          .rect = rect,
                                          .disabled = disabled,
                                      }));
    if (interaction.hovered || interaction.active) {
        const auto cursorShape = isLeftRight ? dgui::PointerCursorShape::ResizeEastWest
                                             : dgui::PointerCursorShape::ResizeNorthSouth;
        DUCT_TRY(dgui::SetPointerCursorShape(context.desc.frame.Context(), cursorShape));
        const float thickness =
            (interaction.active ? kSplitterActiveThickness : kSplitterHoverThickness) *
            context.desc.uiScale.Value();
        const dgui::Vec2 center{.x = (rect.min.x + rect.max.x) * 0.5F,
                                .y = (rect.min.y + rect.max.y) * 0.5F};
        dgui::Rect line;
        if (isLeftRight) {
            line = {
                .min = {.x = center.x - thickness * 0.5F, .y = rect.min.y},
                .max = {.x = center.x + thickness * 0.5F, .y = rect.max.y},
            };
        } else {
            line = {
                .min = {.x = rect.min.x, .y = center.y - thickness * 0.5F},
                .max = {.x = rect.max.x, .y = center.y + thickness * 0.5F},
            };
        }
        DUCT_TRY(context.canvas.AddRectFilled(line.min, line.max,
                                              interaction.active ? activeColor : hoverColor));
    }
    if (interaction.active && context.input.primaryPointerPressed) {
        context.result.intents.emplace_back(PressResizeIntent{
            .target = target,
            .pointer = {.x = context.input.pointerPosition.x, .y = context.input.pointerPosition.y},
            .baseRevision = context.desc.revision,
            .geometryGeneration = context.desc.geometryGeneration,
            .sizeTier = context.desc.sizeTier,
        });
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawSplitters(const CompositionContext& context) -> Result<void> {
    DUCT_TRY_ASSIGN(auto hoverColor,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::BorderStrong));
    DUCT_TRY_ASSIGN(auto activeColor,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::Accent));
    for (const auto& splitter : context.desc.geometry.tree.splitters) {
        DUCT_TRY_ASSIGN(const auto belongs, NodeBelongsToHost(context, splitter.splitNodeId));
        if (!belongs) {
            continue;
        }
        if (!IsFiniteNonEmptyRect(splitter.rect)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Workspace splitter geometry is invalid",
                                     ErrorSubsystem::Editor);
        }
        const auto* node = FindNode(context.desc.acceptedState.layout, splitter.splitNodeId);
        const auto* split = node == nullptr ? nullptr : std::get_if<BinarySplit>(&node->content);
        if (split == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Workspace splitter geometry must identify a binary split",
                                     ErrorSubsystem::Editor);
        }
        const bool isLeftRight = split->axis == SplitAxis::LeftRight;
        if (!isLeftRight && split->axis != SplitAxis::TopBottom) {
            return Result<void>::Err(ErrorCode::InvalidData, "Workspace splitter axis is invalid",
                                     ErrorSubsystem::Editor);
        }
        const auto rect = ToDguiRect(splitter.rect);
        const std::string splitterId =
            "editor.workspace.splitter." + std::to_string(splitter.splitNodeId.Value());
        const auto* resize = context.desc.feedback.ResizeGesture();
        const auto* activeTree =
            resize == nullptr ? nullptr : std::get_if<TreeSplitterTarget>(&resize->target);
        const bool ownsResize =
            activeTree != nullptr && activeTree->splitNode == splitter.splitNodeId;
        const bool disabled = !context.desc.interactionEnabled ||
                              (context.desc.feedback.IsWorkspaceGestureActive() && !ownsResize);
        DUCT_TRY(
            DrawSplitterHit(context, rect, splitterId, isLeftRight, disabled,
                            ResizeTarget{TreeSplitterTarget{.splitNode = splitter.splitNodeId}},
                            hoverColor, activeColor));
    }
    if (context.desc.productShell) {
        for (const auto& splitter : context.desc.geometry.shellSplitters) {
            if (!IsFiniteNonEmptyRect(splitter.rect)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Workspace shell splitter geometry is invalid",
                                         ErrorSubsystem::Editor);
            }
            if (!IsShellSplitter(splitter.splitter)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Workspace shell splitter identity is invalid",
                                         ErrorSubsystem::Editor);
            }
            const bool isLeftRight = splitter.splitter != ShellSplitter::BottomStrip;
            const bool collapsedBottomStrip =
                splitter.splitter == ShellSplitter::BottomStrip &&
                context.desc.acceptedState.anchors.bottomStrip.root.has_value() &&
                context.desc.acceptedState.anchors.bottomStrip.collapsed;
            const auto rect = ToDguiRect(splitter.rect);
            const std::string splitterId =
                "editor.workspace.shell_splitter." +
                std::to_string(static_cast<std::uint8_t>(splitter.splitter));
            const auto* resize = context.desc.feedback.ResizeGesture();
            const auto* activeShell =
                resize == nullptr ? nullptr : std::get_if<ShellSplitterTarget>(&resize->target);
            const bool ownsResize =
                activeShell != nullptr && activeShell->splitter == splitter.splitter;
            const bool disabled =
                !context.desc.interactionEnabled ||
                (context.desc.feedback.IsWorkspaceGestureActive() && !ownsResize) ||
                collapsedBottomStrip;
            DUCT_TRY(
                DrawSplitterHit(context, rect, splitterId, isLeftRight, disabled,
                                ResizeTarget{ShellSplitterTarget{.splitter = splitter.splitter}},
                                hoverColor, activeColor));
        }
    }
    if (context.desc.feedback.IsResizeGestureActive() && context.input.primaryPointerDown &&
        !context.input.primaryPointerPressed) {
        context.result.intents.emplace_back(MoveResizeIntent{
            .pointer = {.x = context.input.pointerPosition.x, .y = context.input.pointerPosition.y},
            .acceptedRevision = context.desc.revision,
            .geometryGeneration = context.desc.geometryGeneration,
        });
    }
    if (context.desc.feedback.IsResizeGestureActive() && context.input.primaryPointerReleased) {
        context.result.intents.emplace_back(
            ReleaseResizeIntent{.acceptedRevision = context.desc.revision});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawDockDirectionBar(dgui::Canvas& canvas, const dgui::Rect& inner,
                                        SceneDockPlacement placement, dgui::Color color, float bar)
    -> Result<void> {
    dgui::Rect barRect = inner;
    switch (placement) {
    case SceneDockPlacement::Left:
        barRect.max.x = inner.min.x + bar;
        break;
    case SceneDockPlacement::Right:
        barRect.min.x = inner.max.x - bar;
        break;
    case SceneDockPlacement::Top:
        barRect.max.y = inner.min.y + bar;
        break;
    case SceneDockPlacement::Bottom:
        barRect.min.y = inner.max.y - bar;
        break;
    case SceneDockPlacement::Tab: {
        const float centerX = (inner.min.x + inner.max.x) * 0.5F;
        const float centerY = (inner.min.y + inner.max.y) * 0.5F;
        barRect = {
            .min = {.x = centerX - bar * 0.5F, .y = centerY - bar * 0.5F},
            .max = {.x = centerX + bar * 0.5F, .y = centerY + bar * 0.5F},
        };
        break;
    }
    }
    if (barRect.max.x <= barRect.min.x || barRect.max.y <= barRect.min.y) {
        return Result<void>::Ok();
    }
    return canvas.AddRectFilled(barRect.min, barRect.max, color);
}

[[nodiscard]] auto DrawDockTargets(const CompositionContext& context) -> Result<void> {
    if (context.desc.host != context.desc.pointerHost) {
        return Result<void>::Ok();
    }
    const auto* paneGesture = context.desc.feedback.PaneTabGesture();
    const auto* groupGesture = context.desc.feedback.PaneGroupDragGesture();
    const std::vector<DockTargetGeometry>* dockTargets = nullptr;
    const std::optional<SceneDockTarget>* highlightedTarget = nullptr;
    if (paneGesture != nullptr && paneGesture->state == GestureState::Dragging) {
        dockTargets = &paneGesture->dockTargets;
        highlightedTarget = &paneGesture->highlightedTarget;
    } else if (groupGesture != nullptr && groupGesture->state == GestureState::Dragging) {
        dockTargets = &groupGesture->dockTargets;
        highlightedTarget = &groupGesture->highlightedTarget;
    }
    if (dockTargets == nullptr) {
        return Result<void>::Ok();
    }
    const float scale = context.desc.uiScale.Value();
    const float rounding = kDockTargetRounding * scale;
    const float inset = kDockTargetInnerInset * scale;
    const float border = 1.0F * scale;
    DUCT_TRY_ASSIGN(const auto raised,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::SurfaceRaised));
    DUCT_TRY_ASSIGN(const auto idleBorder,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::Border));
    DUCT_TRY_ASSIGN(const auto accent,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::Accent));
    DUCT_TRY_ASSIGN(const auto primary,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(const auto secondary,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(const auto disabled,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::TextDisabled));

    for (const auto& target : *dockTargets) {
        if (!IsFiniteNonEmptyRect(target.visibleRect)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Workspace dock target geometry is invalid",
                                     ErrorSubsystem::Editor);
        }
        const bool highlighted = target.enabled && highlightedTarget->has_value() &&
                                 **highlightedTarget == target.target;
        const auto* edge = std::get_if<SceneDockEdgeTarget>(&target.target);
        const bool outer = edge != nullptr && edge->scope == SceneDockScope::Outer;
        const float bar = (outer ? kOuterDockDirectionBar : kLocalDockDirectionBar) * scale;
        const auto rect = ToDguiRect(target.visibleRect);
        const auto fill = highlighted      ? dgui::WithAlpha(accent, kDockPreviewFillAlpha)
                          : target.enabled ? raised
                                           : dgui::WithAlpha(raised, kDisabledDockTargetAlpha);
        const auto stroke = highlighted ? accent : target.enabled ? idleBorder : disabled;
        const auto glyph = highlighted ? primary : target.enabled ? secondary : disabled;
        DUCT_TRY(context.foregroundCanvas.AddRectFilled(rect.min, rect.max, fill, rounding));
        DUCT_TRY(context.foregroundCanvas.AddRect(rect.min, rect.max, stroke, rounding, border));
        const dgui::Rect inner{
            .min = {.x = rect.min.x + inset, .y = rect.min.y + inset},
            .max = {.x = rect.max.x - inset, .y = rect.max.y - inset},
        };
        if (inner.max.x > inner.min.x && inner.max.y > inner.min.y) {
            const float innerBorder = outer ? border * 2.0F : border;
            DUCT_TRY(
                context.foregroundCanvas.AddRect(inner.min, inner.max, glyph, 0.0F, innerBorder));
            const auto placement = DockPlacement(target.target);
            if (!placement.has_value()) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Workspace dock target placement is invalid",
                                         ErrorSubsystem::Editor);
            }
            DUCT_TRY(DrawDockDirectionBar(context.foregroundCanvas, inner, *placement, glyph, bar));
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawBottomStripCoverageTargets(const CompositionContext& context)
    -> Result<void> {
    if (!context.desc.productShell || context.desc.host != context.desc.pointerHost) {
        return Result<void>::Ok();
    }
    const auto* gesture = context.desc.feedback.BottomStripSpanGesture();
    if (gesture == nullptr || gesture->state != GestureState::Dragging) {
        return Result<void>::Ok();
    }
    const float scale = context.desc.uiScale.Value();
    const float rounding = kDockTargetRounding * scale;
    const float inset = kDockTargetInnerInset * scale;
    const float border = 1.0F * scale;
    const float coverageHeight = 5.0F * scale;
    DUCT_TRY_ASSIGN(const auto raised,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::SurfaceRaised));
    DUCT_TRY_ASSIGN(const auto idleBorder,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::Border));
    DUCT_TRY_ASSIGN(const auto accent,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::Accent));
    DUCT_TRY_ASSIGN(const auto idleGlyph,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(const auto disabled,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::TextDisabled));

    for (const auto& target : gesture->targets) {
        if (!IsFiniteNonEmptyRect(target.visibleRect)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Bottom Strip coverage target geometry is invalid",
                                     ErrorSubsystem::Editor);
        }
        const bool highlighted = target.enabled && gesture->highlightedCoverage == target.coverage;
        const auto borderColor = target.enabled ? (highlighted ? accent : idleBorder) : disabled;
        const auto rect = ToDguiRect(target.visibleRect);
        DUCT_TRY(context.foregroundCanvas.AddRectFilled(
            rect.min, rect.max,
            highlighted ? dgui::WithAlpha(accent, kDockPreviewFillAlpha) : raised, rounding));
        DUCT_TRY(
            context.foregroundCanvas.AddRect(rect.min, rect.max, borderColor, rounding, border));
        const dgui::Rect inner{
            .min = {.x = rect.min.x + inset, .y = rect.min.y + inset},
            .max = {.x = rect.max.x - inset, .y = rect.max.y - inset},
        };
        const auto glyph = target.enabled ? (highlighted ? accent : idleGlyph) : disabled;
        DUCT_TRY(context.foregroundCanvas.AddRect(inner.min, inner.max, glyph, 0.0F, border));
        const float third = (inner.max.x - inner.min.x) / 3.0F;
        const bool includeLeft = target.coverage == BottomStripCoverage::LeftAndMain ||
                                 target.coverage == BottomStripCoverage::Full;
        const bool includeRight = target.coverage == BottomStripCoverage::MainAndRight ||
                                  target.coverage == BottomStripCoverage::Full;
        const float first = includeLeft ? 0.0F : 1.0F;
        const float last = includeRight ? 3.0F : 2.0F;
        DUCT_TRY(context.foregroundCanvas.AddRectFilled(
            {.x = inner.min.x + third * first, .y = inner.max.y - coverageHeight},
            {.x = inner.min.x + third * last, .y = inner.max.y}, glyph));
    }
    return Result<void>::Ok();
}

struct BottomStripControlVisual {
    dgui::Rect rect;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorBottomStripSpan;
    ui_theme::ColorRole pressedSurfaceRole = ui_theme::ColorRole::SurfaceActive;
    bool pressed = false;
};

[[nodiscard]] auto DrawBottomStripControl(CompositionContext& context,
                                          const dgui::InteractionResult& interaction,
                                          const BottomStripControlVisual& visual) -> Result<void> {
    if (visual.rect.Width() <= 0.0F || visual.rect.Height() <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Bottom Strip control requires a positive Tab-row rectangle",
                                 ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(const auto raisedHover,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::SurfaceRaisedHover));
    DUCT_TRY_ASSIGN(const auto pressedSurface,
                    context.dguiContext.ResolveColor(visual.pressedSurfaceRole));
    DUCT_TRY_ASSIGN(const auto idleGlyph,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(const auto pressedGlyph,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::TextPrimary));

    const float scale = context.desc.uiScale.Value();
    const float rounding = kBottomStripControlRounding * scale;
    if (visual.pressed) {
        DUCT_TRY(context.canvas.AddRectFilled(visual.rect.min, visual.rect.max, pressedSurface,
                                              rounding, dgui::RectRoundedCorners::Top));
    } else if (interaction.hovered) {
        DUCT_TRY(context.canvas.AddRectFilled(visual.rect.min, visual.rect.max, raisedHover,
                                              rounding, dgui::RectRoundedCorners::Top));
    }

    const auto glyph = visual.pressed ? pressedGlyph : idleGlyph;
    const float iconExtent = kBottomStripControlIconCanvas * scale;
    const float iconX = (visual.rect.min.x + visual.rect.max.x - iconExtent) * 0.5F;
    const float iconY = (visual.rect.min.y + visual.rect.max.y - iconExtent) * 0.5F;
    return context.canvas.AddIcon(visual.icon, {.x = iconX, .y = iconY},
                                  {.x = iconX + iconExtent, .y = iconY + iconExtent}, glyph);
}

[[nodiscard]] auto DrawBottomStripSpanGrip(CompositionContext& context) -> Result<void> {
    if (!context.desc.geometry.scopes.bottomStrip.has_value() ||
        !context.desc.geometry.scopes.bottomStripSpanGrip.has_value()) {
        return Result<void>::Ok();
    }
    const float scale = context.desc.uiScale.Value();
    const auto& gripAnchor = *context.desc.geometry.scopes.bottomStripSpanGrip;
    const auto grip = ToDguiRect(gripAnchor);
    DUCT_TRY_ASSIGN(auto interaction,
                    context.canvas.HitTarget({
                        .id = {.value = "editor.workspace.bottom_strip.span_grip"},
                        .rect = grip,
                        .disabled = !context.desc.interactionEnabled ||
                                    context.desc.feedback.IsPaneTabGestureActive() ||
                                    context.desc.feedback.IsPaneGroupDragGestureActive(),
                    }));
    const bool gestureActive = context.desc.feedback.IsBottomStripSpanGestureActive();
    const bool pressed = interaction.active || gestureActive;
    DUCT_TRY(DrawBottomStripControl(context, interaction,
                                    {.rect = grip,
                                     .icon = ui_theme::EditorIconRole::EditorBottomStripSpan,
                                     .pressedSurfaceRole = ui_theme::ColorRole::Accent,
                                     .pressed = pressed}));

    if (interaction.active && context.input.primaryPointerPressed) {
        context.result.intents.emplace_back(PressBottomStripSpanGripIntent{
            .pointer = {.x = context.input.pointerPosition.x, .y = context.input.pointerPosition.y},
            .dragThreshold = 6.0F * scale,
            .baseRevision = context.desc.revision,
        });
    }
    if (gestureActive &&
        (context.input.primaryPointerDown || context.input.primaryPointerReleased)) {
        context.bottomStripSpanMove = MoveBottomStripSpanGripIntent{
            .pointer = {.x = context.input.pointerPosition.x, .y = context.input.pointerPosition.y},
            .acceptedRevision = context.desc.revision,
            .frameDeltaSeconds = context.desc.frameDeltaSeconds,
        };
    }
    if (gestureActive && context.input.primaryPointerReleased) {
        context.bottomStripSpanRelease = ReleaseBottomStripSpanGripIntent{
            .baseRevision = context.desc.revision,
        };
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawBottomStripCollapse(CompositionContext& context) -> Result<void> {
    if (!context.desc.geometry.scopes.bottomStrip.has_value() ||
        !context.desc.geometry.scopes.bottomStripCollapse.has_value()) {
        return Result<void>::Ok();
    }
    const auto& controlAnchor = *context.desc.geometry.scopes.bottomStripCollapse;
    const auto control = ToDguiRect(controlAnchor);
    DUCT_TRY_ASSIGN(auto interaction,
                    context.canvas.HitTarget({
                        .id = {.value = "editor.workspace.bottom_strip.collapse"},
                        .rect = control,
                        .disabled = !context.desc.interactionEnabled ||
                                    context.desc.feedback.IsWorkspaceGestureActive(),
                    }));
    const auto icon = BottomStripIsCollapsed(context.desc.acceptedState)
                          ? ui_theme::EditorIconRole::EditorChevronUp
                          : ui_theme::EditorIconRole::EditorChevronDown;
    DUCT_TRY(DrawBottomStripControl(context, interaction,
                                    {.rect = control,
                                     .icon = icon,
                                     .pressedSurfaceRole = ui_theme::ColorRole::SurfaceActive,
                                     .pressed = interaction.active}));
    if (interaction.active && context.input.primaryPointerPressed &&
        context.desc.interactionEnabled) {
        context.result.intents.emplace_back(SetBottomStripCollapsedIntent{
            .collapsed = !BottomStripIsCollapsed(context.desc.acceptedState),
            .baseRevision = context.desc.revision,
            .geometryGeneration = context.desc.geometryGeneration,
            .sizeTier = context.desc.sizeTier,
        });
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawDockPreview(const CompositionContext& context) -> Result<void> {
    if (context.desc.host != context.desc.pointerHost) {
        return Result<void>::Ok();
    }
    const auto* paneGesture = context.desc.feedback.PaneTabGesture();
    const auto* spanGesture = context.desc.feedback.BottomStripSpanGesture();
    const auto* groupGesture = context.desc.feedback.PaneGroupDragGesture();
    const auto* preview =
        paneGesture != nullptr && paneGesture->preview.has_value()     ? &*paneGesture->preview
        : spanGesture != nullptr && spanGesture->preview.has_value()   ? &*spanGesture->preview
        : groupGesture != nullptr && groupGesture->preview.has_value() ? &*groupGesture->preview
                                                                       : nullptr;
    if (preview == nullptr) {
        return Result<void>::Ok();
    }
    const float scale = context.desc.uiScale.Value();
    const float border = 1.0F * scale;
    DUCT_TRY_ASSIGN(const auto accent,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::Accent));
    const auto fill = dgui::WithAlpha(accent, kDockPreviewFillAlpha);

    if (!IsFiniteNonEmptyRect(preview->incomingRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace dock preview incoming rectangle is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (!IsFiniteNonEmptyRect(preview->affectedRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace dock preview affected rectangle is invalid",
                                 ErrorSubsystem::Editor);
    }
    std::optional<dgui::WindowScope> overflowPreview;
    std::optional<dgui::Canvas> overflowCanvas;
    auto* canvas = &context.foregroundCanvas;
    if (context.desc.host.kind == HostKind::Floating) {
        const auto host =
            std::ranges::find(context.desc.geometry.floatingHosts, context.desc.host.floatingWindow,
                              &FloatingHostGeometry::window);
        const auto& rect = preview->affectedRect;
        if (host != context.desc.geometry.floatingHosts.end() &&
            (rect.x < host->contentRect.x || rect.y < host->contentRect.y ||
             rect.x + rect.width > host->contentRect.x + host->contentRect.width ||
             rect.y + rect.height > host->contentRect.y + host->contentRect.height)) {
            // The proposed host may grow beyond its current native framebuffer.
            // Reuse the non-interactive desktop preview rather than clipping the result.
            const auto id = "editor.workspace.dock-preview." +
                            std::to_string(context.desc.host.floatingWindow.Value());
            DUCT_TRY_ASSIGN(auto scope, dgui::WindowScope::BeginPointerPreview(
                                            context.desc.frame, id, ToDguiRect(rect)));
            overflowPreview.emplace(std::move(scope));
            DUCT_TRY_ASSIGN(auto created, dgui::Canvas::Create(context.desc.frame));
            overflowCanvas.emplace(std::move(created));
            canvas = &*overflowCanvas;
        }
    }
    const auto incoming = ToDguiRect(preview->incomingRect);
    DUCT_TRY(canvas->AddRectFilled(incoming.min, incoming.max, fill));
    if (preview->bottomStripRect.has_value()) {
        if (!IsFiniteNonEmptyRect(*preview->bottomStripRect)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Workspace dock preview Bottom Strip rectangle is invalid",
                                     ErrorSubsystem::Editor);
        }
        const auto bottom = ToDguiRect(*preview->bottomStripRect);
        DUCT_TRY(canvas->AddRectFilled(bottom.min, bottom.max, fill));
        DUCT_TRY(canvas->AddRect(bottom.min, bottom.max, accent, 0.0F, border));
    }
    for (const auto& neighbor : preview->neighborRects) {
        if (!IsFiniteNonEmptyRect(neighbor)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Workspace dock preview neighbor rectangle is invalid",
                                     ErrorSubsystem::Editor);
        }
    }
    const auto affected = ToDguiRect(preview->affectedRect);
    DUCT_TRY(canvas->AddRect(affected.min, affected.max, accent, 0.0F, border));
    if (!preview->splitterRects.empty() && !preview->splitterAxis.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace dock preview splitter axis is missing",
                                 ErrorSubsystem::Editor);
    }
    for (const auto& splitter : preview->splitterRects) {
        if (!IsFiniteNonEmptyRect(splitter)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Workspace dock preview splitter rectangle is invalid",
                                     ErrorSubsystem::Editor);
        }
        auto line = ToDguiRect(splitter);
        if (*preview->splitterAxis == SplitAxis::LeftRight) {
            const float center = (line.min.x + line.max.x) * 0.5F;
            line.min.x = center - border * 0.5F;
            line.max.x = center + border * 0.5F;
        } else {
            const float center = (line.min.y + line.max.y) * 0.5F;
            line.min.y = center - border * 0.5F;
            line.max.y = center + border * 0.5F;
        }
        DUCT_TRY(canvas->AddRectFilled(line.min, line.max, accent));
    }
    if (overflowPreview.has_value()) {
        DUCT_TRY(overflowPreview->End());
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawToolStationBackdrop(const CompositionContext& context) -> Result<void> {
    if (!context.desc.geometry.scopes.toolStation.has_value()) {
        return Result<void>::Ok();
    }
    if (!IsFiniteNonEmptyRect(*context.desc.geometry.scopes.toolStation)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace Tool Station geometry is invalid",
                                 ErrorSubsystem::Editor);
    }
    const auto rect = ToDguiRect(*context.desc.geometry.scopes.toolStation);
    return context.canvas.AddRectFilled(rect.min, rect.max, context.workspaceBackdrop);
}

} // namespace

auto ComposeFrame(const FrameDesc& desc) -> Result<FrameResult> {
    if (!desc.frame.IsActive() || desc.geometryGeneration == 0 || desc.roots.empty() ||
        !std::isfinite(desc.frameDeltaSeconds) || desc.frameDeltaSeconds <= 0.0F ||
        !IsFiniteNonEmptyRect(desc.geometry.scopes.workspace)) {
        return Result<FrameResult>::Err(
            ErrorCode::InvalidData,
            "Workspace composition requires an active frame, solved geometry, and valid scale",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto frameLayoutScale, desc.frame.Context().LayoutScale());
    if (frameLayoutScale != desc.uiScale || desc.geometry.uiScale != desc.uiScale) {
        return Result<FrameResult>::Err(
            ErrorCode::InvalidData,
            "Workspace composition scale must match the active DGUI frame and solved geometry",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateAcceptedState(desc.acceptedState, desc.paneRegistry));
    const auto& dguiContext = desc.frame.Context();
    if (!dguiContext.IsActive()) {
        return Result<FrameResult>::Err(ErrorCode::InvalidData,
                                        "Workspace composition requires an active UI theme",
                                        ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto workspaceBackdrop,
                    dguiContext.ResolveColor(ui_theme::ColorRole::SurfaceCanvas));
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(desc.frame));
    DUCT_TRY_ASSIGN(auto foregroundCanvas,
                    dgui::Canvas::Create(desc.frame, dgui::CanvasLayer::Foreground));
    FrameResult result;
    CompositionContext context{
        .desc = desc,
        .canvas = canvas,
        .foregroundCanvas = foregroundCanvas,
        .dguiContext = dguiContext,
        .input = desc.input,
        .result = result,
        .workspaceBackdrop = workspaceBackdrop,
    };
    if (desc.productShell) {
        DUCT_TRY(DrawToolStationBackdrop(context));
    }
    for (const auto root : desc.roots) {
        DUCT_TRY(DrawNode(context, root));
    }
    if (desc.productShell) {
        DUCT_TRY(DrawBottomStripSpanGrip(context));
        DUCT_TRY(DrawBottomStripCollapse(context));
    }
    DUCT_TRY(DrawSplitters(context));
    DUCT_TRY(DrawDockPreview(context));
    DUCT_TRY(DrawDockTargets(context));
    DUCT_TRY(DrawBottomStripCoverageTargets(context));
    if (context.paneTabMove.has_value()) {
        result.intents.emplace_back(*context.paneTabMove);
    }
    if (context.paneTabRelease.has_value()) {
        result.intents.emplace_back(*context.paneTabRelease);
    }
    if (context.paneGroupDragMove.has_value()) {
        result.intents.emplace_back(*context.paneGroupDragMove);
    }
    if (context.paneGroupDragRelease.has_value()) {
        result.intents.emplace_back(*context.paneGroupDragRelease);
    }
    if (context.bottomStripSpanMove.has_value()) {
        result.intents.emplace_back(*context.bottomStripSpanMove);
    }
    if (context.bottomStripSpanRelease.has_value()) {
        result.intents.emplace_back(*context.bottomStripSpanRelease);
    }
    return Result<FrameResult>::Ok(std::move(result));
}

} // namespace duct::editor::workspace
