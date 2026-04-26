#pragma once

#include "vec2.h"

namespace duct {
namespace math {

struct int2 {
    int x = 0;
    int y = 0;

    constexpr int2() = default;
    constexpr int2(int xValue, int yValue) : x(xValue), y(yValue) {}
};

[[nodiscard]] constexpr int2 operator+(int2 lhs, int2 rhs) {
    return {lhs.x + rhs.x, lhs.y + rhs.y};
}

[[nodiscard]] constexpr int2 operator-(int2 lhs, int2 rhs) {
    return {lhs.x - rhs.x, lhs.y - rhs.y};
}

[[nodiscard]] constexpr int2 operator*(int2 lhs, int scalar) {
    return {lhs.x * scalar, lhs.y * scalar};
}

[[nodiscard]] constexpr int2 operator*(int scalar, int2 rhs) {
    return rhs * scalar;
}

[[nodiscard]] constexpr int2 operator/(int2 lhs, int scalar) {
    return {lhs.x / scalar, lhs.y / scalar};
}

constexpr int2& operator+=(int2& lhs, int2 rhs) {
    lhs.x += rhs.x;
    lhs.y += rhs.y;
    return lhs;
}

constexpr int2& operator-=(int2& lhs, int2 rhs) {
    lhs.x -= rhs.x;
    lhs.y -= rhs.y;
    return lhs;
}

constexpr int2& operator*=(int2& lhs, int scalar) {
    lhs.x *= scalar;
    lhs.y *= scalar;
    return lhs;
}

constexpr int2& operator/=(int2& lhs, int scalar) {
    lhs.x /= scalar;
    lhs.y /= scalar;
    return lhs;
}

[[nodiscard]] constexpr int2 operator-(int2 value) {
    return {-value.x, -value.y};
}

[[nodiscard]] constexpr bool operator==(int2 lhs, int2 rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y;
}

[[nodiscard]] constexpr bool operator!=(int2 lhs, int2 rhs) {
    return !(lhs == rhs);
}

[[nodiscard]] constexpr int Dot(int2 lhs, int2 rhs) {
    return lhs.x * rhs.x + lhs.y * rhs.y;
}

[[nodiscard]] constexpr int LengthSquared(int2 value) {
    return Dot(value, value);
}

[[nodiscard]] constexpr int2 Min(int2 a, int2 b) {
    return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y};
}

[[nodiscard]] constexpr int2 Max(int2 a, int2 b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y};
}

[[nodiscard]] constexpr int2 Clamp(int2 v, int2 minV, int2 maxV) {
    return {
        v.x < minV.x ? minV.x : (v.x > maxV.x ? maxV.x : v.x),
        v.y < minV.y ? minV.y : (v.y > maxV.y ? maxV.y : v.y),
    };
}

[[nodiscard]] constexpr int2 Abs(int2 v) {
    return {v.x < 0 ? -v.x : v.x, v.y < 0 ? -v.y : v.y};
}

[[nodiscard]] constexpr float2 ToFloat2(int2 v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y)};
}

[[nodiscard]] constexpr int2 ToInt2(float2 v) {
    return {static_cast<int>(v.x), static_cast<int>(v.y)};
}

} // namespace math
} // namespace duct
