#include "engine/ui/dgui/dgui_layout.h"

#include "engine/core/error/error_code.h"

#include <cmath>

namespace duct::dgui {

namespace {

[[nodiscard]] auto IsRectValid(DguiRect rect) noexcept -> bool {
    return rect.max.x >= rect.min.x && rect.max.y >= rect.min.y;
}

[[nodiscard]] auto AlignAxis(float origin, float outerSize, float innerSize,
                             DguiAlign align) noexcept -> float {
    switch (align) {
    case DguiAlign::Start:
        return origin;
    case DguiAlign::Center:
        return origin + (outerSize - innerSize) * 0.5F;
    case DguiAlign::End:
        return origin + (outerSize - innerSize);
    }
    return origin;
}

} // namespace

auto IsFiniteRect(DguiRect rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y);
}

auto IsFiniteNonEmptyRect(DguiRect rect) noexcept -> bool {
    return IsFiniteRect(rect) && rect.Width() > 0.0F && rect.Height() > 0.0F;
}

auto InsetRect(DguiRect rect, float left, float top, float right, float bottom) noexcept
    -> DguiRect {
    return DguiRect{
        .min = DguiVec2{.x = rect.min.x + left, .y = rect.min.y + top},
        .max = DguiVec2{.x = rect.max.x - right, .y = rect.max.y - bottom},
    };
}

auto InsetRect(DguiRect rect, float horizontal, float vertical) noexcept -> DguiRect {
    return InsetRect(rect, horizontal, vertical, horizontal, vertical);
}

auto CenterInRect(DguiRect outer, DguiVec2 size) noexcept -> DguiRect {
    return AlignInRect(outer, size, DguiAlign::Center, DguiAlign::Center);
}

auto AlignInRect(DguiRect outer, DguiVec2 size, DguiAlign horizontal, DguiAlign vertical) noexcept
    -> DguiRect {
    const float x = AlignAxis(outer.min.x, outer.Width(), size.x, horizontal);
    const float y = AlignAxis(outer.min.y, outer.Height(), size.y, vertical);
    return DguiRect{
        .min = DguiVec2{.x = x, .y = y},
        .max = DguiVec2{.x = x + size.x, .y = y + size.y},
    };
}

auto Column(DguiRect rect) -> Result<DguiColumn> {
    if (!IsFiniteRect(rect) || rect.max.x < rect.min.x || rect.max.y < rect.min.y) {
        return Result<DguiColumn>::Err(ErrorCode::InvalidData,
                                       "Column: rect must be finite and non-inverted",
                                       duct::ErrorSubsystem::Editor);
    }
    return Result<DguiColumn>::Ok(DguiColumn(rect));
}

auto DguiColumn::Take(float height) -> Result<DguiRect> {
    if (!std::isfinite(height) || height < 0.0F || height > remaining_.Height()) {
        return Result<DguiRect>::Err(
            ErrorCode::InvalidData,
            "Column: height must be finite, non-negative, and within the remaining rect",
            duct::ErrorSubsystem::Editor);
    }

    const float maxY = height == 0.0F ? remaining_.min.y : remaining_.min.y + height;
    if (!std::isfinite(maxY) || maxY > remaining_.max.y) {
        return Result<DguiRect>::Err(ErrorCode::InvalidData,
                                     "Column: height produces an invalid remaining rect",
                                     duct::ErrorSubsystem::Editor);
    }

    const DguiRect taken{
        .min = remaining_.min,
        .max = DguiVec2{.x = remaining_.max.x, .y = maxY},
    };
    remaining_.min.y = maxY;
    return Result<DguiRect>::Ok(taken);
}

auto SnapToPixel(float value) noexcept -> float {
    return std::round(value);
}

auto SnapRectToPixelGrid(DguiRect rect) noexcept -> DguiRect {
    return DguiRect{
        .min = DguiVec2{.x = SnapToPixel(rect.min.x), .y = SnapToPixel(rect.min.y)},
        .max = DguiVec2{.x = SnapToPixel(rect.max.x), .y = SnapToPixel(rect.max.y)},
    };
}

auto SnapToFramebufferPixel(float value, float framebufferScale) noexcept -> float {
    if (!std::isfinite(value) || !std::isfinite(framebufferScale) || framebufferScale <= 0.0F) {
        return value;
    }
    return std::round(value * framebufferScale) / framebufferScale;
}

auto SnapToFramebufferPixelGrid(DguiVec2 value, float framebufferScale) noexcept -> DguiVec2 {
    return {
        .x = SnapToFramebufferPixel(value.x, framebufferScale),
        .y = SnapToFramebufferPixel(value.y, framebufferScale),
    };
}

auto SnapRectToFramebufferPixelGrid(DguiRect rect, float framebufferScale) noexcept -> DguiRect {
    return {
        .min = SnapToFramebufferPixelGrid(rect.min, framebufferScale),
        .max = SnapToFramebufferPixelGrid(rect.max, framebufferScale),
    };
}

