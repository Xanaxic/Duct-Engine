#pragma once

#include "vec3.h"

namespace duct {
namespace math {

struct int3 {
    int x = 0;
    int y = 0;
    int z = 0;

    constexpr int3() = default;
    constexpr int3(int xValue, int yValue, int zValue)
        : x(xValue), y(yValue), z(zValue) {}
};

[[nodiscard]] constexpr int3 operator+(int3 lhs, int3 rhs) {
    return {lhs.x + rhs.x, lhs.y + rhs.y, lhs.z + rhs.z};
}

[[nodiscard]] constexpr int3 operator-(int3 lhs, int3 rhs) {
    return {lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z};
}

[[nodiscard]] constexpr int3 operator*(int3 lhs, int scalar) {
    return {lhs.x * scalar, lhs.y * scalar, lhs.z * scalar};
}

[[nodiscard]] constexpr int3 operator*(int scalar, int3 rhs) {
    return rhs * scalar;
}

[[nodiscard]] constexpr int3 operator/(int3 lhs, int scalar) {
    return {lhs.x / scalar, lhs.y / scalar, lhs.z / scalar};
}

constexpr int3& operator+=(int3& lhs, int3 rhs) {
    lhs.x += rhs.x;
    lhs.y += rhs.y;
    lhs.z += rhs.z;
    return lhs;
}

constexpr int3& operator-=(int3& lhs, int3 rhs) {
    lhs.x -= rhs.x;
    lhs.y -= rhs.y;
    lhs.z -= rhs.z;
    return lhs;
}

constexpr int3& operator*=(int3& lhs, int scalar) {
    lhs.x *= scalar;
    lhs.y *= scalar;
    lhs.z *= scalar;
    return lhs;
}

constexpr int3& operator/=(int3& lhs, int scalar) {
    lhs.x /= scalar;
    lhs.y /= scalar;
    lhs.z /= scalar;
    return lhs;
}

[[nodiscard]] constexpr int3 operator-(int3 value) {
    return {-value.x, -value.y, -value.z};
}

[[nodiscard]] constexpr bool operator==(int3 lhs, int3 rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z;
}

[[nodiscard]] constexpr bool operator!=(int3 lhs, int3 rhs) {
    return !(lhs == rhs);
}

[[nodiscard]] constexpr int Dot(int3 lhs, int3 rhs) {
    return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z;
}

[[nodiscard]] constexpr int LengthSquared(int3 value) {
    return Dot(value, value);
}

[[nodiscard]] constexpr int3 Min(int3 a, int3 b) {
    return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z};
}

[[nodiscard]] constexpr int3 Max(int3 a, int3 b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z};
}

[[nodiscard]] constexpr int3 Clamp(int3 v, int3 minV, int3 maxV) {
    return {
        v.x < minV.x ? minV.x : (v.x > maxV.x ? maxV.x : v.x),
        v.y < minV.y ? minV.y : (v.y > maxV.y ? maxV.y : v.y),
        v.z < minV.z ? minV.z : (v.z > maxV.z ? maxV.z : v.z),
    };
}

[[nodiscard]] constexpr int3 Abs(int3 v) {
    return {v.x < 0 ? -v.x : v.x, v.y < 0 ? -v.y : v.y, v.z < 0 ? -v.z : v.z};
}

[[nodiscard]] constexpr float3 ToFloat3(int3 v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

[[nodiscard]] constexpr int3 ToInt3(float3 v) {
    return {static_cast<int>(v.x), static_cast<int>(v.y), static_cast<int>(v.z)};
}

} // namespace math
} // namespace duct
