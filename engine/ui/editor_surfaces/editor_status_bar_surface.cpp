#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"

#include <cmath>
#include <cstddef>
#include <utility>

namespace duct::editor {

namespace {

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

[[nodiscard]] auto IsValidFont(const ui_theme::FontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto IsValidTone(StatusBarTextTone tone) noexcept -> bool {
    switch (tone) {
    case StatusBarTextTone::Secondary:
    case StatusBarTextTone::Muted:
    case StatusBarTextTone::Subdued:
    case StatusBarTextTone::Standard:
    case StatusBarTextTone::Strong:
        return true;
    }
    return false;
}

[[nodiscard]] auto IsValidTone(StatusBarReadinessTone tone) noexcept -> bool {
    switch (tone) {
    case StatusBarReadinessTone::Ready:
    case StatusBarReadinessTone::Warning:
    case StatusBarReadinessTone::Error:
        return true;
    }
    return false;
}

[[nodiscard]] auto TextColor(const StatusBarStyle& style, StatusBarTextTone tone) noexcept
    -> dgui::Color {
    switch (tone) {
    case StatusBarTextTone::Secondary:
        return style.textSecondary;
    case StatusBarTextTone::Muted:
        return style.textMuted;
    case StatusBarTextTone::Subdued:
        return style.textSubdued;
    case StatusBarTextTone::Standard:
        return style.textStandard;
    case StatusBarTextTone::Strong:
        return style.textStrong;
    }
    return 0;
}

[[nodiscard]] auto ReadinessColor(const StatusBarStyle& style, StatusBarReadinessTone tone) noexcept
    -> dgui::Color {
    switch (tone) {
    case StatusBarReadinessTone::Ready:
        return style.success;
    case StatusBarReadinessTone::Warning:
        return style.warning;
    case StatusBarReadinessTone::Error:
        return style.error;
    }
    return 0;
}

[[nodiscard]] auto DrawDivider(dgui::Canvas& canvas, float logicalX, const Rect& logicalRect,
                               const StatusBarDesc& desc) -> Result<void> {
    return editor_widgets::DrawCompactDivider(
        canvas, {.orientation = editor_widgets::CompactDividerOrientation::Vertical,
                 .position = logicalX * desc.uiScale.Value(),
                 .start = (logicalRect.y + 4.0F) * desc.uiScale.Value(),
                 .end = (logicalRect.y + logicalRect.height - 4.0F) * desc.uiScale.Value(),
                 .baseColor = desc.style.chrome});
}

[[nodiscard]] auto DrawLeftSegment(dgui::Canvas& canvas, float& logicalX,
                                   const StatusBarSegmentModel& segment, const Rect& logicalRect,
                                   const StatusBarDesc& desc) -> Result<void> {
    DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(desc.fonts.annotation, segment.label));
    DUCT_TRY(canvas.AddText(
        desc.fonts.annotation,
        {.x = (logicalX + 8.0F) * desc.uiScale.Value(),
         .y = (logicalRect.y + (logicalRect.height - size.y / desc.uiScale.Value()) * 0.5F) *
              desc.uiScale.Value()},
        TextColor(desc.style, segment.tone), segment.label));
    logicalX += size.x / desc.uiScale.Value() + 16.0F;
    return DrawDivider(canvas, logicalX, logicalRect, desc);
}

} // namespace

auto ValidateStatusBarModel(const StatusBarModel& model) -> Result<void> {
    if (model.readinessLabel.empty() || !IsValidTone(model.readinessTone)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor Status Bar readiness state is incomplete or invalid",
                                 ErrorSubsystem::Editor);
    }