auto Split3(const DguiSplit3Desc& desc) -> Result<DguiSplit3> {
    if (!IsRectValid(desc.rect)) {
        return Result<DguiSplit3>::Err(ErrorCode::InvalidData, "Split3: rect max is below min",
                                       duct::ErrorSubsystem::Editor);
    }
    if (desc.leftWidth < 0.0F || desc.rightWidth < 0.0F || desc.gap < 0.0F) {
        return Result<DguiSplit3>::Err(ErrorCode::InvalidData,
                                       "Split3: widths and gap must be non-negative",
                                       duct::ErrorSubsystem::Editor);
    }
    const float required = desc.leftWidth + desc.rightWidth + desc.gap * 2.0F;
    if (required > desc.rect.Width()) {
        return Result<DguiSplit3>::Err(ErrorCode::InvalidData,
                                       "Split3: columns exceed available width",
                                       duct::ErrorSubsystem::Editor);
    }

    const float leftMaxX = desc.rect.min.x + desc.leftWidth;
    const float centerMinX = leftMaxX + desc.gap;
    const float rightMinX = desc.rect.max.x - desc.rightWidth;
    const float centerMaxX = rightMinX - desc.gap;
    return Result<DguiSplit3>::Ok(DguiSplit3{
        .left = SnapRectToPixelGrid(
            DguiRect{.min = desc.rect.min, .max = DguiVec2{.x = leftMaxX, .y = desc.rect.max.y}}),
        .center =
            SnapRectToPixelGrid(DguiRect{.min = DguiVec2{.x = centerMinX, .y = desc.rect.min.y},
                                         .max = DguiVec2{.x = centerMaxX, .y = desc.rect.max.y}}),
        .right = SnapRectToPixelGrid(
            DguiRect{.min = DguiVec2{.x = rightMinX, .y = desc.rect.min.y}, .max = desc.rect.max}),
    });
}

auto RowColumns(const DguiRowColumnsDesc& desc) -> Result<DguiRowColumns> {
    if (!IsRectValid(desc.rect)) {
        return Result<DguiRowColumns>::Err(ErrorCode::InvalidData,
                                           "RowColumns: rect max is below min",
                                           duct::ErrorSubsystem::Editor);
    }
    if (desc.iconWidth < 0.0F || desc.versionWidth < 0.0F || desc.statusWidth < 0.0F ||
        desc.chevronWidth < 0.0F || desc.gap < 0.0F) {
        return Result<DguiRowColumns>::Err(ErrorCode::InvalidData,
                                           "RowColumns: widths and gap must be non-negative",
                                           duct::ErrorSubsystem::Editor);
    }
    const float required =
        desc.iconWidth + desc.versionWidth + desc.statusWidth + desc.chevronWidth + desc.gap * 4.0F;
    if (required > desc.rect.Width()) {
        return Result<DguiRowColumns>::Err(ErrorCode::InvalidData,
                                           "RowColumns: columns exceed available width",
                                           duct::ErrorSubsystem::Editor);
    }

    const float iconMaxX = desc.rect.min.x + desc.iconWidth;
    const float mainMinX = iconMaxX + desc.gap;

    const float chevronMinX = desc.rect.max.x - desc.chevronWidth;
    const float statusMaxX = chevronMinX - desc.gap;
    const float statusMinX = statusMaxX - desc.statusWidth;
    const float versionMaxX = statusMinX - desc.gap;
    const float versionMinX = versionMaxX - desc.versionWidth;
    const float mainMaxX = versionMinX - desc.gap;

    return Result<DguiRowColumns>::Ok(DguiRowColumns{
        .icon = SnapRectToPixelGrid(
            DguiRect{.min = desc.rect.min, .max = DguiVec2{.x = iconMaxX, .y = desc.rect.max.y}}),
        .main = SnapRectToPixelGrid(DguiRect{.min = DguiVec2{.x = mainMinX, .y = desc.rect.min.y},
                                             .max = DguiVec2{.x = mainMaxX, .y = desc.rect.max.y}}),
        .version =
            SnapRectToPixelGrid(DguiRect{.min = DguiVec2{.x = versionMinX, .y = desc.rect.min.y},
                                         .max = DguiVec2{.x = versionMaxX, .y = desc.rect.max.y}}),
        .status =
            SnapRectToPixelGrid(DguiRect{.min = DguiVec2{.x = statusMinX, .y = desc.rect.min.y},
                                         .max = DguiVec2{.x = statusMaxX, .y = desc.rect.max.y}}),
        .chevron = SnapRectToPixelGrid(DguiRect{
            .min = DguiVec2{.x = chevronMinX, .y = desc.rect.min.y}, .max = desc.rect.max}),
    });
}

} // namespace duct::dgui
