#pragma once

#include "constants.h"
#include "elementary.h"

namespace duct::math {

struct float3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;

    constexpr float3() = default;
    constexpr float3(float xValue, float yValue, float zValue) : x(xValue), y(yValue), z(zValue) {}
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
    return Sqrt(Dot(value, value));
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

[[nodiscard]] constexpr float LengthSquared(float3 value) {
    return Dot(value, value);
}

[[nodiscard]] inline float Distance(float3 a, float3 b) {
    return Length(b - a);
}

[[nodiscard]] constexpr float DistanceSquared(float3 a, float3 b) {
    return LengthSquared(b - a);
}

[[nodiscard]] constexpr float3 Min(float3 a, float3 b) {
    return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z};
}

[[nodiscard]] constexpr float3 Max(float3 a, float3 b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z};
}

[[nodiscard]] constexpr float3 Clamp(float3 v, float3 minV, float3 maxV) {
    return {
        v.x < minV.x ? minV.x : (v.x > maxV.x ? maxV.x : v.x),
        v.y < minV.y ? minV.y : (v.y > maxV.y ? maxV.y : v.y),
        v.z < minV.z ? minV.z : (v.z > maxV.z ? maxV.z : v.z),
    };
}

[[nodiscard]] constexpr float3 Abs(float3 v) {
    return {v.x < 0 ? -v.x : v.x, v.y < 0 ? -v.y : v.y, v.z < 0 ? -v.z : v.z};
}

[[nodiscard]] inline float3 Floor(float3 v) {
    return {Floor(v.x), Floor(v.y), Floor(v.z)};
}

[[nodiscard]] inline float3 Ceil(float3 v) {
    return {Ceil(v.x), Ceil(v.y), Ceil(v.z)};
}

[[nodiscard]] inline float3 Round(float3 v) {
    return {Round(v.x), Round(v.y), Round(v.z)};
}

[[nodiscard]] inline float3 Sqrt(float3 v) {
    return {Sqrt(v.x), Sqrt(v.y), Sqrt(v.z)};
}

[[nodiscard]] inline float3 Pow(float3 base, float exponent) {
    return {Pow(base.x, exponent), Pow(base.y, exponent), Pow(base.z, exponent)};
}

[[nodiscard]] inline float3 Pow(float3 base, float3 exponent) {
    return {Pow(base.x, exponent.x), Pow(base.y, exponent.y), Pow(base.z, exponent.z)};
}

[[nodiscard]] inline float3 Exp(float3 v) {
    return {Exp(v.x), Exp(v.y), Exp(v.z)};
}

[[nodiscard]] inline float3 Exp2(float3 v) {
    return {Exp2(v.x), Exp2(v.y), Exp2(v.z)};
}

[[nodiscard]] inline float3 Log(float3 v) {
    return {Log(v.x), Log(v.y), Log(v.z)};
}

[[nodiscard]] inline float3 Log2(float3 v) {
    return {Log2(v.x), Log2(v.y), Log2(v.z)};
}

[[nodiscard]] inline float3 Log10(float3 v) {
    return {Log10(v.x), Log10(v.y), Log10(v.z)};
}

[[nodiscard]] inline float3 Sin(float3 v) {
    return {Sin(v.x), Sin(v.y), Sin(v.z)};
}

[[nodiscard]] inline float3 Cos(float3 v) {
    return {Cos(v.x), Cos(v.y), Cos(v.z)};
}

[[nodiscard]] inline float3 Tan(float3 v) {
    return {Tan(v.x), Tan(v.y), Tan(v.z)};
}

[[nodiscard]] inline bool Refract(float3 i, float3 n, float eta, float3& result) {
    float cosI = Dot(i, n);
    float sinT2 = eta * eta * (1.0F - cosI * cosI);
    if (sinT2 > 1.0F) {
        return false; // Total internal reflection
    }
    float cosT = Sqrt(1.0F - sinT2);
    result = eta * i - (eta * cosI + cosT) * n;
    return true;
}

[[nodiscard]] inline float AngleBetween(float3 a, float3 b) {
    float cosTheta = Dot(Normalize(a), Normalize(b));
    if (cosTheta < -1.0F) {
        cosTheta = -1.0F;
    } else if (cosTheta > 1.0F) {
        cosTheta = 1.0F;
    }
    return Acos(cosTheta);
}

} // namespace duct::math
