#include "engine/ui/editor_surfaces/editor_inspector_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/epsilon.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_inspector_section_header.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"
#include "engine/ui/editor_widgets/duct_row.h"
#include "engine/ui/editor_widgets/duct_select.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct DrawContext {
    dgui::DguiCanvas& canvas;
    const dgui::DguiContext& dguiContext;
    const EditorInspectorDesc& desc;
    EditorInspectorResult result;
    float scale = 1.0F;
};

struct PropertyInteraction {
    bool active = false;
    bool committed = false;
};

constexpr float kPanelRounding = 4.0F;
constexpr float kHeaderHeight = 27.0F;
constexpr float kIdentityHeight = 57.0F;
constexpr float kSectionHeaderHeight = 27.0F;
constexpr float kLabelColumnWidth = 112.0F;
constexpr float kFontBody = 11.0F;
constexpr float kScrollbarGutterWidth = 11.0F;
constexpr float kScrollbarWidth = 6.0F;

[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToRect(const dgui::DguiRect& rect) noexcept -> Rect {
    return {.x = rect.min.x,
            .y = rect.min.y,
            .width = rect.max.x - rect.min.x,
            .height = rect.max.y - rect.min.y};
}

[[nodiscard]] auto ToDguiRect(const Rect& rect) noexcept -> dgui::DguiRect {
    return {.min = Min(rect), .max = Max(rect)};
}

[[nodiscard]] auto IsValidFont(const ui_theme::UiFontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.scale;
}

[[nodiscard]] auto Contains(const Rect& rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
           point.y < rect.y + rect.height;
}

[[nodiscard]] auto PropertyId(std::string_view prefix, EditorUiKey key, std::size_t part = 0)
    -> std::string {
    return std::string(prefix) + std::to_string(key.Value()) + "." + std::to_string(part);
}

[[nodiscard]] auto HitProperty(DrawContext& context, std::string_view id, const Rect& row,
                               const Rect& action, bool enabled) -> Result<PropertyInteraction> {
    if (!context.desc.interactionEnabled || !enabled) {
        return Result<PropertyInteraction>::Ok({});
    }
    auto hit = editor_widgets::DuctRow(context.dguiContext, context.canvas,
                                       {.id = {.value = id},
                                        .rect = ToDguiRect(row),
                                        .primaryActionRect = ToDguiRect(action),
                                        .kind = editor_widgets::DuctRowKind::Property,
                                        .scale = context.scale});
    if (hit.IsErr()) {
        return Result<PropertyInteraction>::Err(std::move(hit).TakeError());
    }
    return Result<PropertyInteraction>::Ok(
        {.active = hit.Unwrap().interaction.active, .committed = hit.Unwrap().interaction.pressed});
}

void AppendDiscretePropertyEdit(DrawContext& context, EditorUiKey key,
                                EditorInspectorPropertyValue value) {
    context.result.intents.emplace_back(
        EditorEditInspectorPropertyIntent{.key = key, .phase = EditorPropertyEditPhase::Begin});
    context.result.intents.emplace_back(EditorEditInspectorPropertyIntent{
        .key = key, .phase = EditorPropertyEditPhase::Update, .value = std::move(value)});
    context.result.intents.emplace_back(
        EditorEditInspectorPropertyIntent{.key = key, .phase = EditorPropertyEditPhase::Commit});
}

void AppendContinuousPropertyEdit(DrawContext& context, EditorUiKey key, const Rect& rect,
                                  const PropertyInteraction& interaction,
                                  EditorInspectorPropertyValue value, bool changed) {
    if (context.desc.input.primaryPointerPressed &&
        Contains(rect, context.desc.input.pointerPosition)) {
        context.result.intents.emplace_back(
            EditorEditInspectorPropertyIntent{.key = key, .phase = EditorPropertyEditPhase::Begin});
    }
    if (interaction.active && context.desc.input.primaryPointerDown && changed) {
        context.result.intents.emplace_back(EditorEditInspectorPropertyIntent{
            .key = key, .phase = EditorPropertyEditPhase::Update, .value = std::move(value)});
    }
    if (interaction.committed) {
        context.result.intents.emplace_back(EditorEditInspectorPropertyIntent{
            .key = key, .phase = EditorPropertyEditPhase::Commit});
    }
}

[[nodiscard]] auto FormatFloat(float value, int precision = 3) -> std::string {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(precision) << value;
    return stream.str();
}

[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                        float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}

[[nodiscard]] auto Stroke(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                          float logicalRounding = 0.0F, float logicalThickness = 1.0F)
    -> Result<void> {
    return context.canvas.AddRect(Min(rect), Max(rect), color, Scaled(context, logicalRounding),
                                  Scaled(context, logicalThickness));
}

[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::DguiColor color, float logicalThickness = 1.0F)
    -> Result<void> {
    const float snappedY = std::floor(y / context.scale) * context.scale;
    return context.canvas.AddLine({.x = x0, .y = snappedY}, {.x = x1, .y = snappedY}, color,
                                  Scaled(context, logicalThickness));
}

[[nodiscard]] auto VerticalLine(DrawContext& context, float x, float y0, float y1,
                                dgui::DguiColor color, float logicalThickness = 1.0F)
    -> Result<void> {
    const float snappedX = std::floor(x / context.scale) * context.scale;
    return context.canvas.AddLine({.x = snappedX, .y = y0}, {.x = snappedX, .y = y1}, color,
                                  Scaled(context, logicalThickness));
}

[[nodiscard]] auto Text(DrawContext& context, const ui_theme::UiFontBinding& font,
                        dgui::DguiVec2 position, std::string_view value, dgui::DguiColor color,
                        float logicalSize) -> Result<void> {
    return context.canvas.AddText(font, Scaled(context, logicalSize), position, color, value);
}

[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::UiFontBinding& font,
                           std::string_view value, float logicalSize) -> Result<dgui::DguiVec2> {
    return context.canvas.MeasureText(font, Scaled(context, logicalSize), value);
}

[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const ui_theme::UiFontBinding& font,
                                      const Rect& rect, std::string_view value,
                                      dgui::DguiColor color, float logicalLeftInset,
                                      float logicalSize) -> Result<void> {
    auto measured = Measure(context, font, value, logicalSize);
    if (measured.IsErr()) {
        return Result<void>::Err(std::move(measured).TakeError());
    }
    return Text(context, font,
                {.x = rect.x + Scaled(context, logicalLeftInset),
                 .y = rect.y + (rect.height - measured.Unwrap().y) * 0.5F},
                value, color, logicalSize);
}

[[nodiscard]] auto TextCentered(DrawContext& context, const ui_theme::UiFontBinding& font,
                                const Rect& rect, std::string_view value, dgui::DguiColor color,
                                float logicalSize) -> Result<void> {
    auto measured = Measure(context, font, value, logicalSize);
    if (measured.IsErr()) {
        return Result<void>::Err(std::move(measured).TakeError());
    }
    return Text(context, font,
                {.x = rect.x + (rect.width - measured.Unwrap().x) * 0.5F,
                 .y = rect.y + (rect.height - measured.Unwrap().y) * 0.5F},
                value, color, logicalSize);
}

[[nodiscard]] auto ToDuctInsetSurfaceDesc(const DrawContext& context, const Rect& rect,
                                          float logicalRounding)
    -> editor_widgets::DuctInsetSurfaceDesc {
    return {.rect = {.min = Min(rect), .max = Max(rect)},
            .rounding = Scaled(context, logicalRounding),
            .scale = context.scale};
}

[[nodiscard]] auto DrawField(DrawContext& context, const Rect& rect, std::string_view value)
    -> Result<void> {
    auto surface = editor_widgets::DrawDuctInsetSurface(
        context.dguiContext, context.canvas, ToDuctInsetSurfaceDesc(context, rect, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    return TextVerticalCenter(context, context.desc.fonts.body, rect, value,
                              context.desc.style.text, 7.0F, kFontBody);
}

[[nodiscard]] auto DrawDropdownField(DrawContext& context, const Rect& rect, std::string_view value)
    -> Result<void> {
    auto field = DrawField(context, rect, value);
    if (field.IsErr()) {
        return field;
    }
    const float chevronX = rect.x + rect.width - Scaled(context, 10.0F);
    const float chevronY = rect.y + rect.height * 0.5F;
    auto left = context.canvas.AddLine(
        {.x = chevronX - Scaled(context, 3.0F), .y = chevronY - Scaled(context, 1.0F)},
        {.x = chevronX, .y = chevronY + Scaled(context, 2.0F)}, context.desc.style.textMuted,
        Scaled(context, 1.0F));
    if (left.IsErr()) {
        return left;
    }
    return context.canvas.AddLine(
        {.x = chevronX, .y = chevronY + Scaled(context, 2.0F)},
        {.x = chevronX + Scaled(context, 3.0F), .y = chevronY - Scaled(context, 1.0F)},
        context.desc.style.textMuted, Scaled(context, 1.0F));
}

[[nodiscard]] auto DrawCheckbox(DrawContext& context, const Rect& rect, bool checked,
                                bool indeterminate) -> Result<void> {
    auto surface = editor_widgets::DrawDuctInsetSurface(
        context.dguiContext, context.canvas, ToDuctInsetSurfaceDesc(context, rect, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    if (checked) {
        auto first = context.canvas.AddLine(
            {.x = rect.x + Scaled(context, 4.0F), .y = rect.y + Scaled(context, 8.0F)},
            {.x = rect.x + Scaled(context, 7.0F), .y = rect.y + Scaled(context, 11.0F)},
            context.desc.style.accentHigh, Scaled(context, 1.5F));
        if (first.IsErr()) {
            return first;
        }
        return context.canvas.AddLine(
            {.x = rect.x + Scaled(context, 7.0F), .y = rect.y + Scaled(context, 11.0F)},
            {.x = rect.x + Scaled(context, 12.0F), .y = rect.y + Scaled(context, 5.0F)},
            context.desc.style.accentHigh, Scaled(context, 1.5F));
    }
    if (indeterminate) {
        return Fill(context,
                    {.x = rect.x + Scaled(context, 6.0F),
                     .y = rect.y + Scaled(context, 6.0F),
                     .width = Scaled(context, 4.0F),
                     .height = Scaled(context, 4.0F)},
                    context.desc.style.textMuted);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawUtilityButton(DrawContext& context, const Rect& rect, std::string_view glyph)
    -> Result<void> {
    auto surface = editor_widgets::DrawDuctInsetSurface(
        context.dguiContext, context.canvas, ToDuctInsetSurfaceDesc(context, rect, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    return TextCentered(context, context.desc.fonts.body, rect, glyph,
                        context.desc.style.textSecondary, kFontBody);
}

[[nodiscard]] auto DrawTransformLock(DrawContext& context, float x, float y) -> Result<void> {
    const Rect button{.x = x + Scaled(context, kLabelColumnWidth - 25.0F),
                      .y = y + Scaled(context, 4.0F),
                      .width = Scaled(context, 19.0F),
                      .height = Scaled(context, 19.0F)};
    auto surface = editor_widgets::DrawDuctInsetSurface(
        context.dguiContext, context.canvas, ToDuctInsetSurfaceDesc(context, button, 2.0F));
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
    auto surface = editor_widgets::DrawDuctInsetSurface(
        context.dguiContext, context.canvas, ToDuctInsetSurfaceDesc(context, rect, 2.0F));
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
    auto surface = editor_widgets::DrawDuctInsetSurface(
        context.dguiContext, context.canvas, ToDuctInsetSurfaceDesc(context, rect, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    const dgui::DguiVec2 center{.x = rect.x + rect.width * 0.5F,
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
                               const EditorInspectorAxisRowModel& row) -> Result<void> {
    auto label = TextVerticalCenter(context, context.desc.fonts.body,
                                    {.x = section.x,
                                     .y = y,
                                     .width = Scaled(context, kLabelColumnWidth),
                                     .height = Scaled(context, 27.0F)},
                                    row.label, context.desc.style.textMuted, 12.0F, kFontBody);
    if (label.IsErr()) {
        return label;
    }
    const float startX = section.x + Scaled(context, kLabelColumnWidth + 8.0F);
    const float fieldWidth = (section.width - Scaled(context, kLabelColumnWidth + 22.0F)) / 3.0F;
    for (std::size_t index = 0; index < row.values.size(); ++index) {
        const Rect field{.x = startX +
                              static_cast<float>(index) * (fieldWidth + Scaled(context, 3.0F)),
                         .y = y + Scaled(context, 2.0F),
                         .width = fieldWidth,
                         .height = Scaled(context, 23.0F)};
        auto inset = editor_widgets::DrawDuctInsetSurface(
            context.dguiContext, context.canvas, ToDuctInsetSurfaceDesc(context, field, 2.0F));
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
                                        context.desc.style.text, 10.0F, kFontBody);
        if (value.IsErr()) {
            return value;
        }
    }
    return DrawTransformLock(context, section.x, y);
}

[[nodiscard]] auto DrawAssetRow(DrawContext& context, const Rect& section, float y,
                                const EditorInspectorAssetRowModel& row) -> Result<void> {
    const float bodyHeight = Scaled(context, 82.0F);
    auto label = TextVerticalCenter(
        context, context.desc.fonts.body,
        {.x = section.x, .y = y, .width = Scaled(context, kLabelColumnWidth), .height = bodyHeight},
        row.label, context.desc.style.textMuted, 12.0F, kFontBody);
    if (label.IsErr()) {
        return label;
    }
    const float contentX = section.x + Scaled(context, kLabelColumnWidth + 9.0F);
    const Rect thumbnail{.x = contentX,
                         .y = y + Scaled(context, 8.0F),
                         .width = Scaled(context, 55.0F),
                         .height = Scaled(context, 62.0F)};
    auto thumbnailDrawn = row.thumbnail == EditorInspectorThumbnailKind::Mesh
                              ? DrawMeshThumbnail(context, thumbnail)
                              : DrawMaterialThumbnail(context, thumbnail);
    if (thumbnailDrawn.IsErr()) {
        return thumbnailDrawn;
    }
    const float fieldX = thumbnail.x + thumbnail.width + Scaled(context, 8.0F);
    auto field =
        DrawDropdownField(context,
                          {.x = fieldX,
                           .y = y + Scaled(context, 8.0F),
                           .width = section.x + section.width - fieldX - Scaled(context, 9.0F),
                           .height = Scaled(context, 23.0F)},
                          row.value);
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
                                     std::string_view label) -> Result<void> {
    return TextVerticalCenter(context, context.desc.fonts.body,
                              {.x = section.x,
                               .y = y,
                               .width = Scaled(context, kLabelColumnWidth),
                               .height = Scaled(context, 23.0F)},
                              label, context.desc.style.textMuted, 12.0F, kFontBody);
}

[[nodiscard]] auto DrawSegmentedRow(DrawContext& context, const Rect& section, float y,
                                    const EditorInspectorSegmentedRowModel& row) -> Result<void> {
    auto label = DrawPropertyLabel(context, section, y, row.label);
    if (label.IsErr()) {
        return label;
    }
    const float contentX = section.x + Scaled(context, kLabelColumnWidth + 9.0F);
    const float contentWidth = section.width - Scaled(context, kLabelColumnWidth + 18.0F);
    const float segmentWidth = contentWidth / static_cast<float>(row.options.size());
    for (std::size_t index = 0; index < row.options.size(); ++index) {
        const Rect segment{.x = contentX + static_cast<float>(index) * segmentWidth,
                           .y = y + Scaled(context, 2.0F),
                           .width = segmentWidth,
                           .height = Scaled(context, 21.0F)};
        auto surface = editor_widgets::DrawDuctInsetSurface(
            context.dguiContext, context.canvas, ToDuctInsetSurfaceDesc(context, segment, 2.0F));
        if (surface.IsErr()) {
            return surface;
        }
        if (index == row.selectedIndex) {
            auto selected = Fill(context, segment, context.desc.style.accent);
            if (selected.IsErr()) {
                return selected;
            }
            auto border = Stroke(context, segment, context.desc.style.accentHigh);
            if (border.IsErr()) {
                return border;
            }
        }
        auto text = TextCentered(context, context.desc.fonts.body, segment, row.options[index],
                                 index == row.selectedIndex ? context.desc.style.text
                                                            : context.desc.style.textSecondary,
                                 kFontBody);
        if (text.IsErr()) {
            return text;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawBoolRow(DrawContext& context, const Rect& section, float y,
                               const EditorInspectorBoolRowModel& row) -> Result<void> {
    auto label = DrawPropertyLabel(context, section, y, row.label);
    if (label.IsErr()) {
        return label;
    }
    const float contentX = section.x + Scaled(context, kLabelColumnWidth + 9.0F);
    const Rect checkbox{.x = contentX,
                        .y = y + Scaled(context, 3.0F),
                        .width = Scaled(context, 17.0F),
                        .height = Scaled(context, 17.0F)};
    auto drawn = DrawCheckbox(context, checkbox, row.checked, row.indeterminate);
    if (drawn.IsErr() || row.access != EditorInspectorPropertyAccess::Editable) {
        return drawn;
    }
    const std::string id = PropertyId("editor.inspector.bool.", row.key);
    const Rect propertyRow{
        .x = section.x, .y = y, .width = section.width, .height = Scaled(context, 23.0F)};
    auto interaction = HitProperty(context, id, propertyRow, checkbox, true);
    if (interaction.IsErr()) {
        return Result<void>::Err(std::move(interaction).TakeError());
    }
    if (interaction.Unwrap().committed) {
        AppendDiscretePropertyEdit(context, row.key, !row.checked);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTextRow(DrawContext& context, const Rect& section, float y,
                               const EditorInspectorTextRowModel& row) -> Result<void> {
    auto label = DrawPropertyLabel(context, section, y, row.label);
    if (label.IsErr()) {
        return label;
    }
    const float contentX = section.x + Scaled(context, kLabelColumnWidth + 9.0F);
    const float contentWidth = section.width - Scaled(context, kLabelColumnWidth + 18.0F);
    return DrawField(context,
                     {.x = contentX,
                      .y = y + Scaled(context, 1.0F),
                      .width = contentWidth * 0.58F,
                      .height = Scaled(context, 22.0F)},
                     row.value);
}

template <typename Row>
[[nodiscard]] auto DrawScalarRow(DrawContext& context, const Rect& section, float y, const Row& row,
                                 std::string valueText, EditorInspectorPropertyValue nextValue,
                                 bool changed, std::string_view idPrefix) -> Result<void> {
    auto label = DrawPropertyLabel(context, section, y, row.label);
    if (label.IsErr()) {
        return label;
    }
    const float contentX = section.x + Scaled(context, kLabelColumnWidth + 9.0F);
    const float contentWidth = section.width - Scaled(context, kLabelColumnWidth + 18.0F);
    const Rect field{.x = contentX,
                     .y = y + Scaled(context, 1.0F),
                     .width = contentWidth * 0.58F,
                     .height = Scaled(context, 22.0F)};
    auto fieldDrawn = DrawField(context, field, valueText);
    if (fieldDrawn.IsErr() || row.access != EditorInspectorPropertyAccess::Editable) {
        return fieldDrawn;
    }
    const std::string id = PropertyId(idPrefix, row.key);
    const Rect propertyRow{
        .x = section.x, .y = y, .width = section.width, .height = Scaled(context, 23.0F)};
    auto interaction = HitProperty(context, id, propertyRow, field, true);
    if (interaction.IsErr()) {
        return Result<void>::Err(std::move(interaction).TakeError());
    }
    AppendContinuousPropertyEdit(context, row.key, field, interaction.Unwrap(),
                                 std::move(nextValue), changed);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawIntegerRow(DrawContext& context, const Rect& section, float y,
                                  const EditorInspectorIntegerRowModel& row) -> Result<void> {
    const auto delta = static_cast<std::int32_t>(
        std::round(context.desc.input.pointerDelta.x * static_cast<float>(row.step)));
    const bool overflow =
        (delta > 0 && row.value > std::numeric_limits<std::int32_t>::max() - delta) ||
        (delta < 0 && row.value < std::numeric_limits<std::int32_t>::min() - delta);
    const std::int32_t next = overflow ? row.value : row.value + delta;
    return DrawScalarRow(context, section, y, row, std::to_string(row.value), next,
                         delta != 0 && !overflow, "editor.inspector.integer.");
}

[[nodiscard]] auto DrawFloatRow(DrawContext& context, const Rect& section, float y,
                                const EditorInspectorFloatRowModel& row) -> Result<void> {
    const float delta = context.desc.input.pointerDelta.x * row.step;
    const float next = row.value + delta;
    return DrawScalarRow(context, section, y, row, FormatFloat(row.value), next,
                         std::isfinite(next) && std::fabs(delta) > 0.0F, "editor.inspector.float.");
}

[[nodiscard]] auto DrawFloat3Row(DrawContext& context, const Rect& section, float y,
                                 const EditorInspectorFloat3RowModel& row) -> Result<void> {
    auto label = DrawPropertyLabel(context, section, y, row.label);
    if (label.IsErr()) {
        return label;
    }
    const float startX = section.x + Scaled(context, kLabelColumnWidth + 8.0F);
    const float fieldWidth = (section.width - Scaled(context, kLabelColumnWidth + 22.0F)) / 3.0F;
    const std::array values{row.value.x, row.value.y, row.value.z};
    for (std::size_t axis = 0; axis < values.size(); ++axis) {
        const Rect field{.x = startX +
                              static_cast<float>(axis) * (fieldWidth + Scaled(context, 3.0F)),
                         .y = y + Scaled(context, 2.0F),
                         .width = fieldWidth,
                         .height = Scaled(context, 23.0F)};
        auto inset = editor_widgets::DrawDuctInsetSurface(
            context.dguiContext, context.canvas, ToDuctInsetSurfaceDesc(context, field, 2.0F));
        if (inset.IsErr()) {
            return inset;
        }
        auto axisStripe = Fill(context,
                               {.x = field.x + Scaled(context, 4.0F),
                                .y = field.y + Scaled(context, 4.0F),
                                .width = Scaled(context, 2.0F),
                                .height = field.height - Scaled(context, 8.0F)},
                               context.desc.style.axisColors[axis], Scaled(context, 1.0F));
        if (axisStripe.IsErr()) {
            return axisStripe;
        }
        auto value =
            TextVerticalCenter(context, context.desc.fonts.body, field, FormatFloat(values[axis]),
                               context.desc.style.text, 10.0F, kFontBody);
        if (value.IsErr() || row.access != EditorInspectorPropertyAccess::Editable) {
            if (value.IsErr()) {
                return value;
            }
            continue;
        }
        const std::string id = PropertyId("editor.inspector.float3.", row.key, axis);
        const Rect propertyRow{
            .x = section.x, .y = y, .width = section.width, .height = Scaled(context, 23.0F)};
        auto interaction = HitProperty(context, id, propertyRow, field, true);
        if (interaction.IsErr()) {
            return Result<void>::Err(std::move(interaction).TakeError());
        }
        auto next = row.value;
        const float delta = context.desc.input.pointerDelta.x * row.step;
        if (axis == 0) {
            next.x += delta;
        } else if (axis == 1) {
            next.y += delta;
        } else {
            next.z += delta;
        }
        const float nextAxis = axis == 0 ? next.x : (axis == 1 ? next.y : next.z);
        AppendContinuousPropertyEdit(context, row.key, field, interaction.Unwrap(), next,
                                     std::isfinite(nextAxis) && std::fabs(delta) > 0.0F);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawEnumRow(DrawContext& context, const Rect& section, float y,
                               const EditorInspectorEnumRowModel& row) -> Result<void> {
    const auto selected =
        std::ranges::find(row.options, row.rawValue, &EditorInspectorEnumOptionModel::rawValue);
    auto propertyLabel = DrawPropertyLabel(context, section, y, row.label);
    if (propertyLabel.IsErr()) {
        return propertyLabel;
    }
    const float contentX = section.x + Scaled(context, kLabelColumnWidth + 9.0F);
    const float contentWidth = section.width - Scaled(context, kLabelColumnWidth + 18.0F);
    const Rect field{.x = contentX,
                     .y = y + Scaled(context, 1.0F),
                     .width = contentWidth * 0.72F,
                     .height = Scaled(context, 22.0F)};
    std::vector<std::string> optionIds;
    std::vector<editor_widgets::DuctSelectOptionDesc> options;
    optionIds.reserve(row.options.size());
    options.reserve(row.options.size());
    for (std::size_t index = 0; index < row.options.size(); ++index) {
        optionIds.push_back(PropertyId("editor.inspector.enum.option.", row.key, index));
        options.push_back({.id = {.value = optionIds.back()}, .label = row.options[index].label});
    }
    const auto selectedIndex =
        static_cast<std::size_t>(std::distance(row.options.begin(), selected));
    const std::string controlId = PropertyId("editor.inspector.enum.", row.key);
    auto selection = editor_widgets::DuctSelect(
        context.dguiContext, context.canvas,
        {.id = {.value = controlId},
         .rect = ToDguiRect(field),
         .options = options,
         .selectedOption = options[selectedIndex].id,
         .fontRole = ui_theme::UiFontRole::Body,
         .disabled = !context.desc.interactionEnabled ||
                     row.access != EditorInspectorPropertyAccess::Editable});
    if (selection.IsErr()) {
        return Result<void>::Err(std::move(selection).TakeError());
    }
    if (selection.Unwrap().committedOption.has_value()) {
        const auto chosen = std::ranges::find(options, selection.Unwrap().committedOption->value,
                                              [](const auto& option) { return option.id.value; });
        if (chosen == options.end()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Inspector enum Select committed an unknown option identity",
                                     ErrorSubsystem::Editor);
        }
        const auto index = static_cast<std::size_t>(std::distance(options.begin(), chosen));
        AppendDiscretePropertyEdit(context, row.key, row.options[index].rawValue);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawUnsupportedRow(DrawContext& context, const Rect& section, float y,
                                      const EditorInspectorUnsupportedRowModel& row)
    -> Result<void> {
    auto label = DrawPropertyLabel(context, section, y, row.label);
    if (label.IsErr()) {
        return label;
    }
    const float contentX = section.x + Scaled(context, kLabelColumnWidth + 9.0F);
    const float contentWidth = section.width - Scaled(context, kLabelColumnWidth + 18.0F);
    return TextVerticalCenter(context, context.desc.fonts.body,
                              {.x = contentX,
                               .y = y + Scaled(context, 1.0F),
                               .width = contentWidth,
                               .height = Scaled(context, 22.0F)},
                              row.typeLabel, context.desc.style.textMuted, 7.0F, kFontBody);
}

[[nodiscard]] auto DrawTagsRow(DrawContext& context, const Rect& section, float y,
                               const EditorInspectorTagsRowModel& row) -> Result<void> {
    auto label = DrawPropertyLabel(context, section, y + Scaled(context, 12.0F), row.label);
    if (label.IsErr()) {
        return label;
    }
    float x = section.x + Scaled(context, kLabelColumnWidth + 9.0F);
    const float chipY = y + Scaled(context, 14.0F);
    for (const EditorInspectorTagModel& tag : row.tags) {
        const Rect chip{.x = x,
                        .y = chipY,
                        .width = Scaled(context, tag.width),
                        .height = Scaled(context, 24.0F)};
        auto surface = editor_widgets::DrawDuctInsetSurface(
            context.dguiContext, context.canvas, ToDuctInsetSurfaceDesc(context, chip, 2.0F));
        if (surface.IsErr()) {
            return surface;
        }
        auto text = TextCentered(context, context.desc.fonts.body, chip, tag.label,
                                 context.desc.style.textSecondary, kFontBody);
        if (text.IsErr()) {
            return text;
        }
        x += chip.width + Scaled(context, 6.0F);
    }
    const Rect add{
        .x = x, .y = chipY, .width = Scaled(context, 24.0F), .height = Scaled(context, 24.0F)};
    auto surface = editor_widgets::DrawDuctInsetSurface(context.dguiContext, context.canvas,
                                                        ToDuctInsetSurfaceDesc(context, add, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    return TextCentered(context, context.desc.fonts.body, add, "+",
                        context.desc.style.textSecondary, kFontBody);
}

[[nodiscard]] auto RowAdvance(const EditorInspectorRowModel& row) noexcept -> float {
    if (const auto* axis = std::get_if<EditorInspectorAxisRowModel>(&row)) {
        return axis->advance;
    }
    if (std::holds_alternative<EditorInspectorAssetRowModel>(row)) {
        return 82.0F;
    }
    if (std::holds_alternative<EditorInspectorSegmentedRowModel>(row) ||
        std::holds_alternative<EditorInspectorBoolRowModel>(row) ||
        std::holds_alternative<EditorInspectorIntegerRowModel>(row) ||
        std::holds_alternative<EditorInspectorFloatRowModel>(row) ||
        std::holds_alternative<EditorInspectorFloat3RowModel>(row) ||
        std::holds_alternative<EditorInspectorEnumRowModel>(row) ||
        std::holds_alternative<EditorInspectorUnsupportedRowModel>(row)) {
        return 23.0F;
    }
    if (const auto* text = std::get_if<EditorInspectorTextRowModel>(&row)) {
        return text->advance;
    }
    return 52.0F;
}

[[nodiscard]] auto DrawRow(DrawContext& context, const Rect& section, float y,
                           const EditorInspectorRowModel& row) -> Result<void> {
    if (const auto* axis = std::get_if<EditorInspectorAxisRowModel>(&row)) {
        return DrawAxisRow(context, section, y, *axis);
    }
    if (const auto* asset = std::get_if<EditorInspectorAssetRowModel>(&row)) {
        return DrawAssetRow(context, section, y, *asset);
    }
    if (const auto* segmented = std::get_if<EditorInspectorSegmentedRowModel>(&row)) {
        return DrawSegmentedRow(context, section, y, *segmented);
    }
    if (const auto* boolean = std::get_if<EditorInspectorBoolRowModel>(&row)) {
        return DrawBoolRow(context, section, y, *boolean);
    }
    if (const auto* text = std::get_if<EditorInspectorTextRowModel>(&row)) {
        return DrawTextRow(context, section, y, *text);
    }
    if (const auto* integer = std::get_if<EditorInspectorIntegerRowModel>(&row)) {
        return DrawIntegerRow(context, section, y, *integer);
    }
    if (const auto* scalar = std::get_if<EditorInspectorFloatRowModel>(&row)) {
        return DrawFloatRow(context, section, y, *scalar);
    }
    if (const auto* vector = std::get_if<EditorInspectorFloat3RowModel>(&row)) {
        return DrawFloat3Row(context, section, y, *vector);
    }
    if (const auto* enumeration = std::get_if<EditorInspectorEnumRowModel>(&row)) {
        return DrawEnumRow(context, section, y, *enumeration);
    }
    if (const auto* unsupported = std::get_if<EditorInspectorUnsupportedRowModel>(&row)) {
        return DrawUnsupportedRow(context, section, y, *unsupported);
    }
    return DrawTagsRow(context, section, y, std::get<EditorInspectorTagsRowModel>(row));
}

[[nodiscard]] auto SectionAdvance(const EditorInspectorSectionModel& section) noexcept -> float {
    float result = kSectionHeaderHeight;
    if (!section.expanded) {
        return result;
    }
    for (const EditorInspectorRowModel& row : section.rows) {
        result += RowAdvance(row);
    }
    return result;
}

[[nodiscard]] auto DrawSectionBody(DrawContext& context, const Rect& rect) -> Result<void> {
    auto body = Fill(context, rect, context.desc.style.panel);
    if (body.IsErr()) {
        return body;
    }
    return editor_widgets::DrawDuctCompactDivider(
        context.canvas, {.orientation = editor_widgets::DuctCompactDividerOrientation::Vertical,
                         .position = rect.x + Scaled(context, kLabelColumnWidth),
                         .start = rect.y,
                         .end = rect.y + rect.height,
                         .baseColor = context.desc.style.panel});
}

[[nodiscard]] auto DrawPanelChrome(DrawContext& context, const Rect& panel) -> Result<void> {
    auto background =
        Fill(context, panel, context.desc.style.panel, Scaled(context, kPanelRounding));
    if (background.IsErr()) {
        return background;
    }
    const Rect header{
        .x = panel.x, .y = panel.y, .width = panel.width, .height = Scaled(context, kHeaderHeight)};
    auto drawn =
        editor_widgets::DuctPanelHeader(context.dguiContext, context.canvas,
                                        {.id = {.value = "editor.inspector.panel.header"},
                                         .rect = ToDguiRect(header),
                                         .kind = editor_widgets::DuctPanelHeaderKind::Inspector,
                                         .title = "CONTEXT INSPECTOR",
                                         .scale = context.scale});
    if (drawn.IsErr()) {
        return Result<void>::Err(std::move(drawn).TakeError());
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawIdentity(DrawContext& context, const Rect& panel, float y) -> Result<void> {
    const auto& identity = context.desc.model.identity;
    const Rect rect{
        .x = panel.x, .y = y, .width = panel.width, .height = Scaled(context, kIdentityHeight)};
    auto background = Fill(context, rect, context.desc.style.panel);
    if (background.IsErr()) {
        return background;
    }
    auto icon = context.canvas.AddIcon(
        identity.icon, {.x = panel.x + Scaled(context, 11.0F), .y = y + Scaled(context, 16.0F)},
        {.x = panel.x + Scaled(context, 29.0F), .y = y + Scaled(context, 34.0F)},
        context.desc.style.textSecondary);
    if (icon.IsErr()) {
        return icon;
    }
    auto name = Text(context, context.desc.fonts.body,
                     {.x = panel.x + Scaled(context, 38.0F), .y = y + Scaled(context, 10.0F)},
                     identity.name, context.desc.style.text, kFontBody);
    if (name.IsErr()) {
        return name;
    }
    auto type = Text(context, context.desc.fonts.body,
                     {.x = panel.x + Scaled(context, 38.0F), .y = y + Scaled(context, 31.0F)},
                     identity.typeLabel, context.desc.style.textMuted, kFontBody);
    if (type.IsErr()) {
        return type;
    }
    auto status = DrawDropdownField(context,
                                    {.x = panel.x + panel.width - Scaled(context, 91.0F),
                                     .y = y + Scaled(context, 10.0F),
                                     .width = Scaled(context, 61.0F),
                                     .height = Scaled(context, 23.0F)},
                                    identity.status);
    if (status.IsErr()) {
        return status;
    }
    if (!identity.locked) {
        return Result<void>::Ok();
    }
    return context.canvas.AddIcon(
        ui_theme::EditorIconRole::EditorLock,
        {.x = panel.x + panel.width - Scaled(context, 23.0F), .y = y + Scaled(context, 15.0F)},
        {.x = panel.x + panel.width - Scaled(context, 9.0F), .y = y + Scaled(context, 29.0F)},
        context.desc.style.textMuted);
}

[[nodiscard]] auto DrawScrollbar(DrawContext& context, const Rect& panel, const Rect& viewport,
                                 float contentHeight, float& scrollOffset, float maxScroll)
    -> Result<void> {
    const Rect track{.x = panel.x + panel.width - Scaled(context, kScrollbarWidth + 2.0F),
                     .y = viewport.y + Scaled(context, 4.0F),
                     .width = Scaled(context, kScrollbarWidth),
                     .height = std::max(0.0F, viewport.height - Scaled(context, 8.0F))};
    const float thumbHeight =
        std::max(Scaled(context, 28.0F), track.height * viewport.height / contentHeight);
    const float thumbTravel = std::max(0.0F, track.height - thumbHeight);
    const float thumbOffset = thumbTravel * (scrollOffset / maxScroll);
    const Rect thumb{
        .x = track.x, .y = track.y + thumbOffset, .width = track.width, .height = thumbHeight};
    auto trackDrawn = Fill(context, track, context.desc.style.scrollTrack, Scaled(context, 3.0F));
    if (trackDrawn.IsErr()) {
        return trackDrawn;
    }
    dgui::DguiInteractionResult interaction{};
    if (context.desc.interactionEnabled) {
        auto hit = context.canvas.HitTarget(
            {.id = {.value = "editor.inspector.scroll.thumb"}, .rect = ToDguiRect(thumb)});
        if (hit.IsErr()) {
            return Result<void>::Err(std::move(hit).TakeError());
        }
        interaction = hit.Unwrap();
    }
    if (interaction.active && thumbTravel > 0.0F) {
        scrollOffset = std::clamp(scrollOffset + context.desc.input.pointerDelta.y / context.scale *
                                                     maxScroll / (thumbTravel / context.scale),
                                  0.0F, maxScroll);
    }
    return Fill(context, thumb,
                interaction.hovered ? context.desc.style.scrollThumbHovered
                                    : context.desc.style.scrollThumb,
                Scaled(context, 3.0F));
}

[[nodiscard]] auto ValidateRow(const EditorInspectorRowModel& row) -> Result<void> {
    if (const auto* axis = std::get_if<EditorInspectorAxisRowModel>(&row)) {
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
    if (const auto* asset = std::get_if<EditorInspectorAssetRowModel>(&row)) {
        if (asset->label.empty() || asset->value.empty() || asset->utilityGlyphs.size() > 3 ||
            (asset->thumbnail != EditorInspectorThumbnailKind::Mesh &&
             asset->thumbnail != EditorInspectorThumbnailKind::Material)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector asset rows require valid labels, thumbnails, and at most three "
                "utility glyphs",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* segmented = std::get_if<EditorInspectorSegmentedRowModel>(&row)) {
        if (segmented->label.empty() || segmented->options.empty() ||
            segmented->selectedIndex >= segmented->options.size() ||
            std::ranges::any_of(segmented->options,
                                [](std::string_view value) { return value.empty(); })) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector segmented rows require options and a valid selected index",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* boolean = std::get_if<EditorInspectorBoolRowModel>(&row)) {
        if (boolean->label.empty() || (boolean->checked && boolean->indeterminate) ||
            (boolean->access != EditorInspectorPropertyAccess::PresentationOnly &&
             !boolean->key.IsValid())) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector bool rows require a label and one unambiguous value state",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* text = std::get_if<EditorInspectorTextRowModel>(&row)) {
        if (text->label.empty() || text->value.empty() || !std::isfinite(text->advance) ||
            text->advance <= 0.0F ||
            (text->access != EditorInspectorPropertyAccess::PresentationOnly &&
             !text->key.IsValid()) ||
            text->access == EditorInspectorPropertyAccess::Editable) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector text rows require a label, value, and positive advance",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* integer = std::get_if<EditorInspectorIntegerRowModel>(&row)) {
        if (!integer->key.IsValid() || integer->label.empty() || integer->step <= 0 ||
            integer->access == EditorInspectorPropertyAccess::PresentationOnly) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector integer rows require a property key, label, access, and step",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* scalar = std::get_if<EditorInspectorFloatRowModel>(&row)) {
        if (!scalar->key.IsValid() || scalar->label.empty() || !std::isfinite(scalar->value) ||
            !std::isfinite(scalar->step) || scalar->step <= 0.0F ||
            scalar->access == EditorInspectorPropertyAccess::PresentationOnly) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector float rows require finite keyed values, access, and step",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* vector = std::get_if<EditorInspectorFloat3RowModel>(&row)) {
        if (!vector->key.IsValid() || vector->label.empty() || !math::IsFinite(vector->value) ||
            !std::isfinite(vector->step) || vector->step <= 0.0F ||
            vector->access == EditorInspectorPropertyAccess::PresentationOnly) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector float3 rows require finite keyed values, access, and step",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* enumeration = std::get_if<EditorInspectorEnumRowModel>(&row)) {
        const auto selected = std::ranges::find(enumeration->options, enumeration->rawValue,
                                                &EditorInspectorEnumOptionModel::rawValue);
        std::unordered_set<std::uint64_t> rawValues;
        if (!enumeration->key.IsValid() || enumeration->label.empty() ||
            enumeration->options.empty() || selected == enumeration->options.end() ||
            enumeration->access == EditorInspectorPropertyAccess::PresentationOnly ||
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
    if (const auto* unsupported = std::get_if<EditorInspectorUnsupportedRowModel>(&row)) {
        if (!unsupported->key.IsValid() || unsupported->label.empty() ||
            unsupported->typeLabel.empty()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector unsupported rows require a key, label, and type label",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    const auto& tags = std::get<EditorInspectorTagsRowModel>(row);
    if (tags.label.empty() || tags.tags.empty() ||
        std::ranges::any_of(tags.tags, [](const EditorInspectorTagModel& tag) {
            return tag.label.empty() || !std::isfinite(tag.width) || tag.width <= 0.0F;
        })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor Inspector tag rows require sized non-empty tags",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto ValidateEditorInspectorModel(const EditorInspectorModel& model) -> Result<void> {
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
    std::unordered_set<EditorUiKey> keys;
    keys.reserve(model.sections.size() * 4);
    for (const EditorInspectorSectionModel& section : model.sections) {
        if (!section.key.IsValid() || section.title.empty() || section.rows.empty() ||
            !std::isfinite(section.bodySurfaceHeight) || section.bodySurfaceHeight <= 0.0F ||
            !keys.insert(section.key).second) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector sections require unique keys, titles, rows, and positive surface "
                "height",
                ErrorSubsystem::Editor);
        }
        for (const EditorInspectorRowModel& row : section.rows) {
            auto valid = ValidateRow(row);
            if (valid.IsErr()) {
                return valid;
            }
            const EditorUiKey key = std::visit(
                [](const auto& typed) -> EditorUiKey {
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

auto DrawEditorInspector(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                         const EditorInspectorDesc& desc) -> Result<EditorInspectorResult> {
    auto modelValid = ValidateEditorInspectorModel(desc.model);
    if (modelValid.IsErr()) {
        return Result<EditorInspectorResult>::Err(std::move(modelValid).TakeError());
    }
    if (!dgui::IsFiniteRect(desc.rect) || desc.rect.Width() < 0.0F || desc.rect.Height() < 0.0F ||
        !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F || !IsValidFont(desc.fonts.body) ||
        !IsValidFont(desc.fonts.panelTitle)) {
        return Result<EditorInspectorResult>::Err(
            ErrorCode::InvalidData,
            "Editor Inspector requires finite geometry, scale, and valid font bindings",
            ErrorSubsystem::Editor);
    }
    if (desc.rect.Width() <= 48.0F * desc.uiScale || desc.rect.Height() <= 59.0F * desc.uiScale) {
        return Result<EditorInspectorResult>::Ok({});
    }

    DrawContext context{.canvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = desc,
                        .result = {},
                        .scale = desc.uiScale};
    const Rect panel = ToRect(desc.rect);
    auto chrome = DrawPanelChrome(context, panel);
    if (chrome.IsErr()) {
        return Result<EditorInspectorResult>::Err(std::move(chrome).TakeError());
    }
    float y = panel.y + Scaled(context, kHeaderHeight);
    if (desc.model.sections.empty()) {
        auto empty = TextVerticalCenter(
            context, desc.fonts.body,
            {.x = panel.x,
             .y = y,
             .width = panel.width,
             .height = std::max(Scaled(context, 42.0F), panel.height - (y - panel.y))},
            desc.model.emptyMessage, desc.style.textMuted, 16.0F, kFontBody);
        if (empty.IsErr()) {
            return Result<EditorInspectorResult>::Err(std::move(empty).TakeError());
        }
        return Result<EditorInspectorResult>::Ok(std::move(context.result));
    }
    auto identity = DrawIdentity(context, panel, y);
    if (identity.IsErr()) {
        return Result<EditorInspectorResult>::Err(std::move(identity).TakeError());
    }
    y += Scaled(context, kIdentityHeight);

    const Rect viewport{.x = panel.x,
                        .y = y,
                        .width = panel.width,
                        .height = std::max(0.0F, panel.y + panel.height - y)};
    std::vector<bool> expanded;
    expanded.reserve(desc.model.sections.size());
    float logicalContentHeight = 0.0F;
    for (const EditorInspectorSectionModel& section : desc.model.sections) {
        expanded.push_back(section.expanded);
        logicalContentHeight += SectionAdvance(section);
    }
    float maxScroll = std::max(0.0F, logicalContentHeight - viewport.height / context.scale);
    float scrollOffset = std::clamp(desc.model.scrollOffset, 0.0F, maxScroll);
    if (desc.interactionEnabled && maxScroll > 0.0F &&
        Contains(viewport, desc.input.pointerPosition)) {
        scrollOffset = std::clamp(scrollOffset - desc.input.scrollDelta.y * 34.0F, 0.0F, maxScroll);
    }

    const bool scrollbarVisible = maxScroll > 0.0F;
    const float sectionWidth =
        panel.width - (scrollbarVisible ? Scaled(context, kScrollbarGutterWidth) : 0.0F);
    const Rect contentViewport{
        .x = viewport.x, .y = viewport.y, .width = sectionWidth, .height = viewport.height};
    if (contentViewport.width <= 0.0F || contentViewport.height <= 0.0F) {
        return Result<EditorInspectorResult>::Ok(std::move(context.result));
    }
    auto clip = canvas.BeginClipScope(
        {.min = Min(contentViewport), .max = Max(contentViewport), .intersect = true});
    if (clip.IsErr()) {
        return Result<EditorInspectorResult>::Err(std::move(clip).TakeError());
    }
    auto activeClip = std::move(clip).Unwrap();
    y = viewport.y - Scaled(context, scrollOffset);
    for (std::size_t index = 0; index < desc.model.sections.size(); ++index) {
        const EditorInspectorSectionModel& section = desc.model.sections[index];
        const Rect header{.x = panel.x,
                          .y = y,
                          .width = sectionWidth,
                          .height = Scaled(context, kSectionHeaderHeight)};
        const std::string sectionId =
            "editor.inspector.section." + std::to_string(section.key.Value());
        auto headerDrawn = editor_widgets::DrawDuctInspectorSectionHeader(
            canvas, {.id = {.value = sectionId},
                     .rect = ToDguiRect(header),
                     .interactionClip = ToDguiRect(contentViewport),
                     .label = section.title,
                     .font = desc.fonts.panelTitle,
                     .style = {.surface = desc.style.surfaceActive,
                               .surfaceHovered = desc.style.raised,
                               .surfacePressed = desc.style.toolbar,
                               .shadow = dgui::WithAlpha(desc.style.sectionShadow, 44),
                               .border = desc.style.border,
                               .accent = desc.style.accent,
                               .text = desc.style.textSecondary,
                               .textMuted = desc.style.textMuted},
                     .uiScale = context.scale,
                     .expanded = expanded[index],
                     .interactionEnabled = desc.interactionEnabled});
        if (headerDrawn.IsErr()) {
            return Result<EditorInspectorResult>::Err(std::move(headerDrawn).TakeError());
        }
        if (headerDrawn.Unwrap().toggleRequested) {
            expanded[index] = !expanded[index];
            context.result.intents.emplace_back(EditorSetInspectorSectionExpandedIntent{
                .key = section.key, .expanded = expanded[index]});
        }
        y += Scaled(context, kSectionHeaderHeight);
        if (!expanded[index]) {
            continue;
        }
        const Rect body{.x = panel.x,
                        .y = y,
                        .width = sectionWidth,
                        .height = Scaled(context, section.bodySurfaceHeight)};
        auto bodyDrawn = DrawSectionBody(context, body);
        if (bodyDrawn.IsErr()) {
            return Result<EditorInspectorResult>::Err(std::move(bodyDrawn).TakeError());
        }
        for (const EditorInspectorRowModel& row : section.rows) {
            auto rowDrawn = DrawRow(context, body, y, row);
            if (rowDrawn.IsErr()) {
                return Result<EditorInspectorResult>::Err(std::move(rowDrawn).TakeError());
            }
            y += Scaled(context, RowAdvance(row));
        }
    }
    auto clipEnded = activeClip.End();
    if (clipEnded.IsErr()) {
        return Result<EditorInspectorResult>::Err(std::move(clipEnded).TakeError());
    }

    logicalContentHeight = 0.0F;
    for (std::size_t index = 0; index < desc.model.sections.size(); ++index) {
        const auto& section = desc.model.sections[index];
        logicalContentHeight += kSectionHeaderHeight;
        if (expanded[index]) {
            for (const EditorInspectorRowModel& row : section.rows) {
                logicalContentHeight += RowAdvance(row);
            }
        }
    }
    maxScroll = std::max(0.0F, logicalContentHeight - viewport.height / context.scale);
    scrollOffset = std::clamp(scrollOffset, 0.0F, maxScroll);
    if (maxScroll > 0.0F) {
        auto scrollbar =
            DrawScrollbar(context, panel, viewport, Scaled(context, logicalContentHeight),
                          scrollOffset, maxScroll);
        if (scrollbar.IsErr()) {
            return Result<EditorInspectorResult>::Err(std::move(scrollbar).TakeError());
        }
    } else {
        scrollOffset = 0.0F;
    }
    if (std::fabs(scrollOffset - desc.model.scrollOffset) > 0.001F) {
        context.result.intents.emplace_back(EditorSetInspectorScrollIntent{.offset = scrollOffset});
    }
    return Result<EditorInspectorResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
