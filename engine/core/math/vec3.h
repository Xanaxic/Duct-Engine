#pragma once

#include "constants.h"

#include <cmath>

namespace duct {
namespace math {

struct float3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;

    constexpr float3() = default;
    constexpr float3(float xValue, float yValue, float zValue)
        : x(xValue), y(yValue), z(zValue) {}
};

[[nodiscard]] constexpr float3 operator+(float3 lhs, float3 rhs) {
    return {lhs.x + rhs.x, lhs.y + rhs.y, lhs.z + rhs.z};
}

[[nodiscard]] constexpr float3 operator-(float3 lhs, float3 rhs) {
    return {lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z};
}

[[nodiscard]] constexpr float3 operator*(float3 lhs, float scalar) {
    return {lhs.x * scalar, lhs.y * scalar, lhs.z * scalar};
}

[[nodiscard]] constexpr float3 operator*(float scalar, float3 rhs) {
    return rhs * scalar;
}

[[nodiscard]] constexpr float3 operator/(float3 lhs, float scalar) {
    return {lhs.x / scalar, lhs.y / scalar, lhs.z / scalar};
}

constexpr float3& operator+=(float3& lhs, float3 rhs) {
    lhs.x += rhs.x;
    lhs.y += rhs.y;
    lhs.z += rhs.z;
    return lhs;
}

constexpr float3& operator-=(float3& lhs, float3 rhs) {
    lhs.x -= rhs.x;
    lhs.y -= rhs.y;
    lhs.z -= rhs.z;
    return lhs;
}

constexpr float3& operator*=(float3& lhs, float scalar) {
    lhs.x *= scalar;
    lhs.y *= scalar;
    lhs.z *= scalar;
    return lhs;
}

constexpr float3& operator/=(float3& lhs, float scalar) {
    lhs.x /= scalar;
    lhs.y /= scalar;
    lhs.z /= scalar;
    return lhs;
}

[[nodiscard]] constexpr float3 operator-(float3 value) {
    return {-value.x, -value.y, -value.z};
}

[[nodiscard]] constexpr bool operator==(float3 lhs, float3 rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z;
}

[[nodiscard]] constexpr bool operator!=(float3 lhs, float3 rhs) {
    return !(lhs == rhs);
}

[[nodiscard]] constexpr float Dot(float3 lhs, float3 rhs) {
    return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z;
}

[[nodiscard]] constexpr float3 Cross(float3 lhs, float3 rhs) {
    return {lhs.y * rhs.z - lhs.z * rhs.y, lhs.z * rhs.x - lhs.x * rhs.z,
        lhs.x * rhs.y - lhs.y * rhs.x};
}

[[nodiscard]] inline float Length(float3 value) {
    return std::sqrt(Dot(value, value));
}

[[nodiscard]] inline float3 Normalize(float3 value) {
    const float length = Length(value);
    if (length <= kEpsilon) {
        return {0.0F, 0.0F, 0.0F};
    }
    return value / length;
}

[[nodiscard]] constexpr float3 Lerp(float3 a, float3 b, float t) {
    return a + (b - a) * t;
}

[[nodiscard]] constexpr float3 Reflect(float3 incident, float3 normal) {
    return incident - 2.0F * Dot(incident, normal) * normal;
}

} // namespace math
} // namespace duct