    const auto validateSegment = [](const StatusBarSegmentModel& segment) -> Result<void> {
        if (segment.stableId.empty() || segment.label.empty() || !IsValidTone(segment.tone)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor Status Bar segment is incomplete or invalid",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    };
    for (const StatusBarSegmentModel& segment : model.leftSegments) {
        DUCT_TRY(validateSegment(segment));
    }
    for (const StatusBarSegmentModel& segment : model.rightSegments) {
        DUCT_TRY(validateSegment(segment));
    }

    const auto duplicate = [&](std::string_view stableId) {
        std::size_t count = 0;
        for (const StatusBarSegmentModel& segment : model.leftSegments) {
            count += segment.stableId == stableId ? 1U : 0U;
        }
        for (const StatusBarSegmentModel& segment : model.rightSegments) {
            count += segment.stableId == stableId ? 1U : 0U;
        }
        return count > 1U;
    };
    for (const StatusBarSegmentModel& segment : model.leftSegments) {
        if (duplicate(segment.stableId)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor Status Bar segment IDs must be unique",
                                     ErrorSubsystem::Editor);
        }
    }
    for (const StatusBarSegmentModel& segment : model.rightSegments) {
        if (duplicate(segment.stableId)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor Status Bar segment IDs must be unique",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto DrawStatusBar(dgui::Canvas& canvas, const StatusBarDesc& desc) -> Result<void> {
    DUCT_TRY(ValidateStatusBarModel(desc.model));
    if (!dgui::IsFiniteNonEmptyRect(desc.layout.rect) || !std::isfinite(desc.layout.topBorderY) ||
        desc.layout.topBorderY < desc.layout.rect.min.y - desc.uiScale.Value() ||
        desc.layout.topBorderY > desc.layout.rect.max.y || !std::isfinite(desc.uiScale.Value()) ||
        desc.uiScale.Value() <= 0.0F || !IsValidFont(desc.fonts.body) ||
        !IsValidFont(desc.fonts.annotation)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor Status Bar requires valid geometry, scale, and fonts",
                                 ErrorSubsystem::Editor);
    }

    DUCT_TRY(canvas.AddRectFilled(desc.layout.rect.min, desc.layout.rect.max, desc.style.chrome));
    DUCT_TRY(canvas.AddLine({.x = desc.layout.rect.min.x, .y = desc.layout.topBorderY},
                            {.x = desc.layout.rect.max.x, .y = desc.layout.topBorderY},
                            dgui::WithAlpha(desc.style.borderStrong, 105), desc.uiScale.Value()));

    const Rect logicalRect{
        .x = desc.layout.rect.min.x / desc.uiScale.Value(),
        .y = desc.layout.rect.min.y / desc.uiScale.Value(),
        .width = desc.layout.rect.Width() / desc.uiScale.Value(),
        .height = desc.layout.rect.Height() / desc.uiScale.Value(),
    };
    float leftX = logicalRect.x;
    for (const StatusBarSegmentModel& segment : desc.model.leftSegments) {
        DUCT_TRY(DrawLeftSegment(canvas, leftX, segment, logicalRect, desc));
    }

    float rightX = logicalRect.x + logicalRect.width;
    for (std::size_t reverseIndex = desc.model.rightSegments.size(); reverseIndex > 0;
         --reverseIndex) {
        const StatusBarSegmentModel& segment = desc.model.rightSegments[reverseIndex - 1U];
        DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(desc.fonts.body, segment.label));
        rightX -= size.x / desc.uiScale.Value() + 16.0F;
        DUCT_TRY(DrawDivider(canvas, rightX, logicalRect, desc));
        DUCT_TRY(canvas.AddText(
            desc.fonts.body,
            {.x = (rightX + 8.0F) * desc.uiScale.Value(),
             .y = (logicalRect.y + (logicalRect.height - size.y / desc.uiScale.Value()) * 0.5F) *
                  desc.uiScale.Value()},
            TextColor(desc.style, segment.tone), segment.label));
    }

    DUCT_TRY_ASSIGN(auto readySize, canvas.MeasureText(desc.fonts.body, desc.model.readinessLabel));
    const float readyX = rightX - readySize.x / desc.uiScale.Value() - 26.0F;
    const float messageWidth = (readyX - leftX - 16.0F) * desc.uiScale.Value();
    if (!desc.model.message.empty() && messageWidth > 0.0F) {
        DUCT_TRY_ASSIGN(auto message, canvas.ElideText(desc.fonts.annotation, desc.model.message,
                                                       messageWidth, dgui::TextElideMode::End));
        DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(desc.fonts.annotation, message.text));
        DUCT_TRY(canvas.AddText(
            desc.fonts.annotation,
            {.x = (leftX + 8.0F) * desc.uiScale.Value(),
             .y = (logicalRect.y + (logicalRect.height - size.y / desc.uiScale.Value()) * 0.5F) *
                  desc.uiScale.Value()},
            desc.style.textSecondary, message.text));
    }
    DUCT_TRY(canvas.AddCircleFilled(
        {.x = (readyX + 9.0F) * desc.uiScale.Value(),
         .y = (logicalRect.y + logicalRect.height * 0.5F) * desc.uiScale.Value()},
        3.0F * desc.uiScale.Value(), ReadinessColor(desc.style, desc.model.readinessTone)));
    return canvas.AddText(
        desc.fonts.body,
        {.x = (readyX + 17.0F) * desc.uiScale.Value(),
         .y = (logicalRect.y + (logicalRect.height - readySize.y / desc.uiScale.Value()) * 0.5F) *
              desc.uiScale.Value()},
        desc.style.textSecondary, desc.model.readinessLabel);
}

} // namespace duct::editor
