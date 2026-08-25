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
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor_widgets {

namespace {

struct MeasuredPaneTab {
    float width = 0.0F;
    std::optional<std::size_t> destIndex{};
};

struct MeasuredTabInsertion {
    std::size_t index = 0;
    float lineX = 0.0F;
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
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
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
    if (desc.drop.has_value() &&
        (!std::isfinite(desc.drop->pointer.x) || !std::isfinite(desc.drop->pointer.y) ||
         (desc.drop->insertionIndex.has_value() &&
          *desc.drop->insertionIndex > desc.tabs.size()))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctPaneTabStrip drop requires a finite pointer and insertion",
                                 ErrorSubsystem::Editor);
    }
    if (desc.drag.has_value() && desc.drop.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctPaneTabStrip cannot mix source drag and destination drop",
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

[[nodiscard]] auto ResolveColor(const dgui::DguiContext& context, ui_theme::UiColorRole role)
    -> Result<dgui::DguiColor> {
    return context.ResolveColor(role);
}

[[nodiscard]] auto Contains(const dgui::DguiRect& rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.min.x && point.x <= rect.max.x && point.y >= rect.min.y &&
           point.y <= rect.max.y;
}

[[nodiscard]] auto ResolveMeasuredTabInsertion(std::span<const DuctPaneTabLayout> tabs,
                                               float pointerX) -> MeasuredTabInsertion {
    if (tabs.empty()) {
        return {};
    }

    MeasuredTabInsertion insertion{
        .index = 0U,
        .lineX = tabs.front().rect.min.x,
    };
    for (const auto& tab : tabs) {
        const float midpoint = (tab.rect.min.x + tab.rect.max.x) * 0.5F;
        if (pointerX < midpoint) {
            insertion.index = tab.sourceIndex;
            insertion.lineX = tab.rect.min.x;
            return insertion;
        }
        insertion.index = tab.sourceIndex + 1U;
        insertion.lineX = tab.rect.max.x;
    }
    return insertion;
}

[[nodiscard]] auto MeasurePaneTabWidth(dgui::DguiCanvas& canvas, const DuctPaneTabStyle& style,
                                       std::string_view label, float fixedContentWidth)
    -> Result<float> {
    DUCT_TRY_ASSIGN(auto titleSize, canvas.MeasureText(style.font, label));
    return Result<float>::Ok(std::ceil(fixedContentWidth + titleSize.x));
}

[[nodiscard]] auto DrawMeasuredPaneTab(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                       const DuctPaneTabStyle& style,
                                       const DuctPaneTabDesc& tabDesc,
                                       const dgui::DguiRect& tabRect, float tabWidth,
                                       bool interactionEnabled, bool ghost,
                                       ui_runtime::UiLayoutScale scale) -> Result<DuctTabResult> {
    const float labelWidth = std::max(0.0F, tabWidth - style.horizontalPadding * 2.0F -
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
                                       .interactionEnabled = interactionEnabled,
                                       .ghost = ghost,
                                       .scale = scale}));
    DUCT_TRY(clip.End());
    return Result<DuctTabResult>::Ok(std::move(tab));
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
        .min = {.x = drag.pointer.x + kGhostOffsetX * desc.scale.Value(),
                .y = drag.pointer.y + kGhostOffsetY * desc.scale.Value()},
        .max = {.x = drag.pointer.x + kGhostOffsetX * desc.scale.Value() + sourceRect.Width(),
                .y = drag.pointer.y + kGhostOffsetY * desc.scale.Value() + sourceRect.Height()},
    };
    if (!Contains(layout.stripRect, drag.pointer)) {
        return;
    }

    const auto measuredInsertion = ResolveMeasuredTabInsertion(layout.tabs, drag.pointer.x);
    std::size_t insertion = measuredInsertion.index;
    const float lineX = measuredInsertion.lineX;
    if (insertion > drag.sourceIndex) {
        --insertion;
    }
    insertion = std::min(insertion, desc.tabs.size() - 1U);
    layout.insertionIndex = insertion;
    if (insertion == drag.sourceIndex) {
        return;
    }
    const float thickness = 2.0F * desc.scale.Value();
    layout.insertionLineRect = dgui::DguiRect{
        .min = {.x = lineX - thickness * 0.5F,
                .y = layout.stripRect.min.y + 2.0F * desc.scale.Value()},
        .max = {.x = lineX + thickness * 0.5F,
                .y = layout.stripRect.max.y - 2.0F * desc.scale.Value()},
    };
}

