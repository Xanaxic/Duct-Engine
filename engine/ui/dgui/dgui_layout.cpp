#include "engine/ui/dgui/dgui_layout.h"

#include "engine/core/error/error_code.h"

#include <cmath>

namespace duct::dgui {

namespace {

[[nodiscard]] auto IsRectValid(Rect rect) noexcept -> bool {
    return rect.max.x >= rect.min.x && rect.max.y >= rect.min.y;
}

[[nodiscard]] auto AlignAxis(float origin, float outerSize, float innerSize, Align align) noexcept
    -> float {
    switch (align) {
    case Align::Start:
        return origin;
    case Align::Center:
        return origin + (outerSize - innerSize) * 0.5F;
    case Align::End:
        return origin + (outerSize - innerSize);
    }
    return origin;
}

} // namespace

auto IsFiniteRect(Rect rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y);
}

auto IsFiniteNonEmptyRect(Rect rect) noexcept -> bool {
    return IsFiniteRect(rect) && rect.Width() > 0.0F && rect.Height() > 0.0F;
}

auto ContainsPoint(Rect rect, Vec2 point) noexcept -> bool {
    return IsFiniteRect(rect) && std::isfinite(point.x) && std::isfinite(point.y) &&
           point.x >= rect.min.x && point.x < rect.max.x && point.y >= rect.min.y &&
           point.y < rect.max.y;
}

auto InsetRect(Rect rect, float left, float top, float right, float bottom) noexcept -> Rect {
    return Rect{
        .min = Vec2{.x = rect.min.x + left, .y = rect.min.y + top},
        .max = Vec2{.x = rect.max.x - right, .y = rect.max.y - bottom},
    };
}

auto InsetRect(Rect rect, float horizontal, float vertical) noexcept -> Rect {
    return InsetRect(rect, horizontal, vertical, horizontal, vertical);
}

auto CenterInRect(Rect outer, Vec2 size) noexcept -> Rect {
    return AlignInRect(outer, size, Align::Center, Align::Center);
}

auto AlignInRect(Rect outer, Vec2 size, Align horizontal, Align vertical) noexcept -> Rect {
    const float x = AlignAxis(outer.min.x, outer.Width(), size.x, horizontal);
    const float y = AlignAxis(outer.min.y, outer.Height(), size.y, vertical);
    return Rect{
        .min = Vec2{.x = x, .y = y},
        .max = Vec2{.x = x + size.x, .y = y + size.y},
    };
}

auto Column(Rect rect) -> Result<ColumnLayout> {
    if (!IsFiniteRect(rect) || rect.max.x < rect.min.x || rect.max.y < rect.min.y) {
        return Result<ColumnLayout>::Err(ErrorCode::InvalidData,
                                         "Column: rect must be finite and non-inverted",
                                         duct::ErrorSubsystem::Editor);
    }
    return Result<ColumnLayout>::Ok(ColumnLayout(rect));
}

auto ColumnLayout::Take(float height) -> Result<Rect> {
    if (!std::isfinite(height) || height < 0.0F || height > remaining_.Height()) {
        return Result<Rect>::Err(
            ErrorCode::InvalidData,
            "Column: height must be finite, non-negative, and within the remaining rect",
            duct::ErrorSubsystem::Editor);
    }

    const float maxY = height == 0.0F ? remaining_.min.y : remaining_.min.y + height;
    if (!std::isfinite(maxY) || maxY > remaining_.max.y) {
        return Result<Rect>::Err(ErrorCode::InvalidData,
                                 "Column: height produces an invalid remaining rect",
                                 duct::ErrorSubsystem::Editor);
    }

    const Rect taken{
        .min = remaining_.min,
        .max = Vec2{.x = remaining_.max.x, .y = maxY},
    };
    remaining_.min.y = maxY;
    return Result<Rect>::Ok(taken);
}

auto SnapToPixel(float value) noexcept -> float {
    return std::round(value);
}

auto SnapRectToPixelGrid(Rect rect) noexcept -> Rect {
    return Rect{
        .min = Vec2{.x = SnapToPixel(rect.min.x), .y = SnapToPixel(rect.min.y)},
        .max = Vec2{.x = SnapToPixel(rect.max.x), .y = SnapToPixel(rect.max.y)},
    };
}

auto SnapToFramebufferPixel(float value, float framebufferScale) noexcept -> float {
    if (!std::isfinite(value) || !std::isfinite(framebufferScale) || framebufferScale <= 0.0F) {
        return value;
    }
    return std::round(value * framebufferScale) / framebufferScale;
}

