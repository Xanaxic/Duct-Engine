#include "engine/ui/editor_surfaces/editor_inspector_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_checkbox.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_inspector_section_header.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"
#include "engine/ui/editor_widgets/duct_row.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"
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
#include <variant>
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
    dgui::Canvas& canvas;
    const dgui::Context& dguiContext;
    const InspectorDesc& desc;
    InspectorResult result;
    ui_runtime::UiLayoutScale scale;
    bool continuousCancelEmitted = false;
    bool continuousCommitEmitted = false;
};

struct PropertyInteraction {
    bool active = false;
    bool pressed = false;
};

constexpr float kPanelRounding = 4.0F;
constexpr float kHeaderHeight = 27.0F;
constexpr float kIdentityHeight = 57.0F;
constexpr float kSectionHeaderHeight = 27.0F;
constexpr float kLabelColumnWidth = 112.0F;
constexpr float kFontBody = 11.0F;
constexpr float kScrollbarGutterWidth = 11.0F;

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

[[nodiscard]] auto IsValidFont(const ui_theme::UiFontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.scale.Value();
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
    auto hit = editor_widgets::Row(context.dguiContext, context.canvas,
                                       {.id = {.value = id},
                                        .rect = ToDguiRect(row),
                                        .primaryActionRect = ToDguiRect(action),
                                        .kind = editor_widgets::RowKind::Property,
                                        .scale = context.scale});
    if (hit.IsErr()) {
        return Result<PropertyInteraction>::Err(std::move(hit).TakeError());
    }
    return Result<PropertyInteraction>::Ok({.active = hit.Unwrap().interaction.active,
                                            .pressed = hit.Unwrap().interaction.pressed});
}

void AppendDiscretePropertyEdit(DrawContext& context, UiKey key,
                                InspectorPropertyValue value) {
    context.result.intents.emplace_back(
        EditInspectorPropertyIntent{.key = key, .phase = PropertyEditPhase::Begin});
    context.result.intents.emplace_back(EditInspectorPropertyIntent{
        .key = key, .phase = PropertyEditPhase::Update, .value = std::move(value)});
    context.result.intents.emplace_back(
        EditInspectorPropertyIntent{.key = key, .phase = PropertyEditPhase::Commit});
}

void NoteContinuousOwner(DrawContext& context, UiKey key, const Rect& ownerRect,
                         bool editing) {
    const bool inside = Contains(ownerRect, context.desc.input.pointerPosition);
    if (!editing && !(context.desc.input.primaryPointerPressed && inside)) {
        return;
    }
    context.result.owner.observedKey = key;
    context.result.owner.pointerInsideControl = inside;
}

[[nodiscard]] auto HasPropertyPhase(const DrawContext& context, UiKey key,
                                    PropertyEditPhase phase) -> bool {
    for (const InspectorIntent& intent : context.result.intents) {
        const auto* edit = std::get_if<EditInspectorPropertyIntent>(&intent);
        if (edit != nullptr && edit->key == key && edit->phase == phase) {
            return true;
        }
    }
    return false;
}

