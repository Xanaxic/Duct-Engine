#include "engine/ui/editor_widgets/duct_command_menu.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/editor_widgets/duct_tooltip.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

namespace duct::editor_widgets {

namespace {

constexpr float kRowHeightLogical = 24.0F;
constexpr float kHighlightInsetLogical = 1.0F;
constexpr float kSlotLogical = 16.0F;
constexpr float kIconLogical = 12.0F;
constexpr float kCheckedDotDiameterLogical = 6.0F;
constexpr float kSeparatorLogical = 8.0F;
constexpr float kMinOuterWidthLogical = 160.0F;
constexpr float kShortcutGapLogical = 18.0F;

struct CommandMenuStyle {
    ui_theme::FontBinding font{};
    ui_theme::FontBinding shortcutFont{};
    TooltipStyle tooltip;
    dgui::Color shell = 0;
    dgui::Color popupBorder = 0;
    dgui::Color text = 0;
    dgui::Color textDisabled = 0;
    dgui::Color hover = 0;
    dgui::Color active = 0;
    dgui::Color accent = 0;
    dgui::Color divider = 0;
};

struct CommandMenuMetrics {
    float scale = 1.0F;
    float shellPad = 0.0F;
    float rowPad = 0.0F;
    float endPad = 0.0F;
    float rowHeight = 0.0F;
    float rounding = 0.0F;
    float border = 0.0F;
    float highlightInset = 0.0F;
    float highlightRounding = 0.0F;
    float checkSlot = 0.0F;
    float chevronSlot = 0.0F;
    float iconSize = 0.0F;
    float separatorHeight = 0.0F;
    float minOuterWidth = 0.0F;
};

struct LevelLayout {
    float contentWidth = 0.0F;
    float contentHeight = 0.0F;
    bool hasCheckSlot = false;
    bool hasChevronSlot = false;
};

struct LevelDrawResult {
    bool visible = false;
    std::optional<std::string_view> activatedId{};
    bool closeStack = false;
};

[[nodiscard]] auto Invalid(std::string_view message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::string(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto ValidateItems(std::span<const CommandMenuItem> items, std::string_view owner)
    -> Result<void> {
    if (items.empty()) {
        return Invalid(std::string(owner) + " requires at least one item");
    }
    std::vector<std::string_view> seen;
    seen.reserve(items.size());
    for (const auto& item : items) {
        switch (item.kind) {
        case CommandMenuItemKind::Separator:
            if (!item.id.empty() || !item.label.empty() || !item.shortcut.empty() ||
                !item.disabledReason.empty() || item.checked.has_value() ||
                !item.children.empty()) {
                return Invalid(std::string(owner) + " separators cannot carry command fields");
            }
            break;
        case CommandMenuItemKind::Command:
            if (item.id.empty() || item.label.empty()) {
                return Invalid(std::string(owner) +
                               " commands require stable identities and labels");
            }
            if (!item.children.empty()) {
                return Invalid(std::string(owner) + " commands cannot carry children");
            }
            break;
        case CommandMenuItemKind::Group:
            if (item.id.empty() || item.label.empty()) {
                return Invalid(std::string(owner) + " groups require stable identities and labels");
            }
            if (item.checked.has_value()) {
                return Invalid(std::string(owner) + " groups cannot carry a checked projection");
            }
            if (!item.children.empty() || !item.disabled) {
                DUCT_TRY(ValidateItems(item.children, owner));
            }
            break;
        default:
            return Invalid(std::string(owner) + " item kind is out of range");
        }
        if (item.kind != CommandMenuItemKind::Separator) {
            if (std::ranges::find(seen, item.id) != seen.end()) {
                return Invalid(std::string(owner) + " item identities must be unique");
            }
            seen.push_back(item.id);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateDesc(const CommandMenuDesc& desc) -> Result<void> {
    if (desc.region != CommandMenuRegion::Ordinary && desc.region != CommandMenuRegion::Viewport) {
        return Invalid("CommandMenu region is out of range");
    }
    if (desc.popupId.empty()) {
        return Invalid("CommandMenu requires a stable popup id");
    }
    if (!std::isfinite(desc.origin.x) || !std::isfinite(desc.origin.y)) {
        return Invalid("CommandMenu requires a finite origin");
    }
    return ValidateItems(desc.items, "CommandMenu");
}

[[nodiscard]] auto ResolveStyle(const dgui::Context& context) -> Result<CommandMenuStyle> {
    DUCT_TRY(detail::ValidateContext(context, "CommandMenu"));
    DUCT_TRY(detail::ValidateIconRole(context, ui_theme::EditorIconRole::EditorChevronRight,
                                      "CommandMenu"));
    DUCT_TRY_ASSIGN(auto font, context.ResolveFont(ui_theme::FontRole::PanelTitle));
    DUCT_TRY_ASSIGN(auto shortcutFont, context.ResolveFont(ui_theme::FontRole::Body));
    DUCT_TRY_ASSIGN(auto shell, context.ResolveColor(ui_theme::ColorRole::SurfaceChrome));
    DUCT_TRY_ASSIGN(auto popupBorder,
                    context.ResolveColor(ui_theme::ColorRole::SurfacePopupBorder));
    DUCT_TRY_ASSIGN(auto text, context.ResolveColor(ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto textDisabled, context.ResolveColor(ui_theme::ColorRole::TextDisabled));
    DUCT_TRY_ASSIGN(auto hover, context.ResolveColor(ui_theme::ColorRole::SurfaceRaisedHover));
    DUCT_TRY_ASSIGN(auto active, context.ResolveColor(ui_theme::ColorRole::SurfaceActive));
    DUCT_TRY_ASSIGN(auto accent, context.ResolveColor(ui_theme::ColorRole::Accent));
    DUCT_TRY_ASSIGN(auto divider, context.ResolveColor(ui_theme::ColorRole::Divider));
    DUCT_TRY_ASSIGN(auto body, context.ResolveFont(ui_theme::FontRole::Body));
    DUCT_TRY_ASSIGN(auto annotation, context.ResolveFont(ui_theme::FontRole::Annotation));
    DUCT_TRY_ASSIGN(auto tooltipSurface, context.ResolveColor(ui_theme::ColorRole::SurfacePopup));
    DUCT_TRY_ASSIGN(auto tooltipBorder, context.ResolveColor(ui_theme::ColorRole::BorderStrong));
    DUCT_TRY_ASSIGN(auto tooltipShortcut, context.ResolveColor(ui_theme::ColorRole::AccentHovered));
    return Result<CommandMenuStyle>::Ok({
        .font = font,
        .shortcutFont = shortcutFont,
        .tooltip = {.bodyFont = body,
                    .annotationFont = annotation,
                    .surface = dgui::WithAlpha(tooltipSurface, 248),
                    .border = dgui::WithAlpha(tooltipBorder, 210),
                    .title = text,
                    .shortcut = tooltipShortcut,
                    .hint = textDisabled},
        .shell = shell,
        .popupBorder = popupBorder,
        .text = text,
        .textDisabled = textDisabled,
        .hover = hover,
        .active = active,
        .accent = accent,
        .divider = divider,
    });
}

[[nodiscard]] auto ResolveMetrics(const dgui::Context& context) -> Result<CommandMenuMetrics> {
    DUCT_TRY_ASSIGN(auto scale, context.LayoutScale());
    const auto& metrics = context.Style().metrics;
    const float value = scale.Value();
    return Result<CommandMenuMetrics>::Ok({
        .scale = value,
        .shellPad = metrics.padXs,
        .rowPad = metrics.padSm,
        .endPad = metrics.padSm,
        .rowHeight = kRowHeightLogical * value,
        .rounding = metrics.radiusXs,
        .border = metrics.border,
        .highlightInset = kHighlightInsetLogical * value,
        .highlightRounding = metrics.radiusXs,
        .checkSlot = kSlotLogical * value,
        .chevronSlot = kSlotLogical * value,
        .iconSize = kIconLogical * value,
        .separatorHeight = kSeparatorLogical * value,
        .minOuterWidth = kMinOuterWidthLogical * value,
    });
}

[[nodiscard]] auto MeasureLevel(std::span<const CommandMenuItem> items,
                                const CommandMenuStyle& style, const CommandMenuMetrics& metrics)
    -> Result<LevelLayout> {
    LevelLayout layout;
    for (const auto& item : items) {
        if (item.kind == CommandMenuItemKind::Separator) {
            layout.contentHeight += metrics.separatorHeight;
            continue;
        }
        if (item.checked.has_value()) {
            layout.hasCheckSlot = true;
        }
        if (item.kind == CommandMenuItemKind::Group) {
            layout.hasChevronSlot = true;
        }
        DUCT_TRY_ASSIGN(auto size, dgui::MeasureText(style.font, item.label));
        if (!item.shortcut.empty()) {
            DUCT_TRY_ASSIGN(auto shortcutSize,
                            dgui::MeasureText(style.shortcutFont, item.shortcut));
            size.x += kShortcutGapLogical * metrics.scale + shortcutSize.x;
        }
        layout.contentWidth = std::max(layout.contentWidth, size.x);
        layout.contentHeight += metrics.rowHeight;
    }
    layout.contentWidth += metrics.rowPad + metrics.endPad;
    if (layout.hasCheckSlot) {
        layout.contentWidth += metrics.checkSlot;
    }
    if (layout.hasChevronSlot) {
        layout.contentWidth += metrics.chevronSlot;
    }
    return Result<LevelLayout>::Ok(layout);
}

[[nodiscard]] auto IconRect(const dgui::Rect& slot, float iconSize) noexcept -> dgui::Rect {
    const float x = slot.min.x + (slot.Width() - iconSize) * 0.5F;
    const float y = slot.min.y + (slot.Height() - iconSize) * 0.5F;
    return {.min = {.x = x, .y = y}, .max = {.x = x + iconSize, .y = y + iconSize}};
}

[[nodiscard]] auto Contains(dgui::Rect rect, dgui::Vec2 point) noexcept -> bool {
    return point.x >= rect.min.x && point.y >= rect.min.y && point.x < rect.max.x &&
           point.y < rect.max.y;
}

auto CascadeWidth(std::span<const CommandMenuItem> items, const CommandMenuStyle& style,
                  const CommandMenuMetrics& metrics, float chrome, float levelWidth)
    -> Result<float> {
    float widestChild = 0.0F;
    for (const auto& item : items) {
        if (item.kind != CommandMenuItemKind::Group || item.disabled || item.children.empty())
            continue;
        DUCT_TRY_ASSIGN(auto child, MeasureLevel(item.children, style, metrics));
        const auto childWidth = std::max(levelWidth, std::ceil(child.contentWidth + chrome));
        DUCT_TRY_ASSIGN(auto cascade,
                        CascadeWidth(item.children, style, metrics, chrome, childWidth));
        widestChild = std::max(widestChild, cascade);
    }
    return Result<float>::Ok(levelWidth + widestChild);
}

auto DrawMenuLevel(const dgui::Context& context, dgui::Canvas& hostCanvas,
                   const CommandMenuStyle& style, const CommandMenuMetrics& metrics,
                   std::string_view popupId, dgui::Vec2 origin,
                   std::span<const CommandMenuItem> items, bool interactionEnabled,
                   float parentOuterWidth, bool placeOrigin, dgui::Rect hostBounds,
                   std::string_view title = {},
                   const detail::ViewportPopupStyle* viewportStyle = nullptr)
    -> Result<LevelDrawResult> {
    DUCT_TRY_ASSIGN(auto layout, MeasureLevel(items, style, metrics));
    if (!title.empty()) {
        DUCT_TRY_ASSIGN(auto titleSize, dgui::MeasureText(style.shortcutFont, title));
        layout.contentWidth = std::max(layout.contentWidth, titleSize.x + metrics.rowPad * 2.0F);
        layout.contentHeight += metrics.rowHeight + metrics.separatorHeight;
    }
    const float chrome = metrics.shellPad * 2.0F + (viewportStyle ? 0.0F : metrics.border * 2.0F);
    const float outerWidth = std::max(
        {std::ceil(layout.contentWidth + chrome), parentOuterWidth, metrics.minOuterWidth});
    layout.contentWidth = outerWidth - chrome;
    const float outerHeight = std::ceil(layout.contentHeight + chrome);

    if (placeOrigin) {
        if (parentOuterWidth == 0.0F) {
            // Leave room for right-opening levels. Native window clamping each child
            // independently would overlap its parent and make rows in that chain unreachable.
            DUCT_TRY_ASSIGN(auto cascadeWidth,
                            CascadeWidth(items, style, metrics, chrome, outerWidth));
            if (cascadeWidth <= hostBounds.Width())
                origin.x = std::clamp(origin.x, hostBounds.min.x, hostBounds.max.x - cascadeWidth);
        }
        DUCT_TRY(dgui::SetNextWindowPosition(context, origin));
    }
    DUCT_TRY(dgui::SetNextWindowSize(context, {.x = outerWidth, .y = outerHeight}));
    DUCT_TRY_ASSIGN(
        auto popupStyle,
        dgui::StyleScope::Begin(
            context, {.preset = dgui::StylePreset::Popup,
                      .padding = {.x = metrics.shellPad, .y = metrics.shellPad},
                      .firstColor = viewportStyle ? viewportStyle->transparent : style.shell,
                      .secondColor = viewportStyle ? viewportStyle->transparent : style.popupBorder,
                      .popupRounding = metrics.rounding}));
    DUCT_TRY_ASSIGN(auto popup, dgui::PopupScope::Begin(context, {.stableId = popupId,
                                                                  .noResize = true,
                                                                  .noMove = true,
                                                                  .noScrollbar = true,
                                                                  .noScrollWithMouse = true,
                                                                  .autoResize = false,
                                                                  .closeOnEscape = false}));
    LevelDrawResult result{.visible = popup.IsVisible()};
    if (!popup.IsVisible()) {
        DUCT_TRY(popupStyle.End());
        return Result<LevelDrawResult>::Ok(result);
    }

    DUCT_TRY_ASSIGN(auto canvas, hostCanvas.CreateForActiveWindow());
    if (viewportStyle) {
        const auto position = canvas.WindowPosition();
        const auto size = canvas.WindowSize();
        DUCT_TRY(detail::DrawViewportPopupShell(
            canvas, {.min = position, .max = {position.x + size.x, position.y + size.y}},
            *viewportStyle));
    }
    DUCT_TRY_ASSIGN(auto input, dgui::QueryInputState(context));
    const auto contentOrigin = viewportStyle
                                   ? dgui::Vec2{canvas.WindowPosition().x + metrics.shellPad,
                                                canvas.WindowPosition().y + metrics.shellPad}
                                   : canvas.CursorScreenPosition();

    struct LaidOutEntry {
        const CommandMenuItem* item = nullptr;
        dgui::Rect row{};
        bool separator = false;
    };
    std::vector<LaidOutEntry> entries;
    entries.reserve(items.size());
    float layoutY = contentOrigin.y;
    if (!title.empty()) {
        DUCT_TRY(canvas.AddTextClipped(
            style.shortcutFont,
            {contentOrigin.x + metrics.rowPad,
             layoutY + (metrics.rowHeight - style.shortcutFont.sizePx) * 0.5F},
            style.textDisabled, title, {contentOrigin.x, layoutY},
            {contentOrigin.x + layout.contentWidth, layoutY + metrics.rowHeight}));
        layoutY += metrics.rowHeight;
        DUCT_TRY(canvas.AddLine(
            {contentOrigin.x, layoutY + metrics.separatorHeight * 0.5F},
            {contentOrigin.x + layout.contentWidth, layoutY + metrics.separatorHeight * 0.5F},
            style.divider, metrics.border));
        layoutY += metrics.separatorHeight;
        DUCT_TRY(dgui::Dummy(context,
                             {layout.contentWidth, metrics.rowHeight + metrics.separatorHeight}));
    }
    for (const auto& item : items) {
        if (item.kind == CommandMenuItemKind::Separator) {
            entries.push_back({
                .row = {.min = {.x = contentOrigin.x, .y = layoutY},
                        .max = {.x = contentOrigin.x + layout.contentWidth,
                                .y = layoutY + metrics.separatorHeight}},
                .separator = true,
            });
            layoutY += metrics.separatorHeight;
            continue;
        }
        entries.push_back({
            .item = &item,
            .row = {.min = {.x = contentOrigin.x, .y = layoutY},
                    .max = {.x = contentOrigin.x + layout.contentWidth,
                            .y = layoutY + metrics.rowHeight}},
        });
        layoutY += metrics.rowHeight;
    }

    std::optional<std::size_t> hotRow;
    std::size_t scanIndex = 0;
    for (const auto& entry : entries) {
        if (entry.separator || entry.item == nullptr) {
            continue;
        }
        if (!entry.item->disabled && interactionEnabled && input.pointerHoverAllowed &&
            input.pointerPositionValid && Contains(entry.row, input.pointerPosition)) {
            hotRow = scanIndex;
        }
        ++scanIndex;
    }

    struct OpenGroup {
        std::string popupId;
        dgui::Vec2 origin{};
        std::span<const CommandMenuItem> children{};
        bool placeOrigin = false;
    };
    std::optional<OpenGroup> openGroup;
    std::size_t rowIndex = 0;

    for (const auto& entry : entries) {
        if (entry.separator) {
            const float lineY = entry.row.min.y + metrics.separatorHeight * 0.5F;
            DUCT_TRY(canvas.AddLine({.x = contentOrigin.x, .y = lineY},
                                    {.x = contentOrigin.x + layout.contentWidth, .y = lineY},
                                    style.divider, metrics.border));
            DUCT_TRY(dgui::SetCursorScreenPosition(context,
                                                   {.x = contentOrigin.x, .y = entry.row.min.y}));
            DUCT_TRY(
                dgui::Dummy(context, {.x = layout.contentWidth, .y = metrics.separatorHeight}));
            continue;
        }

        const CommandMenuItem& item = *entry.item;
        const dgui::Rect& row = entry.row;
        const std::string itemId = std::string(popupId) + ".item." + std::string(item.id);
        const bool rowDisabled = item.disabled || !interactionEnabled;
        const bool rowHot = hotRow.has_value() && *hotRow == rowIndex;
        const bool siblingHot = hotRow.has_value() && *hotRow != rowIndex;
        const bool rowPressed = rowHot && input.primaryPointerDown;
        DUCT_TRY_ASSIGN(
            auto interaction,
            canvas.HitTarget({.id = {.value = itemId}, .rect = row, .disabled = false}));
        const std::string childPopupId = std::string(popupId) + ".group." + std::string(item.id);
        DUCT_TRY_ASSIGN(const bool childOpen, item.kind == CommandMenuItemKind::Group
                                                  ? dgui::IsPopupOpen(context, childPopupId)
                                                  : Result<bool>::Ok(false));
        const bool keepOpenChrome = childOpen && !siblingHot;
        const bool highlighted = !rowDisabled && (rowHot || keepOpenChrome || rowPressed);
        if (highlighted) {
            const dgui::Rect highlight{
                .min = {.x = row.min.x, .y = row.min.y + metrics.highlightInset},
                .max = {.x = row.max.x, .y = row.max.y - metrics.highlightInset},
            };
            const auto fill = rowPressed ? style.active : style.hover;
            DUCT_TRY(canvas.AddRectFilled(highlight.min, highlight.max, fill,
                                          metrics.highlightRounding));
        }

        float textX = row.min.x + metrics.rowPad;
        if (layout.hasCheckSlot) {
            if (item.checked.value_or(false)) {
                const dgui::Rect slot{
                    .min = {.x = row.min.x, .y = row.min.y},
                    .max = {.x = row.min.x + metrics.checkSlot, .y = row.max.y},
                };
                const dgui::Vec2 center{(slot.min.x + slot.max.x) * 0.5F,
                                        (slot.min.y + slot.max.y) * 0.5F};
                DUCT_TRY(canvas.AddCircleFilled(
                    center, kCheckedDotDiameterLogical * metrics.scale * 0.5F, style.accent));
            }
            textX += metrics.checkSlot;
        }
        const auto textColor = rowDisabled ? style.textDisabled : style.text;
        const dgui::Vec2 textPos{
            .x = textX,
            .y = row.min.y + (metrics.rowHeight - style.font.sizePx) * 0.5F,
        };
        DUCT_TRY(canvas.AddText(style.font, textPos, textColor, item.label));
        if (!item.shortcut.empty()) {
            DUCT_TRY_ASSIGN(auto shortcutSize,
                            canvas.MeasureText(style.shortcutFont, item.shortcut));
            DUCT_TRY(canvas.AddText(
                style.shortcutFont,
                {.x = row.max.x - metrics.endPad -
                      (layout.hasChevronSlot ? metrics.chevronSlot : 0.0F) - shortcutSize.x,
                 .y = row.min.y + (metrics.rowHeight - style.shortcutFont.sizePx) * 0.5F},
                style.textDisabled, item.shortcut));
        }
        if (layout.hasChevronSlot && item.kind == CommandMenuItemKind::Group) {
            const dgui::Rect slot{
                .min = {.x = row.max.x - metrics.chevronSlot, .y = row.min.y},
                .max = {.x = row.max.x, .y = row.max.y},
            };
            const auto icon = IconRect(slot, metrics.iconSize);
            DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::EditorChevronRight, icon.min,
                                    icon.max, textColor));
        }

        if (item.disabled && !item.disabledReason.empty() && interactionEnabled) {
            DUCT_TRY_ASSIGN(const bool hovered, dgui::QueryPointerHover(context, row));
            DUCT_TRY_ASSIGN(const bool ready,
                            TooltipReady(context, {itemId}, hovered, interaction.focused));
            if (ready) {
                const TooltipMetrics tooltipMetrics;
                TooltipDesc tooltip{.title = item.label, .hint = item.disabledReason};
                const dgui::Rect anchor{
                    .min = {canvas.WindowPosition().x, row.min.y},
                    .max = {canvas.WindowPosition().x + canvas.WindowSize().x, row.max.y}};
                DUCT_TRY_ASSIGN(auto scale, context.LayoutScale());
                DUCT_TRY_ASSIGN(tooltip.rect,
                                PositionTooltip(canvas, tooltip, anchor, hostBounds, style.tooltip,
                                                tooltipMetrics, scale));
                DUCT_TRY_ASSIGN(auto clip, canvas.BeginClipScope({.min = hostBounds.min,
                                                                  .max = hostBounds.max,
                                                                  .intersect = false}));
                DUCT_TRY(Tooltip(canvas, tooltip, style.tooltip, tooltipMetrics, scale));
                DUCT_TRY(clip.End());
            }
        }

        if (item.kind == CommandMenuItemKind::Command && interaction.pressed && !rowDisabled) {
            result.activatedId = item.id;
            result.closeStack = true;
            DUCT_TRY(dgui::CloseCurrentPopup(context));
        }
        if (item.kind == CommandMenuItemKind::Group) {
            const bool openThisGroup =
                !rowDisabled && (rowHot || interaction.pressed || keepOpenChrome);
            if (childOpen && !openThisGroup) {
                DUCT_TRY(dgui::ClosePopup(context, childPopupId));
            } else if (openThisGroup) {
                const auto windowPos = canvas.WindowPosition();
                const auto windowSize = canvas.WindowSize();
                openGroup = OpenGroup{
                    .popupId = childPopupId,
                    .origin = {.x = windowPos.x + windowSize.x, .y = row.min.y - metrics.shellPad},
                    .children = item.children,
                    .placeOrigin = !childOpen,
                };
                if ((rowHot || interaction.pressed) && !childOpen) {
                    DUCT_TRY(dgui::OpenPopup(context, childPopupId));
                }
            }
        }
        ++rowIndex;
    }

    if (openGroup.has_value() && !result.closeStack) {
        DUCT_TRY_ASSIGN(auto child,
                        DrawMenuLevel(context, hostCanvas, style, metrics, openGroup->popupId,
                                      openGroup->origin, openGroup->children, interactionEnabled,
                                      canvas.WindowSize().x, openGroup->placeOrigin, hostBounds, {},
                                      viewportStyle));
        if (child.activatedId.has_value()) {
            result.activatedId = child.activatedId;
            result.closeStack = true;
            DUCT_TRY(dgui::CloseCurrentPopup(context));
        }
    }

    DUCT_TRY(popup.End());
    DUCT_TRY(popupStyle.End());
    return Result<LevelDrawResult>::Ok(result);
}

} // namespace

auto CommandMenu(const dgui::Context& context, dgui::Canvas& canvas, const CommandMenuDesc& desc)
    -> Result<CommandMenuResult> {
    DUCT_TRY(ValidateDesc(desc));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<CommandMenuResult>::Err(
            ErrorCode::InvalidData, "CommandMenu requires a canvas from the active DGUI frame",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto style, ResolveStyle(context));
    DUCT_TRY_ASSIGN(auto metrics, ResolveMetrics(context));
    std::optional<detail::ViewportPopupStyle> viewportStyle;
    auto origin = desc.origin;
    if (desc.region == CommandMenuRegion::Viewport) {
        DUCT_TRY_ASSIGN(auto resolved, detail::ResolveViewportPopupStyle(context));
        viewportStyle = resolved;
        style.font = resolved.font;
        style.shell = resolved.shell;
        style.popupBorder = resolved.border;
        style.text = resolved.text;
        style.hover = resolved.hover;
        style.active = resolved.active;
        metrics.shellPad = resolved.shellPad;
        metrics.checkSlot = 14.0F * metrics.scale;
        metrics.rowPad = resolved.textInset - metrics.checkSlot;
        metrics.endPad = resolved.endInset;
        metrics.rowHeight = resolved.rowHeight;
        metrics.rounding = resolved.rounding;
        metrics.border = resolved.borderWidth;
        metrics.highlightInset = 0.0F;
        metrics.highlightRounding = resolved.rowRounding;
        metrics.minOuterWidth = resolved.minWidth;
        origin.y += resolved.anchorGap;
    }
    DUCT_TRY_ASSIGN(const bool wasOpen, dgui::IsPopupOpen(context, desc.popupId));
    if (desc.openRequested && desc.interactionEnabled && !wasOpen) {
        DUCT_TRY(dgui::OpenPopup(context, desc.popupId));
    }
    const auto hostPosition = canvas.WindowPosition();
    const auto hostSize = canvas.WindowSize();
    const dgui::Rect hostBounds{.min = hostPosition,
                                .max = {hostPosition.x + hostSize.x, hostPosition.y + hostSize.y}};
    DUCT_TRY_ASSIGN(auto drawn,
                    DrawMenuLevel(context, canvas, style, metrics, desc.popupId, origin, desc.items,
                                  desc.interactionEnabled, 0.0F, !wasOpen, hostBounds, desc.title,
                                  viewportStyle ? &*viewportStyle : nullptr));
    return Result<CommandMenuResult>::Ok({
        .visible = drawn.visible,
        .activatedId = drawn.activatedId,
    });
}

} // namespace duct::editor_widgets
