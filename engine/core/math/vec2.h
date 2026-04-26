#pragma once

#include "constants.h"

#include <cmath>

namespace duct {
namespace math {

struct float2 {
    float x = 0.0F;
    float y = 0.0F;

    constexpr float2() = default;
    constexpr float2(float xValue, float yValue) : x(xValue), y(yValue) {}
};

[[nodiscard]] constexpr float2 operator+(float2 lhs, float2 rhs) {
    return {lhs.x + rhs.x, lhs.y + rhs.y};
}

[[nodiscard]] constexpr float2 operator-(float2 lhs, float2 rhs) {
    return {lhs.x - rhs.x, lhs.y - rhs.y};
}

[[nodiscard]] constexpr float2 operator*(float2 lhs, float scalar) {
    return {lhs.x * scalar, lhs.y * scalar};
}

[[nodiscard]] constexpr float2 operator*(float scalar, float2 rhs) {
    return rhs * scalar;
}

[[nodiscard]] constexpr float2 operator/(float2 lhs, float scalar) {
    return {lhs.x / scalar, lhs.y / scalar};
}

constexpr float2& operator+=(float2& lhs, float2 rhs) {
    lhs.x += rhs.x;
    lhs.y += rhs.y;
    return lhs;
}

constexpr float2& operator-=(float2& lhs, float2 rhs) {
    lhs.x -= rhs.x;
    lhs.y -= rhs.y;
    return lhs;
}

constexpr float2& operator*=(float2& lhs, float scalar) {
    lhs.x *= scalar;
    lhs.y *= scalar;
    return lhs;
}

constexpr float2& operator/=(float2& lhs, float scalar) {
    lhs.x /= scalar;
    lhs.y /= scalar;
    return lhs;
}

[[nodiscard]] constexpr float2 operator-(float2 value) {
    return {-value.x, -value.y};
}

[[nodiscard]] constexpr bool operator==(float2 lhs, float2 rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y;
}

[[nodiscard]] constexpr bool operator!=(float2 lhs, float2 rhs) {
    return !(lhs == rhs);
}

[[nodiscard]] constexpr float Dot(float2 lhs, float2 rhs) {
    return lhs.x * rhs.x + lhs.y * rhs.y;
}

[[nodiscard]] inline float Length(float2 value) {
    return std::sqrt(Dot(value, value));
}

[[nodiscard]] inline float2 Normalize(float2 value) {
    const float length = Length(value);
    if (length <= kEpsilon) {
        return {0.0F, 0.0F};
    }
    return value / length;
}

[[nodiscard]] constexpr float2 Lerp(float2 a, float2 b, float t) {
    return a + (b - a) * t;
}

[[nodiscard]] constexpr float LengthSquared(float2 value) {
    return Dot(value, value);
}

[[nodiscard]] inline float Distance(float2 a, float2 b) {
    return Length(b - a);
}

[[nodiscard]] constexpr float DistanceSquared(float2 a, float2 b) {
    return LengthSquared(b - a);
}

[[nodiscard]] constexpr float2 Min(float2 a, float2 b) {
    return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y};
}

[[nodiscard]] constexpr float2 Max(float2 a, float2 b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y};
}

[[nodiscard]] constexpr float2 Clamp(float2 v, float2 minV, float2 maxV) {
    return {
        v.x < minV.x ? minV.x : (v.x > maxV.x ? maxV.x : v.x),
        v.y < minV.y ? minV.y : (v.y > maxV.y ? maxV.y : v.y),
    };
}

[[nodiscard]] constexpr float2 Abs(float2 v) {
    return {v.x < 0 ? -v.x : v.x, v.y < 0 ? -v.y : v.y};
}

[[nodiscard]] inline float2 Floor(float2 v) {
    return {std::floor(v.x), std::floor(v.y)};
}

[[nodiscard]] inline float2 Ceil(float2 v) {
    return {std::ceil(v.x), std::ceil(v.y)};
}

[[nodiscard]] inline float2 Round(float2 v) {
    return {std::round(v.x), std::round(v.y)};
}

} // namespace math
} // namespace duct
