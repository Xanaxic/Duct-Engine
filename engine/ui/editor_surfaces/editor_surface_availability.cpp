#include "editor_surface_availability.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsFiniteRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

[[nodiscard]] auto IsValidFont(const ui_theme::UiFontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto WrapText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                            std::string_view text, float maximumWidth)
    -> Result<std::vector<std::string>> {
    std::vector<std::string> lines;
    std::string line;
    std::size_t begin = 0;
    while (begin < text.size()) {
        const std::size_t end = text.find(' ', begin);
        const std::string_view word =
            text.substr(begin, end == std::string_view::npos ? text.size() - begin : end - begin);
        std::string candidate = line;
        if (!candidate.empty()) {
            candidate.push_back(' ');
        }
        candidate.append(word);
        DUCT_TRY_ASSIGN(const auto measured, canvas.MeasureText(font, candidate));
        if (!line.empty() && measured.x > maximumWidth) {
            lines.push_back(std::move(line));
            line.assign(word);
        } else {
            line = std::move(candidate);
        }
        begin = end == std::string_view::npos ? text.size() : end + 1;
    }
    if (!line.empty()) {
        lines.push_back(std::move(line));
    }
    return Result<std::vector<std::string>>::Ok(std::move(lines));
}

} // namespace

auto ValidateEditorSurfaceAvailability(EditorSurfaceAvailability availability) -> Result<void> {
    switch (availability.state) {
    case EditorSurfaceAvailabilityState::Ready:
        if (!availability.reason.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Ready Editor surface cannot carry an unavailable reason",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    case EditorSurfaceAvailabilityState::Unavailable:
        if (availability.reason.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Unavailable Editor surface requires a reason",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Editor surface availability is invalid",
                             ErrorSubsystem::Editor);
}

auto DrawEditorUnavailableSurface(dgui::DguiCanvas& canvas,
                                  const EditorUnavailableSurfaceDesc& desc) -> Result<void> {
    DUCT_TRY(ValidateEditorSurfaceAvailability(desc.availability));
    if (desc.availability.state != EditorSurfaceAvailabilityState::Unavailable ||
        !IsFiniteRect(desc.rect) || !IsValidFont(desc.titleFont) || !IsValidFont(desc.bodyFont) ||
        !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Unavailable Editor surface description is invalid",
                                 ErrorSubsystem::Editor);
    }

    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, desc.background));
    constexpr std::string_view kTitle = "Unavailable";
    DUCT_TRY_ASSIGN(const auto titleSize, canvas.MeasureText(desc.titleFont, kTitle));
    const float horizontalInset = 12.0F * desc.uiScale;
    DUCT_TRY_ASSIGN(auto reasonLines,
                    WrapText(canvas, desc.bodyFont, desc.availability.reason,
                             std::max(1.0F, desc.rect.Width() - horizontalInset * 2.0F)));
    DUCT_TRY_ASSIGN(const auto bodyLineSize, canvas.MeasureText(desc.bodyFont, "Ag"));
    const float gap = 8.0F * desc.uiScale;
    const float reasonHeight = bodyLineSize.y * static_cast<float>(reasonLines.size());
    const float totalHeight = titleSize.y + gap + reasonHeight;
    const float centerX = (desc.rect.min.x + desc.rect.max.x) * 0.5F;
    if (desc.rect.Height() < totalHeight + 24.0F * desc.uiScale) {
        return canvas.AddText(desc.titleFont,
                              {.x = centerX - titleSize.x * 0.5F,
                               .y = (desc.rect.min.y + desc.rect.max.y - titleSize.y) * 0.5F},
                              desc.titleColor, kTitle);
    }
    const float top = std::max(desc.rect.min.y + 12.0F * desc.uiScale,
                               (desc.rect.min.y + desc.rect.max.y - totalHeight) * 0.5F);
    DUCT_TRY(canvas.AddText(desc.titleFont, {.x = centerX - titleSize.x * 0.5F, .y = top},
                            desc.titleColor, kTitle));
    float lineY = top + titleSize.y + gap;
    for (const auto& line : reasonLines) {
        DUCT_TRY_ASSIGN(const auto lineSize, canvas.MeasureText(desc.bodyFont, line));
        DUCT_TRY(canvas.AddText(desc.bodyFont, {.x = centerX - lineSize.x * 0.5F, .y = lineY},
                                desc.reasonColor, line));
        lineY += bodyLineSize.y;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