[[nodiscard]] auto InsertionLineX(const DuctPaneTabStripLayout& layout, std::size_t insertion)
    -> float {
    if (layout.tabs.empty()) {
        return layout.stripRect.min.x;
    }
    if (insertion == 0U) {
        return layout.tabs.front().rect.min.x;
    }
    if (insertion >= layout.tabs.size()) {
        return layout.tabs.back().rect.max.x;
    }
    return layout.tabs[insertion].rect.min.x;
}

void ResolveDropLayout(DuctPaneTabStripLayout& layout, const DuctPaneTabStripDesc& desc) {
    if (!desc.drop.has_value() || layout.tabs.empty()) {
        return;
    }
    const auto& drop = *desc.drop;
    std::optional<std::size_t> insertion = drop.insertionIndex;
    if (Contains(layout.stripRect, drop.pointer)) {
        insertion = ResolveMeasuredTabInsertion(layout.tabs, drop.pointer.x).index;
    }
    if (!insertion.has_value()) {
        return;
    }
    insertion = std::min(*insertion, layout.tabs.size());
    layout.insertionIndex = insertion;
    const float lineX = InsertionLineX(layout, *insertion);
    const float thickness = 2.0F * desc.scale.Value();
    layout.insertionLineRect = dgui::DguiRect{
        .min = {.x = lineX - thickness * 0.5F,
                .y = layout.stripRect.min.y + 2.0F * desc.scale.Value()},
        .max = {.x = lineX + thickness * 0.5F,
                .y = layout.stripRect.max.y - 2.0F * desc.scale.Value()},
    };
}

void FitMeasuredTabs(std::vector<MeasuredPaneTab>& measuredTabs, float stripWidth,
                     float minimumTabWidth, float maxInterTabGap, float& interTabGap) {
    const float tabCount = static_cast<float>(measuredTabs.size());
    const float minimumTabsWidth = minimumTabWidth * tabCount;
    interTabGap = 0.0F;
    if (measuredTabs.size() > 1U && stripWidth > minimumTabsWidth) {
        const float gapCount = static_cast<float>(measuredTabs.size() - 1U);
        interTabGap = std::min(maxInterTabGap, (stripWidth - minimumTabsWidth) / gapCount);
    }
    const float tabWidthBudget =
        stripWidth - interTabGap * static_cast<float>(measuredTabs.size() - 1U);
    float preferredTabsWidth = 0.0F;
    for (const auto& tab : measuredTabs) {
        preferredTabsWidth += tab.width;
    }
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
    for (auto& tab : measuredTabs) {
        if (!std::isfinite(tab.width) || tab.width <= 0.0F) {
            tab.width = 1.0F;
        }
    }
}

} // namespace

