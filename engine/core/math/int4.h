#pragma once

#include "vec4.h"

namespace duct::math {

struct int4 {
    int x = 0;
    int y = 0;
    int z = 0;
    int w = 0;

    constexpr int4() = default;
    constexpr int4(int xValue, int yValue, int zValue, int wValue)
        : x(xValue), y(yValue), z(zValue), w(wValue) {}
};

[[nodiscard]] constexpr int4 operator+(int4 lhs, int4 rhs) {
    return {lhs.x + rhs.x, lhs.y + rhs.y, lhs.z + rhs.z, lhs.w + rhs.w};
}

[[nodiscard]] constexpr int4 operator-(int4 lhs, int4 rhs) {
    return {lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z, lhs.w - rhs.w};
}

[[nodiscard]] constexpr int4 operator*(int4 lhs, int scalar) {
    return {lhs.x * scalar, lhs.y * scalar, lhs.z * scalar, lhs.w * scalar};
}

[[nodiscard]] constexpr int4 operator*(int scalar, int4 rhs) {
    return rhs * scalar;
}

[[nodiscard]] constexpr int4 operator/(int4 lhs, int scalar) {
    return {lhs.x / scalar, lhs.y / scalar, lhs.z / scalar, lhs.w / scalar};
}

constexpr int4& operator+=(int4& lhs, int4 rhs) {
    lhs.x += rhs.x;
    lhs.y += rhs.y;
    lhs.z += rhs.z;
    lhs.w += rhs.w;
    return lhs;
}

constexpr int4& operator-=(int4& lhs, int4 rhs) {
    lhs.x -= rhs.x;
    lhs.y -= rhs.y;
    lhs.z -= rhs.z;
    lhs.w -= rhs.w;
    return lhs;
}

constexpr int4& operator*=(int4& lhs, int scalar) {
    lhs.x *= scalar;
    lhs.y *= scalar;
    lhs.z *= scalar;
    lhs.w *= scalar;
    return lhs;
}

constexpr int4& operator/=(int4& lhs, int scalar) {
    lhs.x /= scalar;
    lhs.y /= scalar;
    lhs.z /= scalar;
    lhs.w /= scalar;
    return lhs;
}

[[nodiscard]] constexpr int4 operator-(int4 value) {
    return {-value.x, -value.y, -value.z, -value.w};
}

[[nodiscard]] constexpr bool operator==(int4 lhs, int4 rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z && lhs.w == rhs.w;
}

[[nodiscard]] constexpr bool operator!=(int4 lhs, int4 rhs) {
    return !(lhs == rhs);
}

[[nodiscard]] constexpr int Dot(int4 lhs, int4 rhs) {
    return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z + lhs.w * rhs.w;
}

[[nodiscard]] constexpr int LengthSquared(int4 value) {
    return Dot(value, value);
}

[[nodiscard]] constexpr int4 Min(int4 a, int4 b) {
    return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z,
            a.w < b.w ? a.w : b.w};
}

[[nodiscard]] constexpr int4 Max(int4 a, int4 b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z,
            a.w > b.w ? a.w : b.w};
}

[[nodiscard]] constexpr int4 Clamp(int4 v, int4 minV, int4 maxV) {
    return {
        v.x < minV.x ? minV.x : (v.x > maxV.x ? maxV.x : v.x),
        v.y < minV.y ? minV.y : (v.y > maxV.y ? maxV.y : v.y),
        v.z < minV.z ? minV.z : (v.z > maxV.z ? maxV.z : v.z),
        v.w < minV.w ? minV.w : (v.w > maxV.w ? maxV.w : v.w),
    };
}

[[nodiscard]] constexpr int4 Abs(int4 v) {
    return {v.x < 0 ? -v.x : v.x, v.y < 0 ? -v.y : v.y, v.z < 0 ? -v.z : v.z, v.w < 0 ? -v.w : v.w};
}

[[nodiscard]] constexpr float4 ToFloat4(int4 v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z),
            static_cast<float>(v.w)};
}

[[nodiscard]] constexpr int4 ToInt4(float4 v) {
    return {static_cast<int>(v.x), static_cast<int>(v.y), static_cast<int>(v.z),
            static_cast<int>(v.w)};
}

} // namespace duct::math
