#include "engine/ui/editor_widgets/duct_pane_tab_strip.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_pane_tab_style.h"
#include "engine/ui/editor_widgets/duct_tab.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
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

constexpr float kGroupDragHandleWidth = 22.0F;
constexpr float kGroupDragHandleIcon = 16.0F;
constexpr float kGroupDragHandleRounding = 3.0F;
constexpr float kGhostOffsetX = 6.0F;
constexpr float kGhostOffsetY = 4.0F;
constexpr dgui::Color kGroupDragHandleIconColor = 0xFFFFFFFFU;

struct MeasuredPaneTab {
    float width = 0.0F;
    std::optional<std::size_t> destIndex{};
    std::optional<std::size_t> incomingIndex{};
};

struct MeasuredTabInsertion {
    std::size_t index = 0;
    float lineX = 0.0F;
};

[[nodiscard]] auto ValidateDesc(const PaneTabStripDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(desc.availableRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PaneTabStrip requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.tabs.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PaneTabStrip requires at least one Pane tab",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PaneTabStrip requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    if (desc.drag.has_value() &&
        (desc.drag->sourceIndex >= desc.tabs.size() || !std::isfinite(desc.drag->pointer.x) ||
         !std::isfinite(desc.drag->pointer.y))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PaneTabStrip drag requires a valid source and pointer",
                                 ErrorSubsystem::Editor);
    }
    if (desc.drop.has_value() &&
        (!std::isfinite(desc.drop->pointer.x) || !std::isfinite(desc.drop->pointer.y) ||
         (desc.drop->insertionIndex.has_value() &&
          *desc.drop->insertionIndex > desc.tabs.size()))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PaneTabStrip drop requires a finite pointer and insertion",
                                 ErrorSubsystem::Editor);
    }
    if (desc.drag.has_value() && desc.drop.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PaneTabStrip cannot mix source drag and destination drop",
                                 ErrorSubsystem::Editor);
    }
    if (desc.groupDrag.has_value() && (desc.drag.has_value() || desc.drop.has_value())) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PaneTabStrip cannot mix group drag with tab drag or drop",
                                 ErrorSubsystem::Editor);
    }
    if (desc.groupDrag.has_value() &&
        (!std::isfinite(desc.groupDrag->pointer.x) || !std::isfinite(desc.groupDrag->pointer.y))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PaneTabStrip group drag requires a finite pointer",
                                 ErrorSubsystem::Editor);
    }
    if (desc.drop.has_value()) {
        for (const auto& incoming : desc.drop->incomingTabs) {
            if (!incoming.id.IsValid() || incoming.label.empty() || !incoming.icon.has_value()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "PaneTabStrip incoming tabs require stable ids, labels, and icons",
                    ErrorSubsystem::Editor);
            }
        }
    }
    std::size_t selectedCount = 0;
    for (std::size_t index = 0; index < desc.tabs.size(); ++index) {
        const auto& tab = desc.tabs[index];
        if (!tab.id.IsValid() || tab.label.empty() || !tab.icon.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "PaneTabStrip items require stable ids, labels, and icons",
                                     ErrorSubsystem::Editor);
        }
        selectedCount += tab.selected ? 1U : 0U;
        for (std::size_t preceding = 0; preceding < index; ++preceding) {
            if (desc.tabs[preceding].id.value == tab.id.value) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "PaneTabStrip requires unique stable control ids",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    if (selectedCount != 1U) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PaneTabStrip requires exactly one selected Pane tab",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const dgui::Context& context, ui_theme::UiColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

[[nodiscard]] auto Contains(const dgui::Rect& rect, dgui::Vec2 point) noexcept -> bool {
    return point.x >= rect.min.x && point.x <= rect.max.x && point.y >= rect.min.y &&
           point.y <= rect.max.y;
}

[[nodiscard]] auto ResolveMeasuredTabInsertion(std::span<const PaneTabLayout> tabs,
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

[[nodiscard]] auto MeasurePaneTabWidth(dgui::Canvas& canvas, const PaneTabStyle& style,
                                       std::string_view label, float fixedContentWidth)
    -> Result<float> {
    DUCT_TRY_ASSIGN(auto titleSize, canvas.MeasureText(style.font, label));
    return Result<float>::Ok(std::ceil(fixedContentWidth + titleSize.x));
}

[[nodiscard]] auto DrawMeasuredPaneTab(const dgui::Context& context, dgui::Canvas& canvas,
                                       const PaneTabStyle& style,
                                       const PaneTabDesc& tabDesc,
                                       const dgui::Rect& tabRect, float tabWidth,
                                       bool interactionEnabled, bool ghost,
                                       ui_runtime::UiLayoutScale scale) -> Result<TabResult> {
    const float labelWidth = std::max(0.0F, tabWidth - style.horizontalPadding * 2.0F -
                                                style.iconSize - style.iconLabelGap);
    DUCT_TRY_ASSIGN(auto label, canvas.ElideText(style.font, tabDesc.label, labelWidth,
                                                 dgui::TextElideMode::End));
    const std::string_view visibleLabel =
        label.text.empty() ? std::string_view{"…"} : std::string_view{label.text};
    DUCT_TRY_ASSIGN(auto clip, canvas.BeginClipScope({.min = tabRect.min, .max = tabRect.max}));
    DUCT_TRY_ASSIGN(auto tab, Tab(context, canvas,
                                      {.id = tabDesc.id,
                                       .rect = tabRect,
                                       .label = visibleLabel,
                                       .kind = TabKind::Pane,
                                       .fontRole = ui_theme::UiFontRole::Body,
                                       .icon = tabDesc.icon,
                                       .selected = tabDesc.selected,
                                       .interactionEnabled = interactionEnabled,
                                       .ghost = ghost,
                                       .scale = scale}));
    DUCT_TRY(clip.End());
    return Result<TabResult>::Ok(std::move(tab));
}

void ResolveDragLayout(PaneTabStripLayout& layout, const PaneTabStripDesc& desc) {
    if (!desc.drag.has_value()) {
        return;
    }
    const auto& drag = *desc.drag;
    const auto& sourceRect = layout.tabs[drag.sourceIndex].rect;
    layout.sourcePlaceholderRect = sourceRect;
    layout.ghostRect = dgui::Rect{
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
    layout.insertionLineRect = dgui::Rect{
        .min = {.x = lineX - thickness * 0.5F,
                .y = layout.stripRect.min.y + 2.0F * desc.scale.Value()},
        .max = {.x = lineX + thickness * 0.5F,
                .y = layout.stripRect.max.y - 2.0F * desc.scale.Value()},
    };
}

[[nodiscard]] auto InsertionLineX(const PaneTabStripLayout& layout, std::size_t insertion)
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

void ResolveDropLayout(PaneTabStripLayout& layout, const PaneTabStripDesc& desc) {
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
    layout.insertionLineRect = dgui::Rect{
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

auto PaneTabStrip(dgui::Frame& frame, dgui::Canvas& canvas,
                      const PaneTabStripDesc& desc) -> Result<PaneTabStripResult> {
    const auto& context = frame.Context();
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY(detail::ValidateContext(context, "PaneTabStrip"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<PaneTabStripResult>::Err(
            ErrorCode::InvalidData, "PaneTabStrip requires a canvas from the active DGUI frame",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(const auto style, ResolvePaneTabStyle(context));
    if (desc.availableRect.Height() < style.tabHeight) {
        return Result<PaneTabStripResult>::Err(
            ErrorCode::InvalidData,
            "PaneTabStrip requires a strip at least as tall as one Pane Tab",
            ErrorSubsystem::Editor);
    }

    const dgui::Rect stripRect{
        .min = desc.availableRect.min,
        .max = {.x = desc.availableRect.max.x, .y = desc.availableRect.min.y + style.tabHeight},
    };
    DUCT_TRY_ASSIGN(auto ellipsisSize, canvas.MeasureText(style.font, "…"));
    const float fixedContentWidth =
        style.horizontalPadding * 2.0F + style.iconSize + style.iconLabelGap;
    const float minimumTabWidth = std::ceil(fixedContentWidth + ellipsisSize.x);
    const bool showGroupDragHandle = desc.tabs.size() >= 2U && !desc.hideGroupDragHandle;
    if (showGroupDragHandle && !desc.groupDragHandleId.IsValid()) {
        return Result<PaneTabStripResult>::Err(
            ErrorCode::InvalidData, "PaneTabStrip group drag handle requires a stable id",
            ErrorSubsystem::Editor);
    }
    const float handleWidth = kGroupDragHandleWidth * desc.scale.Value();
    const float handleGap = showGroupDragHandle ? style.interTabGap : 0.0F;
    const float tabStripWidth =
        std::max(1.0F, stripRect.Width() - (showGroupDragHandle ? handleWidth + handleGap : 0.0F));
    std::vector<MeasuredPaneTab> measuredTabs;
    measuredTabs.reserve(desc.tabs.size() +
                         (desc.drop.has_value() ? desc.drop->incomingTabs.size() : 0U));
    for (std::size_t index = 0; index < desc.tabs.size(); ++index) {
        DUCT_TRY_ASSIGN(
            const auto preferredWidth,
            MeasurePaneTabWidth(canvas, style, desc.tabs[index].label, fixedContentWidth));
        measuredTabs.push_back({.width = preferredWidth, .destIndex = index});
    }

    const bool pointerOverDestinationStrip =
        desc.drop.has_value() && Contains(stripRect, desc.drop->pointer);
    const bool occupyIncomingSlot =
        desc.drop.has_value() && !desc.drop->incomingTabs.empty() &&
        desc.drop->insertionIndex.has_value() && !pointerOverDestinationStrip;
    if (occupyIncomingSlot) {
        const auto incomingSlot = std::min(*desc.drop->insertionIndex, desc.tabs.size());
        for (std::size_t incomingIndex = 0; incomingIndex < desc.drop->incomingTabs.size();
             ++incomingIndex) {
            const auto& incoming = desc.drop->incomingTabs[incomingIndex];
            DUCT_TRY_ASSIGN(const auto incomingWidth,
                            MeasurePaneTabWidth(canvas, style, incoming.label, fixedContentWidth));
            measuredTabs.insert(measuredTabs.begin() +
                                    static_cast<std::ptrdiff_t>(incomingSlot + incomingIndex),
                                MeasuredPaneTab{.width = incomingWidth,
                                                .destIndex = std::nullopt,
                                                .incomingIndex = incomingIndex});
        }
    }

    float interTabGap = 0.0F;
    FitMeasuredTabs(measuredTabs, tabStripWidth, minimumTabWidth, style.interTabGap, interTabGap);

    DUCT_TRY_ASSIGN(auto backdrop, ResolveColor(context, style.backdropRole));

    PaneTabStripResult result{.layout = {.stripRect = stripRect}};
    result.layout.tabs.reserve(desc.tabs.size());
    std::vector<dgui::Rect> visualRects;
    visualRects.reserve(measuredTabs.size() + (showGroupDragHandle ? 1U : 0U));
    float tabX = stripRect.min.x;
    if (showGroupDragHandle) {
        const dgui::Rect handleRect{
            .min = {.x = stripRect.min.x, .y = stripRect.min.y},
            .max = {.x = stripRect.min.x + handleWidth, .y = stripRect.max.y},
        };
        result.layout.groupDragHandleRect = handleRect;
        visualRects.push_back(handleRect);
        tabX = handleRect.max.x + handleGap;

        const bool handleDisabled = !desc.interactionEnabled;
        DUCT_TRY_ASSIGN(auto handleHit,
                        canvas.HitTarget({
                            .id = desc.groupDragHandleId,
                            .rect = handleRect,
                            .disabled = handleDisabled,
                        }));
        const bool handlePressed = desc.groupDragHandlePressed || handleHit.active;
        DUCT_TRY_ASSIGN(auto raised, ResolveColor(context, ui_theme::UiColorRole::SurfaceRaised));
        DUCT_TRY_ASSIGN(auto raisedHover,
                        ResolveColor(context, ui_theme::UiColorRole::SurfaceRaisedHover));
        DUCT_TRY_ASSIGN(auto accent, ResolveColor(context, ui_theme::UiColorRole::Accent));
        const float rounding = kGroupDragHandleRounding * desc.scale.Value();
        const auto handleFill = handlePressed ? accent : (handleHit.hovered ? raisedHover : raised);
        DUCT_TRY(canvas.AddRectFilled(handleRect.min, handleRect.max, handleFill, rounding,
                                      dgui::RectRoundedCorners::Top));
        const float icon = kGroupDragHandleIcon * desc.scale.Value();
        const float iconX = (handleRect.min.x + handleRect.max.x - icon) * 0.5F;
        const float iconY = (handleRect.min.y + handleRect.max.y - icon) * 0.5F;
        DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::EditorDockGroupDrag,
                                {.x = iconX, .y = iconY}, {.x = iconX + icon, .y = iconY + icon},
                                kGroupDragHandleIconColor));
        if (desc.input.primaryPointerPressed && handleHit.active) {
            result.pressedGroupDragHandle = true;
        }
        if (handleHit.active) {
            result.heldGroupDragHandle = true;
        }
        if (handleHit.pressed) {
            result.releasedGroupDragHandle = true;
        }
    }
    for (const auto& measured : measuredTabs) {
        const float nextTabX = tabX + measured.width;
        const dgui::Rect tabRect{
            .min = {.x = tabX, .y = stripRect.min.y},
            .max = {.x = nextTabX, .y = stripRect.max.y},
        };
        visualRects.push_back(tabRect);
        tabX = nextTabX + interTabGap;
        if (measured.incomingIndex.has_value()) {
            const auto& incoming = desc.drop->incomingTabs[*measured.incomingIndex];
            if (!dgui::IsFiniteNonEmptyRect(tabRect)) {
                continue;
            }
            DUCT_TRY_ASSIGN(auto incomingTab,
                            DrawMeasuredPaneTab(context, canvas, style, incoming, tabRect,
                                                measured.width, false, true, desc.scale));
            (void)incomingTab;
            if (!result.layout.incomingRect.has_value()) {
                result.layout.incomingRect = tabRect;
            } else {
                result.layout.incomingRect->max.x = tabRect.max.x;
            }
            continue;
        }
        const std::size_t index = *measured.destIndex;
        const auto& tabDesc = desc.tabs[index];
        if (!dgui::IsFiniteNonEmptyRect(tabRect)) {
            result.layout.tabs.push_back({.sourceIndex = index, .rect = tabRect});
            continue;
        }
        const bool isSource = (desc.drag.has_value() && desc.drag->sourceIndex == index) ||
                              desc.groupDrag.has_value();
        DUCT_TRY_ASSIGN(auto tab,
                        DrawMeasuredPaneTab(context, canvas, style, tabDesc, tabRect,
                                            measured.width,
                                            desc.interactionEnabled && !isSource &&
                                                !desc.groupDragHandlePressed,
                                            isSource, desc.scale));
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
        result.layout.unusedBackdropRect = dgui::Rect{
            .min = {.x = visualRects.back().max.x, .y = stripRect.min.y},
            .max = stripRect.max,
        };
        DUCT_TRY(canvas.AddRectFilled(result.layout.unusedBackdropRect->min,
                                      result.layout.unusedBackdropRect->max, backdrop));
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
    if (desc.groupDrag.has_value() && !desc.tabs.empty()) {
        const float ghostW = std::ceil(style.horizontalPadding * 2.0F + style.iconSize);
        const float ghostH = style.tabHeight;
        const float gap = style.interTabGap;
        const float originX = desc.groupDrag->pointer.x + kGhostOffsetX * desc.scale.Value();
        const float originY = desc.groupDrag->pointer.y + kGhostOffsetY * desc.scale.Value();
        result.layout.ghostRects.reserve(desc.tabs.size());
        for (std::size_t index = 0; index < desc.tabs.size(); ++index) {
            const float ghostX = originX + static_cast<float>(index) * (ghostW + gap);
            const dgui::Rect ghostRect{
                .min = {.x = ghostX, .y = originY},
                .max = {.x = ghostX + ghostW, .y = originY + ghostH},
            };
            result.layout.ghostRects.push_back(ghostRect);
        }
        if (!result.layout.ghostRects.empty()) {
            result.layout.ghostRect = dgui::Rect{
                .min = result.layout.ghostRects.front().min,
                .max = result.layout.ghostRects.back().max,
            };
        }
    }
    if (result.layout.ghostRect.has_value()) {
        const std::string previewId =
            desc.groupDrag.has_value()
                ? std::string(desc.groupDragHandleId.value) + ".preview"
                : std::string(desc.tabs[desc.drag->sourceIndex].id.value) + ".preview";
        DUCT_TRY_ASSIGN(auto preview, dgui::WindowScope::BeginPointerPreview(
                                          frame, previewId, *result.layout.ghostRect));
        if (preview.IsVisible()) {
            DUCT_TRY_ASSIGN(auto previewCanvas, dgui::Canvas::Create(frame));
            const std::size_t count = desc.groupDrag.has_value() ? desc.tabs.size() : 1U;
            for (std::size_t index = 0; index < count; ++index) {
                const auto& source =
                    desc.tabs[desc.groupDrag.has_value() ? index : desc.drag->sourceIndex];
                const auto& rect = desc.groupDrag.has_value() ? result.layout.ghostRects[index]
                                                              : *result.layout.ghostRect;
                const std::string ghostId = std::string(source.id.value) + ".drag-ghost";
                DUCT_TRY_ASSIGN(auto ghost,
                                Tab(context, previewCanvas,
                                        {.id = {.value = ghostId},
                                         .rect = rect,
                                         .label = desc.groupDrag.has_value() ? " " : source.label,
                                         .kind = TabKind::Pane,
                                         .fontRole = ui_theme::UiFontRole::Body,
                                         .icon = source.icon,
                                         .selected = source.selected,
                                         .interactionEnabled = false,
                                         .ghost = true,
                                         .scale = desc.scale}));
                (void)ghost;
            }
        }
        DUCT_TRY(preview.End());
    }

    return Result<PaneTabStripResult>::Ok(std::move(result));
}

} // namespace duct::editor_widgets
