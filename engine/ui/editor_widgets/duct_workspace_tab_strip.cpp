#include "engine/ui/editor_widgets/duct_workspace_tab_strip.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"
#include "engine/ui/editor_widgets/duct_tab.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto IsFinite(dgui::DguiVec2 value) noexcept -> bool {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

[[nodiscard]] auto Contains(dgui::DguiRect rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.min.x && point.y >= rect.min.y && point.x < rect.max.x &&
           point.y < rect.max.y;
}

[[nodiscard]] auto Scale(float value, const DuctWorkspaceTabStripDesc& desc) noexcept -> float {
    return value * desc.scale.Value();
}

[[nodiscard]] auto FindTabIndex(std::span<const DuctWorkspaceTabItemDesc> tabs,
                                DuctWorkspaceTabId id) -> std::optional<std::size_t> {
    const auto found =
        std::find_if(tabs.begin(), tabs.end(), [id](const auto& tab) { return tab.id == id; });
    if (found == tabs.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(std::distance(tabs.begin(), found));
}

[[nodiscard]] auto ValidateMetrics(const DuctWorkspaceTabStripMetrics& metrics) -> Result<void> {
    const std::array positive{
        metrics.height,
        metrics.minimumTabWidth,
        metrics.preferredTabWidth,
        metrics.maximumTabWidth,
        metrics.overflowButtonWidth,
        metrics.topAccentThickness,
        metrics.bottomAccentThickness,
        metrics.insertionLineThickness,
    };
    if (std::ranges::any_of(positive,
                            [](float value) { return !std::isfinite(value) || value <= 0.0F; }) ||
        !std::isfinite(metrics.textInset) || metrics.textInset < 0.0F ||
        metrics.minimumTabWidth > metrics.preferredTabWidth ||
        metrics.preferredTabWidth > metrics.maximumTabWidth) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Duct workspace tabs require ordered positive metrics",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateDesc(const DuctWorkspaceTabStripDesc& desc) -> Result<void> {
    if (!desc.id.IsValid() || !dgui::IsFiniteRect(desc.rect) || desc.rect.Width() < 0.0F ||
        desc.rect.Height() < 0.0F || !std::isfinite(desc.scale.Value()) ||
        desc.scale.Value() <= 0.0F || desc.scale.Value() > 8.0F ||
        !IsFinite(desc.input.pointerPosition)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Duct workspace tab strip requires valid identity and geometry",
                                 ErrorSubsystem::Editor);
    }
    auto metrics = ValidateMetrics(desc.metrics);
    if (metrics.IsErr()) {
        return metrics;
    }
    std::unordered_set<std::uint64_t> ids;
    for (const auto& tab : desc.tabs) {
        if (!tab.id.IsValid() || tab.label.empty() || !ids.insert(tab.id.value).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Duct workspace tabs require unique IDs and labels",
                                     ErrorSubsystem::Editor);
        }
    }
    if (desc.tabs.empty() && desc.activeTab.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "An empty workspace tab strip cannot have an active tab",
                                 ErrorSubsystem::Editor);
    }
    if (desc.activeTab.has_value() && !FindTabIndex(desc.tabs, *desc.activeTab).has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "The active workspace tab must belong to this strip",
                                 ErrorSubsystem::Editor);
    }
    if (desc.contextMenuTab.has_value() &&
        !FindTabIndex(desc.tabs, *desc.contextMenuTab).has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "The workspace context menu target must belong to this strip",
                                 ErrorSubsystem::Editor);
    }
    if (desc.drag.has_value() &&
        (!desc.drag->workspace.IsValid() || !IsFinite(desc.drag->pointer) ||
         (desc.drag->sourceIsThisHost &&
          !FindTabIndex(desc.tabs, desc.drag->workspace).has_value()))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace drag visuals require a valid source workspace",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto Color(const dgui::DguiContext& context, ui_theme::UiColorRole role)
    -> Result<dgui::DguiColor> {
    return context.ResolveColor(role);
}

[[nodiscard]] auto ContextPopupId(const DuctWorkspaceTabStripDesc& desc) -> std::string {
    return std::string(desc.id.value) + ".context";
}

[[nodiscard]] auto ContextActionId(DuctWorkspaceTabContextAction action) noexcept
    -> std::string_view {
    switch (action) {
    case DuctWorkspaceTabContextAction::ReturnToMainWindow:
        return "return_to_main_window";
    case DuctWorkspaceTabContextAction::MoveToWindow:
        return "move_to_window";
    case DuctWorkspaceTabContextAction::MoveToNewWindow:
        return "move_to_new_window";
    case DuctWorkspaceTabContextAction::ResetWorkspaceLayout:
        return "reset_workspace_layout";
    case DuctWorkspaceTabContextAction::CloseWorkspace:
        return "close_workspace";
    }
    return {};
}

} // namespace

