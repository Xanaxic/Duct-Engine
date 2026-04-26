#pragma once

#include "int2.h"
#include "vec2.h"

#include <algorithm>

namespace duct {
namespace math {

// Floating-point rectangle (e.g., UV region, normalized coords).
// Coordinates are half-open [min, max).
struct Rect {
    float2 min{};
    float2 max{};

    [[nodiscard]] static constexpr Rect Empty() { return {}; }

    [[nodiscard]] float2 Size() const { return max - min; }
    [[nodiscard]] float Width() const { return max.x - min.x; }
    [[nodiscard]] float Height() const { return max.y - min.y; }
    [[nodiscard]] float Area() const { return Width() * Height(); }
    [[nodiscard]] constexpr bool IsEmpty() const { return max.x <= min.x || max.y <= min.y; }

    [[nodiscard]] bool Contains(float2 point) const {
        return point.x >= min.x && point.x < max.x &&
               point.y >= min.y && point.y < max.y;
    }
};

// Integer pixel rectangle. Coordinates are half-open [min, max).
struct IntRect {
    int2 min{};
    int2 max{};

    [[nodiscard]] static constexpr IntRect Empty() { return {}; }

    [[nodiscard]] int2 Size() const { return max - min; }
    [[nodiscard]] int Width() const { return max.x - min.x; }
    [[nodiscard]] int Height() const { return max.y - min.y; }
    [[nodiscard]] constexpr bool IsEmpty() const { return max.x <= min.x || max.y <= min.y; }

    [[nodiscard]] bool Contains(int2 point) const {
        return point.x >= min.x && point.x < max.x &&
               point.y >= min.y && point.y < max.y;
    }
};

// 2D dimensions (width, height).
struct Extent2D {
    float width = 0.0F;
    float height = 0.0F;
};

// Viewport definition (pixel coordinates, half-open).
struct Viewport {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
    float minDepth = 0.0F;
    float maxDepth = 1.0F;

    [[nodiscard]] float AspectRatio() const {
        return height > 0.0F ? width / height : 1.0F;
    }
};

// --- Operations ---

[[nodiscard]] constexpr bool Overlap(const Rect& a, const Rect& b) {
    return a.min.x < b.max.x && b.min.x < a.max.x &&
           a.min.y < b.max.y && b.min.y < a.max.y;
}

[[nodiscard]] constexpr Rect Intersection(const Rect& a, const Rect& b) {
    if (!Overlap(a, b)) return Rect::Empty();
    return Rect{
        float2{std::max(a.min.x, b.min.x), std::max(a.min.y, b.min.y)},
        float2{std::min(a.max.x, b.max.x), std::min(a.max.y, b.max.y)},
    };
}

[[nodiscard]] constexpr Rect Union(const Rect& a, const Rect& b) {
    if (a.IsEmpty()) return b;
    if (b.IsEmpty()) return a;
    return Rect{
        float2{std::min(a.min.x, b.min.x), std::min(a.min.y, b.min.y)},
        float2{std::max(a.max.x, b.max.x), std::max(a.max.y, b.max.y)},
    };
}

[[nodiscard]] constexpr Rect Expand(const Rect& r, float amount) {
    return Rect{
        float2{r.min.x - amount, r.min.y - amount},
        float2{r.max.x + amount, r.max.y + amount},
    };
}

} // namespace math
} // namespace duct
