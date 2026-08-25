#include "engine/ui/editor_widgets/duct_pane_tab_strip.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_pane_tab_style.h"
#include "engine/ui/editor_widgets/duct_tab.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor_widgets {

namespace {

struct MeasuredPaneTab {
    float width = 0.0F;
};

[[nodiscard]] auto ValidateDesc(const DuctPaneTabStripDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(desc.availableRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctPaneTabStrip requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.tabs.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctPaneTabStrip requires at least one Pane tab",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale) || desc.scale <= 0.0F || desc.scale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctPaneTabStrip requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    if (desc.drag.has_value() &&
        (desc.drag->sourceIndex >= desc.tabs.size() || !std::isfinite(desc.drag->pointer.x) ||
         !std::isfinite(desc.drag->pointer.y))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctPaneTabStrip drag requires a valid source and pointer",
                                 ErrorSubsystem::Editor);
    }
    std::size_t selectedCount = 0;
    for (std::size_t index = 0; index < desc.tabs.size(); ++index) {
        const auto& tab = desc.tabs[index];
        if (!tab.id.IsValid() || tab.label.empty() || !tab.icon.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctPaneTabStrip items require stable ids, labels, and icons",
                                     ErrorSubsystem::Editor);
        }
        selectedCount += tab.selected ? 1U : 0U;
        for (std::size_t preceding = 0; preceding < index; ++preceding) {
            if (desc.tabs[preceding].id.value == tab.id.value) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "DuctPaneTabStrip requires unique stable control ids",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    if (selectedCount != 1U) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctPaneTabStrip requires exactly one selected Pane tab",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const ui_theme::UiThemeRuntimeStore& theme,
                                ui_theme::UiColorRole role) -> Result<dgui::DguiColor> {
    DUCT_TRY_ASSIGN(auto color, ui_theme::TryColor(theme, role));
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(color));
}

[[nodiscard]] auto Contains(const dgui::DguiRect& rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.min.x && point.x <= rect.max.x && point.y >= rect.min.y &&
           point.y <= rect.max.y;
}

void ResolveDragLayout(DuctPaneTabStripLayout& layout, const DuctPaneTabStripDesc& desc) {
    if (!desc.drag.has_value()) {
        return;
    }
    const auto& drag = *desc.drag;
    const auto& sourceRect = layout.tabs[drag.sourceIndex].rect;
    layout.sourcePlaceholderRect = sourceRect;
    // Stay below-right of the pointer hotspot without covering it.
    constexpr float kGhostOffsetX = 6.0F;
    constexpr float kGhostOffsetY = 4.0F;
    layout.ghostRect = dgui::DguiRect{
        .min = {.x = drag.pointer.x + kGhostOffsetX * desc.scale,
                .y = drag.pointer.y + kGhostOffsetY * desc.scale},
        .max = {.x = drag.pointer.x + kGhostOffsetX * desc.scale + sourceRect.Width(),
                .y = drag.pointer.y + kGhostOffsetY * desc.scale + sourceRect.Height()},
    };
    if (!Contains(layout.stripRect, drag.pointer)) {
        return;
    }

    std::size_t insertion = 0;
    float lineX = layout.tabs.front().rect.min.x;
    for (const auto& tab : layout.tabs) {
        const float midpoint = (tab.rect.min.x + tab.rect.max.x) * 0.5F;
        if (drag.pointer.x < midpoint) {
            insertion = tab.sourceIndex;
            lineX = tab.rect.min.x;
            break;
        }
        insertion = tab.sourceIndex + 1U;
        lineX = tab.rect.max.x;
    }
    if (insertion > drag.sourceIndex) {
        --insertion;
    }
    insertion = std::min(insertion, desc.tabs.size() - 1U);
    layout.insertionIndex = insertion;
    if (insertion == drag.sourceIndex) {
        return;
    }
    const float thickness = 2.0F * desc.scale;
    layout.insertionLineRect = dgui::DguiRect{
        .min = {.x = lineX - thickness * 0.5F, .y = layout.stripRect.min.y + 2.0F * desc.scale},
        .max = {.x = lineX + thickness * 0.5F, .y = layout.stripRect.max.y - 2.0F * desc.scale},
    };
}

} // namespace