auto BuildDuctWorkspaceTabStripLayout(const DuctWorkspaceTabStripDesc& desc)
    -> Result<DuctWorkspaceTabStripLayout> {
    auto valid = ValidateDesc(desc);
    if (valid.IsErr()) {
        return Result<DuctWorkspaceTabStripLayout>::Err(std::move(valid).TakeError());
    }

    DuctWorkspaceTabStripLayout layout{.stripRect = desc.rect};
    if (desc.tabs.empty() || desc.rect.Width() <= 0.0F || desc.rect.Height() <= 0.0F) {
        return Result<DuctWorkspaceTabStripLayout>::Ok(std::move(layout));
    }

    const float minimumWidth = Scale(desc.metrics.minimumTabWidth, desc);
    const float preferredWidth = Scale(desc.metrics.preferredTabWidth, desc);
    const float maximumWidth = Scale(desc.metrics.maximumTabWidth, desc);
    const float overflowWidth = Scale(desc.metrics.overflowButtonWidth, desc);
    const std::size_t tabCount = desc.tabs.size();
    std::size_t visibleCount = tabCount;
    bool overflow = minimumWidth * static_cast<float>(tabCount) > desc.rect.Width();
    float tabsWidth = desc.rect.Width();
    if (overflow) {
        if (desc.rect.Width() < minimumWidth + overflowWidth) {
            layout.overflowedIndices.resize(tabCount);
            std::iota(layout.overflowedIndices.begin(), layout.overflowedIndices.end(), 0U);
            layout.overflowButtonRect = desc.rect;
            return Result<DuctWorkspaceTabStripLayout>::Ok(std::move(layout));
        }
        tabsWidth = desc.rect.Width() - overflowWidth;
        visibleCount = std::max<std::size_t>(
            1, static_cast<std::size_t>(std::floor(tabsWidth / minimumWidth)));
        visibleCount = std::min(visibleCount, tabCount);
    }

    std::size_t firstVisible = 0;
    if (visibleCount < tabCount && desc.activeTab.has_value()) {
        const std::size_t active = *FindTabIndex(desc.tabs, *desc.activeTab);
        if (active >= visibleCount) {
            firstVisible = std::min(active - visibleCount + 1, tabCount - visibleCount);
        }
    }

    const float tabWidth = std::clamp(tabsWidth / static_cast<float>(visibleCount), minimumWidth,
                                      std::min(preferredWidth, maximumWidth));
    float x = desc.rect.min.x;
    layout.visibleTabs.reserve(visibleCount);
    for (std::size_t offset = 0; offset < visibleCount; ++offset) {
        const std::size_t index = firstVisible + offset;
        layout.visibleTabs.push_back(DuctWorkspaceTabLayoutItem{
            .sourceIndex = index,
            .rect = {.min = {.x = x, .y = desc.rect.min.y},
                     .max = {.x = x + tabWidth,
                             .y = desc.rect.min.y + Scale(desc.metrics.height, desc)}},
        });
        x += tabWidth;
    }
    for (std::size_t index = 0; index < tabCount; ++index) {
        if (index < firstVisible || index >= firstVisible + visibleCount) {
            layout.overflowedIndices.push_back(index);
        }
    }
    if (overflow) {
        layout.overflowButtonRect = dgui::DguiRect{
            .min = {.x = desc.rect.max.x - overflowWidth, .y = desc.rect.min.y},
            .max = {.x = desc.rect.max.x, .y = desc.rect.min.y + Scale(desc.metrics.height, desc)},
        };
    }

    if (!desc.drag.has_value()) {
        return Result<DuctWorkspaceTabStripLayout>::Ok(std::move(layout));
    }
    const auto& drag = *desc.drag;
    if (drag.sourceIsThisHost) {
        const auto source = FindTabIndex(desc.tabs, drag.workspace);
        const auto visible =
            std::find_if(layout.visibleTabs.begin(), layout.visibleTabs.end(),
                         [source](const auto& item) { return item.sourceIndex == *source; });
        if (visible != layout.visibleTabs.end()) {
            layout.ghostPlaceholderRect = visible->rect;
        }
    }
    const dgui::DguiRect dropRect{
        .min = desc.rect.min,
        .max = {.x = layout.overflowButtonRect.has_value() ? layout.overflowButtonRect->min.x
                                                           : desc.rect.max.x,
                .y = desc.rect.min.y + Scale(desc.metrics.height, desc)},
    };
    if (!drag.acceptsDrop || !Contains(dropRect, drag.pointer)) {
        return Result<DuctWorkspaceTabStripLayout>::Ok(std::move(layout));
    }

    std::size_t insertion = firstVisible;
    float lineX = layout.visibleTabs.front().rect.min.x;
    for (const auto& item : layout.visibleTabs) {
        const float midpoint = (item.rect.min.x + item.rect.max.x) * 0.5F;
        if (drag.pointer.x < midpoint) {
            insertion = item.sourceIndex;
            lineX = item.rect.min.x;
            break;
        }
        insertion = item.sourceIndex + 1;
        lineX = item.rect.max.x;
    }
    if (drag.sourceIsThisHost) {
        const std::size_t source = *FindTabIndex(desc.tabs, drag.workspace);
        if (insertion > source) {
            --insertion;
        }
        insertion = std::min(insertion, desc.tabs.size() - 1);
    } else {
        insertion = std::min(insertion, desc.tabs.size());
    }
    const float thickness = Scale(desc.metrics.insertionLineThickness, desc);
    layout.insertionIndex = insertion;
    layout.insertionLineRect = dgui::DguiRect{
        .min = {.x = lineX - thickness * 0.5F, .y = dropRect.min.y + 2.0F * desc.scale.Value()},
        .max = {.x = lineX + thickness * 0.5F, .y = dropRect.max.y - 2.0F * desc.scale.Value()},
    };
    return Result<DuctWorkspaceTabStripLayout>::Ok(std::move(layout));
}

