#pragma once

#include "constants.h"

#include <cmath>

namespace duct {
namespace math {

struct alignas(16) float4 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    float w = 0.0F;

    constexpr float4() = default;
    constexpr float4(float xValue, float yValue, float zValue, float wValue)
        : x(xValue), y(yValue), z(zValue), w(wValue) {}
};

static_assert(alignof(float4) == 16);
static_assert(sizeof(float4) == 16);

[[nodiscard]] constexpr float4 operator+(float4 lhs, float4 rhs) {
    return {lhs.x + rhs.x, lhs.y + rhs.y, lhs.z + rhs.z, lhs.w + rhs.w};
}

[[nodiscard]] constexpr float4 operator-(float4 lhs, float4 rhs) {
    return {lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z, lhs.w - rhs.w};
}

[[nodiscard]] constexpr float4 operator*(float4 lhs, float scalar) {
    return {lhs.x * scalar, lhs.y * scalar, lhs.z * scalar, lhs.w * scalar};
}

[[nodiscard]] constexpr float4 operator*(float scalar, float4 rhs) {
    return rhs * scalar;
}

[[nodiscard]] constexpr float4 operator/(float4 lhs, float scalar) {
    return {lhs.x / scalar, lhs.y / scalar, lhs.z / scalar, lhs.w / scalar};
}

constexpr float4& operator+=(float4& lhs, float4 rhs) {
    lhs.x += rhs.x;
    lhs.y += rhs.y;
    lhs.z += rhs.z;
    lhs.w += rhs.w;
    return lhs;
}

constexpr float4& operator-=(float4& lhs, float4 rhs) {
    lhs.x -= rhs.x;
    lhs.y -= rhs.y;
    lhs.z -= rhs.z;
    lhs.w -= rhs.w;
    return lhs;
}

constexpr float4& operator*=(float4& lhs, float scalar) {
    lhs.x *= scalar;
    lhs.y *= scalar;
    lhs.z *= scalar;
    lhs.w *= scalar;
    return lhs;
}

constexpr float4& operator/=(float4& lhs, float scalar) {
    lhs.x /= scalar;
    lhs.y /= scalar;
    lhs.z /= scalar;
    lhs.w /= scalar;
    return lhs;
}

[[nodiscard]] constexpr float4 operator-(float4 value) {
    return {-value.x, -value.y, -value.z, -value.w};
}

[[nodiscard]] constexpr bool operator==(float4 lhs, float4 rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z && lhs.w == rhs.w;
}

[[nodiscard]] constexpr bool operator!=(float4 lhs, float4 rhs) {
    return !(lhs == rhs);
}

[[nodiscard]] constexpr float Dot(float4 lhs, float4 rhs) {
    return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z + lhs.w * rhs.w;
}

[[nodiscard]] inline float Length(float4 value) {
    return std::sqrt(Dot(value, value));
}

[[nodiscard]] inline float4 Normalize(float4 value) {
    const float length = Length(value);
    if (length <= kEpsilon) {
        return {0.0F, 0.0F, 0.0F, 0.0F};
    }
    return value / length;
}

[[nodiscard]] constexpr float4 Lerp(float4 a, float4 b, float t) {
    return a + (b - a) * t;
}

} // namespace math
} // namespace duct