auto DuctPaneTabStrip(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                      dgui::DguiCanvas& foregroundCanvas, const DuctPaneTabStripDesc& desc)
    -> Result<DuctPaneTabStripResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY(detail::ValidateContext(context, "DuctPaneTabStrip"));
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<DuctPaneTabStripResult>::Err(ErrorCode::InvalidData,
                                                   "DuctPaneTabStrip requires an active theme",
                                                   ErrorSubsystem::Editor);
    }
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctPaneTabStripResult>::Err(
            ErrorCode::InvalidData, "DuctPaneTabStrip requires a canvas from the active DGUI frame",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(const auto style, ResolveDuctPaneTabStyle(*context.Ui()->theme->Current()));
    if (desc.availableRect.Height() <= style.tabHeight) {
        return Result<DuctPaneTabStripResult>::Err(
            ErrorCode::InvalidData,
            "DuctPaneTabStrip requires room below the strip for Pane content",
            ErrorSubsystem::Editor);
    }

    const dgui::DguiRect stripRect{
        .min = desc.availableRect.min,
        .max = {.x = desc.availableRect.max.x, .y = desc.availableRect.min.y + style.tabHeight},
    };
    DUCT_TRY_ASSIGN(auto ellipsisSize, canvas.MeasureText(style.font, "…"));
    const float fixedContentWidth =
        style.horizontalPadding * 2.0F + style.iconSize + style.iconLabelGap;
    const float minimumTabWidth = std::ceil(fixedContentWidth + ellipsisSize.x);
    float preferredTabsWidth = 0.0F;
    std::vector<MeasuredPaneTab> measuredTabs;
    measuredTabs.reserve(desc.tabs.size());
    for (const auto& tab : desc.tabs) {
        DUCT_TRY_ASSIGN(auto titleSize, canvas.MeasureText(style.font, tab.label));
        const float preferredWidth = std::ceil(fixedContentWidth + titleSize.x);
        preferredTabsWidth += preferredWidth;
        measuredTabs.push_back({.width = preferredWidth});
    }

    const float tabCount = static_cast<float>(measuredTabs.size());
    const float minimumTabsWidth = minimumTabWidth * tabCount;
    float interTabGap = 0.0F;
    if (measuredTabs.size() > 1U && stripRect.Width() > minimumTabsWidth) {
        const float gapCount = static_cast<float>(measuredTabs.size() - 1U);
        interTabGap =
            std::min(style.interTabGap, (stripRect.Width() - minimumTabsWidth) / gapCount);
    }
    const float tabWidthBudget =
        stripRect.Width() - interTabGap * static_cast<float>(measuredTabs.size() - 1U);
    if (preferredTabsWidth > tabWidthBudget && tabWidthBudget <= minimumTabsWidth) {
        const float width = tabWidthBudget / tabCount;
        for (auto& tab : measuredTabs) {
            tab.width = width;
        }
    } else if (preferredTabsWidth > tabWidthBudget) {
        const float remainingWidth = tabWidthBudget - minimumTabsWidth;
        const float expandableWidth = preferredTabsWidth - minimumTabsWidth;
        for (auto& tab : measuredTabs) {
            tab.width =
                minimumTabWidth + (tab.width - minimumTabWidth) * remainingWidth / expandableWidth;
        }
    }

    DUCT_TRY_ASSIGN(auto backdrop, ResolveColor(*context.Ui()->theme, style.backdropRole));

    DuctPaneTabStripResult result{.layout = {.stripRect = stripRect}};
    result.layout.tabs.reserve(desc.tabs.size());
    float tabX = stripRect.min.x;
    for (std::size_t index = 0; index < desc.tabs.size(); ++index) {
        const auto& tabDesc = desc.tabs[index];
        const float nextTabX = tabX + measuredTabs[index].width;
        const dgui::DguiRect tabRect{
            .min = {.x = tabX, .y = stripRect.min.y},
            .max = {.x = nextTabX, .y = stripRect.max.y},
        };
        const float labelWidth =
            std::max(0.0F, measuredTabs[index].width - style.horizontalPadding * 2.0F -
                               style.iconSize - style.iconLabelGap);
        DUCT_TRY_ASSIGN(auto label, canvas.ElideText(style.font, tabDesc.label, labelWidth,
                                                     dgui::DguiTextElideMode::End));
        const std::string_view visibleLabel =
            label.text.empty() ? std::string_view{"…"} : std::string_view{label.text};
        DUCT_TRY_ASSIGN(auto clip, canvas.BeginClipScope({.min = tabRect.min, .max = tabRect.max}));
        DUCT_TRY_ASSIGN(auto tab,
                        DuctTab(context, canvas,
                                {.id = tabDesc.id,
                                 .rect = tabRect,
                                 .label = visibleLabel,
                                 .kind = DuctTabKind::Pane,
                                 .fontRole = ui_theme::UiFontRole::Body,
                                 .icon = tabDesc.icon,
                                 .selected = tabDesc.selected,
                                 .interactionEnabled =
                                     desc.interactionEnabled &&
                                     (!desc.drag.has_value() || desc.drag->sourceIndex != index),
                                 .ghost = desc.drag.has_value() && desc.drag->sourceIndex == index,
                                 .scale = desc.scale}));
        if (desc.input.primaryPointerPressed && tab.interaction.active) {
            result.pressedTabIndex = index;
        }
        if (tab.interaction.active) {
            result.heldTabIndex = index;
        }
        if (tab.interaction.pressed) {
            result.releasedTabIndex = index;
        }
        DUCT_TRY(clip.End());
        result.layout.tabs.push_back({.sourceIndex = index, .rect = tabRect});
        tabX = nextTabX + interTabGap;
    }
    for (std::size_t index = 1; index < result.layout.tabs.size(); ++index) {
        const auto& previous = result.layout.tabs[index - 1U].rect;
        const auto& current = result.layout.tabs[index].rect;
        if (previous.max.x < current.min.x) {
            DUCT_TRY(canvas.AddRectFilled({.x = previous.max.x, .y = stripRect.min.y},
                                          {.x = current.min.x, .y = stripRect.max.y}, backdrop));
        }
    }
    if (!result.layout.tabs.empty() && result.layout.tabs.back().rect.max.x < stripRect.max.x) {
        result.layout.unusedBackdropRect = dgui::DguiRect{
            .min = {.x = result.layout.tabs.back().rect.max.x, .y = stripRect.min.y},
            .max = stripRect.max,
        };
        DUCT_TRY(canvas.AddRectFilled(result.layout.unusedBackdropRect->min,
                                      result.layout.unusedBackdropRect->max, backdrop));
    }
    if (foregroundCanvas.HostFrameSerial() != context.HostFrameSerial() ||
        foregroundCanvas.Layer() != dgui::DguiCanvasLayer::Foreground) {
        return Result<DuctPaneTabStripResult>::Err(
            ErrorCode::InvalidData,
            "DuctPaneTabStrip requires a foreground canvas from the active DGUI frame",
            ErrorSubsystem::Editor);
    }

    ResolveDragLayout(result.layout, desc);
    if (result.layout.insertionLineRect.has_value()) {
        DUCT_TRY_ASSIGN(auto accent,
                        ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::Accent));
        DUCT_TRY(canvas.AddRectFilled(result.layout.insertionLineRect->min,
                                      result.layout.insertionLineRect->max, accent));
    }
    if (result.layout.ghostRect.has_value()) {
        const auto& source = desc.tabs[desc.drag->sourceIndex];
        const std::string ghostId = std::string(source.id.value) + ".drag-ghost";
        DUCT_TRY_ASSIGN(auto ghost, DuctTab(context, foregroundCanvas,
                                            {.id = {.value = ghostId},
                                             .rect = *result.layout.ghostRect,
                                             .label = source.label,
                                             .kind = DuctTabKind::Pane,
                                             .fontRole = ui_theme::UiFontRole::Body,
                                             .icon = source.icon,
                                             .selected = source.selected,
                                             .interactionEnabled = false,
                                             .ghost = true,
                                             .scale = desc.scale}));
        (void)ghost;
    }

    return Result<DuctPaneTabStripResult>::Ok(std::move(result));
}

} // namespace duct::editor_widgets