auto BuildDuctWorkspaceTabContextActions(bool primaryHost, std::size_t otherHostCount)
    -> std::vector<DuctWorkspaceTabContextActionDesc> {
    return {
        {.action = DuctWorkspaceTabContextAction::ReturnToMainWindow,
         .label = "Return to Main Window",
         .enabled = !primaryHost},
        {.action = DuctWorkspaceTabContextAction::MoveToWindow,
         .label = "Move to Window",
         .enabled = otherHostCount > 0},
        {.action = DuctWorkspaceTabContextAction::MoveToNewWindow, .label = "Move to New Window"},
        {.action = DuctWorkspaceTabContextAction::ResetWorkspaceLayout,
         .label = "Reset Workspace Layout"},
        {.action = DuctWorkspaceTabContextAction::CloseWorkspace, .label = "Close Workspace"},
    };
}

auto DuctWorkspaceTabStrip(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                           const DuctWorkspaceTabStripDesc& desc)
    -> Result<DuctWorkspaceTabStripResult> {
    auto validContext = detail::ValidateContext(context, "DuctWorkspaceTabStrip");
    if (validContext.IsErr() || canvas.Layer() != dgui::DguiCanvasLayer::Window ||
        canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctWorkspaceTabStripResult>::Err(
            ErrorCode::InvalidState,
            "Duct workspace tab strip requires same-frame canvas and theme",
            ErrorSubsystem::Editor);
    }
    auto layoutResult = BuildDuctWorkspaceTabStripLayout(desc);
    if (layoutResult.IsErr()) {
        return Result<DuctWorkspaceTabStripResult>::Err(std::move(layoutResult).TakeError());
    }
    DuctWorkspaceTabStripResult result{.layout = std::move(layoutResult).Unwrap()};
    DUCT_TRY_ASSIGN(const auto font, context.ResolveFont(ui_theme::UiFontRole::Ui));
    if (!font.handle.IsValid() || !std::isfinite(font.sizePx) || font.sizePx <= 0.0F) {
        return Result<DuctWorkspaceTabStripResult>::Err(
            ErrorCode::InvalidData, "Duct workspace tab strip requires the UI font",
            ErrorSubsystem::Editor);
    }
    if (result.layout.stripRect.Width() <= 0.0F || result.layout.stripRect.Height() <= 0.0F) {
        return Result<DuctWorkspaceTabStripResult>::Ok(std::move(result));
    }

    DUCT_TRY_ASSIGN(const auto stripColor, Color(context, ui_theme::UiColorRole::SurfaceChrome));
    auto stripFill =
        canvas.AddRectFilled(result.layout.stripRect.min, result.layout.stripRect.max, stripColor);
    if (stripFill.IsErr()) {
        return Result<DuctWorkspaceTabStripResult>::Err(std::move(stripFill).TakeError());
    }
    auto idScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DuctWorkspaceTabStripResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();
    std::optional<DuctWorkspaceTabId> contextRequest;
    for (const auto& itemLayout : result.layout.visibleTabs) {
        const auto& tab = desc.tabs[itemLayout.sourceIndex];
        const std::string nativeId = "workspace-tab-" + std::to_string(tab.id.value);
        const bool selected = desc.activeTab == tab.id;
        const bool ghost = result.layout.ghostPlaceholderRect.has_value() &&
                           result.layout.ghostPlaceholderRect->min.x == itemLayout.rect.min.x;
        auto drawn = DuctTab(context, canvas,
                             DuctTabDesc{
                                 .id = {.value = nativeId},
                                 .rect = itemLayout.rect,
                                 .label = tab.label,
                                 .kind = DuctTabKind::Workspace,
                                 .fontRole = ui_theme::UiFontRole::Ui,
                                 .selected = selected,
                                 .disabled = tab.disabled,
                                 .interactionEnabled = desc.interactionEnabled,
                                 .ghost = ghost,
                                 .scale = desc.scale,
                             });
        if (drawn.IsErr()) {
            return Result<DuctWorkspaceTabStripResult>::Err(std::move(drawn).TakeError());
        }
        if (ghost) {
            DUCT_TRY_ASSIGN(const auto outlineColor,
                            Color(context, ui_theme::UiColorRole::Divider));
            auto outline = canvas.AddRect(itemLayout.rect.min, itemLayout.rect.max, outlineColor);
            if (outline.IsErr()) {
                return Result<DuctWorkspaceTabStripResult>::Err(std::move(outline).TakeError());
            }
        }
        const DuctTabResult tabResult = std::move(drawn).Unwrap();
        if (tabResult.interaction.pressed) {
            result.activatedTab = tab.id;
        }
        if (tabResult.interaction.active) {
            result.heldTab = tab.id;
        }
        if (tabResult.interaction.contextPressed) {
            contextRequest = tab.id;
        }
    }

    if (result.layout.overflowButtonRect.has_value()) {
        auto overflowInteraction = canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = {.value = "workspace-tabs-overflow"},
            .rect = *result.layout.overflowButtonRect,
            .disabled = !desc.interactionEnabled,
        });
        if (overflowInteraction.IsErr()) {
            return Result<DuctWorkspaceTabStripResult>::Err(
                std::move(overflowInteraction).TakeError());
        }
        const auto& rect = *result.layout.overflowButtonRect;
        DUCT_TRY_ASSIGN(const auto overflowColor,
                        Color(context, overflowInteraction.Unwrap().hovered
                                           ? ui_theme::UiColorRole::SurfaceRaisedHover
                                           : ui_theme::UiColorRole::SurfaceChrome));
        auto fill = canvas.AddRectFilled(rect.min, rect.max, overflowColor);
        auto textSize = canvas.MeasureText(font, "...");
        if (fill.IsErr()) {
            return Result<DuctWorkspaceTabStripResult>::Err(std::move(fill).TakeError());
        }
        if (textSize.IsErr()) {
            return Result<DuctWorkspaceTabStripResult>::Err(std::move(textSize).TakeError());
        }
        DUCT_TRY_ASSIGN(const auto textColor, Color(context, ui_theme::UiColorRole::TextSecondary));
        auto text = canvas.AddText(font,
                                   {.x = rect.min.x + (rect.Width() - textSize.Unwrap().x) * 0.5F,
                                    .y = rect.min.y + (rect.Height() - font.sizePx) * 0.5F},
                                   textColor, "...");
        if (text.IsErr()) {
            return Result<DuctWorkspaceTabStripResult>::Err(std::move(text).TakeError());
        }
        result.overflowPressed = overflowInteraction.Unwrap().pressed;
    }

    if (result.layout.insertionLineRect.has_value()) {
        DUCT_TRY_ASSIGN(const auto lineColor, Color(context, ui_theme::UiColorRole::Accent));
        auto line = canvas.AddRectFilled(result.layout.insertionLineRect->min,
                                         result.layout.insertionLineRect->max, lineColor);
        if (line.IsErr()) {
            return Result<DuctWorkspaceTabStripResult>::Err(std::move(line).TakeError());
        }
        if (desc.input.primaryPointerReleased) {
            result.dropIndex = result.layout.insertionIndex;
        }
    }

    const std::string popupId = ContextPopupId(desc);
    if (contextRequest.has_value()) {
        result.openContextMenuFor = contextRequest;
    }
    const auto menuTarget = contextRequest.has_value() ? contextRequest : desc.contextMenuTab;
    if (menuTarget.has_value()) {
        const auto actions =
            BuildDuctWorkspaceTabContextActions(desc.primaryHost, desc.otherHostCount);
        std::vector<DuctCommandMenuItem> items;
        items.reserve(actions.size());
        for (const auto& action : actions) {
            items.push_back({
                .kind = DuctCommandMenuItemKind::Command,
                .id = ContextActionId(action.action),
                .label = action.label,
                .disabled = !action.enabled || !desc.interactionEnabled,
            });
        }
        auto menu = DuctCommandMenu(context, canvas,
                                    {.popupId = popupId,
                                     .origin = desc.input.pointerPosition,
                                     .items = items,
                                     .openRequested = contextRequest.has_value(),
                                     .interactionEnabled = desc.interactionEnabled});
        if (menu.IsErr()) {
            return Result<DuctWorkspaceTabStripResult>::Err(std::move(menu).TakeError());
        }
        auto drawn = std::move(menu).Unwrap();
        if (drawn.visible) {
            result.openContextMenuFor = menuTarget;
        }
        if (drawn.activatedId.has_value()) {
            for (const auto& action : actions) {
                if (ContextActionId(action.action) == *drawn.activatedId) {
                    result.contextActionWorkspace = menuTarget;
                    result.contextAction = action.action;
                    break;
                }
            }
        }
    }
    auto ended = scope.End();
    if (ended.IsErr()) {
        return Result<DuctWorkspaceTabStripResult>::Err(std::move(ended).TakeError());
    }
    return Result<DuctWorkspaceTabStripResult>::Ok(std::move(result));
}

} // namespace duct::editor_widgets
