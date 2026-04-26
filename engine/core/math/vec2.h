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

} // namespace math
} // namespace duct