auto SnapToFramebufferPixelGrid(Vec2 value, float framebufferScale) noexcept -> Vec2 {
    return {
        .x = SnapToFramebufferPixel(value.x, framebufferScale),
        .y = SnapToFramebufferPixel(value.y, framebufferScale),
    };
}

auto SnapRectToFramebufferPixelGrid(Rect rect, float framebufferScale) noexcept -> Rect {
    return {
        .min = SnapToFramebufferPixelGrid(rect.min, framebufferScale),
        .max = SnapToFramebufferPixelGrid(rect.max, framebufferScale),
    };
}

auto Split3(const Split3Desc& desc) -> Result<Split3Layout> {
    if (!IsRectValid(desc.rect)) {
        return Result<Split3Layout>::Err(ErrorCode::InvalidData, "Split3: rect max is below min",
                                         duct::ErrorSubsystem::Editor);
    }
    if (desc.leftWidth < 0.0F || desc.rightWidth < 0.0F || desc.gap < 0.0F) {
        return Result<Split3Layout>::Err(ErrorCode::InvalidData,
                                         "Split3: widths and gap must be non-negative",
                                         duct::ErrorSubsystem::Editor);
    }
    const float required = desc.leftWidth + desc.rightWidth + desc.gap * 2.0F;
    if (required > desc.rect.Width()) {
        return Result<Split3Layout>::Err(ErrorCode::InvalidData,
                                         "Split3: columns exceed available width",
                                         duct::ErrorSubsystem::Editor);
    }

    const float leftMaxX = desc.rect.min.x + desc.leftWidth;
    const float centerMinX = leftMaxX + desc.gap;
    const float rightMinX = desc.rect.max.x - desc.rightWidth;
    const float centerMaxX = rightMinX - desc.gap;
    return Result<Split3Layout>::Ok(Split3Layout{
        .left = SnapRectToPixelGrid(
            Rect{.min = desc.rect.min, .max = Vec2{.x = leftMaxX, .y = desc.rect.max.y}}),
        .center = SnapRectToPixelGrid(Rect{.min = Vec2{.x = centerMinX, .y = desc.rect.min.y},
                                           .max = Vec2{.x = centerMaxX, .y = desc.rect.max.y}}),
        .right = SnapRectToPixelGrid(
            Rect{.min = Vec2{.x = rightMinX, .y = desc.rect.min.y}, .max = desc.rect.max}),
    });
}

auto RowColumns(const RowColumnsDesc& desc) -> Result<RowColumnsLayout> {
    if (!IsRectValid(desc.rect)) {
        return Result<RowColumnsLayout>::Err(ErrorCode::InvalidData,
                                             "RowColumns: rect max is below min",
                                             duct::ErrorSubsystem::Editor);
    }
    if (desc.iconWidth < 0.0F || desc.versionWidth < 0.0F || desc.statusWidth < 0.0F ||
        desc.chevronWidth < 0.0F || desc.gap < 0.0F) {
        return Result<RowColumnsLayout>::Err(ErrorCode::InvalidData,
                                             "RowColumns: widths and gap must be non-negative",
                                             duct::ErrorSubsystem::Editor);
    }
    const float required =
        desc.iconWidth + desc.versionWidth + desc.statusWidth + desc.chevronWidth + desc.gap * 4.0F;
    if (required > desc.rect.Width()) {
        return Result<RowColumnsLayout>::Err(ErrorCode::InvalidData,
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

    return Result<RowColumnsLayout>::Ok(RowColumnsLayout{
        .icon = SnapRectToPixelGrid(
            Rect{.min = desc.rect.min, .max = Vec2{.x = iconMaxX, .y = desc.rect.max.y}}),
        .main = SnapRectToPixelGrid(Rect{.min = Vec2{.x = mainMinX, .y = desc.rect.min.y},
                                         .max = Vec2{.x = mainMaxX, .y = desc.rect.max.y}}),
        .version = SnapRectToPixelGrid(Rect{.min = Vec2{.x = versionMinX, .y = desc.rect.min.y},
                                            .max = Vec2{.x = versionMaxX, .y = desc.rect.max.y}}),
        .status = SnapRectToPixelGrid(Rect{.min = Vec2{.x = statusMinX, .y = desc.rect.min.y},
                                           .max = Vec2{.x = statusMaxX, .y = desc.rect.max.y}}),
        .chevron = SnapRectToPixelGrid(
            Rect{.min = Vec2{.x = chevronMinX, .y = desc.rect.min.y}, .max = desc.rect.max}),
    });
}

} // namespace duct::dgui
