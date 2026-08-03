#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"

#include <cmath>
#include <cstddef>
#include <utility>

namespace duct::editor {

namespace {

constexpr float kBodyFontSize = 11.0F;
constexpr float kAnnotationFontSize = 10.0F;

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

[[nodiscard]] auto IsValidFont(const ui_theme::UiFontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto IsValidRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

[[nodiscard]] auto IsValidTone(EditorStatusBarTextTone tone) noexcept -> bool {
    switch (tone) {
    case EditorStatusBarTextTone::Secondary:
    case EditorStatusBarTextTone::Muted:
    case EditorStatusBarTextTone::Subdued:
    case EditorStatusBarTextTone::Standard:
    case EditorStatusBarTextTone::Strong:
        return true;
    }
    return false;
}

[[nodiscard]] auto IsValidTone(EditorStatusBarReadinessTone tone) noexcept -> bool {
    switch (tone) {
    case EditorStatusBarReadinessTone::Ready:
    case EditorStatusBarReadinessTone::Warning:
    case EditorStatusBarReadinessTone::Error:
        return true;
    }
    return false;
}

[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
}

[[nodiscard]] auto SnapTextPosition(dgui::DguiVec2 position, float framebufferScale) noexcept
    -> dgui::DguiVec2 {
    if (std::isfinite(framebufferScale) && framebufferScale > 0.0F) {
        position.x = std::round(position.x * framebufferScale) / framebufferScale;
        position.y = std::round(position.y * framebufferScale) / framebufferScale;
    }
    return position;
}

[[nodiscard]] auto TextColor(const EditorStatusBarStyle& style,
                             EditorStatusBarTextTone tone) noexcept -> dgui::DguiColor {
    switch (tone) {
    case EditorStatusBarTextTone::Secondary:
        return style.textSecondary;
    case EditorStatusBarTextTone::Muted:
        return style.textMuted;
    case EditorStatusBarTextTone::Subdued:
        return style.textSubdued;
    case EditorStatusBarTextTone::Standard:
        return style.textStandard;
    case EditorStatusBarTextTone::Strong:
        return style.textStrong;
    }
    return 0;
}

[[nodiscard]] auto ReadinessColor(const EditorStatusBarStyle& style,
                                  EditorStatusBarReadinessTone tone) noexcept -> dgui::DguiColor {
    switch (tone) {
    case EditorStatusBarReadinessTone::Ready:
        return style.success;
    case EditorStatusBarReadinessTone::Warning:
        return style.warning;
    case EditorStatusBarReadinessTone::Error:
        return style.error;
    }
    return 0;
}

[[nodiscard]] auto DrawDivider(dgui::DguiCanvas& canvas, float logicalX, const Rect& logicalRect,
                               const EditorStatusBarDesc& desc) -> Result<void> {
    return editor_widgets::DrawDuctCompactDivider(
        canvas, {.orientation = editor_widgets::DuctCompactDividerOrientation::Vertical,
                 .position = logicalX * desc.uiScale,
                 .start = (logicalRect.y + 4.0F) * desc.uiScale,
                 .end = (logicalRect.y + logicalRect.height - 4.0F) * desc.uiScale,
                 .baseColor = desc.style.chrome});
}

[[nodiscard]] auto DrawLeftSegment(dgui::DguiCanvas& canvas, float& logicalX,
                                   const EditorStatusBarSegmentModel& segment,
                                   const Rect& logicalRect, const EditorStatusBarDesc& desc)
    -> Result<void> {
    const float drawSize = kAnnotationFontSize * desc.uiScale;
    DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(desc.fonts.annotation, drawSize, segment.label));
    DUCT_TRY(canvas.AddText(
        desc.fonts.annotation, drawSize,
        SnapTextPosition(
            {.x = (logicalX + 8.0F) * desc.uiScale,
             .y = (logicalRect.y + (logicalRect.height - size.y / desc.uiScale) * 0.5F) *
                  desc.uiScale},
            canvas.FramebufferScale()),
        TextColor(desc.style, segment.tone), segment.label));
    logicalX += size.x / desc.uiScale + 16.0F;
    return DrawDivider(canvas, logicalX, logicalRect, desc);
}

} // namespace

auto ValidateEditorStatusBarModel(const EditorStatusBarModel& model) -> Result<void> {
    if (model.readinessLabel.empty() || !IsValidTone(model.readinessTone)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor Status Bar readiness state is incomplete or invalid",
                                 ErrorSubsystem::Editor);
    }

