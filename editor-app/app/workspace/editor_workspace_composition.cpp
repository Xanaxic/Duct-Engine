#include "editor_workspace_composition.h"

#include "editor_pane_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/editor_widgets/duct_dock_tab_style.h"
#include "engine/ui/editor_widgets/duct_tab.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

namespace duct::editor {

namespace {

constexpr float kDockTargetRounding = 5.0F;
constexpr float kDockTargetHaloExpansion = 2.0F;
constexpr float kDockTargetInnerInset = 7.0F;
constexpr float kDockTargetDirectionInset = 8.0F;
constexpr float kDockTargetDirectionThickness = 5.0F;
constexpr float kDockTargetShadowOffset = 2.0F;
constexpr float kSplitterHoverThickness = 1.0F;
constexpr float kSplitterActiveThickness = 2.0F;

template <typename T> [[nodiscard]] auto CompositionError(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto ToDguiRect(const EditorWorkspaceLogicalRect& rect) noexcept -> dgui::DguiRect {
    return {
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

[[nodiscard]] auto IsFiniteNonEmptyRect(const EditorWorkspaceLogicalRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width > 0.0F && rect.height > 0.0F;
}

[[nodiscard]] auto ContainsPoint(const EditorWorkspaceLogicalRect& rect,
                                 dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
           point.y < rect.y + rect.height;
}

[[nodiscard]] constexpr auto HasCapability(EditorPaneCapabilities capabilities,
                                           EditorPaneCapabilities required) noexcept -> bool {
    return (static_cast<std::uint8_t>(capabilities) & static_cast<std::uint8_t>(required)) != 0U;
}

[[nodiscard]] auto DockPlacementName(SceneDockPlacement placement) noexcept -> std::string_view {
    switch (placement) {
    case SceneDockPlacement::Tab:
        return "tab";
    case SceneDockPlacement::Left:
        return "left";
    case SceneDockPlacement::Right:
        return "right";
    case SceneDockPlacement::Top:
        return "top";
    case SceneDockPlacement::Bottom:
        return "bottom";
    }
    return {};
}

[[nodiscard]] auto DockTargetId(const SceneDockTarget& target) -> std::string {
    return std::visit(
        [](const auto& value) {
            using Target = std::decay_t<decltype(value)>;
            std::string id = "editor.workspace.dock_target.";
            if constexpr (std::is_same_v<Target, SceneDockPaneLeafTarget>) {
                id += "pane." + std::to_string(value.paneGroup.Value());
            } else if constexpr (std::is_same_v<Target, SceneDockViewportTarget>) {
                id += "viewport";
            } else if constexpr (std::is_same_v<Target, SceneDockMainWorkAreaTarget>) {
                id += "main_work_area";
            } else {
                id += "workspace";
            }
            id += ".";
            id += DockPlacementName(value.placement);
            return id;
        },
        target);
}

[[nodiscard]] auto DockTargetPlacement(const SceneDockTarget& target) noexcept
    -> SceneDockPlacement {
    return std::visit([](const auto& value) { return value.placement; }, target);
}

[[nodiscard]] auto FindNode(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId nodeId)
    -> const EditorWorkspaceNode* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), nodeId, &EditorWorkspaceNode::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] auto FindNodeGeometry(const EditorWorkspaceGeometry& geometry,
                                    EditorWorkspaceNodeId nodeId)
    -> const EditorWorkspaceNodeGeometry* {
    const auto found =
        std::ranges::find(geometry.tree.nodes, nodeId, &EditorWorkspaceNodeGeometry::nodeId);
    return found == geometry.tree.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto ResolveColor(const ui_theme::UiThemeRuntimeStore& theme,
                                ui_theme::UiColorRole role) -> Result<dgui::DguiColor> {
    DUCT_TRY_ASSIGN(auto color, ui_theme::TryColor(theme, role));
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(color));
}

struct CompositionContext {
    const EditorWorkspaceFrameDesc& desc;
    dgui::DguiCanvas& canvas;
    dgui::DguiCanvas& foregroundCanvas;
    const ui_theme::UiThemeRuntimeStore& theme;
    const editor_widgets::DuctDockTabStyle& tabStyle;
    const dgui::DguiInputState& input;
    EditorWorkspaceFrameResult& result;
    dgui::DguiColor workspaceBackdrop = 0;
};

struct PaneTabPresentation {
    const EditorPaneDescriptor* descriptor = nullptr;
    EditorSurfaceAvailability availability{};
    float width = 0.0F;
};

struct PaneTabStripPresentation {
    std::vector<PaneTabPresentation> tabs;
    float interTabGap = 0.0F;
};

[[nodiscard]] auto BuildPaneTabPresentations(const CompositionContext& context,
                                             const EditorWorkspacePaneGroup& group,
                                             float availableWidth)
    -> Result<PaneTabStripPresentation> {
    DUCT_TRY_ASSIGN(auto ellipsisSize, context.canvas.MeasureText(context.tabStyle.font, "…"));
    const float fixedContentWidth = context.tabStyle.horizontalPadding * 2.0F +
                                    context.tabStyle.iconSize + context.tabStyle.iconLabelGap;
    const float minimumTabWidth = std::ceil(fixedContentWidth + ellipsisSize.x);
    float preferredTabsWidth = 0.0F;
    std::vector<PaneTabPresentation> tabs;
    tabs.reserve(group.tabs.size());
    for (const auto& pane : group.tabs) {
        DUCT_TRY_ASSIGN(auto descriptorResult, context.desc.paneRegistry.Find(pane));
        const auto& descriptor = descriptorResult.get();
        DUCT_TRY_ASSIGN(auto availability,
                        descriptor.provider->EvaluateAvailability(
                            {.frameSerial = context.desc.frame.HostToken().Serial()}));
        DUCT_TRY(ValidateEditorSurfaceAvailability(availability));
        DUCT_TRY_ASSIGN(auto titleSize,
                        context.canvas.MeasureText(context.tabStyle.font, descriptor.title));
        const float preferredWidth = std::ceil(fixedContentWidth + titleSize.x);
        preferredTabsWidth += preferredWidth;
        tabs.push_back({
            .descriptor = &descriptor,
            .availability = availability,
            .width = preferredWidth,
        });
    }

    const float tabCount = static_cast<float>(tabs.size());
    const float minimumTabsWidth = minimumTabWidth * tabCount;
    float interTabGap = 0.0F;
    if (tabs.size() > 1U && availableWidth > minimumTabsWidth) {
        const float gapCount = static_cast<float>(tabs.size() - 1U);
        interTabGap =
            std::min(context.tabStyle.interTabGap, (availableWidth - minimumTabsWidth) / gapCount);
    }
    const float tabWidthBudget =
        availableWidth - interTabGap * static_cast<float>(tabs.size() - 1U);

    if (preferredTabsWidth > tabWidthBudget && tabWidthBudget <= minimumTabsWidth) {
        const float width = tabWidthBudget / tabCount;
        for (auto& tab : tabs) {
            tab.width = width;
        }
    } else if (preferredTabsWidth > tabWidthBudget) {
        const float remainingWidth = tabWidthBudget - minimumTabsWidth;
        const float expandableWidth = preferredTabsWidth - minimumTabsWidth;
        for (auto& tab : tabs) {
            tab.width =
                minimumTabWidth + (tab.width - minimumTabWidth) * remainingWidth / expandableWidth;
        }
    }
    return Result<PaneTabStripPresentation>::Ok({
        .tabs = std::move(tabs),
        .interTabGap = interTabGap,
    });
}

struct DockFeedbackStyle {
    dgui::DguiColor shell = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor glyph = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor glyphOnAccent = 0;
};

[[nodiscard]] auto DrawUnavailablePane(const CompositionContext& context,
                                       const EditorWorkspaceLogicalRect& contentRect,
                                       EditorSurfaceAvailability availability) -> Result<void> {
    DUCT_TRY_ASSIGN(auto titleFont,
                    ui_theme::TryFont(context.theme, ui_theme::UiFontRole::PanelTitle));
    DUCT_TRY_ASSIGN(auto bodyFont, ui_theme::TryFont(context.theme, ui_theme::UiFontRole::Body));
    DUCT_TRY_ASSIGN(auto background,
                    ResolveColor(context.theme, ui_theme::UiColorRole::SurfaceInset));
    DUCT_TRY_ASSIGN(auto titleColor,
                    ResolveColor(context.theme, ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto reasonColor,
                    ResolveColor(context.theme, ui_theme::UiColorRole::TextSecondary));
    return DrawEditorUnavailableSurface(context.canvas, {.rect = ToDguiRect(contentRect),
                                                         .availability = availability,
                                                         .titleFont = titleFont,
                                                         .bodyFont = bodyFont,
                                                         .background = background,
                                                         .titleColor = titleColor,
                                                         .reasonColor = reasonColor,
                                                         .uiScale = context.desc.uiScale});
}

[[nodiscard]] auto DrawPaneContent(const CompositionContext& context,
                                   const EditorPaneDescriptor& descriptor,
                                   const EditorWorkspaceLogicalRect& contentRect,
                                   EditorSurfaceAvailability availability) -> Result<void> {
    if (availability.state == EditorSurfaceAvailabilityState::Unavailable) {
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
        .presentation = {},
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
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawPaneGroup(const CompositionContext& context, EditorWorkspaceNodeId nodeId,
                                 const EditorWorkspacePaneGroup& group,
                                 const EditorWorkspaceLogicalRect& groupRect) -> Result<void> {
    if (group.tabs.empty() || groupRect.height <= context.tabStyle.tabHeight) {
        return CompositionError<void>(
            "Workspace Pane group requires room for its Tab strip and content");
    }

    const EditorWorkspaceLogicalRect stripRect{
        .x = groupRect.x,
        .y = groupRect.y,
        .width = groupRect.width,
        .height = context.tabStyle.tabHeight,
    };
    const auto dguiStripRect = ToDguiRect(stripRect);
    DUCT_TRY_ASSIGN(auto tabStrip,
                    BuildPaneTabPresentations(context, group, dguiStripRect.Width()));

    DUCT_TRY_ASSIGN(auto backdrop, ResolveColor(context.theme, context.tabStyle.backdropRole));
    DUCT_TRY(context.canvas.AddRectFilled(dguiStripRect.min, dguiStripRect.max, backdrop));

    EditorSurfaceAvailability activeAvailability{};
    const EditorPaneDescriptor* activeDescriptor = nullptr;
    float tabX = stripRect.x;
    for (std::size_t index = 0; index < group.tabs.size(); ++index) {
        const auto& pane = group.tabs[index];
        const auto& descriptor = *tabStrip.tabs[index].descriptor;
        const auto availability = tabStrip.tabs[index].availability;

        const bool active = pane == group.activePane;
        if (active) {
            activeDescriptor = &descriptor;
            activeAvailability = availability;
        }
        const float nextTabX = tabX + tabStrip.tabs[index].width;
        const float labelWidth =
            std::max(0.0F, tabStrip.tabs[index].width - context.tabStyle.horizontalPadding * 2.0F -
                               context.tabStyle.iconSize - context.tabStyle.iconLabelGap);
        DUCT_TRY_ASSIGN(auto label,
                        context.canvas.ElideText(context.tabStyle.font, descriptor.title,
                                                 labelWidth, dgui::DguiTextElideMode::End));
        const std::string_view visibleLabel =
            label.text.empty() ? std::string_view{"…"} : std::string_view{label.text};
        const std::string tabId = "editor.workspace.pane_tab." + std::to_string(nodeId.Value()) +
                                  "." + descriptor.stableKey.value;
        DUCT_TRY_ASSIGN(auto clip,
                        context.canvas.BeginClipScope(
                            {.min = {.x = tabX, .y = stripRect.y},
                             .max = {.x = nextTabX, .y = stripRect.y + stripRect.height}}));
        const bool canInteract = context.desc.interactionEnabled;
        const bool canBeginDock =
            canInteract && active &&
            HasCapability(descriptor.capabilities, EditorPaneCapabilities::Tab);
        DUCT_TRY_ASSIGN(auto tab,
                        editor_widgets::DuctTab(
                            context.desc.frame.Context(), context.canvas,
                            {.id = {.value = tabId},
                             .rect = {.min = {.x = tabX, .y = stripRect.y},
                                      .max = {.x = nextTabX, .y = stripRect.y + stripRect.height}},
                             .label = visibleLabel,
                             .kind = editor_widgets::DuctTabKind::Pane,
                             .fontRole = ui_theme::UiFontRole::Body,
                             .icon = descriptor.icon,
                             .selected = active,
                             .interactionEnabled = canInteract,
                             .scale = context.desc.uiScale}));
        if (!active && canInteract && context.input.primaryPointerPressed &&
            tab.interaction.active) {
            context.result.intents.emplace_back(EditorActivatePaneTabIntent{
                .paneGroup = nodeId,
                .pane = pane,
                .baseRevision = context.desc.revision,
            });
        } else if (canBeginDock && context.input.primaryPointerPressed && tab.interaction.active) {
            context.result.intents.emplace_back(EditorBeginPaneDockIntent{
                .pane = pane,
                .sourcePaneGroup = nodeId,
                .baseRevision = context.desc.revision,
            });
        }
        DUCT_TRY(clip.End());
        tabX = nextTabX + tabStrip.interTabGap;
    }

    if (activeDescriptor == nullptr) {
        return CompositionError<void>("Workspace Pane group has no active Pane descriptor");
    }
    const EditorWorkspaceLogicalRect contentRect{
        .x = groupRect.x,
        .y = groupRect.y + stripRect.height,
        .width = groupRect.width,
        .height = groupRect.height - stripRect.height,
    };
    return DrawPaneContent(context, *activeDescriptor, contentRect, activeAvailability);
}

[[nodiscard]] auto DrawWorkspaceNode(const CompositionContext& context,
                                     EditorWorkspaceNodeId nodeId) -> Result<void> {
    const auto* node = FindNode(context.desc.acceptedState.layout, nodeId);
    const auto* geometry = FindNodeGeometry(context.desc.geometry, nodeId);
    if (node == nullptr || geometry == nullptr || !IsFiniteNonEmptyRect(geometry->rect)) {
        return CompositionError<void>(
            "Workspace composition requires solved geometry for each node");
    }
    if (std::holds_alternative<EditorWorkspaceViewportLeaf>(node->content)) {
        return Result<void>::Ok();
    }
    if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node->content)) {
        return DrawPaneGroup(context, nodeId, *group, geometry->rect);
    }
    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr) {
        return CompositionError<void>("Workspace node content is invalid");
    }
    DUCT_TRY(DrawWorkspaceNode(context, split->first));
    return DrawWorkspaceNode(context, split->second);
}

[[nodiscard]] auto DrawSplitters(const CompositionContext& context) -> Result<void> {
    DUCT_TRY_ASSIGN(auto hoverColor,
                    ResolveColor(context.theme, ui_theme::UiColorRole::BorderStrong));
    DUCT_TRY_ASSIGN(auto activeColor, ResolveColor(context.theme, ui_theme::UiColorRole::Accent));
    for (const auto& splitter : context.desc.geometry.tree.splitters) {
        if (!IsFiniteNonEmptyRect(splitter.rect)) {
            return CompositionError<void>("Workspace splitter geometry is invalid");
        }
        const auto* node = FindNode(context.desc.acceptedState.layout, splitter.splitNodeId);
        const auto* split =
            node == nullptr ? nullptr : std::get_if<EditorWorkspaceBinarySplit>(&node->content);
        if (split == nullptr) {
            return CompositionError<void>(
                "Workspace splitter geometry must identify a binary split");
        }
        const auto rect = ToDguiRect(splitter.rect);
        DUCT_TRY(context.canvas.AddRectFilled(rect.min, rect.max, context.workspaceBackdrop));
        const std::string splitterId =
            "editor.workspace.splitter." + std::to_string(splitter.splitNodeId.Value());
        DUCT_TRY_ASSIGN(auto interaction,
                        context.canvas.HitTarget({.id = {.value = splitterId},
                                                  .rect = rect,
                                                  .disabled = !context.desc.interactionEnabled}));
        if (interaction.hovered || interaction.active) {
            const bool isLeftRight = split->axis == EditorWorkspaceSplitAxis::LeftRight;
            if (!isLeftRight && split->axis != EditorWorkspaceSplitAxis::TopBottom) {
                return CompositionError<void>("Workspace splitter axis is invalid");
            }
            const auto cursorShape = isLeftRight ? dgui::DguiPointerCursorShape::ResizeEastWest
                                                 : dgui::DguiPointerCursorShape::ResizeNorthSouth;
            DUCT_TRY(dgui::SetPointerCursorShape(context.desc.frame.Context(), cursorShape));
            const float thickness =
                (interaction.active ? kSplitterActiveThickness : kSplitterHoverThickness) *
                context.desc.uiScale;
            const dgui::DguiVec2 center{.x = (rect.min.x + rect.max.x) * 0.5F,
                                        .y = (rect.min.y + rect.max.y) * 0.5F};
            dgui::DguiRect line;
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
        if (interaction.active && context.input.primaryPointerDown) {
            context.result.intents.emplace_back(EditorResizeWorkspaceSplitIntent{
                .splitNode = splitter.splitNodeId,
                .pointer = {.x = context.input.pointerPosition.x,
                            .y = context.input.pointerPosition.y},
                .acceptedRevision = context.desc.revision,
                .geometryGeneration = context.desc.geometryGeneration,
                .sizeTier = context.desc.sizeTier,
            });
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawToolStationBackdrop(const CompositionContext& context) -> Result<void> {
    if (!context.desc.geometry.scopes.toolStation.has_value()) {
        return Result<void>::Ok();
    }
    if (!IsFiniteNonEmptyRect(*context.desc.geometry.scopes.toolStation)) {
        return CompositionError<void>("Workspace Tool Station geometry is invalid");
    }
    const auto rect = ToDguiRect(*context.desc.geometry.scopes.toolStation);
    return context.canvas.AddRectFilled(rect.min, rect.max, context.workspaceBackdrop);
}

[[nodiscard]] auto ResolveDockDirectionRect(dgui::DguiRect visible,
                                            SceneDockPlacement placement) noexcept
    -> std::optional<dgui::DguiRect> {
    switch (placement) {
    case SceneDockPlacement::Tab:
        return std::nullopt;
    case SceneDockPlacement::Left:
        return dgui::DguiRect{
            .min = {.x = visible.min.x + kDockTargetDirectionInset,
                    .y = visible.min.y + kDockTargetDirectionInset},
            .max = {.x = visible.min.x + kDockTargetDirectionInset + kDockTargetDirectionThickness,
                    .y = visible.max.y - kDockTargetDirectionInset},
        };
    case SceneDockPlacement::Right:
        return dgui::DguiRect{
            .min = {.x = visible.max.x - kDockTargetDirectionInset - kDockTargetDirectionThickness,
                    .y = visible.min.y + kDockTargetDirectionInset},
            .max = {.x = visible.max.x - kDockTargetDirectionInset,
                    .y = visible.max.y - kDockTargetDirectionInset},
        };
    case SceneDockPlacement::Top:
        return dgui::DguiRect{
            .min = {.x = visible.min.x + kDockTargetDirectionInset,
                    .y = visible.min.y + kDockTargetDirectionInset},
            .max = {.x = visible.max.x - kDockTargetDirectionInset,
                    .y = visible.min.y + kDockTargetDirectionInset + kDockTargetDirectionThickness},
        };
    case SceneDockPlacement::Bottom:
        return dgui::DguiRect{
            .min = {.x = visible.min.x + kDockTargetDirectionInset,
                    .y = visible.max.y - kDockTargetDirectionInset - kDockTargetDirectionThickness},
            .max = {.x = visible.max.x - kDockTargetDirectionInset,
                    .y = visible.max.y - kDockTargetDirectionInset},
        };
    }
    return std::nullopt;
}

[[nodiscard]] auto DrawDockTargetGlyph(const CompositionContext& context,
                                       const DockFeedbackStyle& style,
                                       const EditorWorkspaceDockTargetGeometry& target,
                                       bool highlighted) -> Result<void> {
    const auto visible = ToDguiRect(target.visibleRect);
    const auto hit = ToDguiRect(target.hitRect);
    const std::string targetId = DockTargetId(target.target);
    DUCT_TRY_ASSIGN(auto interaction,
                    context.canvas.HitTarget({.id = {.value = targetId}, .rect = hit}));
    static_cast<void>(interaction);

    const dgui::DguiVec2 shadowMin{.x = visible.min.x,
                                   .y = visible.min.y + kDockTargetShadowOffset};
    const dgui::DguiVec2 shadowMax{.x = visible.max.x,
                                   .y = visible.max.y + kDockTargetShadowOffset};
    DUCT_TRY(context.foregroundCanvas.AddRectFilled(shadowMin, shadowMax,
                                                    dgui::WithAlpha(context.workspaceBackdrop, 120),
                                                    kDockTargetRounding));
    dgui::DguiColor shell = style.shell;
    dgui::DguiColor border = style.border;
    dgui::DguiColor glyph = style.glyph;
    if (highlighted) {
        DUCT_TRY(context.foregroundCanvas.AddRectFilled(
            {.x = visible.min.x - kDockTargetHaloExpansion,
             .y = visible.min.y - kDockTargetHaloExpansion},
            {.x = visible.max.x + kDockTargetHaloExpansion,
             .y = visible.max.y + kDockTargetHaloExpansion},
            dgui::WithAlpha(style.accent, 56), kDockTargetRounding + kDockTargetHaloExpansion));
        shell = dgui::WithAlpha(style.accent, 72);
        border = style.accent;
        glyph = style.glyphOnAccent;
    }
    DUCT_TRY(context.foregroundCanvas.AddRectFilled(visible.min, visible.max, shell,
                                                    kDockTargetRounding));
    DUCT_TRY(context.foregroundCanvas.AddRect(visible.min, visible.max, border, kDockTargetRounding,
                                              1.0F));

    const dgui::DguiRect inner{
        .min = {.x = visible.min.x + kDockTargetInnerInset,
                .y = visible.min.y + kDockTargetInnerInset},
        .max = {.x = visible.max.x - kDockTargetInnerInset,
                .y = visible.max.y - kDockTargetInnerInset},
    };
    DUCT_TRY(context.foregroundCanvas.AddRect(inner.min, inner.max, glyph, 2.0F, 1.0F));
    const auto direction = ResolveDockDirectionRect(visible, DockTargetPlacement(target.target));
    if (!direction.has_value()) {
        return Result<void>::Ok();
    }
    return context.foregroundCanvas.AddRectFilled(direction->min, direction->max, glyph);
}

[[nodiscard]] auto DrawDockFeedback(const CompositionContext& context) -> Result<void> {
    const auto& highlighted = context.desc.dockFeedback.HighlightedTarget();
    const auto& preview = context.desc.dockFeedback.PreviewRect();
    if (highlighted.has_value() != preview.has_value()) {
        return CompositionError<void>(
            "Workspace Dock feedback requires target highlight and Preview together");
    }
    if (context.desc.dockFeedback.Targets().empty() && !preview.has_value()) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto shell, ResolveColor(context.theme, ui_theme::UiColorRole::SurfaceRaised));
    DUCT_TRY_ASSIGN(auto border, ResolveColor(context.theme, ui_theme::UiColorRole::BorderStrong));
    DUCT_TRY_ASSIGN(auto glyph, ResolveColor(context.theme, ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto accent, ResolveColor(context.theme, ui_theme::UiColorRole::Accent));
    DUCT_TRY_ASSIGN(auto glyphOnAccent,
                    ResolveColor(context.theme, ui_theme::UiColorRole::TextOnAccent));
    const DockFeedbackStyle style{
        .shell = shell,
        .border = border,
        .glyph = glyph,
        .accent = accent,
        .glyphOnAccent = glyphOnAccent,
    };
    if (preview.has_value()) {
        if (!IsFiniteNonEmptyRect(*preview)) {
            return CompositionError<void>("Workspace Dock Preview geometry is invalid");
        }
        const auto rect = ToDguiRect(*preview);
        DUCT_TRY(context.foregroundCanvas.AddRectFilled(rect.min, rect.max,
                                                        dgui::WithAlpha(accent, 36)));
        DUCT_TRY(context.foregroundCanvas.AddRect(rect.min, rect.max, accent, 0.0F, 1.0F));
    }
    for (const auto& target : context.desc.dockFeedback.Targets()) {
        if (!IsFiniteNonEmptyRect(target.visibleRect) || !IsFiniteNonEmptyRect(target.hitRect)) {
            return CompositionError<void>("Workspace Dock Target geometry is invalid");
        }
        DUCT_TRY(DrawDockTargetGlyph(context, style, target,
                                     highlighted.has_value() && target.target == *highlighted));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto HasBeginPaneDockIntent(const EditorWorkspaceFrameResult& result) noexcept
    -> bool {
    return std::ranges::any_of(result.intents, [](const auto& intent) {
        return std::holds_alternative<EditorBeginPaneDockIntent>(intent);
    });
}

[[nodiscard]] auto PointerHitsPreparedTarget(const EditorWorkspaceFrameDesc& desc,
                                             dgui::DguiVec2 pointer) noexcept -> bool {
    const auto& highlighted = desc.dockFeedback.HighlightedTarget();
    if (!highlighted.has_value() || !desc.dockFeedback.PreviewRect().has_value()) {
        return false;
    }
    return std::ranges::any_of(desc.dockFeedback.Targets(), [&](const auto& target) {
        return target.target == *highlighted && ContainsPoint(target.hitRect, pointer);
    });
}

void AppendDockLifecycleIntent(const EditorWorkspaceFrameDesc& desc,
                               const dgui::DguiInputState& input,
                               EditorWorkspaceFrameResult& result) {
    if (!desc.interactionEnabled) {
        return;
    }
    if (input.primaryPointerReleased && desc.dockFeedback.IsPaneDockActive()) {
        if (PointerHitsPreparedTarget(desc, input.pointerPosition)) {
            result.intents.emplace_back(EditorCommitPaneDockIntent{
                .baseRevision = desc.revision,
                .geometryGeneration = desc.geometryGeneration,
            });
        } else {
            result.intents.emplace_back(EditorCancelPaneDockIntent{});
        }
        return;
    }
    if (input.primaryPointerDown &&
        (desc.dockFeedback.IsPaneDockActive() || HasBeginPaneDockIntent(result))) {
        result.intents.emplace_back(EditorUpdatePaneDockIntent{
            .pointer = {.x = input.pointerPosition.x, .y = input.pointerPosition.y},
            .observedAt = desc.observedAt,
            .acceptedRevision = desc.revision,
            .geometryGeneration = desc.geometryGeneration,
            .sizeTier = desc.sizeTier,
        });
    }
}

} // namespace

auto ComposeEditorWorkspaceFrame(const EditorWorkspaceFrameDesc& desc)
    -> Result<EditorWorkspaceFrameResult> {
    if (!desc.frame.IsActive() || !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        desc.uiScale > 8.0F || desc.geometryGeneration == 0 ||
        !IsFiniteNonEmptyRect(desc.geometry.scopes.workspace)) {
        return CompositionError<EditorWorkspaceFrameResult>(
            "Workspace composition requires an active frame, solved geometry, and valid scale");
    }
    DUCT_TRY(ValidateEditorWorkspaceAcceptedState(desc.acceptedState, desc.paneRegistry));
    const auto* ui = desc.frame.Context().Ui();
    if (ui == nullptr || ui->theme == nullptr || ui->theme->Current() == nullptr) {
        return CompositionError<EditorWorkspaceFrameResult>(
            "Workspace composition requires an active UI theme");
    }
    DUCT_TRY_ASSIGN(auto tabStyle, editor_widgets::ResolveDuctDockTabStyle(*ui->theme->Current()));
    DUCT_TRY_ASSIGN(auto input, dgui::QueryInputState(desc.frame.Context()));
    DUCT_TRY_ASSIGN(auto workspaceBackdrop,
                    ResolveColor(*ui->theme, ui_theme::UiColorRole::SurfaceCanvas));
    DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(desc.frame));
    DUCT_TRY_ASSIGN(auto foregroundCanvas,
                    dgui::DguiCanvas::Create(desc.frame, dgui::DguiCanvasLayer::Foreground));
    EditorWorkspaceFrameResult result;
    const CompositionContext context{
        .desc = desc,
        .canvas = canvas,
        .foregroundCanvas = foregroundCanvas,
        .theme = *ui->theme,
        .tabStyle = tabStyle,
        .input = input,
        .result = result,
        .workspaceBackdrop = workspaceBackdrop,
    };
    DUCT_TRY(DrawToolStationBackdrop(context));
    DUCT_TRY(DrawWorkspaceNode(context, desc.acceptedState.layout.primaryRoot));
    DUCT_TRY(DrawSplitters(context));
    DUCT_TRY(DrawDockFeedback(context));
    AppendDockLifecycleIntent(desc, input, result);
    return Result<EditorWorkspaceFrameResult>::Ok(std::move(result));
}

} // namespace duct::editor
