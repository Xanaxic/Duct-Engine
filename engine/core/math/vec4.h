#pragma once

#include "constants.h"
#include "elementary.h"

namespace duct::math {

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
    return Sqrt(Dot(value, value));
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

[[nodiscard]] constexpr float LengthSquared(float4 value) {
    return Dot(value, value);
}

[[nodiscard]] inline float Distance(float4 a, float4 b) {
    return Length(b - a);
}

[[nodiscard]] constexpr float DistanceSquared(float4 a, float4 b) {
    return LengthSquared(b - a);
}

[[nodiscard]] constexpr float4 Min(float4 a, float4 b) {
    return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z,
            a.w < b.w ? a.w : b.w};
}

[[nodiscard]] constexpr float4 Max(float4 a, float4 b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z,
            a.w > b.w ? a.w : b.w};
}

[[nodiscard]] constexpr float4 Clamp(float4 v, float4 minV, float4 maxV) {
    return {
        v.x < minV.x ? minV.x : (v.x > maxV.x ? maxV.x : v.x),
        v.y < minV.y ? minV.y : (v.y > maxV.y ? maxV.y : v.y),
        v.z < minV.z ? minV.z : (v.z > maxV.z ? maxV.z : v.z),
        v.w < minV.w ? minV.w : (v.w > maxV.w ? maxV.w : v.w),
    };
}

[[nodiscard]] constexpr float4 Abs(float4 v) {
    return {v.x < 0 ? -v.x : v.x, v.y < 0 ? -v.y : v.y, v.z < 0 ? -v.z : v.z, v.w < 0 ? -v.w : v.w};
}

[[nodiscard]] inline float4 Floor(float4 v) {
    return {Floor(v.x), Floor(v.y), Floor(v.z), Floor(v.w)};
}

[[nodiscard]] inline float4 Ceil(float4 v) {
    return {Ceil(v.x), Ceil(v.y), Ceil(v.z), Ceil(v.w)};
}

[[nodiscard]] inline float4 Round(float4 v) {
    return {Round(v.x), Round(v.y), Round(v.z), Round(v.w)};
}

[[nodiscard]] inline float4 Sqrt(float4 v) {
    return {Sqrt(v.x), Sqrt(v.y), Sqrt(v.z), Sqrt(v.w)};
}

[[nodiscard]] inline float4 Pow(float4 base, float exponent) {
    return {Pow(base.x, exponent), Pow(base.y, exponent), Pow(base.z, exponent),
            Pow(base.w, exponent)};
}

[[nodiscard]] inline float4 Pow(float4 base, float4 exponent) {
    return {Pow(base.x, exponent.x), Pow(base.y, exponent.y), Pow(base.z, exponent.z),
            Pow(base.w, exponent.w)};
}

[[nodiscard]] inline float4 Exp(float4 v) {
    return {Exp(v.x), Exp(v.y), Exp(v.z), Exp(v.w)};
}

[[nodiscard]] inline float4 Exp2(float4 v) {
    return {Exp2(v.x), Exp2(v.y), Exp2(v.z), Exp2(v.w)};
}

[[nodiscard]] inline float4 Log(float4 v) {
    return {Log(v.x), Log(v.y), Log(v.z), Log(v.w)};
}

[[nodiscard]] inline float4 Log2(float4 v) {
    return {Log2(v.x), Log2(v.y), Log2(v.z), Log2(v.w)};
}

[[nodiscard]] inline float4 Log10(float4 v) {
    return {Log10(v.x), Log10(v.y), Log10(v.z), Log10(v.w)};
}

[[nodiscard]] inline float4 Sin(float4 v) {
    return {Sin(v.x), Sin(v.y), Sin(v.z), Sin(v.w)};
}

[[nodiscard]] inline float4 Cos(float4 v) {
    return {Cos(v.x), Cos(v.y), Cos(v.z), Cos(v.w)};
}

[[nodiscard]] inline float4 Tan(float4 v) {
    return {Tan(v.x), Tan(v.y), Tan(v.z), Tan(v.w)};
}

} // namespace duct::math