    const auto validateSegment = [](const EditorStatusBarSegmentModel& segment) -> Result<void> {
        if (segment.stableId.empty() || segment.label.empty() || !IsValidTone(segment.tone)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor Status Bar segment is incomplete or invalid",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    };
    for (const EditorStatusBarSegmentModel& segment : model.leftSegments) {
        DUCT_TRY(validateSegment(segment));
    }
    for (const EditorStatusBarSegmentModel& segment : model.rightSegments) {
        DUCT_TRY(validateSegment(segment));
    }

    const auto duplicate = [&](std::string_view stableId) {
        std::size_t count = 0;
        for (const EditorStatusBarSegmentModel& segment : model.leftSegments) {
            count += segment.stableId == stableId ? 1U : 0U;
        }
        for (const EditorStatusBarSegmentModel& segment : model.rightSegments) {
            count += segment.stableId == stableId ? 1U : 0U;
        }
        return count > 1U;
    };
    for (const EditorStatusBarSegmentModel& segment : model.leftSegments) {
        if (duplicate(segment.stableId)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor Status Bar segment IDs must be unique",
                                     ErrorSubsystem::Editor);
        }
    }
    for (const EditorStatusBarSegmentModel& segment : model.rightSegments) {
        if (duplicate(segment.stableId)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor Status Bar segment IDs must be unique",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto DrawEditorStatusBar(dgui::DguiCanvas& canvas, const EditorStatusBarDesc& desc)
    -> Result<void> {
    DUCT_TRY(ValidateEditorStatusBarModel(desc.model));
    if (!IsValidRect(desc.layout.rect) || !std::isfinite(desc.layout.topBorderY) ||
        desc.layout.topBorderY < desc.layout.rect.min.y - desc.uiScale ||
        desc.layout.topBorderY > desc.layout.rect.max.y || !std::isfinite(desc.uiScale) ||
        desc.uiScale <= 0.0F || !IsValidFont(desc.fonts.body) ||
        !IsValidFont(desc.fonts.annotation)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor Status Bar requires valid geometry, scale, and fonts",
                                 ErrorSubsystem::Editor);
    }

    DUCT_TRY(canvas.AddRectFilled(desc.layout.rect.min, desc.layout.rect.max, desc.style.chrome));
    DUCT_TRY(canvas.AddLine({.x = desc.layout.rect.min.x, .y = desc.layout.topBorderY},
                            {.x = desc.layout.rect.max.x, .y = desc.layout.topBorderY},
                            WithAlpha(desc.style.borderStrong, 105), desc.uiScale));

    const Rect logicalRect{
        .x = desc.layout.rect.min.x / desc.uiScale,
        .y = desc.layout.rect.min.y / desc.uiScale,
        .width = desc.layout.rect.Width() / desc.uiScale,
        .height = desc.layout.rect.Height() / desc.uiScale,
    };
    float leftX = logicalRect.x;
    for (const EditorStatusBarSegmentModel& segment : desc.model.leftSegments) {
        DUCT_TRY(DrawLeftSegment(canvas, leftX, segment, logicalRect, desc));
    }

    const float bodyDrawSize = kBodyFontSize * desc.uiScale;
    float rightX = logicalRect.x + logicalRect.width;
    for (std::size_t reverseIndex = desc.model.rightSegments.size(); reverseIndex > 0;
         --reverseIndex) {
        const EditorStatusBarSegmentModel& segment = desc.model.rightSegments[reverseIndex - 1U];
        DUCT_TRY_ASSIGN(auto size,
                        canvas.MeasureText(desc.fonts.body, bodyDrawSize, segment.label));
        rightX -= size.x / desc.uiScale + 16.0F;
        DUCT_TRY(DrawDivider(canvas, rightX, logicalRect, desc));
        DUCT_TRY(canvas.AddText(
            desc.fonts.body, bodyDrawSize,
            SnapTextPosition(
                {.x = (rightX + 8.0F) * desc.uiScale,
                 .y = (logicalRect.y + (logicalRect.height - size.y / desc.uiScale) * 0.5F) *
                      desc.uiScale},
                canvas.FramebufferScale()),
            TextColor(desc.style, segment.tone), segment.label));
    }

    DUCT_TRY_ASSIGN(auto readySize,
                    canvas.MeasureText(desc.fonts.body, bodyDrawSize, desc.model.readinessLabel));
    const float readyX = rightX - readySize.x / desc.uiScale - 26.0F;
    DUCT_TRY(canvas.AddCircleFilled(
        {.x = (readyX + 9.0F) * desc.uiScale,
         .y = (logicalRect.y + logicalRect.height * 0.5F) * desc.uiScale},
        3.0F * desc.uiScale, ReadinessColor(desc.style, desc.model.readinessTone)));
    return canvas.AddText(
        desc.fonts.body, bodyDrawSize,
        SnapTextPosition(
            {.x = (readyX + 17.0F) * desc.uiScale,
             .y = (logicalRect.y + (logicalRect.height - readySize.y / desc.uiScale) * 0.5F) *
                  desc.uiScale},
            canvas.FramebufferScale()),
        desc.style.textSecondary, desc.model.readinessLabel);
}

} // namespace duct::editor
