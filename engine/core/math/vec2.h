#pragma once

#include "constants.h"
#include "elementary.h"

namespace duct::math {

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
    return Sqrt(Dot(value, value));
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
    return {Floor(v.x), Floor(v.y)};
}

[[nodiscard]] inline float2 Ceil(float2 v) {
    return {Ceil(v.x), Ceil(v.y)};
}

[[nodiscard]] inline float2 Round(float2 v) {
    return {Round(v.x), Round(v.y)};
}

[[nodiscard]] inline float2 Sqrt(float2 v) {
    return {Sqrt(v.x), Sqrt(v.y)};
}

[[nodiscard]] inline float2 Pow(float2 base, float exponent) {
    return {Pow(base.x, exponent), Pow(base.y, exponent)};
}

[[nodiscard]] inline float2 Pow(float2 base, float2 exponent) {
    return {Pow(base.x, exponent.x), Pow(base.y, exponent.y)};
}

[[nodiscard]] inline float2 Exp(float2 v) {
    return {Exp(v.x), Exp(v.y)};
}

[[nodiscard]] inline float2 Exp2(float2 v) {
    return {Exp2(v.x), Exp2(v.y)};
}

[[nodiscard]] inline float2 Log(float2 v) {
    return {Log(v.x), Log(v.y)};
}

[[nodiscard]] inline float2 Log2(float2 v) {
    return {Log2(v.x), Log2(v.y)};
}

[[nodiscard]] inline float2 Log10(float2 v) {
    return {Log10(v.x), Log10(v.y)};
}

[[nodiscard]] inline float2 Sin(float2 v) {
    return {Sin(v.x), Sin(v.y)};
}

[[nodiscard]] inline float2 Cos(float2 v) {
    return {Cos(v.x), Cos(v.y)};
}

[[nodiscard]] inline float2 Tan(float2 v) {
    return {Tan(v.x), Tan(v.y)};
}

} // namespace duct::math
