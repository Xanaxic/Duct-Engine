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

} // namespace

auto DuctPaneTabStrip(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                      const DuctPaneTabStripDesc& desc) -> Result<DuctPaneTabStripResult> {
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
    DUCT_TRY(canvas.AddRectFilled(stripRect.min, stripRect.max, backdrop));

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
        DUCT_TRY_ASSIGN(auto tab, DuctTab(context, canvas,
                                          {.id = tabDesc.id,
                                           .rect = tabRect,
                                           .label = visibleLabel,
                                           .kind = DuctTabKind::Pane,
                                           .fontRole = ui_theme::UiFontRole::Body,
                                           .icon = tabDesc.icon,
                                           .selected = tabDesc.selected,
                                           .interactionEnabled = desc.interactionEnabled,
                                           .scale = desc.scale}));
        if (tab.interaction.active) {
            result.heldTabIndex = index;
        }
        DUCT_TRY(clip.End());
        result.layout.tabs.push_back({.sourceIndex = index, .rect = tabRect});
        tabX = nextTabX + interTabGap;
    }

    return Result<DuctPaneTabStripResult>::Ok(std::move(result));
}

} // namespace duct::editor_widgets