auto DuctPaneTabStrip(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                      dgui::DguiCanvas& foregroundCanvas, const DuctPaneTabStripDesc& desc)
    -> Result<DuctPaneTabStripResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY(detail::ValidateContext(context, "DuctPaneTabStrip"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctPaneTabStripResult>::Err(
            ErrorCode::InvalidData, "DuctPaneTabStrip requires a canvas from the active DGUI frame",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(const auto style, ResolveDuctPaneTabStyle(context));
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
    std::vector<MeasuredPaneTab> measuredTabs;
    measuredTabs.reserve(desc.tabs.size() + 1U);
    for (std::size_t index = 0; index < desc.tabs.size(); ++index) {
        DUCT_TRY_ASSIGN(
            const auto preferredWidth,
            MeasurePaneTabWidth(canvas, style, desc.tabs[index].label, fixedContentWidth));
        measuredTabs.push_back({.width = preferredWidth, .destIndex = index});
    }

    const bool pointerOverDestinationStrip =
        desc.drop.has_value() && Contains(stripRect, desc.drop->pointer);
    const bool occupyIncomingSlot =
        desc.drop.has_value() && desc.drop->incomingTab.has_value() &&
        desc.drop->insertionIndex.has_value() && !pointerOverDestinationStrip &&
        desc.drop->incomingTab->id.IsValid() && !desc.drop->incomingTab->label.empty();
    if (occupyIncomingSlot) {
        const auto& incoming = *desc.drop->incomingTab;
        const auto incomingSlot = std::min(*desc.drop->insertionIndex, desc.tabs.size());
        DUCT_TRY_ASSIGN(const auto incomingWidth,
                        MeasurePaneTabWidth(canvas, style, incoming.label, fixedContentWidth));
        measuredTabs.insert(measuredTabs.begin() + static_cast<std::ptrdiff_t>(incomingSlot),
                            MeasuredPaneTab{.width = incomingWidth, .destIndex = std::nullopt});
    }

    float interTabGap = 0.0F;
    FitMeasuredTabs(measuredTabs, stripRect.Width(), minimumTabWidth, style.interTabGap,
                    interTabGap);

    DUCT_TRY_ASSIGN(auto backdrop, ResolveColor(context, style.backdropRole));

    DuctPaneTabStripResult result{.layout = {.stripRect = stripRect}};
    result.layout.tabs.reserve(desc.tabs.size());
    std::vector<dgui::DguiRect> visualRects;
    visualRects.reserve(measuredTabs.size());
    float tabX = stripRect.min.x;
    for (const auto& measured : measuredTabs) {
        const float nextTabX = tabX + measured.width;
        const dgui::DguiRect tabRect{
            .min = {.x = tabX, .y = stripRect.min.y},
            .max = {.x = nextTabX, .y = stripRect.max.y},
        };
        visualRects.push_back(tabRect);
        tabX = nextTabX + interTabGap;
        if (!measured.destIndex.has_value()) {
            const auto& incoming = *desc.drop->incomingTab;
            if (!dgui::IsFiniteNonEmptyRect(tabRect)) {
                continue;
            }
            DUCT_TRY_ASSIGN(auto incomingTab,
                            DrawMeasuredPaneTab(context, canvas, style, incoming, tabRect,
                                                measured.width, false, true, desc.scale));
            (void)incomingTab;
            result.layout.incomingRect = tabRect;
            continue;
        }
        const std::size_t index = *measured.destIndex;
        const auto& tabDesc = desc.tabs[index];
        if (!dgui::IsFiniteNonEmptyRect(tabRect)) {
            result.layout.tabs.push_back({.sourceIndex = index, .rect = tabRect});
            continue;
        }
        const bool isSource = desc.drag.has_value() && desc.drag->sourceIndex == index;
        DUCT_TRY_ASSIGN(auto tab, DrawMeasuredPaneTab(
                                      context, canvas, style, tabDesc, tabRect, measured.width,
                                      desc.interactionEnabled && !isSource, isSource, desc.scale));
        if (desc.input.primaryPointerPressed && tab.interaction.active) {
            result.pressedTabIndex = index;
        }
        if (tab.interaction.active) {
            result.heldTabIndex = index;
        }
        if (tab.interaction.pressed) {
            result.releasedTabIndex = index;
        }
        result.layout.tabs.push_back({.sourceIndex = index, .rect = tabRect});
    }
    for (std::size_t index = 1; index < visualRects.size(); ++index) {
        const auto& previous = visualRects[index - 1U];
        const auto& current = visualRects[index];
        if (previous.max.x < current.min.x) {
            DUCT_TRY(canvas.AddRectFilled({.x = previous.max.x, .y = stripRect.min.y},
                                          {.x = current.min.x, .y = stripRect.max.y}, backdrop));
        }
    }
    if (!visualRects.empty() && visualRects.back().max.x < stripRect.max.x) {
        result.layout.unusedBackdropRect = dgui::DguiRect{
            .min = {.x = visualRects.back().max.x, .y = stripRect.min.y},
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
    ResolveDropLayout(result.layout, desc);
    if (occupyIncomingSlot) {
        result.layout.insertionLineRect.reset();
    }
    if (result.layout.insertionLineRect.has_value()) {
        DUCT_TRY_ASSIGN(auto accent, ResolveColor(context, ui_theme::UiColorRole::Accent));
        DUCT_TRY(canvas.AddRectFilled(result.layout.insertionLineRect->min,
                                      result.layout.insertionLineRect->max, accent));
    }
    if (result.layout.ghostRect.has_value() && desc.drag.has_value() &&
        dgui::IsFiniteNonEmptyRect(*result.layout.ghostRect)) {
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