void AppendContinuousPropertyEdit(DrawContext& context, UiKey key, const Rect& hitRect,
                                  const Rect& ownerRect, const PropertyInteraction& interaction,
                                  InspectorPropertyValue value, bool changed, bool editing) {
    NoteContinuousOwner(context, key, ownerRect, editing);
    const bool insideHit = Contains(hitRect, context.desc.input.pointerPosition);
    const bool insideOwner = Contains(ownerRect, context.desc.input.pointerPosition);
    if (editing && !insideOwner &&
        (context.desc.input.primaryPointerDown || context.desc.input.primaryPointerReleased) &&
        !context.continuousCancelEmitted) {
        context.result.intents.emplace_back(
            EditInspectorPropertyIntent{.key = key, .phase = PropertyEditPhase::Cancel});
        context.continuousCancelEmitted = true;
        return;
    }
    if (context.desc.input.primaryPointerPressed && insideHit) {
        context.result.intents.emplace_back(
            EditInspectorPropertyIntent{.key = key, .phase = PropertyEditPhase::Begin});
    }
    const bool gestureOwned =
        editing || HasPropertyPhase(context, key, PropertyEditPhase::Begin);
    if (gestureOwned && interaction.active && context.desc.input.primaryPointerDown && insideHit &&
        changed) {
        context.result.intents.emplace_back(EditInspectorPropertyIntent{
            .key = key, .phase = PropertyEditPhase::Update, .value = std::move(value)});
    }
    if (gestureOwned && context.desc.input.primaryPointerReleased && insideOwner &&
        !context.continuousCancelEmitted && !context.continuousCommitEmitted) {
        context.result.intents.emplace_back(EditInspectorPropertyIntent{
            .key = key, .phase = PropertyEditPhase::Commit});
        context.continuousCommitEmitted = true;
    }
}

[[nodiscard]] auto FormatFloat(float value, int precision = 3) -> std::string {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(precision) << value;
    return stream.str();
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
                                dgui::Color color, float logicalThickness = 1.0F)
    -> Result<void> {
    const float snappedX = std::floor(x / context.scale.Value()) * context.scale.Value();
    return context.canvas.AddLine({.x = snappedX, .y = y0}, {.x = snappedX, .y = y1}, color,
                                  Scaled(context, logicalThickness));
}

[[nodiscard]] auto Text(DrawContext& context, const ui_theme::UiFontBinding& font,
                        dgui::Vec2 position, std::string_view value, dgui::Color color,
                        float logicalSize) -> Result<void> {
    return context.canvas.AddText(font, Scaled(context, logicalSize), position, color, value);
}

[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::UiFontBinding& font,
                           std::string_view value, float logicalSize) -> Result<dgui::Vec2> {
    return context.canvas.MeasureText(font, Scaled(context, logicalSize), value);
}

