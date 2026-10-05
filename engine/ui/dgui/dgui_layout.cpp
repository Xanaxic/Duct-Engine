#include "engine/ui/dgui/dgui_layout.h"

#include "engine/core/error/assert.h"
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

auto Row(Rect rect) noexcept -> RowLayout {
    DUCT_ASSERT(IsFiniteRect(rect) && IsRectValid(rect),
                "Row: rect must be finite and non-inverted");
    return RowLayout(rect);
}

auto RowLayout::Take(float width) noexcept -> Rect {
    DUCT_ASSERT(std::isfinite(width) && width >= 0.0F, "Row: width must be finite, non-negative");
    const Rect taken{
        .min = remaining_.min,
        .max = Vec2{.x = remaining_.min.x + width, .y = remaining_.max.y},
    };
    remaining_.min.x = taken.max.x;
    return taken;
}

void RowLayout::Skip(float width) noexcept {
    DUCT_ASSERT(std::isfinite(width) && width >= 0.0F, "Row: gap must be finite, non-negative");
    remaining_.min.x += width;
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

} // namespace duct::dgui
