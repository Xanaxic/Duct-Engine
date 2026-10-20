#include "engine/ui/editor_widgets/duct_inspector_section_header.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateDesc(const InspectorSectionHeaderDesc& desc) -> Result<void> {
    if (!desc.id.IsValid() || desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctInspectorSectionHeader requires a stable id and label",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteRect(desc.rect) || desc.rect.Width() < 0.0F || desc.rect.Height() < 0.0F ||
        !dgui::IsFiniteRect(desc.interactionClip) || desc.interactionClip.Width() < 0.0F ||
        desc.interactionClip.Height() < 0.0F || !std::isfinite(desc.uiScale.Value()) ||
        desc.uiScale.Value() <= 0.0F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DuctInspectorSectionHeader requires finite non-empty scaled geometry",
            ErrorSubsystem::Editor);
    }
    if (!desc.font.handle.IsValid() || !std::isfinite(desc.font.sizePx) ||
        desc.font.sizePx <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctInspectorSectionHeader requires a valid font binding",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto DrawInspectorSectionHeader(dgui::Canvas& canvas, const InspectorSectionHeaderDesc& desc)
    -> Result<InspectorSectionHeaderResult> {
    DUCT_TRY(ValidateDesc(desc));
    if (desc.rect.Width() <= 6.0F * desc.uiScale.Value() ||
        desc.rect.Height() < 24.0F * desc.uiScale.Value()) {
        return Result<InspectorSectionHeaderResult>::Ok({});
    }

    const float scale = desc.uiScale.Value();
    const auto scaled = [scale](float value) { return value * scale; };
    dgui::InteractionResult interaction{};
    const dgui::Rect hitRect{
        .min = {.x = std::max(desc.rect.min.x, desc.interactionClip.min.x),
                .y = std::max(desc.rect.min.y, desc.interactionClip.min.y)},
        .max = {.x = std::min(desc.rect.max.x, desc.interactionClip.max.x),
                .y = std::min(desc.rect.max.y, desc.interactionClip.max.y)},
    };
    if (desc.interactionEnabled && dgui::IsFiniteNonEmptyRect(hitRect)) {
        auto hit = canvas.HitTarget({.id = desc.id, .rect = hitRect});
        if (hit.IsErr()) {
            return Result<InspectorSectionHeaderResult>::Err(std::move(hit).TakeError());
        }
        interaction = hit.Unwrap();
    }

    const float headerX = desc.rect.min.x;
    const float headerY = desc.rect.min.y;
    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max,
                                  interaction.active    ? desc.style.surfacePressed
                                  : interaction.hovered ? desc.style.surfaceHovered
                                                        : desc.style.surface));

    const float chevronSize = scaled(10.0F);
    const dgui::Vec2 chevronMin{
        .x = headerX + scaled(11.0F),
        .y = headerY + (desc.rect.Height() - chevronSize) * 0.5F,
    };
    auto chevron = canvas.AddIcon(
        desc.expanded ? ui_theme::EditorIconRole::EditorChevronDown
                      : ui_theme::EditorIconRole::EditorChevronRight,
        chevronMin, {.x = chevronMin.x + chevronSize, .y = chevronMin.y + chevronSize},
        desc.style.textMuted);
    if (chevron.IsErr()) {
        return Result<InspectorSectionHeaderResult>::Err(std::move(chevron).TakeError());
    }

    auto measured = canvas.MeasureText(desc.font, desc.label);
    if (measured.IsErr()) {
        return Result<InspectorSectionHeaderResult>::Err(std::move(measured).TakeError());
    }
    const dgui::Vec2 textPosition{
        .x = headerX + scaled(28.0F),
        .y = headerY + (desc.rect.Height() - measured.Unwrap().y) * 0.5F,
    };
    auto text = canvas.AddText(desc.font, textPosition, desc.style.text, desc.label);
    if (text.IsErr()) {
        return Result<InspectorSectionHeaderResult>::Err(std::move(text).TakeError());
    }

    return Result<InspectorSectionHeaderResult>::Ok({
        .toggleRequested = interaction.pressed,
        .hovered = interaction.hovered,
        .active = interaction.active,
    });
}

} // namespace duct::editor_widgets