[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const ui_theme::UiFontBinding& font,
                                      const Rect& rect, std::string_view value,
                                      dgui::Color color, float logicalLeftInset,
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
                                const Rect& rect, std::string_view value, dgui::Color color,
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
    -> editor_widgets::InsetSurfaceDesc {
    return {.rect = {.min = Min(rect), .max = Max(rect)},
            .rounding = Scaled(context, logicalRounding),
            .scale = context.scale};
}

[[nodiscard]] auto DrawField(DrawContext& context, const Rect& rect, std::string_view value)
    -> Result<void> {
    auto surface = editor_widgets::DrawInsetSurface(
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
    const float chevronSize = Scaled(context, 11.0F);
    const dgui::Vec2 chevronMin{
        .x = rect.x + rect.width - Scaled(context, 6.0F) - chevronSize,
        .y = rect.y + (rect.height - chevronSize) * 0.5F,
    };
    return context.canvas.AddIcon(
        ui_theme::EditorIconRole::EditorChevronDown, chevronMin,
        {.x = chevronMin.x + chevronSize, .y = chevronMin.y + chevronSize},
        context.desc.style.textMuted);
}

[[nodiscard]] auto DrawUtilityButton(DrawContext& context, const Rect& rect, std::string_view glyph)
    -> Result<void> {
    auto surface = editor_widgets::DrawInsetSurface(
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
    auto surface = editor_widgets::DrawInsetSurface(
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
    auto surface = editor_widgets::DrawInsetSurface(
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
    auto surface = editor_widgets::DrawInsetSurface(
        context.dguiContext, context.canvas, ToDuctInsetSurfaceDesc(context, rect, 2.0F));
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
                               const InspectorAxisRowModel& row) -> Result<void> {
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
        auto inset = editor_widgets::DrawInsetSurface(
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
                                const InspectorAssetRowModel& row) -> Result<void> {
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
    auto thumbnailDrawn = row.thumbnail == InspectorThumbnailKind::Mesh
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
                                    const InspectorSegmentedRowModel& row) -> Result<void> {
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
        auto surface = editor_widgets::DrawInsetSurface(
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
                               const InspectorBoolRowModel& row) -> Result<void> {
    auto label = DrawPropertyLabel(context, section, y, row.label);
    if (label.IsErr()) {
        return label;
    }
    const float contentX = section.x + Scaled(context, kLabelColumnWidth + 9.0F);
    const Rect checkbox{.x = contentX,
                        .y = y + Scaled(context, 2.5F),
                        .width = Scaled(context, 18.0F),
                        .height = Scaled(context, 18.0F)};
    auto state = editor_widgets::CheckboxState::Unchecked;
    if (row.indeterminate) {
        state = editor_widgets::CheckboxState::Indeterminate;
    } else if (row.checked) {
        state = editor_widgets::CheckboxState::Checked;
    }
    auto drawn =
        editor_widgets::DrawCheckbox(context.dguiContext, context.canvas,
                                         {.rect = {.min = Min(checkbox), .max = Max(checkbox)},
                                          .state = state,
                                          .scale = context.scale});
    if (drawn.IsErr() || row.access != InspectorPropertyAccess::Editable) {
        return drawn;
    }
    const std::string id = PropertyId("editor.inspector.bool.", row.key);
    const Rect propertyRow{
        .x = section.x, .y = y, .width = section.width, .height = Scaled(context, 23.0F)};
    auto interaction = HitProperty(context, id, propertyRow, checkbox, true);
    if (interaction.IsErr()) {
        return Result<void>::Err(std::move(interaction).TakeError());
    }
    if (interaction.Unwrap().pressed) {
        AppendDiscretePropertyEdit(context, row.key, !row.checked);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTextRow(DrawContext& context, const Rect& section, float y,
                               const InspectorTextRowModel& row) -> Result<void> {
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
                                 std::string valueText, InspectorPropertyValue nextValue,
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
    if (fieldDrawn.IsErr() || row.access != InspectorPropertyAccess::Editable) {
        return fieldDrawn;
    }
    const std::string id = PropertyId(idPrefix, row.key);
    const Rect propertyRow{
        .x = section.x, .y = y, .width = section.width, .height = Scaled(context, 23.0F)};
    auto interaction = HitProperty(context, id, propertyRow, field, true);
    if (interaction.IsErr()) {
        return Result<void>::Err(std::move(interaction).TakeError());
    }
    AppendContinuousPropertyEdit(context, row.key, field, field, interaction.Unwrap(),
                                 std::move(nextValue), changed, row.editing);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawIntegerRow(DrawContext& context, const Rect& section, float y,
                                  const InspectorIntegerRowModel& row) -> Result<void> {
    const auto delta = static_cast<std::int32_t>(
        std::round(context.desc.input.pointerDelta.x * static_cast<float>(row.step)));
    const bool overflow =
        (delta > 0 && row.value > std::numeric_limits<std::int32_t>::max() - delta) ||
        (delta < 0 && row.value < std::numeric_limits<std::int32_t>::min() - delta);
    const std::int32_t next = overflow ? row.value : row.value + delta;
    return DrawScalarRow(context, section, y, row, std::to_string(row.value), next,
                         next != row.value, "editor.inspector.integer.");
}

[[nodiscard]] auto DrawFloatRow(DrawContext& context, const Rect& section, float y,
                                const InspectorFloatRowModel& row) -> Result<void> {
    const float delta = context.desc.input.pointerDelta.x * row.step;
    const float next = row.value + delta;
    return DrawScalarRow(context, section, y, row, FormatFloat(row.value), next,
                         std::isfinite(next) && next != row.value, "editor.inspector.float.");
}

[[nodiscard]] auto DrawFloat3Row(DrawContext& context, const Rect& section, float y,
                                 const InspectorFloat3RowModel& row) -> Result<void> {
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
                         .height = Scaled(context, 21.0F)};
        auto inset = editor_widgets::DrawInsetSurface(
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
        if (value.IsErr() || row.access != InspectorPropertyAccess::Editable) {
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
        AppendContinuousPropertyEdit(context, row.key, field, propertyRow, interaction.Unwrap(),
                                     next, std::isfinite(nextAxis) && next != row.value,
                                     row.editing);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawEnumRow(DrawContext& context, const Rect& section, float y,
                               const InspectorEnumRowModel& row) -> Result<void> {
    const auto selected =
        std::ranges::find(row.options, row.rawValue, &InspectorEnumOptionModel::rawValue);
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
    std::vector<editor_widgets::SelectOptionDesc> options;
    optionIds.reserve(row.options.size());
    options.reserve(row.options.size());
    for (std::size_t index = 0; index < row.options.size(); ++index) {
        optionIds.push_back(PropertyId("editor.inspector.enum.option.", row.key, index));
        options.push_back({.id = {.value = optionIds.back()}, .label = row.options[index].label});
    }
    const auto selectedIndex =
        static_cast<std::size_t>(std::distance(row.options.begin(), selected));
    const std::string controlId = PropertyId("editor.inspector.enum.", row.key);
    auto selection = editor_widgets::Select(
        context.dguiContext, context.canvas,
        {.id = {.value = controlId},
         .rect = ToDguiRect(field),
         .options = options,
         .selectedOption = options[selectedIndex].id,
         .fontRole = ui_theme::UiFontRole::Body,
         .disabled = !context.desc.interactionEnabled ||
                     row.access != InspectorPropertyAccess::Editable});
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
                                      const InspectorUnsupportedRowModel& row)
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
                               const InspectorTagsRowModel& row) -> Result<void> {
    auto label = DrawPropertyLabel(context, section, y + Scaled(context, 12.0F), row.label);
    if (label.IsErr()) {
        return label;
    }
    float x = section.x + Scaled(context, kLabelColumnWidth + 9.0F);
    const float chipY = y + Scaled(context, 14.0F);
    for (const InspectorTagModel& tag : row.tags) {
        const Rect chip{.x = x,
                        .y = chipY,
                        .width = Scaled(context, tag.width),
                        .height = Scaled(context, 24.0F)};
        auto surface = editor_widgets::DrawInsetSurface(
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
    auto surface = editor_widgets::DrawInsetSurface(context.dguiContext, context.canvas,
                                                        ToDuctInsetSurfaceDesc(context, add, 2.0F));
    if (surface.IsErr()) {
        return surface;
    }
    return TextCentered(context, context.desc.fonts.body, add, "+",
                        context.desc.style.textSecondary, kFontBody);
}

[[nodiscard]] auto RowAdvance(const InspectorRowModel& row) noexcept -> float {
    if (const auto* axis = std::get_if<InspectorAxisRowModel>(&row)) {
        return axis->advance;
    }
    if (std::holds_alternative<InspectorAssetRowModel>(row)) {
        return 82.0F;
    }
    if (std::holds_alternative<InspectorSegmentedRowModel>(row) ||
        std::holds_alternative<InspectorBoolRowModel>(row) ||
        std::holds_alternative<InspectorIntegerRowModel>(row) ||
        std::holds_alternative<InspectorFloatRowModel>(row) ||
        std::holds_alternative<InspectorFloat3RowModel>(row) ||
        std::holds_alternative<InspectorEnumRowModel>(row) ||
        std::holds_alternative<InspectorUnsupportedRowModel>(row)) {
        return 23.0F;
    }
    if (const auto* text = std::get_if<InspectorTextRowModel>(&row)) {
        return text->advance;
    }
    return 52.0F;
}

[[nodiscard]] auto DrawRow(DrawContext& context, const Rect& section, float y,
                           const InspectorRowModel& row) -> Result<void> {
    if (const auto* axis = std::get_if<InspectorAxisRowModel>(&row)) {
        return DrawAxisRow(context, section, y, *axis);
    }
    if (const auto* asset = std::get_if<InspectorAssetRowModel>(&row)) {
        return DrawAssetRow(context, section, y, *asset);
    }
    if (const auto* segmented = std::get_if<InspectorSegmentedRowModel>(&row)) {
        return DrawSegmentedRow(context, section, y, *segmented);
    }
    if (const auto* boolean = std::get_if<InspectorBoolRowModel>(&row)) {
        return DrawBoolRow(context, section, y, *boolean);
    }
    if (const auto* text = std::get_if<InspectorTextRowModel>(&row)) {
        return DrawTextRow(context, section, y, *text);
    }
    if (const auto* integer = std::get_if<InspectorIntegerRowModel>(&row)) {
        return DrawIntegerRow(context, section, y, *integer);
    }
    if (const auto* scalar = std::get_if<InspectorFloatRowModel>(&row)) {
        return DrawFloatRow(context, section, y, *scalar);
    }
    if (const auto* vector = std::get_if<InspectorFloat3RowModel>(&row)) {
        return DrawFloat3Row(context, section, y, *vector);
    }
    if (const auto* enumeration = std::get_if<InspectorEnumRowModel>(&row)) {
        return DrawEnumRow(context, section, y, *enumeration);
    }
    if (const auto* unsupported = std::get_if<InspectorUnsupportedRowModel>(&row)) {
        return DrawUnsupportedRow(context, section, y, *unsupported);
    }
    return DrawTagsRow(context, section, y, std::get<InspectorTagsRowModel>(row));
}

[[nodiscard]] auto SectionAdvance(const InspectorSectionModel& section) noexcept -> float {
    float result = kSectionHeaderHeight;
    if (!section.expanded) {
        return result;
    }
    for (const InspectorRowModel& row : section.rows) {
        result += RowAdvance(row);
    }
    return result;
}

[[nodiscard]] auto DrawSectionBody(DrawContext& context, const Rect& rect) -> Result<void> {
    auto body = Fill(context, rect, context.desc.style.panel);
    if (body.IsErr()) {
        return body;
    }
    return editor_widgets::DrawCompactDivider(
        context.canvas, {.orientation = editor_widgets::CompactDividerOrientation::Vertical,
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
        editor_widgets::PanelHeader(context.dguiContext, context.canvas,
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

[[nodiscard]] auto ValidateRow(const InspectorRowModel& row) -> Result<void> {
    if (const auto* axis = std::get_if<InspectorAxisRowModel>(&row)) {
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
    if (const auto* asset = std::get_if<InspectorAssetRowModel>(&row)) {
        if (asset->label.empty() || asset->value.empty() || asset->utilityGlyphs.size() > 3 ||
            (asset->thumbnail != InspectorThumbnailKind::Mesh &&
             asset->thumbnail != InspectorThumbnailKind::Material)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector asset rows require valid labels, thumbnails, and at most three "
                "utility glyphs",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* segmented = std::get_if<InspectorSegmentedRowModel>(&row)) {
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
    if (const auto* boolean = std::get_if<InspectorBoolRowModel>(&row)) {
        if (boolean->label.empty() || (boolean->checked && boolean->indeterminate) ||
            (boolean->access != InspectorPropertyAccess::PresentationOnly &&
             !boolean->key.IsValid())) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector bool rows require a label and one unambiguous value state",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* text = std::get_if<InspectorTextRowModel>(&row)) {
        if (text->label.empty() || text->value.empty() || !std::isfinite(text->advance) ||
            text->advance <= 0.0F ||
            (text->access != InspectorPropertyAccess::PresentationOnly &&
             !text->key.IsValid()) ||
            text->access == InspectorPropertyAccess::Editable) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector text rows require a label, value, and positive advance",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* integer = std::get_if<InspectorIntegerRowModel>(&row)) {
        if (!integer->key.IsValid() || integer->label.empty() || integer->step <= 0 ||
            integer->access == InspectorPropertyAccess::PresentationOnly) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector integer rows require a property key, label, access, and step",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* scalar = std::get_if<InspectorFloatRowModel>(&row)) {
        if (!scalar->key.IsValid() || scalar->label.empty() || !std::isfinite(scalar->value) ||
            !std::isfinite(scalar->step) || scalar->step <= 0.0F ||
            scalar->access == InspectorPropertyAccess::PresentationOnly) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector float rows require finite keyed values, access, and step",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* vector = std::get_if<InspectorFloat3RowModel>(&row)) {
        if (!vector->key.IsValid() || vector->label.empty() || !math::IsFinite(vector->value) ||
            !std::isfinite(vector->step) || vector->step <= 0.0F ||
            vector->access == InspectorPropertyAccess::PresentationOnly) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector float3 rows require finite keyed values, access, and step",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* enumeration = std::get_if<InspectorEnumRowModel>(&row)) {
        const auto selected = std::ranges::find(enumeration->options, enumeration->rawValue,
                                                &InspectorEnumOptionModel::rawValue);
        std::unordered_set<std::uint64_t> rawValues;
        if (!enumeration->key.IsValid() || enumeration->label.empty() ||
            enumeration->options.empty() || selected == enumeration->options.end() ||
            enumeration->access == InspectorPropertyAccess::PresentationOnly ||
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
    if (const auto* unsupported = std::get_if<InspectorUnsupportedRowModel>(&row)) {
        if (!unsupported->key.IsValid() || unsupported->label.empty() ||
            unsupported->typeLabel.empty()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector unsupported rows require a key, label, and type label",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    const auto& tags = std::get<InspectorTagsRowModel>(row);
    if (tags.label.empty() || tags.tags.empty() ||
        std::ranges::any_of(tags.tags, [](const InspectorTagModel& tag) {
            return tag.label.empty() || !std::isfinite(tag.width) || tag.width <= 0.0F;
        })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor Inspector tag rows require sized non-empty tags",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto ValidateInspectorModel(const InspectorModel& model) -> Result<void> {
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
    for (const InspectorSectionModel& section : model.sections) {
        if (!section.key.IsValid() || section.title.empty() || section.rows.empty() ||
            !std::isfinite(section.bodySurfaceHeight) || section.bodySurfaceHeight <= 0.0F ||
            !keys.insert(section.key).second) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Inspector sections require unique keys, titles, rows, and positive surface "
                "height",
                ErrorSubsystem::Editor);
        }
        for (const InspectorRowModel& row : section.rows) {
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

auto DrawInspector(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                         const InspectorDesc& desc) -> Result<InspectorResult> {
    DUCT_TRY_ASSIGN(auto layoutScale, dguiContext.LayoutScale());
    const float scale = layoutScale.Value();
    auto modelValid = ValidateInspectorModel(desc.model);
    if (modelValid.IsErr()) {
        return Result<InspectorResult>::Err(std::move(modelValid).TakeError());
    }
    if (!dgui::IsFiniteRect(desc.rect) || desc.rect.Width() < 0.0F || desc.rect.Height() < 0.0F ||
        !IsValidFont(desc.fonts.body) || !IsValidFont(desc.fonts.panelTitle)) {
        return Result<InspectorResult>::Err(
            ErrorCode::InvalidData,
            "Editor Inspector requires finite geometry, scale, and valid font bindings",
            ErrorSubsystem::Editor);
    }
    if (desc.rect.Width() <= 48.0F * scale || desc.rect.Height() <= 59.0F * scale) {
        return Result<InspectorResult>::Ok({.owner = {.paneDrawn = true}});
    }

    DrawContext context{.canvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = desc,
                        .result = {.owner = {.paneDrawn = true}},
                        .scale = layoutScale};
    const Rect panel = ToRect(desc.rect);
    auto chrome = DrawPanelChrome(context, panel);
    if (chrome.IsErr()) {
        return Result<InspectorResult>::Err(std::move(chrome).TakeError());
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
            return Result<InspectorResult>::Err(std::move(empty).TakeError());
        }
        return Result<InspectorResult>::Ok(std::move(context.result));
    }
    auto identity = DrawIdentity(context, panel, y);
    if (identity.IsErr()) {
        return Result<InspectorResult>::Err(std::move(identity).TakeError());
    }
    y += Scaled(context, kIdentityHeight);

    const Rect viewport{.x = panel.x,
                        .y = y,
                        .width = panel.width,
                        .height = std::max(0.0F, panel.y + panel.height - y)};
    std::vector<bool> expanded;
    expanded.reserve(desc.model.sections.size());
    float logicalContentHeight = 0.0F;
    for (const InspectorSectionModel& section : desc.model.sections) {
        expanded.push_back(section.expanded);
        logicalContentHeight += SectionAdvance(section);
    }
    float maxScroll =
        std::max(0.0F, logicalContentHeight - viewport.height / context.scale.Value());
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
        return Result<InspectorResult>::Ok(std::move(context.result));
    }
    auto clip = canvas.BeginClipScope(
        {.min = Min(contentViewport), .max = Max(contentViewport), .intersect = true});
    if (clip.IsErr()) {
        return Result<InspectorResult>::Err(std::move(clip).TakeError());
    }
    auto activeClip = std::move(clip).Unwrap();
    y = viewport.y - Scaled(context, scrollOffset);
    for (std::size_t index = 0; index < desc.model.sections.size(); ++index) {
        const InspectorSectionModel& section = desc.model.sections[index];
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
                               .shadow = dgui::WithAlpha(desc.style.sectionShadow, 44),
                               .border = desc.style.border,
                               .accent = desc.style.accent,
                               .text = desc.style.textSecondary,
                               .textMuted = desc.style.textMuted},
                     .uiScale = context.scale,
                     .expanded = expanded[index],
                     .interactionEnabled = desc.interactionEnabled});
        if (headerDrawn.IsErr()) {
            return Result<InspectorResult>::Err(std::move(headerDrawn).TakeError());
        }
        if (headerDrawn.Unwrap().toggleRequested) {
            expanded[index] = !expanded[index];
            context.result.intents.emplace_back(SetInspectorSectionExpandedIntent{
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
            return Result<InspectorResult>::Err(std::move(bodyDrawn).TakeError());
        }
        for (const InspectorRowModel& row : section.rows) {
            auto rowDrawn = DrawRow(context, body, y, row);
            if (rowDrawn.IsErr()) {
                return Result<InspectorResult>::Err(std::move(rowDrawn).TakeError());
            }
            y += Scaled(context, RowAdvance(row));
        }
    }
    auto clipEnded = activeClip.End();
    if (clipEnded.IsErr()) {
        return Result<InspectorResult>::Err(std::move(clipEnded).TakeError());
    }

    logicalContentHeight = 0.0F;
    for (std::size_t index = 0; index < desc.model.sections.size(); ++index) {
        const auto& section = desc.model.sections[index];
        logicalContentHeight += kSectionHeaderHeight;
        if (expanded[index]) {
            for (const InspectorRowModel& row : section.rows) {
                logicalContentHeight += RowAdvance(row);
            }
        }
    }
    maxScroll = std::max(0.0F, logicalContentHeight - viewport.height / context.scale.Value());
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
            return Result<InspectorResult>::Err(std::move(scrollbar).TakeError());
        }
        scrollOffset = scrollbar.Unwrap().offset / context.scale.Value();
    } else {
        scrollOffset = 0.0F;
    }
    if (std::fabs(scrollOffset - desc.model.scrollOffset) > 0.001F) {
        context.result.intents.emplace_back(SetInspectorScrollIntent{.offset = scrollOffset});
    }
    return Result<InspectorResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
