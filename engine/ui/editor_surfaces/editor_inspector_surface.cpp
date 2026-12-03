#include "engine/ui/editor_surfaces/editor_inspector_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_checkbox.h"
#include "engine/ui/editor_widgets/duct_color_picker.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_inspector_section_header.h"
#include "engine/ui/editor_widgets/duct_number_field.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"
#include "engine/ui/editor_widgets/duct_row.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"
#include "engine/ui/editor_widgets/duct_segmented_control.h"
#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/editor_widgets/duct_tooltip.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor::inspector {

namespace {

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct DrawContext {
    dgui::Canvas& canvas;
    const dgui::Context& dguiContext;
    const Desc& desc;
    DrawResult result;
    ui_runtime::LayoutScale scale;
    editor_widgets::TooltipDesc tooltip{};
    std::string resetTooltip{};
};

struct PropertyInteraction {
    bool active = false;
    bool pressed = false;
    bool hovered = false;
};

constexpr float kHeaderHeight = 27.0F;
constexpr float kIdentityHeight = 60.0F;
constexpr float kSectionHeaderHeight = 26.0F;
constexpr float kSectionGap = 8.0F;
constexpr float kPropertyRowHeight = 26.0F;
constexpr float kResetColumnWidth = 24.0F;
constexpr float kScrollbarGutterWidth = 11.0F;
constexpr float kInlineTextPadding = 4.0F;
constexpr float kInlineWarningIconSize = 12.0F;
constexpr float kInlineWarningIconGap = 6.0F;

[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToRect(const dgui::Rect& rect) noexcept -> Rect {
    return {.x = rect.min.x,
            .y = rect.min.y,
            .width = rect.max.x - rect.min.x,
            .height = rect.max.y - rect.min.y};
}

[[nodiscard]] auto ToDguiRect(const Rect& rect) noexcept -> dgui::Rect {
    return {.min = Min(rect), .max = Max(rect)};
}

[[nodiscard]] auto IsValidFont(const ui_theme::FontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.scale.Value();
}

[[nodiscard]] auto DrawPropertyTooltip(DrawContext& context) -> Result<void> {
    const auto& desc = context.desc;
    if (desc.tooltipCanvas == nullptr || context.tooltip.title.empty())
        return Result<void>::Ok();
    auto& foreground = *desc.tooltipCanvas;
    DUCT_TRY_ASSIGN(auto surface,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::SurfacePopup));
    const editor_widgets::TooltipStyle style{.bodyFont = desc.fonts.body,
                                             .annotationFont = desc.fonts.body,
                                             .surface = dgui::WithAlpha(surface, 248),
                                             .border =
                                                 dgui::WithAlpha(desc.style.borderStrong, 210),
                                             .title = desc.style.text,
                                             .hint = desc.style.textSecondary};
    const editor_widgets::TooltipMetrics metrics;
    const auto origin = foreground.WindowPosition();
    const auto size = foreground.WindowSize();
    const dgui::Rect bounds{origin, {origin.x + size.x, origin.y + size.y}};
    const auto anchor = context.tooltip.rect;
    DUCT_TRY_ASSIGN(context.tooltip.rect,
                    editor_widgets::PositionTooltip(foreground, context.tooltip, anchor, bounds,
                                                    style, metrics, context.scale));
    DUCT_TRY_ASSIGN(auto clip, foreground.BeginClipScope(
                                   {.min = bounds.min, .max = bounds.max, .intersect = false}));
    DUCT_TRY(editor_widgets::Tooltip(foreground, context.tooltip, style, metrics, context.scale));
    return clip.End();
}

[[nodiscard]] auto LabelWidth(const DrawContext& context, float sectionWidth) noexcept -> float {
    return std::clamp(sectionWidth * 0.38F, Scaled(context, 118), Scaled(context, 158));
}

[[nodiscard]] auto PanelRounding(const DrawContext& context) noexcept -> float {
    return context.dguiContext.Style().metrics.radiusSm;
}

[[nodiscard]] auto Contains(const Rect& rect, dgui::Vec2 point) noexcept -> bool {
    return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
           point.y < rect.y + rect.height;
}

[[nodiscard]] auto PropertyId(std::string_view prefix, UiKey key, std::size_t part = 0)
    -> std::string {
    return std::string(prefix) + std::to_string(key.Value()) + "." + std::to_string(part);
}

[[nodiscard]] auto HitProperty(DrawContext& context, std::string_view id, const Rect& row,
                               const Rect& action, bool enabled) -> Result<PropertyInteraction> {
    if (!context.desc.interactionEnabled || !enabled) {
        return Result<PropertyInteraction>::Ok({});
    }
    return editor_widgets::Row(context.dguiContext, context.canvas,
                               {.id = {.value = id},
                                .rect = ToDguiRect(row),
                                .primaryActionRect = ToDguiRect(action),
                                .kind = editor_widgets::RowKind::Property,
                                .scale = context.scale})
        .Map([](auto hit) {
            return PropertyInteraction{.active = hit.interaction.active,
                                       .pressed = hit.interaction.pressed,
                                       .hovered = hit.interaction.hovered};
        });
}

void AppendDiscretePropertyEdit(DrawContext& context, UiKey key, PropertyValue value) {
    context.result.intents.emplace_back(
        EditPropertyIntent{.key = key, .phase = PropertyEditPhase::Begin});
    context.result.intents.emplace_back(EditPropertyIntent{
        .key = key, .phase = PropertyEditPhase::Update, .value = std::move(value)});
    context.result.intents.emplace_back(
        EditPropertyIntent{.key = key, .phase = PropertyEditPhase::Commit});
}

[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::Color color,
                        float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}

[[nodiscard]] auto Stroke(DrawContext& context, const Rect& rect, dgui::Color color,
                          float logicalRounding = 0.0F, float logicalThickness = 1.0F)
    -> Result<void> {
    return context.canvas.AddRect(Min(rect), Max(rect), color, Scaled(context, logicalRounding),
                                  Scaled(context, logicalThickness));
}

[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::Color color, float logicalThickness = 1.0F)
    -> Result<void> {
    const float snappedY = std::floor(y / context.scale.Value()) * context.scale.Value();
    return context.canvas.AddLine({.x = x0, .y = snappedY}, {.x = x1, .y = snappedY}, color,
                                  Scaled(context, logicalThickness));
}

[[nodiscard]] auto VerticalLine(DrawContext& context, float x, float y0, float y1,
                                dgui::Color color, float logicalThickness = 1.0F) -> Result<void> {
    const float snappedX = std::floor(x / context.scale.Value()) * context.scale.Value();
    return context.canvas.AddLine({.x = snappedX, .y = y0}, {.x = snappedX, .y = y1}, color,
                                  Scaled(context, logicalThickness));
}

[[nodiscard]] auto Text(DrawContext& context, const ui_theme::FontBinding& font,
                        dgui::Vec2 position, std::string_view value, dgui::Color color)
    -> Result<void> {
    return context.canvas.AddText(font, position, color, value);
}

[[nodiscard]] auto Measure(const DrawContext& context, const ui_theme::FontBinding& font,
                           std::string_view value) -> Result<dgui::Vec2> {
    return context.canvas.MeasureText(font, value);
}

[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const ui_theme::FontBinding& font,
                                      const Rect& rect, std::string_view value, dgui::Color color,
                                      float logicalLeftInset) -> Result<void> {
    return Measure(context, font, value).AndThen([&](auto measured) {
        return Text(context, font,
                    {.x = rect.x + Scaled(context, logicalLeftInset),
                     .y = rect.y + (rect.height - measured.y) * 0.5F},
                    value, color);
    });
}

[[nodiscard]] auto TextCentered(DrawContext& context, const ui_theme::FontBinding& font,
                                const Rect& rect, std::string_view value, dgui::Color color)
    -> Result<void> {
    return Measure(context, font, value).AndThen([&](auto measured) {
        return Text(context, font,
                    {.x = rect.x + (rect.width - measured.x) * 0.5F,
                     .y = rect.y + (rect.height - measured.y) * 0.5F},
                    value, color);
    });
}

[[nodiscard]] auto ToInsetSurfaceDesc(const DrawContext& context, const Rect& rect,
                                      float logicalRounding) -> editor_widgets::InsetSurfaceDesc {
    return {.rect = {.min = Min(rect), .max = Max(rect)},
            .rounding = Scaled(context, logicalRounding),
            .scale = context.scale};
}

[[nodiscard]] auto DrawField(DrawContext& context, const Rect& rect, std::string_view value)
    -> Result<void> {
    auto surface = editor_widgets::DrawInsetSurface(context.dguiContext, context.canvas,
                                                    ToInsetSurfaceDesc(context, rect, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    return TextVerticalCenter(context, context.desc.fonts.body, rect, value,
                              context.desc.style.text, 7.0F);
}

[[nodiscard]] auto DrawUtilityButton(DrawContext& context, const Rect& rect, std::string_view glyph)
    -> Result<void> {
    auto surface = editor_widgets::DrawInsetSurface(context.dguiContext, context.canvas,
                                                    ToInsetSurfaceDesc(context, rect, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    return TextCentered(context, context.desc.fonts.body, rect, glyph,
                        context.desc.style.textSecondary);
}

[[nodiscard]] auto DrawTransformLock(DrawContext& context, const Rect& section, float y)
    -> Result<void> {
    const Rect button{.x =
                          section.x + (LabelWidth(context, section.width) - Scaled(context, 25.0F)),
                      .y = y + Scaled(context, 4.0F),
                      .width = Scaled(context, 19.0F),
                      .height = Scaled(context, 19.0F)};
    auto surface = editor_widgets::DrawInsetSurface(context.dguiContext, context.canvas,
                                                    ToInsetSurfaceDesc(context, button, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    return context.canvas.AddIcon(
        ui_theme::EditorIconRole::EditorLock,
        {.x = button.x + Scaled(context, 3.0F), .y = button.y + Scaled(context, 3.0F)},
        {.x = button.x + Scaled(context, 16.0F), .y = button.y + Scaled(context, 16.0F)},
        context.desc.style.textMuted);
}

[[nodiscard]] auto DrawMeshThumbnail(DrawContext& context, const Rect& rect) -> Result<void> {
    auto surface = editor_widgets::DrawInsetSurface(context.dguiContext, context.canvas,
                                                    ToInsetSurfaceDesc(context, rect, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    const Rect mesh{.x = rect.x + rect.width * 0.38F,
                    .y = rect.y + Scaled(context, 8.0F),
                    .width = rect.width * 0.24F,
                    .height = rect.height - Scaled(context, 16.0F)};
    auto gradient = context.canvas.AddRectFilledMultiColor(
        Min(mesh), Max(mesh), context.desc.style.meshGradient[0],
        context.desc.style.meshGradient[1], context.desc.style.meshGradient[2],
        context.desc.style.meshGradient[3]);
    if (gradient.IsErr()) {
        return gradient;
    }
    auto border = Stroke(context, mesh, context.desc.style.borderStrong);
    if (border.IsErr()) {
        return border;
    }
    auto detail = VerticalLine(context, mesh.x + mesh.width * 0.35F, mesh.y + Scaled(context, 3.0F),
                               mesh.y + mesh.height - Scaled(context, 3.0F),
                               dgui::WithAlpha(context.desc.style.textSecondary, 100));
    if (detail.IsErr()) {
        return detail;
    }
    return HorizontalLine(
        context, rect.x + Scaled(context, 1.0F), rect.x + rect.width - Scaled(context, 1.0F),
        rect.y + rect.height - Scaled(context, 2.0F), context.desc.style.accent, 2.0F);
}

[[nodiscard]] auto DrawMaterialThumbnail(DrawContext& context, const Rect& rect) -> Result<void> {
    auto surface = editor_widgets::DrawInsetSurface(context.dguiContext, context.canvas,
                                                    ToInsetSurfaceDesc(context, rect, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    const dgui::Vec2 center{.x = rect.x + rect.width * 0.5F,
                            .y = rect.y + rect.height * 0.5F - Scaled(context, 1.0F)};
    const float radius = std::min(rect.width, rect.height) * 0.31F;
    auto base = context.canvas.AddCircleFilled(center, radius, context.desc.style.materialBase, 32);
    if (base.IsErr()) {
        return base;
    }
    auto mid = context.canvas.AddCircleFilled(
        {.x = center.x - radius * 0.25F, .y = center.y - radius * 0.28F}, radius * 0.58F,
        context.desc.style.materialMid, 24);
    if (mid.IsErr()) {
        return mid;
    }
    auto highlight = context.canvas.AddCircleFilled(
        {.x = center.x - radius * 0.42F, .y = center.y - radius * 0.46F}, radius * 0.18F,
        context.desc.style.materialHighlight, 16);
    if (highlight.IsErr()) {
        return highlight;
    }
    auto outline = context.canvas.AddCircle(center, radius, context.desc.style.materialOutline, 32,
                                            Scaled(context, 1.0F));
    if (outline.IsErr()) {
        return outline;
    }
    return HorizontalLine(
        context, rect.x + Scaled(context, 1.0F), rect.x + rect.width - Scaled(context, 1.0F),
        rect.y + rect.height - Scaled(context, 2.0F), context.desc.style.accent, 2.0F);
}

[[nodiscard]] auto DrawAxisRow(DrawContext& context, const Rect& section, float y,
                               const AxisRowModel& row) -> Result<void> {
    auto label = TextVerticalCenter(context, context.desc.fonts.body,
                                    {.x = section.x,
                                     .y = y,
                                     .width = LabelWidth(context, section.width),
                                     .height = Scaled(context, 27.0F)},
                                    row.label, context.desc.style.textSecondary, 12.0F);
    if (label.IsErr()) {
        return label;
    }
    const float startX = section.x + (LabelWidth(context, section.width) + Scaled(context, 8.0));
    const float fieldWidth =
        (section.width - (LabelWidth(context, section.width) + Scaled(context, 22.0))) / 3.0F;
    for (std::size_t index = 0; index < row.values.size(); ++index) {
        const Rect field{.x = startX +
                              static_cast<float>(index) * (fieldWidth + Scaled(context, 3.0F)),
                         .y = y + Scaled(context, 2.0F),
                         .width = fieldWidth,
                         .height = Scaled(context, 23.0F)};
        auto inset = editor_widgets::DrawInsetSurface(context.dguiContext, context.canvas,
                                                      ToInsetSurfaceDesc(context, field, 2.0F));
        if (inset.IsErr()) {
            return inset;
        }
        auto axis = Fill(context,
                         {.x = field.x + Scaled(context, 4.0F),
                          .y = field.y + Scaled(context, 4.0F),
                          .width = Scaled(context, 2.0F),
                          .height = field.height - Scaled(context, 8.0F)},
                         context.desc.style.axisColors[index], Scaled(context, 1.0F));
        if (axis.IsErr()) {
            return axis;
        }
        auto value = TextVerticalCenter(context, context.desc.fonts.body, field, row.values[index],
                                        context.desc.style.text, 10.0F);
        if (value.IsErr()) {
            return value;
        }
    }
    return DrawTransformLock(context, section, y);
}

[[nodiscard]] auto DrawAssetRow(DrawContext& context, const Rect& section, float y,
                                const AssetRowModel& row) -> Result<void> {
    const float bodyHeight = Scaled(context, 82.0F);
    auto label = TextVerticalCenter(
        context, context.desc.fonts.body,
        {.x = section.x, .y = y, .width = LabelWidth(context, section.width), .height = bodyHeight},
        row.label, context.desc.style.textSecondary, 12.0F);
    if (label.IsErr()) {
        return label;
    }
    const float contentX = section.x + (LabelWidth(context, section.width) + Scaled(context, 12.0));
    const Rect thumbnail{.x = contentX,
                         .y = y + Scaled(context, 8.0F),
                         .width = Scaled(context, 55.0F),
                         .height = Scaled(context, 62.0F)};
    auto thumbnailDrawn = row.thumbnail == ThumbnailKind::Mesh
                              ? DrawMeshThumbnail(context, thumbnail)
                              : DrawMaterialThumbnail(context, thumbnail);
    if (thumbnailDrawn.IsErr()) {
        return thumbnailDrawn;
    }
    const float fieldX = thumbnail.x + thumbnail.width + Scaled(context, 8.0F);
    auto field = editor_widgets::DrawSelectTrigger(
        context.dguiContext, context.canvas,
        {.rect =
             ToDguiRect(Rect{.x = fieldX,
                             .y = y + Scaled(context, 8.0F),
                             .width = section.x + section.width - fieldX - Scaled(context, 12.0F),
                             .height = Scaled(context, 20.0F)}),
         .label = row.value,
         .fontRole = ui_theme::FontRole::Body,
         .disabled = true,
         .triggerStyle = editor_widgets::SelectTriggerStyle::CompactInset});
    if (field.IsErr()) {
        return field;
    }
    for (std::size_t index = 0; index < row.utilityGlyphs.size(); ++index) {
        auto button =
            DrawUtilityButton(context,
                              {.x = fieldX + static_cast<float>(index) * Scaled(context, 29.0F),
                               .y = y + Scaled(context, 39.0F),
                               .width = Scaled(context, 23.0F),
                               .height = Scaled(context, 23.0F)},
                              row.utilityGlyphs[index]);
        if (button.IsErr()) {
            return button;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawPropertyLabel(DrawContext& context, const Rect& section, float y,
                                     std::string_view label, std::optional<dgui::Color> color = {},
                                     float reserved = 0) -> Result<void> {
    return TextVerticalCenter(context, context.desc.fonts.body,
                              {.x = section.x,
                               .y = y,
                               .width = LabelWidth(context, section.width) - reserved,
                               .height = Scaled(context, kPropertyRowHeight)},
                              label, color.value_or(context.desc.style.textSecondary), 12.0F);
}

[[nodiscard]] auto PropertyValueRect(const DrawContext& context, const Rect& section,
                                     float y) noexcept -> Rect {
    const float label = LabelWidth(context, section.width);
    return {section.x + label + Scaled(context, 7.0F), y + Scaled(context, 2.0F),
            std::max(0.0F, section.width - label - Scaled(context, 7 + kResetColumnWidth)),
            Scaled(context, 22.0F)};
}

template <typename Option>
[[nodiscard]] auto MaxOptionWidth(const DrawContext& context, std::span<const Option> options)
    -> Result<float> {
    float widest = 0.0F;
    for (const auto& option : options) {
        DUCT_TRY_ASSIGN(auto size, Measure(context, context.desc.fonts.body, option.label));
        widest = std::max(widest, size.x);
    }
    return Result<float>::Ok(widest);
}

[[nodiscard]] auto DrawSegmentedRow(DrawContext& context, const Rect& section, float y,
                                    const EnumRowModel& row) -> Result<void> {
    const auto& font = context.desc.fonts.body;
    DUCT_TRY(DrawPropertyLabel(context, section, y, row.label));
    auto group = PropertyValueRect(context, section, y);
    group.width = std::min(group.width, Scaled(context, row.options.size() == 2 ? 148.0F : 200.0F));
    const bool editable = context.desc.interactionEnabled && row.access == PropertyAccess::Editable;
    std::vector<editor_widgets::SegmentOption> segments;
    std::vector<std::string> ids;
    segments.reserve(row.options.size());
    ids.reserve(row.options.size());
    for (std::size_t index = 0; index < row.options.size(); ++index) {
        ids.push_back(PropertyId("editor.inspector.segment.", row.key, index));
        const auto& option = row.options[index];
        segments.push_back({.id = {ids.back()},
                            .label = option.label,
                            .selected = option.rawValue == row.rawValue});
    }
    DUCT_TRY_ASSIGN(const auto result,
                    editor_widgets::SegmentedControl(context.dguiContext, context.canvas,
                                                     {.value = "editor.inspector.segment"},
                                                     ToDguiRect(group), font, segments, !editable));
    if (result.pressed)
        AppendDiscretePropertyEdit(context, row.key, row.options[*result.pressed].rawValue);
    if (result.hovered && context.desc.interactionEnabled) {
        const auto index = *result.hovered;
        const auto& option = row.options[index];
        if (!option.hint.empty()) {
            DUCT_TRY_ASSIGN(const bool ready,
                            editor_widgets::TooltipReady(context.dguiContext, segments[index].id,
                                                         true, result.focused));
            if (ready)
                context.tooltip = {
                    .rect = result.hoveredRect, .title = option.label, .hint = option.hint};
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto VectorField(const DrawContext& context, const Rect& group,
                               std::size_t axis) noexcept -> dgui::Rect {
    const float gap = Scaled(context, 4);
    const float width = std::max(0.0F, group.width - 2 * gap) / 3;
    const float x = group.x + static_cast<float>(axis) * (width + gap);
    return ToDguiRect({x, group.y, width, group.height});
}

[[nodiscard]] auto DrawBoolProperty(DrawContext& context, const Rect& propertyRow,
                                    const Rect& checkbox, const BoolRowModel& row,
                                    std::string_view id) -> Result<void> {
    auto state = editor_widgets::CheckboxState::Unchecked;
    if (row.indeterminate) {
        state = editor_widgets::CheckboxState::Indeterminate;
    } else if (row.checked) {
        state = editor_widgets::CheckboxState::Checked;
    }
    auto drawn = editor_widgets::DrawCheckbox(context.dguiContext, context.canvas,
                                              {.rect = {.min = Min(checkbox), .max = Max(checkbox)},
                                               .state = state,
                                               .scale = context.scale,
                                               .compact = checkbox.width < Scaled(context, 18)});
    if (drawn.IsErr() || row.access != PropertyAccess::Editable) {
        return drawn;
    }
    auto interaction = HitProperty(context, id, propertyRow, checkbox, true);
    if (interaction.IsErr()) {
        return Result<void>::Err(std::move(interaction).TakeError());
    }
    if (interaction.Unwrap().pressed) {
        AppendDiscretePropertyEdit(context, row.key, !row.checked);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawBoolRow(DrawContext& context, const Rect& section, float y,
                               const BoolRowModel& row) -> Result<void> {
    DUCT_TRY(DrawPropertyLabel(context, section, y, row.label));
    const Rect checkbox{.x = PropertyValueRect(context, section, y).x,
                        .y = y + Scaled(context, 6),
                        .width = Scaled(context, 14),
                        .height = Scaled(context, 14)};
    return DrawBoolProperty(context,
                            {section.x, y, section.width - Scaled(context, kResetColumnWidth),
                             Scaled(context, kPropertyRowHeight)},
                            checkbox, row, PropertyId("editor.inspector.bool.", row.key));
}

[[nodiscard]] auto TextRowColor(const dgui::Context& gui, const TextRowModel& row,
                                dgui::Color regular) -> Result<dgui::Color> {
    if (row.error)
        return gui.ResolveColor(ui_theme::ColorRole::Error);
    if (row.warning)
        return gui.ResolveColor(ui_theme::ColorRole::Warning);
    return Result<dgui::Color>::Ok(regular);
}

struct InlineTextLayout {
    std::string wrapped;
    float advance = 0.0F;
};

[[nodiscard]] auto LayoutInlineText(const DrawContext& context, float width,
                                    const TextRowModel& row) -> Result<InlineTextLayout> {
    const auto& font = context.desc.fonts.body;
    const float inset =
        row.warning ? 24.0F + kInlineWarningIconSize + kInlineWarningIconGap : 24.0F;
    DUCT_TRY_ASSIGN(
        auto wrapped,
        context.canvas.WrapText(font, row.value, std::max(1.0F, width - Scaled(context, inset))));
    DUCT_TRY_ASSIGN(const auto size, Measure(context, font, wrapped));
    const float advance =
        2.0F * kInlineTextPadding +
        std::max(size.y / context.scale.Value(), row.warning ? kInlineWarningIconSize : 0.0F);
    return Result<InlineTextLayout>::Ok({std::move(wrapped), advance});
}

[[nodiscard]] auto DrawTextRow(DrawContext& context, const Rect& section, float y,
                               const TextRowModel& row, const InlineTextLayout* inlineText)
    -> Result<void> {
    DUCT_TRY_ASSIGN(const auto color, TextRowColor(context.dguiContext, row,
                                                   row.muted ? context.desc.style.textMuted
                                                             : context.desc.style.text));
    if (!row.fullWidth)
        DUCT_TRY(DrawPropertyLabel(context, section, y, row.label,
                                   row.error ? color : context.desc.style.textSecondary));
    if (context.desc.interactionEnabled && !row.diagnostic.empty()) {
        const auto rect =
            ToDguiRect({section.x, y, section.width,
                        Scaled(context, inlineText ? inlineText->advance : row.advance)});
        DUCT_TRY_ASSIGN(const bool hovered, dgui::QueryPointerHover(context.dguiContext, rect));
        DUCT_TRY_ASSIGN(const bool ready,
                        editor_widgets::TooltipReady(
                            context.dguiContext,
                            {PropertyId("editor.inspector.diagnostic.", row.key)}, hovered));
        if (ready)
            context.tooltip = {.rect = rect, .title = row.diagnostic};
    }
    if (inlineText) {
        const float left = section.x + Scaled(context, 12);
        const float textTop = y + Scaled(context, kInlineTextPadding);
        const float iconSize = Scaled(context, kInlineWarningIconSize);
        const float iconAdvance =
            row.warning ? iconSize + Scaled(context, kInlineWarningIconGap) : 0;
        if (row.warning) {
            // Align to the first line, not the top of the icon or the center of wrapped text.
            const float iconTop = textTop + (context.desc.fonts.body.sizePx - iconSize) * 0.5F;
            DUCT_TRY(context.canvas.AddIcon(ui_theme::EditorIconRole::EditorWarning,
                                            {left, iconTop}, {left + iconSize, iconTop + iconSize},
                                            color));
        }
        return Text(context, context.desc.fonts.body, {left + iconAdvance, textTop},
                    inlineText->wrapped, row.muted ? context.desc.style.textSecondary : color);
    }
    const Rect valueRect{section.x + LabelWidth(context, section.width) + Scaled(context, 12), y,
                         section.width - LabelWidth(context, section.width) - Scaled(context, 24),
                         Scaled(context, row.advance)};
    DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, valueRect, row.value, color, 0));
    if (!row.secondaryText.empty()) {
        DUCT_TRY_ASSIGN(auto measured, Measure(context, context.desc.fonts.body, row.value));
        const Rect suffix{valueRect.x + measured.x + Scaled(context, 8), y,
                          valueRect.width - measured.x - Scaled(context, 8), valueRect.height};
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, suffix, row.secondaryText,
                                    row.error ? color : context.desc.style.textMuted, 0));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawActionRow(DrawContext& context, const Rect& section, float y,
                                 const ActionRowModel& row) -> Result<void> {
    DUCT_TRY(DrawPropertyLabel(context, section, y, row.label));
    DUCT_TRY_ASSIGN(auto measured, Measure(context, context.desc.fonts.body, row.buttonLabel));
    DUCT_TRY_ASSIGN(
        auto button,
        editor_widgets::Button(
            context.dguiContext, context.canvas,
            {.id = {.value = PropertyId("editor.inspector.action.", row.key)},
             .rect = ToDguiRect(
                 {section.x + LabelWidth(context, section.width) + Scaled(context, 12),
                  y + Scaled(context, 2), measured.x + Scaled(context, 18), Scaled(context, 20)}),
             .kind = editor_widgets::ButtonKind::Dialog,
             .semantics = {.role = editor_widgets::ActionRole::Secondary},
             .label = row.buttonLabel,
             .fontRole = ui_theme::FontRole::Body,
             .disabled = !row.enabled || !context.desc.interactionEnabled,
             .scale = context.scale}));
    if (button.clicked)
        context.result.intents.emplace_back(InvokeActionIntent{row.key});
    return Result<void>::Ok();
}

[[nodiscard]] auto PropertyEditInsertion(const DrawContext& context, bool finishesPriorGesture)
    -> std::size_t {
    const auto& intents = context.result.intents;
    if (!finishesPriorGesture)
        return intents.size();
    // Native deactivation can arrive after the replacement field was drawn (Shift+Tab).
    // Normalize once here, where the actual field terminal/Begin facts are still available.
    const auto begin = std::ranges::find_if(intents, [](const Intent& intent) {
        const auto* property = std::get_if<EditPropertyIntent>(&intent);
        return property && property->phase == PropertyEditPhase::Begin;
    });
    return static_cast<std::size_t>(begin - intents.begin());
}

void AppendNumberEdit(DrawContext& context, UiKey key, const dgui::NumberEditResult& edit,
                      PropertyValue value) {
    auto& intents = context.result.intents;
    auto insertion = PropertyEditInsertion(context, (edit.committed || edit.cancelled) &&
                                                        !edit.interaction.pressed);
    const auto emit = [&](PropertyEditPhase phase, PropertyValue candidate = {}) {
        intents.insert(intents.begin() + static_cast<std::ptrdiff_t>(insertion++),
                       EditPropertyIntent{key, phase, std::move(candidate)});
    };
    if (edit.interaction.pressed)
        emit(PropertyEditPhase::Begin);
    if (edit.cancelled) {
        emit(PropertyEditPhase::Cancel);
    } else {
        if (edit.interaction.edited)
            emit(PropertyEditPhase::Update, std::move(value));
        if (edit.committed)
            emit(PropertyEditPhase::Commit);
    }
    const bool active = edit.interaction.active || edit.textEditing || edit.interaction.pressed;
    if (active || ((edit.committed || edit.cancelled) && !context.result.owner.ownsEditFocus)) {
        context.result.owner.observedKey = key;
        context.result.owner.pointerInsideControl = edit.interaction.hovered;
        context.result.owner.ownsEditFocus = active;
    }
}

template <typename Row>
[[nodiscard]] auto DrawScalarProperty(DrawContext& context, dgui::Rect rect, const Row& row,
                                      std::string_view id, bool showFullLabel = false,
                                      std::string_view displaySuffix = {},
                                      bool inspectorChrome = false) -> Result<void> {
    constexpr bool integer = std::is_same_v<Row, IntegerRowModel>;
    editor_widgets::NumberFieldDesc desc{.id = {.value = id},
                                         .rect = rect,
                                         .value = static_cast<double>(row.value),
                                         .minimum = row.minimum,
                                         .maximum = row.maximum,
                                         .font = context.desc.fonts.body,
                                         .integer = integer,
                                         .disabled = !context.desc.interactionEnabled ||
                                                     row.access != PropertyAccess::Editable};
    desc.inputGeneration = context.desc.inputGeneration;
    desc.displaySuffix = displaySuffix;
    desc.inspectorChrome = inspectorChrome;
    if (inspectorChrome)
        desc.font = ui_theme::FontRole::Mono;
    if constexpr (!integer) {
        desc.precision = row.precision;
        desc.unit = row.unit;
        desc.step = row.step;
        desc.showMeter = inspectorChrome && row.showMeter;
        desc.rejectOutOfRangeText = row.rejectOutOfRangeText;
    }
    DUCT_TRY_ASSIGN(auto edit,
                    editor_widgets::NumberField(context.dguiContext, context.canvas, desc));
    PropertyValue value;
    if constexpr (integer)
        value = static_cast<std::int32_t>(edit.value);
    else
        value = static_cast<float>(edit.value);
    AppendNumberEdit(context, row.key, edit, std::move(value));
    std::string_view hint;
    if constexpr (!integer)
        hint = row.hint;
    if (context.desc.interactionEnabled && !edit.interaction.active && !edit.textEditing &&
        (showFullLabel || !hint.empty())) {
        DUCT_TRY_ASSIGN(const bool ready, editor_widgets::TooltipReady(context.dguiContext, {id},
                                                                       edit.interaction.hovered,
                                                                       edit.interaction.focused));
        if (ready)
            context.tooltip = {.rect = desc.rect, .title = row.label, .hint = hint};
    }
    return Result<void>::Ok();
}

template <typename Row>
[[nodiscard]] auto DrawScalarRow(DrawContext& context, const Rect& section, float y, const Row& row)
    -> Result<void> {
    DUCT_TRY(DrawPropertyLabel(context, section, y, row.label));
    constexpr bool integer = std::is_same_v<Row, IntegerRowModel>;
    auto field = PropertyValueRect(context, section, y);
    field.width = std::min(field.width, Scaled(context, 118));
    if (field.width <= 0.0F)
        return Result<void>::Ok();
    return DrawScalarProperty(
        context, ToDguiRect(field), row,
        PropertyId(integer ? "editor.inspector.integer." : "editor.inspector.float.", row.key),
        false, {}, true);
}

[[nodiscard]] auto DrawFloat3Row(DrawContext& context, const Rect& section, float y,
                                 const Float3RowModel& row) -> Result<void> {
    DUCT_TRY(DrawPropertyLabel(context, section, y, row.label));
    auto group = PropertyValueRect(context, section, y);
    group.width = std::min(group.width, Scaled(context, 224));
    if (group.width <= Scaled(context, 8))
        return Result<void>::Ok();
    constexpr std::array axes{"X", "Y", "Z"};
    const std::array values{row.value.x, row.value.y, row.value.z};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const auto id = PropertyId("editor.inspector.float3.", row.key, axis);
        DUCT_TRY_ASSIGN(auto edit, editor_widgets::NumberField(
                                       context.dguiContext, context.canvas,
                                       {.id = {.value = id},
                                        .rect = VectorField(context, group, axis),
                                        .value = values[axis],
                                        .precision = 2,
                                        .unit = row.unit,
                                        .step = row.step,
                                        .font = ui_theme::FontRole::Mono,
                                        .axis = axes[axis],
                                        .axisColor = context.desc.style.axisColors[axis],
                                        .disabled = !context.desc.interactionEnabled ||
                                                    row.access != PropertyAccess::Editable,
                                        .inputGeneration = context.desc.inputGeneration,
                                        .inspectorChrome = true}));
        auto next = row.value;
        if (axis == 0)
            next.x = static_cast<float>(edit.value);
        if (axis == 1)
            next.y = static_cast<float>(edit.value);
        if (axis == 2)
            next.z = static_cast<float>(edit.value);
        AppendNumberEdit(context, row.key, edit, next);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawColorProperty(DrawContext& context, dgui::Rect field,
                                     const ColorRowModel& row, std::string_view id,
                                     bool showReadout = false) -> Result<void> {
    if (context.desc.colorPicker == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Inspector color rows require owned picker state",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto edited,
                    editor_widgets::ColorPicker(context.dguiContext, context.canvas,
                                                {.id = {.value = id},
                                                 .rect = field,
                                                 .value = row.value,
                                                 .editing = row.editing,
                                                 .disabled = !context.desc.interactionEnabled ||
                                                             row.access != PropertyAccess::Editable,
                                                 .inputGeneration = context.desc.inputGeneration,
                                                 .showReadout = showReadout},
                                                *context.desc.colorPicker));
    auto insertion =
        PropertyEditInsertion(context, (edited.applied || edited.cancelled) && !edited.began);
    const auto emit = [&](PropertyEditPhase phase, PropertyValue value = {}) {
        context.result.intents.insert(context.result.intents.begin() +
                                          static_cast<std::ptrdiff_t>(insertion++),
                                      EditPropertyIntent{row.key, phase, std::move(value)});
    };
    if (edited.began)
        emit(PropertyEditPhase::Begin);
    if (edited.changed)
        emit(PropertyEditPhase::Update, edited.value);
    if (edited.applied)
        emit(PropertyEditPhase::Commit);
    if (edited.cancelled)
        emit(PropertyEditPhase::Cancel);
    if (edited.visible || edited.began) {
        context.result.owner.observedKey = row.key;
        context.result.owner.ownsEditFocus = true;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawColorRow(DrawContext& context, const Rect& section, float y,
                                const ColorRowModel& row) -> Result<void> {
    DUCT_TRY(DrawPropertyLabel(context, section, y, row.label));
    auto field = PropertyValueRect(context, section, y);
    field.width = std::min(field.width, Scaled(context, 118));
    field.height = Scaled(context, 20);
    field.y += Scaled(context, 1);
    if (field.width <= 0.0F)
        return Result<void>::Ok();
    return DrawColorProperty(context, ToDguiRect(field), row,
                             PropertyId("editor.inspector.color.", row.key), true);
}

[[nodiscard]] auto RotationDegrees(const math::Quat& rotation) noexcept -> math::float3 {
    if (!math::IsFinite(rotation)) {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        return {nan, nan, nan};
    }
    math::float3 angles;
    math::ToEuler(rotation, angles.x, angles.y, angles.z);
    return angles * (180.0F / math::kPi);
}

[[nodiscard]] auto DrawRotationRow(DrawContext& context, const Rect& section, float y,
                                   const RotationRowModel& row) -> Result<void> {
    DUCT_TRY(DrawPropertyLabel(context, section, y, row.label));
    auto group = PropertyValueRect(context, section, y);
    group.width = std::min(group.width, Scaled(context, 224));
    if (group.width <= Scaled(context, 8))
        return Result<void>::Ok();
    if (context.desc.rotationEdit == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Inspector rotation rows require owned edit state",
                                 ErrorSubsystem::Editor);
    }
    auto& state = *context.desc.rotationEdit;
    if (state.key != row.key || !row.editing ||
        state.inputGeneration != context.desc.inputGeneration) {
        state.degrees = RotationDegrees(row.value);
        state.initial = row.value;
        state.key = row.key;
        state.inputGeneration = context.desc.inputGeneration;
    }
    auto& angles = state.degrees;
    constexpr std::array axes{"X", "Y", "Z"};
    std::array<dgui::NumberEditResult, 3> edits;
    const std::array values{angles.x, angles.y, angles.z};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const auto id = PropertyId("editor.inspector.rotation.", row.key, axis);
        DUCT_TRY_ASSIGN(edits[axis], editor_widgets::NumberField(
                                         context.dguiContext, context.canvas,
                                         {.id = {.value = id},
                                          .rect = VectorField(context, group, axis),
                                          .value = values[axis],
                                          .precision = 1,
                                          .unit = editor_widgets::NumberUnit::Degrees,
                                          .font = context.desc.fonts.body,
                                          .axis = axes[axis],
                                          .axisColor = context.desc.style.axisColors[axis],
                                          .disabled = row.access != PropertyAccess::Editable ||
                                                      !context.desc.interactionEnabled,
                                          .inputGeneration = context.desc.inputGeneration,
                                          .inspectorChrome = true}));
    }
    // Restore/finish the whole previous quaternion before deriving any replacement-axis value.
    // This is the same terminal-before-Begin order used for the surface's property intents.
    std::array<std::size_t, 3> order{0, 1, 2};
    std::stable_partition(order.begin(), order.end(), [&](std::size_t axis) {
        const auto& edit = edits[axis];
        return (edit.cancelled || edit.committed) && !edit.interaction.pressed;
    });
    for (const auto axis : order) {
        const auto& edit = edits[axis];
        if (edit.cancelled) {
            angles = RotationDegrees(state.initial);
        }
        if (edit.interaction.pressed) {
            const auto radians = angles * (math::kPi / 180.0F);
            state.initial = math::IsFinite(angles)
                                ? math::Quat::FromEuler(radians.x, radians.y, radians.z)
                                : row.value;
        }
        if (edit.interaction.edited && !edit.cancelled) {
            // Repairing one Euler axis starts the other axes at zero. The original quaternion
            // remains owned by the property transaction for Cancel and Undo.
            if (!math::IsFinite(angles))
                angles = {};
            if (axis == 0)
                angles.x = static_cast<float>(edit.value);
            if (axis == 1)
                angles.y = static_cast<float>(edit.value);
            if (axis == 2)
                angles.z = static_cast<float>(edit.value);
        }
        const auto radians = angles * (math::kPi / 180.0F);
        AppendNumberEdit(context, row.key, edit,
                         math::Quat::FromEuler(radians.x, radians.y, radians.z));
    }
    return Result<void>::Ok();
}

template <typename Option>
[[nodiscard]] auto DrawPropertySelect(DrawContext& context, UiKey key, const Rect& field,
                                      std::span<const Option> rows, std::size_t selected,
                                      PropertyAccess access, bool browse = false)
    -> Result<std::optional<std::size_t>> {
    std::vector<std::string> optionIds;
    std::vector<editor_widgets::SelectOptionDesc> options;
    optionIds.reserve(rows.size());
    options.reserve(rows.size());
    for (std::size_t index = 0; index < rows.size(); ++index) {
        if constexpr (std::is_same_v<Option, AssetChoice>) {
            optionIds.push_back(PropertyId("editor.inspector.asset.option.", key) + ":" +
                                core::FormatGuid(rows[index].asset));
            options.push_back({.id = {.value = optionIds.back()},
                               .label = rows[index].label,
                               .disabled = rows[index].disabled});
        } else {
            optionIds.push_back(PropertyId("editor.inspector.enum.option.", key, index));
            options.push_back({.id = {.value = optionIds.back()}, .label = rows[index].label});
        }
    }
    const std::string controlId = PropertyId("editor.inspector.enum.", key);
    const auto rect = ToDguiRect(field);
    const bool disabled = !context.desc.interactionEnabled || access != PropertyAccess::Editable;
    std::string_view label = options[selected].label;
    dgui::TextElideResult elided;
    if constexpr (std::is_same_v<Option, AssetChoice>) {
        // Elide only the trigger; the popup retains the original path.
        if (const auto slash = label.find_last_of("/\\"); slash != std::string_view::npos)
            label.remove_prefix(slash + 1);
        const auto& metrics = context.dguiContext.Style().metrics;
        const float labelWidth =
            std::max(0.0F, field.width - 2 * metrics.padSm - metrics.gapXs - Scaled(context, 9));
        DUCT_TRY_ASSIGN(elided, context.canvas.ElideText(context.desc.fonts.body, label, labelWidth,
                                                         dgui::TextElideMode::Middle));
        label = elided.text;
    }
    const auto popupId = controlId + ".popup";
    DUCT_TRY_ASSIGN(const auto open, dgui::IsPopupOpen(context.dguiContext, popupId));
    DUCT_TRY_ASSIGN(
        const auto trigger,
        context.canvas.HitTarget({.id = {.value = controlId}, .rect = rect, .disabled = disabled}));
    DUCT_TRY(editor_widgets::DrawSelectTrigger(
        context.dguiContext, context.canvas,
        {.rect = rect,
         .label = label,
         .fontRole = ui_theme::FontRole::Body,
         .interaction = trigger,
         .open = open,
         .disabled = disabled,
         .triggerStyle = editor_widgets::SelectTriggerStyle::CompactInset}));
    DUCT_TRY_ASSIGN(auto popup,
                    editor_widgets::SelectPopup(
                        context.dguiContext, context.canvas,
                        {.id = {.value = popupId},
                         .anchor = rect,
                         .options = options,
                         .selectedOption = options[selected].id,
                         .fontRole = ui_theme::FontRole::Body,
                         .region = editor_widgets::SelectPopupRegion::Inset,
                         .openRequested = !disabled && !open && (trigger.pressed || browse),
                         .closeRequested = disabled || (open && (trigger.pressed || browse)),
                         .interactionEnabled = !disabled}));
    if (!popup.committedOption)
        return Result<std::optional<std::size_t>>::Ok(std::nullopt);
    const auto chosen = std::ranges::find(options, popup.committedOption->value,
                                          [](const auto& option) { return option.id.value; });
    if (chosen == options.end())
        return Result<std::optional<std::size_t>>::Err(
            ErrorCode::InvalidState, "Inspector Select committed an unknown option",
            ErrorSubsystem::Editor);
    return Result<std::optional<std::size_t>>::Ok(
        static_cast<std::size_t>(std::distance(options.begin(), chosen)));
}

[[nodiscard]] auto DrawEnumRow(DrawContext& context, const Rect& section, float y,
                               const EnumRowModel& row) -> Result<void> {
    const auto selected = std::ranges::find(row.options, row.rawValue, &EnumOptionModel::rawValue);
    DUCT_TRY(DrawPropertyLabel(context, section, y, row.label));
    auto field = PropertyValueRect(context, section, y);
    if (field.width <= 0.0F)
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(const auto widest, MaxOptionWidth(context, row.options));
    field.width = std::min(field.width, std::clamp(widest + Scaled(context, 30),
                                                   Scaled(context, 108), Scaled(context, 184)));
    DUCT_TRY_ASSIGN(
        auto chosen,
        DrawPropertySelect(context, row.key, field, row.options,
                           static_cast<std::size_t>(std::distance(row.options.begin(), selected)),
                           row.access));
    if (chosen)
        AppendDiscretePropertyEdit(context, row.key, row.options[*chosen].rawValue);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawUtility(DrawContext& context, const Rect& rect, std::string_view id,
                               ui_theme::EditorIconRole icon, std::string_view label,
                               bool disabled = false) -> Result<bool> {
    DUCT_TRY_ASSIGN(
        const auto button,
        editor_widgets::Button(context.dguiContext, context.canvas,
                               {.id = {id},
                                .rect = ToDguiRect(rect),
                                .kind = editor_widgets::ButtonKind::AssetToolbar,
                                .semantics = {.role = editor_widgets::ActionRole::Utility},
                                .presentation = editor_widgets::ButtonPresentation::Icon,
                                .iconTone = editor_widgets::ButtonIconTone::Muted,
                                .iconRole = icon,
                                .disabled = disabled,
                                .scale = context.scale}));
    DUCT_TRY_ASSIGN(const bool tip, editor_widgets::TooltipReady(context.dguiContext, {id},
                                                                 button.interaction.hovered,
                                                                 button.interaction.focused));
    if (tip)
        context.tooltip = {.rect = ToDguiRect(rect), .title = label};
    return Result<bool>::Ok(button.clicked);
}

[[nodiscard]] auto DrawAssetChoiceRow(DrawContext& context, const Rect& section, float y,
                                      const AssetChoiceRowModel& row) -> Result<void> {
    const auto selected = std::ranges::find(row.choices, row.selected, &AssetChoice::asset);
    if (selected == row.choices.end())
        return Result<void>::Err(ErrorCode::InvalidData, "Inspector asset selection is absent",
                                 ErrorSubsystem::Editor);
    using Icon = ui_theme::EditorIconRole;
    auto field = PropertyValueRect(context, section, y);
    if (field.width <= Scaled(context, 19))
        return Result<void>::Ok();
    const float edge = Scaled(context, 36), gap = Scaled(context, 4);
    const bool narrow = field.width < Scaled(context, 184);
    DUCT_TRY(DrawPropertyLabel(context, section, y + Scaled(context, 9), row.label, {},
                               narrow ? edge + gap : 0));
    const Rect thumb{narrow ? section.x + LabelWidth(context, section.width) - edge - gap : field.x,
                     y + Scaled(context, 4), edge, edge};
    field.x += narrow ? 0 : edge + gap;
    field.width = std::min(field.width - (narrow ? 0 : edge + gap), Scaled(context, 144));
    field.y = thumb.y;
    field.height = Scaled(context, 20);
    const auto well = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(20, 20, 20));
    DUCT_TRY(Fill(context, thumb, well, Scaled(context, 3)));
    DUCT_TRY(Stroke(context, thumb, context.desc.style.border, Scaled(context, 3)));
    const float iconInset = Scaled(context, 8);
    const auto preview = !row.selected.IsNull() && !selected->disabled && context.desc.assetPreview
                             ? context.desc.assetPreview(row.selected)
                             : std::nullopt;
    if (preview) {
        const float inset = Scaled(context, 1);
        DUCT_TRY(context.canvas.AddImage(preview->texture, {thumb.x + inset, thumb.y + inset},
                                         {thumb.x + edge - inset, thumb.y + edge - inset},
                                         preview->uv, 0xFFFFFFFFU));
    } else {
        DUCT_TRY(context.canvas.AddIcon(Icon::EditorEnvironment,
                                        {thumb.x + iconInset, thumb.y + iconInset},
                                        {thumb.x + edge - iconInset, thumb.y + edge - iconInset},
                                        context.desc.style.textMuted));
    }
    const bool disabled =
        !context.desc.interactionEnabled || row.access != PropertyAccess::Editable;
    Rect tool{field.x, field.y + Scaled(context, 22), Scaled(context, 18), Scaled(context, 16)};
    DUCT_TRY_ASSIGN(const bool browse,
                    DrawUtility(context, tool,
                                PropertyId("editor.inspector.asset.browse.", row.key),
                                Icon::EditorAssetFolder, "Browse", disabled));
    if (field.width >= Scaled(context, 60)) {
        tool.x += Scaled(context, 21);
        DUCT_TRY_ASSIGN(const bool locate,
                        DrawUtility(context, tool,
                                    PropertyId("editor.inspector.asset.locate.", row.key),
                                    Icon::EditorLocate, "Locate in Asset Browser",
                                    !context.desc.interactionEnabled || row.selected.IsNull() ||
                                        selected->disabled));
        if (locate)
            context.result.intents.emplace_back(LocateAssetIntent{row.key, row.selected});
        tool.x += Scaled(context, 21);
        DUCT_TRY_ASSIGN(const bool clear,
                        DrawUtility(context, tool,
                                    PropertyId("editor.inspector.asset.clear.", row.key),
                                    Icon::ChromeClose, "Clear", disabled || row.selected.IsNull()));
        if (clear)
            context.result.intents.emplace_back(AssignAssetIntent{row.key, {}, {}});
    }
    DUCT_TRY_ASSIGN(
        auto chosen,
        DrawPropertySelect(context, row.key, field, row.choices,
                           static_cast<std::size_t>(std::distance(row.choices.begin(), selected)),
                           row.access, browse));
    if (chosen)
        context.result.intents.emplace_back(
            AssignAssetIntent{row.key, row.choices[*chosen].asset, {}});
    if (context.desc.interactionEnabled && row.access == PropertyAccess::Editable) {
        const auto dropId = PropertyId("editor.inspector.asset.drop.", row.key);
        DUCT_TRY_ASSIGN(auto dropped,
                        context.canvas.AcceptDragDrop(
                            {.value = dropId},
                            {{thumb.x, thumb.y}, {field.x + field.width, thumb.y + edge}},

                            kEnvironmentDragPayloadType));
        if (dropped) {
            if (dropped->bytes.size() != sizeof(AssetDragPayload))
                return Result<void>::Err(ErrorCode::InvalidData, "Invalid asset drop payload",
                                         ErrorSubsystem::Editor);
            AssetDragPayload payload;
            std::memcpy(&payload, dropped->bytes.data(), sizeof(payload));
            context.result.intents.emplace_back(
                AssignAssetIntent{row.key, payload.assetId, payload});
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawUnsupportedRow(DrawContext& context, const Rect& section, float y,
                                      const UnsupportedRowModel& row) -> Result<void> {
    auto label = DrawPropertyLabel(context, section, y, row.label);
    if (label.IsErr()) {
        return label;
    }
    const float contentX = section.x + (LabelWidth(context, section.width) + Scaled(context, 12.0));
    const float contentWidth =
        section.width - (LabelWidth(context, section.width) + Scaled(context, 24.0));
    return TextVerticalCenter(context, context.desc.fonts.body,
                              {.x = contentX,
                               .y = y + Scaled(context, 1.0F),
                               .width = contentWidth,
                               .height = Scaled(context, 22.0F)},
                              row.typeLabel, context.desc.style.textMuted, 7.0F);
}

[[nodiscard]] auto DrawTagsRow(DrawContext& context, const Rect& section, float y,
                               const TagsRowModel& row) -> Result<void> {
    auto label = DrawPropertyLabel(context, section, y + Scaled(context, 12.0F), row.label);
    if (label.IsErr()) {
        return label;
    }
    float x = section.x + (LabelWidth(context, section.width) + Scaled(context, 12.0));
    const float chipY = y + Scaled(context, 14.0F);
    for (const TagModel& tag : row.tags) {
        const Rect chip{.x = x,
                        .y = chipY,
                        .width = Scaled(context, tag.width),
                        .height = Scaled(context, 24.0F)};
        auto surface = editor_widgets::DrawInsetSurface(context.dguiContext, context.canvas,
                                                        ToInsetSurfaceDesc(context, chip, 2.0F));
        if (surface.IsErr()) {
            return surface;
        }
        auto text = TextCentered(context, context.desc.fonts.body, chip, tag.label,
                                 context.desc.style.textSecondary);
        if (text.IsErr()) {
            return text;
        }
        x += chip.width + Scaled(context, 6.0F);
    }
    const Rect add{
        .x = x, .y = chipY, .width = Scaled(context, 24.0F), .height = Scaled(context, 24.0F)};
    auto surface = editor_widgets::DrawInsetSurface(context.dguiContext, context.canvas,
                                                    ToInsetSurfaceDesc(context, add, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    return TextCentered(context, context.desc.fonts.body, add, "+",
                        context.desc.style.textSecondary);
}

[[nodiscard]] auto RowAdvance(const RowModel& row) noexcept -> float {
    if (const auto* axis = std::get_if<AxisRowModel>(&row)) {
        return axis->advance;
    }
    if (std::holds_alternative<AssetRowModel>(row)) {
        return 82.0F;
    }
    if (std::holds_alternative<AssetChoiceRowModel>(row))
        return 44.0F;
    if (std::holds_alternative<BoolRowModel>(row) || std::holds_alternative<IntegerRowModel>(row) ||
        std::holds_alternative<FloatRowModel>(row) || std::holds_alternative<Float3RowModel>(row) ||
        std::holds_alternative<ColorRowModel>(row) ||
        std::holds_alternative<RotationRowModel>(row) ||
        std::holds_alternative<EnumRowModel>(row) || std::holds_alternative<ActionRowModel>(row) ||
        std::holds_alternative<UnsupportedRowModel>(row)) {
        return kPropertyRowHeight;
    }
    if (const auto* text = std::get_if<TextRowModel>(&row)) {
        return text->advance;
    }
    return 52.0F;
}

[[nodiscard]] auto DrawRow(DrawContext& context, const Rect& section, float y, const RowModel& row,
                           const InlineTextLayout* inlineText) -> Result<void> {
    const auto height = Scaled(context, inlineText ? inlineText->advance : RowAdvance(row));
    if (context.desc.interactionEnabled) {
        DUCT_TRY(std::visit(
            [&](const auto& property) -> Result<void> {
                if constexpr (
                    requires { property.defaultValue; } || requires { property.defaultAsset; }) {
                    if (property.access != PropertyAccess::Editable)
                        return Result<void>::Ok();
                    const auto& value = [&]() -> const auto& {
                        if constexpr (requires { property.defaultAsset; })
                            return property.defaultAsset;
                        else
                            return property.defaultValue;
                    }();
                    if (!value)
                        return Result<void>::Ok();
                    const float width = Scaled(context, kResetColumnWidth);
                    const Rect reset{section.x + section.width - width,
                                     y + (height - Scaled(context, 20)) * 0.5F, width,
                                     Scaled(context, 20)};
                    DUCT_TRY_ASSIGN(const bool clicked,
                                    DrawUtility(context, reset,
                                                PropertyId("editor.inspector.reset.", property.key),
                                                ui_theme::EditorIconRole::EditorReset, "Reset"));
                    if (context.tooltip.rect.min.x == reset.x &&
                        context.tooltip.rect.min.y == reset.y && context.tooltip.title == "Reset") {
                        context.resetTooltip = "Reset " + std::string(property.label);
                        context.tooltip.title = context.resetTooltip;
                    }
                    if (clicked) {
                        if constexpr (requires { property.defaultAsset; })
                            context.result.intents.emplace_back(
                                AssignAssetIntent{property.key, *value, {}});
                        else
                            AppendDiscretePropertyEdit(context, property.key, *value);
                    }
                }
                return Result<void>::Ok();
            },
            row));
    }
    if (const auto* axis = std::get_if<AxisRowModel>(&row)) {
        return DrawAxisRow(context, section, y, *axis);
    }
    if (const auto* asset = std::get_if<AssetRowModel>(&row)) {
        return DrawAssetRow(context, section, y, *asset);
    }
    if (const auto* choice = std::get_if<AssetChoiceRowModel>(&row))
        return DrawAssetChoiceRow(context, section, y, *choice);
    if (const auto* boolean = std::get_if<BoolRowModel>(&row)) {
        return DrawBoolRow(context, section, y, *boolean);
    }
    if (const auto* action = std::get_if<ActionRowModel>(&row))
        return DrawActionRow(context, section, y, *action);
    if (const auto* text = std::get_if<TextRowModel>(&row)) {
        return DrawTextRow(context, section, y, *text, inlineText);
    }
    if (const auto* integer = std::get_if<IntegerRowModel>(&row)) {
        return DrawScalarRow(context, section, y, *integer);
    }
    if (const auto* scalar = std::get_if<FloatRowModel>(&row)) {
        return DrawScalarRow(context, section, y, *scalar);
    }
    if (const auto* vector = std::get_if<Float3RowModel>(&row)) {
        return DrawFloat3Row(context, section, y, *vector);
    }
    if (const auto* enumeration = std::get_if<EnumRowModel>(&row)) {
        if (enumeration->presentation == EnumPresentation::Segments)
            return DrawSegmentedRow(context, section, y, *enumeration);
        return DrawEnumRow(context, section, y, *enumeration);
    }
    if (const auto* color = std::get_if<ColorRowModel>(&row)) {
        return DrawColorRow(context, section, y, *color);
    }
    if (const auto* rotation = std::get_if<RotationRowModel>(&row)) {
        return DrawRotationRow(context, section, y, *rotation);
    }
    if (const auto* unsupported = std::get_if<UnsupportedRowModel>(&row)) {
        return DrawUnsupportedRow(context, section, y, *unsupported);
    }
    return DrawTagsRow(context, section, y, std::get<TagsRowModel>(row));
}

struct SectionLayout {
    std::vector<InlineTextLayout> inlineRows;
    float rowsAdvance = 0.0F;
};

[[nodiscard]] auto LayoutSection(const DrawContext& context, float width,
                                 const SectionModel& section) -> Result<SectionLayout> {
    SectionLayout layout;
    for (const RowModel& row : section.rows) {
        if (const auto* text = std::get_if<TextRowModel>(&row); text && text->fullWidth) {
            DUCT_TRY_ASSIGN(auto inlineText, LayoutInlineText(context, width, *text));
            layout.rowsAdvance += inlineText.advance;
            layout.inlineRows.push_back(std::move(inlineText));
        } else {
            layout.rowsAdvance += RowAdvance(row);
        }
    }
    return Result<SectionLayout>::Ok(std::move(layout));
}

[[nodiscard]] auto DrawSectionBody(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY(Fill(context, rect, context.desc.style.panel));
    return editor_widgets::DrawCompactDivider(
        context.canvas, {.orientation = editor_widgets::CompactDividerOrientation::Vertical,
                         .position = rect.x + LabelWidth(context, rect.width),
                         .start = rect.y,
                         .end = rect.y + rect.height,
                         .baseColor = context.desc.style.panel});
}

[[nodiscard]] auto DrawPanelChrome(DrawContext& context, const Rect& panel) -> Result<void> {
    auto background = Fill(context, panel, context.desc.style.panel, PanelRounding(context));
    if (background.IsErr()) {
        return background;
    }
    const Rect header{
        .x = panel.x, .y = panel.y, .width = panel.width, .height = Scaled(context, kHeaderHeight)};
    auto drawn = editor_widgets::PanelHeader(context.dguiContext, context.canvas,
                                             {.id = {.value = "editor.inspector.panel.header"},
                                              .rect = ToDguiRect(header),
                                              .kind = editor_widgets::PanelHeaderKind::Inspector,
                                              .title = "CONTEXT INSPECTOR",
                                              .scale = context.scale});
    if (drawn.IsErr()) {
        return Result<void>::Err(std::move(drawn).TakeError());
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawIdentity(DrawContext& context, const Rect& panel, float y) -> Result<void> {
    const auto& identity = context.desc.model.identity;
    const auto& style = context.desc.style;
    const auto& font = context.desc.fonts.body;
    const Rect rect{panel.x, y, panel.width, Scaled(context, kIdentityHeight)};
    DUCT_TRY(Fill(context, rect, style.panel));
    DUCT_TRY(context.canvas.AddIcon(
        identity.icon, {panel.x + Scaled(context, 11), y + Scaled(context, 16)},
        {panel.x + Scaled(context, 31), y + Scaled(context, 36)}, style.textSecondary));

    const float right = panel.x + panel.width - Scaled(context, 12);
    const float left = panel.x + Scaled(context, 39);
    const float nameY = y + Scaled(context, 10);
    const float typeY = y + Scaled(context, 31);
    const float gap = Scaled(context, 8);
    DUCT_TRY_ASSIGN(const auto nameFont,
                    context.dguiContext.ResolveFont(ui_theme::FontRole::PanelTitleStrong));
    const auto drawLabel = [&](const ui_theme::FontBinding& binding, float x, float baseline,
                               float width, std::string_view label,
                               dgui::Color color) -> Result<void> {
        if (width <= 0.0F || label.empty())
            return Result<void>::Ok();
        DUCT_TRY_ASSIGN(auto elided,
                        context.canvas.ElideText(binding, label, width, dgui::TextElideMode::End));
        return Text(context, binding, {x, baseline}, elided.text, color);
    };

    float nameEnd = right;
    if (identity.locked) {
        const float iconTop = nameY + (font.sizePx - Scaled(context, 14)) * 0.5F;
        DUCT_TRY(context.canvas.AddIcon(ui_theme::EditorIconRole::EditorLock,
                                        {right - Scaled(context, 14), iconTop},
                                        {right, iconTop + Scaled(context, 14)}, style.textMuted));
        nameEnd -= Scaled(context, 18);
    }
    if (!identity.status.empty() && identity.status != "Editable") {
        DUCT_TRY_ASSIGN(auto size, Measure(context, font, identity.status));
        const float width = std::min(size.x, std::max(0.0F, (nameEnd - left) * 0.5F));
        DUCT_TRY(
            drawLabel(font, nameEnd - width, nameY, width, identity.status, style.textSecondary));
        nameEnd -= width + gap;
    } else if (identity.locked) {
        nameEnd -= gap;
    }
    DUCT_TRY(drawLabel(nameFont, left, nameY, nameEnd - left, identity.name, style.text));

    float typeEnd = right;
    const float maxChipWidth = std::min(Scaled(context, 148), panel.width * 0.5F);
    const float minChipWidth = Scaled(context, 60);
    if (!identity.layers.empty() && maxChipWidth >= minChipWidth) {
        if (identity.selectedLayer && *identity.selectedLayer >= identity.layers.size())
            return Result<void>::Err(ErrorCode::InvalidData, "Inspector layer selection is invalid",
                                     ErrorSubsystem::Editor);
        const auto label = identity.selectedLayer ? identity.layers[*identity.selectedLayer].name
                                                  : std::string_view{"Mixed"};
        DUCT_TRY_ASSIGN(auto textSize, Measure(context, font, label));
        const float chipWidth =
            std::clamp(textSize.x + Scaled(context, 37), minChipWidth, maxChipWidth);
        const float chipHeight = Scaled(context, 20);
        const float chipX = right - chipWidth;
        const Rect chip{chipX, typeY + (font.sizePx - chipHeight) * 0.5F, chipWidth, chipHeight};
        typeEnd = chipX - gap;

        std::vector<editor_widgets::SelectOptionDesc> options;
        options.reserve(identity.layers.size());
        for (const auto& layer : identity.layers) {
            const auto& rgb = layer.colorSrgb;
            options.push_back({.id = {.value = layer.id},
                               .label = layer.name,
                               .swatchColor = dgui::PackColor(
                                   ui_theme::MakeLinearColorFromSrgb8(rgb[0], rgb[1], rgb[2]))});
        }
        DUCT_TRY_ASSIGN(
            auto selected,
            editor_widgets::Select(
                context.dguiContext, context.canvas,
                {.id = {.value = "editor.inspector.layer"},
                 .rect = ToDguiRect(chip),
                 .options = options,
                 .selectedOption =
                     identity.selectedLayer ? options[*identity.selectedLayer].id : dgui::Id{},
                 .fontRole = ui_theme::FontRole::Body,
                 .disabled = !context.desc.interactionEnabled || !identity.layerEditable,
                 .triggerStyle = editor_widgets::SelectTriggerStyle::LayerChip,
                 .placeholder = "Mixed",
                 .popupMinWidth = Scaled(context, 140),
                 .popupBounds = ToDguiRect(panel)}));
        if (selected.committedOption) {
            const auto chosen = std::ranges::find(identity.layers, selected.committedOption->value,
                                                  &LayerOption::id);
            if (chosen != identity.layers.end())
                context.result.intents.emplace_back(SetEntityLayerIntent{
                    .index = static_cast<std::size_t>(chosen - identity.layers.begin())});
        }
    }
    return drawLabel(font, left, typeY, typeEnd - left, identity.typeLabel, style.textMuted);
}

[[nodiscard]] auto ValidateRow(const RowModel& row) -> Result<void> {
    if (const auto* axis = std::get_if<AxisRowModel>(&row)) {
        if (axis->label.empty() || !std::isfinite(axis->advance) || axis->advance <= 0.0F ||
            std::ranges::any_of(axis->values,
                                [](std::string_view value) { return value.empty(); })) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor Inspector axis rows require a label, three values, "
                                     "and a positive advance",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* asset = std::get_if<AssetRowModel>(&row)) {
        if (asset->label.empty() || asset->value.empty() || asset->utilityGlyphs.size() > 3 ||
            (asset->thumbnail != ThumbnailKind::Mesh &&
             asset->thumbnail != ThumbnailKind::Material)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector asset rows require valid labels, thumbnails, and at most three "
                "utility glyphs",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* boolean = std::get_if<BoolRowModel>(&row)) {
        if (boolean->label.empty() || (boolean->checked && boolean->indeterminate) ||
            (boolean->access != PropertyAccess::PresentationOnly && !boolean->key.IsValid())) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector bool rows require a label and one unambiguous value state",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* action = std::get_if<ActionRowModel>(&row)) {
        if (!action->key.IsValid() || action->label.empty() || action->buttonLabel.empty())
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Inspector action requires a key and label",
                                     ErrorSubsystem::Editor);
        return Result<void>::Ok();
    }
    if (const auto* text = std::get_if<TextRowModel>(&row)) {
        if ((!text->fullWidth && text->label.empty()) || text->value.empty() ||
            !std::isfinite(text->advance) || text->advance <= 0.0F ||
            (text->access != PropertyAccess::PresentationOnly && !text->key.IsValid()) ||
            text->access == PropertyAccess::Editable) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector text rows require a value, positive advance, and a label "
                "unless full width",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* integer = std::get_if<IntegerRowModel>(&row)) {
        if (!integer->key.IsValid() || integer->label.empty() ||
            (integer->minimum && integer->maximum && *integer->minimum > *integer->maximum) ||
            integer->access == PropertyAccess::PresentationOnly) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector integer rows require a property key, label, access, and step",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* scalar = std::get_if<FloatRowModel>(&row)) {
        if (!scalar->key.IsValid() || scalar->label.empty() || !std::isfinite(scalar->step) ||
            scalar->step <= 0.0F || (scalar->minimum && !std::isfinite(*scalar->minimum)) ||
            (scalar->maximum && !std::isfinite(*scalar->maximum)) ||
            (scalar->minimum && scalar->maximum && *scalar->minimum > *scalar->maximum) ||
            scalar->access == PropertyAccess::PresentationOnly) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector float rows require a key, access, and finite bounds and step",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* vector = std::get_if<Float3RowModel>(&row)) {
        if (!vector->key.IsValid() || vector->label.empty() || !std::isfinite(vector->step) ||
            vector->step <= 0.0F || vector->access == PropertyAccess::PresentationOnly) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector float3 rows require a key, access, and finite step",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* color = std::get_if<ColorRowModel>(&row)) {
        if (!color->key.IsValid() || color->label.empty() ||
            color->access == PropertyAccess::PresentationOnly) {
            return Result<void>::Err(ErrorCode::InvalidData, "Inspector color row is invalid",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* rotation = std::get_if<RotationRowModel>(&row)) {
        if (!rotation->key.IsValid() || rotation->label.empty() ||
            (math::IsFinite(rotation->value) &&
             math::Dot(rotation->value, rotation->value) <= math::kEpsilon) ||
            rotation->access == PropertyAccess::PresentationOnly) {
            return Result<void>::Err(ErrorCode::InvalidData, "Inspector rotation row is invalid",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* enumeration = std::get_if<EnumRowModel>(&row)) {
        const auto selected = std::ranges::find(enumeration->options, enumeration->rawValue,
                                                &EnumOptionModel::rawValue);
        std::unordered_set<std::uint64_t> rawValues;
        if (!enumeration->key.IsValid() || enumeration->label.empty() ||
            enumeration->options.empty() || selected == enumeration->options.end() ||
            enumeration->access == PropertyAccess::PresentationOnly ||
            std::ranges::any_of(enumeration->options, [&](const auto& option) {
                return option.label.empty() || !rawValues.insert(option.rawValue).second;
            })) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector enum rows require a keyed value and unique labeled options",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* choice = std::get_if<AssetChoiceRowModel>(&row)) {
        std::unordered_set<core::AssetId, core::AssetIdHash> ids;
        if (!choice->key.IsValid() || choice->label.empty() ||
            choice->access == PropertyAccess::PresentationOnly ||
            std::ranges::any_of(choice->choices,
                                [&](const auto& option) {
                                    return option.label.empty() || !ids.insert(option.asset).second;
                                }) ||
            !ids.contains(choice->selected)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Inspector asset selection requires unique labeled options",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* unsupported = std::get_if<UnsupportedRowModel>(&row)) {
        if (!unsupported->key.IsValid() || unsupported->label.empty() ||
            unsupported->typeLabel.empty()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector unsupported rows require a key, label, and type label",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    const auto& tags = std::get<TagsRowModel>(row);
    if (tags.label.empty() || tags.tags.empty() ||
        std::ranges::any_of(tags.tags, [](const TagModel& tag) {
            return tag.label.empty() || !std::isfinite(tag.width) || tag.width <= 0.0F;
        })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor Inspector tag rows require sized non-empty tags",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto ValidateModel(const Model& model) -> Result<void> {
    if (!std::isfinite(model.scrollOffset) || model.scrollOffset < 0.0F ||
        (model.sections.empty() && model.emptyMessage.empty()) ||
        (!model.sections.empty() &&
         (model.identity.name.empty() || model.identity.typeLabel.empty() ||
          model.identity.status.empty()))) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor Inspector requires selected identity sections or an explicit empty state",
            ErrorSubsystem::Editor);
    }
    std::unordered_set<UiKey> keys;
    keys.reserve(model.sections.size() * 4);
    for (const SectionModel& section : model.sections) {
        if (!section.key.IsValid() || section.title.empty() || section.rows.empty() ||
            !std::isfinite(section.bodySurfaceHeight) || section.bodySurfaceHeight <= 0.0F ||
            !keys.insert(section.key).second) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector sections require unique keys, titles, rows, and positive surface "
                "height",
                ErrorSubsystem::Editor);
        }
        for (const RowModel& row : section.rows) {
            auto valid = ValidateRow(row);
            if (valid.IsErr()) {
                return valid;
            }
            const UiKey key = std::visit(
                [](const auto& typed) -> UiKey {
                    if constexpr (requires { typed.key; }) {
                        return typed.key;
                    } else {
                        return {};
                    }
                },
                row);
            if (key.IsValid() && !keys.insert(key).second) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Editor Inspector property keys must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    return Result<void>::Ok();
}

auto Draw(dgui::Canvas& canvas, const dgui::Context& dguiContext, const Desc& desc)
    -> Result<DrawResult> {
    DUCT_TRY_ASSIGN(auto layoutScale, dguiContext.LayoutScale());
    const float scale = layoutScale.Value();
    DUCT_TRY(ValidateModel(desc.model));
    if (desc.rotationEdit) {
        bool editing = false;
        for (const auto& section : desc.model.sections) {
            if (!section.expanded)
                continue;
            for (const auto& row : section.rows) {
                if (const auto* rotation = std::get_if<RotationRowModel>(&row)) {
                    editing |= rotation->editing && rotation->key == desc.rotationEdit->key;
                }
            }
        }
        if (!editing)
            desc.rotationEdit->key = {};
    }
    if (desc.colorPicker && !desc.colorPicker->popupId.empty()) {
        bool ownerPresent = false;
        for (const auto& section : desc.model.sections) {
            if (!section.expanded)
                continue;
            for (const auto& row : section.rows) {
                if (const auto* color = std::get_if<ColorRowModel>(&row)) {
                    ownerPresent |= color->editing &&
                                    PropertyId("editor.inspector.color.", color->key) + ".popup" ==
                                        desc.colorPicker->popupId;
                }
            }
        }
        if (!ownerPresent) {
            DUCT_TRY(dgui::ClosePopup(dguiContext, desc.colorPicker->popupId));
            desc.colorPicker->popupId.clear();
        }
    }
    if (!dgui::IsFiniteRect(desc.rect) || desc.rect.Width() < 0.0F || desc.rect.Height() < 0.0F ||
        !IsValidFont(desc.fonts.body) || !IsValidFont(desc.fonts.panelTitle)) {
        return Result<DrawResult>::Err(
            ErrorCode::InvalidData,
            "Editor Inspector requires finite geometry, scale, and valid font bindings",
            ErrorSubsystem::Editor);
    }
    if (desc.rect.Width() <= 48.0F * scale || desc.rect.Height() <= 59.0F * scale) {
        return Result<DrawResult>::Ok({.owner = {.paneDrawn = true}});
    }

    DrawContext context{.canvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = desc,
                        .result = {.owner = {.paneDrawn = true}},
                        .scale = layoutScale};
    const Rect panel = ToRect(desc.rect);
    DUCT_TRY(DrawPanelChrome(context, panel));
    float y = panel.y + Scaled(context, kHeaderHeight);
    if (desc.model.sections.empty()) {
        auto empty = TextVerticalCenter(
            context, desc.fonts.body,
            {.x = panel.x,
             .y = y,
             .width = panel.width,
             .height = std::max(Scaled(context, 42.0F), panel.height - (y - panel.y))},
            desc.model.emptyMessage, desc.style.textMuted, 16.0F);
        if (empty.IsErr()) {
            return Result<DrawResult>::Err(std::move(empty).TakeError());
        }
        return Result<DrawResult>::Ok(std::move(context.result));
    }
    DUCT_TRY(DrawIdentity(context, panel, y));
    y += Scaled(context, kIdentityHeight);

    const Rect viewport{.x = panel.x,
                        .y = y,
                        .width = panel.width,
                        .height = std::max(0.0F, panel.y + panel.height - y)};
    std::vector<bool> expanded;
    expanded.reserve(desc.model.sections.size());
    for (const SectionModel& section : desc.model.sections)
        expanded.push_back(section.expanded);

    std::vector<SectionLayout> layouts;
    layouts.reserve(desc.model.sections.size());
    const auto measureSections = [&](float width) -> Result<void> {
        layouts.clear();
        for (const SectionModel& section : desc.model.sections) {
            DUCT_TRY_ASSIGN(auto layout, LayoutSection(context, width, section));
            layouts.push_back(std::move(layout));
        }
        return Result<void>::Ok();
    };
    const auto contentHeight = [&]() {
        float height = 0.0F;
        for (std::size_t index = 0; index < layouts.size(); ++index)
            height += kSectionHeaderHeight + kSectionGap +
                      (expanded[index] ? layouts[index].rowsAdvance : 0.0F);
        return height;
    };
    float sectionWidth = panel.width;
    DUCT_TRY(measureSections(sectionWidth));
    const float visibleHeight = viewport.height / context.scale.Value();
    float logicalContentHeight = contentHeight();
    if (logicalContentHeight > visibleHeight) {
        sectionWidth -= Scaled(context, kScrollbarGutterWidth);
        DUCT_TRY(measureSections(sectionWidth));
        logicalContentHeight = contentHeight();
    }
    float maxScroll = std::max(0.0F, logicalContentHeight - visibleHeight);
    float scrollOffset = std::clamp(desc.model.scrollOffset, 0.0F, maxScroll);
    if (desc.interactionEnabled && maxScroll > 0.0F &&
        Contains(viewport, desc.input.pointerPosition) && desc.input.scrollDelta.y != 0) {
        DUCT_TRY_ASSIGN(const bool ownsPointer,
                        dgui::QueryPointerHover(dguiContext, ToDguiRect(viewport)));
        if (ownsPointer)
            scrollOffset =
                std::clamp(scrollOffset - desc.input.scrollDelta.y * 34.0F, 0.0F, maxScroll);
    }

    const Rect contentViewport{
        .x = viewport.x, .y = viewport.y, .width = sectionWidth, .height = viewport.height};
    if (contentViewport.width <= 0.0F || contentViewport.height <= 0.0F) {
        return Result<DrawResult>::Ok(std::move(context.result));
    }
    auto clip = canvas.BeginClipScope(
        {.min = Min(contentViewport), .max = Max(contentViewport), .intersect = true});
    if (clip.IsErr()) {
        return Result<DrawResult>::Err(std::move(clip).TakeError());
    }
    auto activeClip = std::move(clip).Unwrap();
    y = viewport.y - Scaled(context, scrollOffset);
    for (std::size_t index = 0; index < desc.model.sections.size(); ++index) {
        const SectionModel& section = desc.model.sections[index];
        const Rect header{.x = panel.x,
                          .y = y,
                          .width = sectionWidth,
                          .height = Scaled(context, kSectionHeaderHeight)};
        const std::string sectionId =
            "editor.inspector.section." + std::to_string(section.key.Value());
        auto headerDrawn = editor_widgets::DrawInspectorSectionHeader(
            canvas, {.id = {.value = sectionId},
                     .rect = ToDguiRect(header),
                     .interactionClip = ToDguiRect(contentViewport),
                     .label = section.title,
                     .font = desc.fonts.panelTitle,
                     .style = {.surface = desc.style.surfaceActive,
                               .surfaceHovered = desc.style.raised,
                               .surfacePressed = desc.style.toolbar,
                               .shadow = dgui::WithAlpha(desc.style.headerShadow, 44),
                               .border = desc.style.border,
                               .text = desc.style.text,
                               .textMuted = desc.style.textMuted},
                     .uiScale = context.scale,
                     .expanded = expanded[index],
                     .interactionEnabled = desc.interactionEnabled});
        if (headerDrawn.IsErr()) {
            return Result<DrawResult>::Err(std::move(headerDrawn).TakeError());
        }
        if (headerDrawn.Unwrap().toggleRequested) {
            expanded[index] = !expanded[index];
            context.result.intents.emplace_back(
                SetSectionExpandedIntent{.key = section.key, .expanded = expanded[index]});
        }
        y += Scaled(context, kSectionHeaderHeight);
        if (!expanded[index]) {
            y += Scaled(context, kSectionGap);
            continue;
        }
        const Rect body{.x = panel.x,
                        .y = y,
                        .width = sectionWidth,
                        .height = Scaled(context, section.bodySurfaceHeight)};
        DUCT_TRY(DrawSectionBody(context, body));
        auto inlineRow = layouts[index].inlineRows.begin();
        for (const RowModel& row : section.rows) {
            const auto* text = std::get_if<TextRowModel>(&row);
            const auto* inlineText = text && text->fullWidth ? &*inlineRow++ : nullptr;
            DUCT_TRY(DrawRow(context, body, y, row, inlineText));
            y += Scaled(context, inlineText ? inlineText->advance : RowAdvance(row));
        }
        y += Scaled(context, kSectionGap);
    }
    DUCT_TRY(activeClip.End());

    logicalContentHeight = contentHeight();
    maxScroll = std::max(0.0F, logicalContentHeight - visibleHeight);
    scrollOffset = std::clamp(scrollOffset, 0.0F, maxScroll);
    if (maxScroll > 0.0F) {
        auto scrollbar = editor_widgets::Scrollbar(
            context.dguiContext, context.canvas,
            {.id = {.value = "editor.inspector.scroll.thumb"},
             .rect =
                 ToDguiRect({panel.x + panel.width - Scaled(context, kScrollbarGutterWidth),
                             viewport.y, Scaled(context, kScrollbarGutterWidth), viewport.height}),
             .kind = editor_widgets::ScrollbarKind::Inspector,
             .contentHeight = Scaled(context, logicalContentHeight),
             .offset = Scaled(context, scrollOffset),
             .dragDeltaY = context.desc.input.pointerDelta.y,
             .scale = context.scale,
             .interactionEnabled = context.desc.interactionEnabled});
        if (scrollbar.IsErr()) {
            return Result<DrawResult>::Err(std::move(scrollbar).TakeError());
        }
        scrollOffset = scrollbar.Unwrap().offset / context.scale.Value();
    } else {
        scrollOffset = 0.0F;
    }
    if (std::fabs(scrollOffset - desc.model.scrollOffset) > 0.001F) {
        context.result.intents.emplace_back(SetScrollIntent{.offset = scrollOffset});
    }
    DUCT_TRY(DrawPropertyTooltip(context));
    return Result<DrawResult>::Ok(std::move(context.result));
}

auto DrawQuickProperties(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                         const QuickPropertiesDesc& quick) -> Result<DrawResult> {
    DUCT_TRY_ASSIGN(const auto layoutScale, dguiContext.LayoutScale());
    const Desc desc{.fonts = {.body = quick.font},
                    .style = quick.style,
                    .interactionEnabled = quick.interactionEnabled,
                    .tooltipCanvas = quick.tooltipCanvas,
                    .colorPicker = quick.colorPicker,
                    .inputGeneration = quick.inputGeneration};
    DrawContext context{.canvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = desc,
                        .result = {},
                        .scale = layoutScale};
    const auto scale = layoutScale.Value();
    const auto gap = 7.0F * scale;
    const auto iconSize = 16.0F * scale;
    const auto iconGap = 5.0F * scale;
    constexpr std::string_view kIdPrefix = "editor.scene.quick.";
    const auto colorWidth = 34.0F * scale;
    const auto boolWidth = 18.0F * scale;
    struct FieldLayout {
        float labelWidth = 0.0F;
        float controlWidth = 0.0F;
    };
    std::vector<FieldLayout> fields;
    fields.reserve(quick.properties.size());
    dgui::TextElideResult fitted;
    float nameWidth = 0.0F;
    float required = quick.entityIcon ? iconSize + iconGap : 0.0F;
    if (!quick.properties.empty() && dgui::IsFiniteNonEmptyRect(quick.rect)) {
        DUCT_TRY_ASSIGN(fitted, canvas.ElideText(quick.font, quick.entityName, 100.0F * scale,
                                                 dgui::TextElideMode::End));
        DUCT_TRY_ASSIGN(const auto measuredName, canvas.MeasureText(quick.font, fitted.text));
        nameWidth = measuredName.x;
        required += nameWidth;
        for (const auto& property : quick.properties) {
            FieldLayout field;
            if (!property.shortLabel.empty()) {
                DUCT_TRY_ASSIGN(const auto measured,
                                canvas.MeasureText(quick.font, property.shortLabel));
                field.labelWidth = measured.x + 4.0F * scale;
            }
            if (std::holds_alternative<BoolRowModel>(property.row)) {
                field.controlWidth = boolWidth;
            } else if (std::holds_alternative<ColorRowModel>(property.row)) {
                field.controlWidth = colorWidth;
            } else if (std::holds_alternative<TextRowModel>(property.row)) {
                // The estimate changes during a drag; its length must not move or hide the edit.
                field.controlWidth = 116.0F * scale;
            } else {
                field.controlWidth = 64.0F * scale;
                if (!property.displaySuffix.empty()) {
                    DUCT_TRY_ASSIGN(
                        const auto measured,
                        canvas.MeasureText(quick.font, std::string{"000.00"} +
                                                           std::string{property.displaySuffix}));
                    field.controlWidth = std::max(field.controlWidth, measured.x + 12.0F * scale);
                }
            }
            fields.push_back(field);
            required += gap + field.labelWidth + field.controlWidth;
        }
    }
    const bool visible = !fields.empty() && required <= quick.rect.Width();
    if (quick.colorPicker != nullptr && !quick.colorPicker->popupId.empty()) {
        const bool ownerPresent =
            visible && quick.interactionEnabled &&
            std::ranges::any_of(quick.properties, [](const QuickProperty& property) {
                const auto* color = std::get_if<ColorRowModel>(&property.row);
                return color != nullptr && color->editing;
            });
        if (!ownerPresent) {
            DUCT_TRY(dgui::ClosePopup(dguiContext, quick.colorPicker->popupId));
            quick.colorPicker->popupId.clear();
        }
    }
    if (!visible)
        return Result<DrawResult>::Ok({});

    context.result.owner.paneDrawn = true;
    const Rect bar = ToRect(quick.rect);
    float x = bar.x;
    if (quick.entityIcon) {
        const Rect icon{x, bar.y + (bar.height - iconSize) * 0.5F, iconSize, iconSize};
        DUCT_TRY(
            canvas.AddIcon(*quick.entityIcon, Min(icon), Max(icon), quick.style.textSecondary));
        x += iconSize + iconGap;
    }
    const Rect name{x, bar.y, nameWidth, bar.height};
    DUCT_TRY(TextVerticalCenter(context, quick.font, name, fitted.text, quick.style.text, 0));
    if (fitted.elided && quick.interactionEnabled) {
        DUCT_TRY_ASSIGN(const bool hovered, dgui::QueryPointerHover(dguiContext, ToDguiRect(name)));
        DUCT_TRY_ASSIGN(const bool ready, editor_widgets::TooltipReady(
                                              dguiContext, {"editor.quick.entity"}, hovered));
        if (ready)
            context.tooltip = {
                .rect = ToDguiRect(name), .title = quick.entityName, .wrapTitle = true};
    }
    x += nameWidth;
    const auto fieldAt = [&](float width, float height) {
        return Rect{x, bar.y + (bar.height - height) * 0.5F, width, height};
    };
    for (std::size_t i = 0; i < quick.properties.size(); ++i) {
        const auto& property = quick.properties[i];
        const auto& layout = fields[i];
        const std::string id = std::string(kIdPrefix) + std::string(property.name);
        x += gap;
        if (const auto* readout = std::get_if<TextRowModel>(&property.row)) {
            const auto rect = fieldAt(layout.controlWidth, bar.height);
            DUCT_TRY_ASSIGN(const auto color,
                            TextRowColor(dguiContext, *readout, quick.style.textSecondary));
            DUCT_TRY_ASSIGN(auto text, canvas.ElideText(quick.font, readout->value, rect.width,
                                                        dgui::TextElideMode::End));
            DUCT_TRY(TextVerticalCenter(context, quick.font, rect, text.text, color, 0));
            if (quick.interactionEnabled && (text.elided || !readout->diagnostic.empty())) {
                DUCT_TRY_ASSIGN(const bool hovered,
                                dgui::QueryPointerHover(dguiContext, ToDguiRect(rect)));
                DUCT_TRY_ASSIGN(const bool ready,
                                editor_widgets::TooltipReady(dguiContext, {id}, hovered));
                if (ready) {
                    context.tooltip = {.rect = ToDguiRect(rect),
                                       .title = readout->value,
                                       .hint = readout->diagnostic};
                }
            }
            x += layout.controlWidth;
            continue;
        }
        if (layout.labelWidth > 0.0F) {
            DUCT_TRY(TextVerticalCenter(context, quick.font, fieldAt(layout.labelWidth, bar.height),
                                        property.shortLabel, quick.style.textSecondary, 0));
            x += layout.labelWidth;
        }
        const auto field = ToDguiRect(fieldAt(layout.controlWidth, 20 * scale));
        if (const auto* boolean = std::get_if<BoolRowModel>(&property.row)) {
            const auto checkbox = fieldAt(layout.controlWidth, boolWidth);
            DUCT_TRY(DrawBoolProperty(context, checkbox, checkbox, *boolean, id));
            if (quick.interactionEnabled && property.shortLabel != boolean->label) {
                DUCT_TRY_ASSIGN(const bool hovered,
                                dgui::QueryPointerHover(dguiContext, ToDguiRect(checkbox)));
                DUCT_TRY_ASSIGN(const bool ready,
                                editor_widgets::TooltipReady(dguiContext, {id}, hovered));
                if (ready)
                    context.tooltip = {.rect = ToDguiRect(checkbox), .title = boolean->label};
            }
        } else if (const auto* color = std::get_if<ColorRowModel>(&property.row)) {
            DUCT_TRY(DrawColorProperty(context, field, *color, id));
            if (quick.interactionEnabled && !context.result.owner.ownsEditFocus &&
                property.shortLabel != color->label) {
                DUCT_TRY_ASSIGN(const bool hovered, dgui::QueryPointerHover(dguiContext, field));
                DUCT_TRY_ASSIGN(const bool ready,
                                editor_widgets::TooltipReady(dguiContext, {id}, hovered));
                if (ready)
                    context.tooltip = {.rect = field, .title = color->label};
            }
        } else if (const auto* integer = std::get_if<IntegerRowModel>(&property.row)) {
            DUCT_TRY(DrawScalarProperty(context, field, *integer, id,
                                        property.shortLabel != integer->label));
        } else {
            const auto& scalar = std::get<FloatRowModel>(property.row);
            DUCT_TRY(DrawScalarProperty(context, field, scalar, id,
                                        property.shortLabel != scalar.label,
                                        property.displaySuffix));
        }
        x += layout.controlWidth;
    }
    DUCT_TRY(DrawPropertyTooltip(context));
    return Result<DrawResult>::Ok(std::move(context.result));
}

} // namespace duct::editor::inspector
