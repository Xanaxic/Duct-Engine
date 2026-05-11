#pragma once

#include "constants.h"
#include "elementary.h"
#include "vec4.h"

namespace duct::math {

struct double4 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 0.0;

    constexpr double4() = default;
    constexpr double4(double xValue, double yValue, double zValue, double wValue)
        : x(xValue), y(yValue), z(zValue), w(wValue) {}
};

[[nodiscard]] constexpr double4 operator+(double4 lhs, double4 rhs) {
    return {lhs.x + rhs.x, lhs.y + rhs.y, lhs.z + rhs.z, lhs.w + rhs.w};
}

[[nodiscard]] constexpr double4 operator-(double4 lhs, double4 rhs) {
    return {lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z, lhs.w - rhs.w};
}

[[nodiscard]] constexpr double4 operator*(double4 lhs, double scalar) {
    return {lhs.x * scalar, lhs.y * scalar, lhs.z * scalar, lhs.w * scalar};
}

[[nodiscard]] constexpr double4 operator*(double scalar, double4 rhs) {
    return rhs * scalar;
}

[[nodiscard]] constexpr double4 operator/(double4 lhs, double scalar) {
    return {lhs.x / scalar, lhs.y / scalar, lhs.z / scalar, lhs.w / scalar};
}

constexpr double4& operator+=(double4& lhs, double4 rhs) {
    lhs.x += rhs.x;
    lhs.y += rhs.y;
    lhs.z += rhs.z;
    lhs.w += rhs.w;
    return lhs;
}

constexpr double4& operator-=(double4& lhs, double4 rhs) {
    lhs.x -= rhs.x;
    lhs.y -= rhs.y;
    lhs.z -= rhs.z;
    lhs.w -= rhs.w;
    return lhs;
}

constexpr double4& operator*=(double4& lhs, double scalar) {
    lhs.x *= scalar;
    lhs.y *= scalar;
    lhs.z *= scalar;
    lhs.w *= scalar;
    return lhs;
}

constexpr double4& operator/=(double4& lhs, double scalar) {
    lhs.x /= scalar;
    lhs.y /= scalar;
    lhs.z /= scalar;
    lhs.w /= scalar;
    return lhs;
}

[[nodiscard]] constexpr double4 operator-(double4 value) {
    return {-value.x, -value.y, -value.z, -value.w};
}

[[nodiscard]] constexpr bool operator==(double4 lhs, double4 rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z && lhs.w == rhs.w;
}

[[nodiscard]] constexpr bool operator!=(double4 lhs, double4 rhs) {
    return !(lhs == rhs);
}

[[nodiscard]] constexpr double Dot(double4 lhs, double4 rhs) {
    return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z + lhs.w * rhs.w;
}

[[nodiscard]] inline double Length(double4 value) {
    return Sqrt(Dot(value, value));
}

[[nodiscard]] inline double4 Normalize(double4 value) {
    const double length = Length(value);
    if (length <= kEpsilonD) {
        return {0.0, 0.0, 0.0, 0.0};
    }
    return value / length;
}

[[nodiscard]] constexpr double4 Lerp(double4 a, double4 b, double t) {
    return a + (b - a) * t;
}

[[nodiscard]] constexpr double LengthSquared(double4 value) {
    return Dot(value, value);
}

[[nodiscard]] inline double Distance(double4 a, double4 b) {
    return Length(b - a);
}

[[nodiscard]] constexpr double DistanceSquared(double4 a, double4 b) {
    return LengthSquared(b - a);
}

[[nodiscard]] constexpr double4 Min(double4 a, double4 b) {
    return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z,
            a.w < b.w ? a.w : b.w};
}

[[nodiscard]] constexpr double4 Max(double4 a, double4 b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z,
            a.w > b.w ? a.w : b.w};
}

[[nodiscard]] constexpr double4 Clamp(double4 v, double4 minV, double4 maxV) {
    return {
        v.x < minV.x ? minV.x : (v.x > maxV.x ? maxV.x : v.x),
        v.y < minV.y ? minV.y : (v.y > maxV.y ? maxV.y : v.y),
        v.z < minV.z ? minV.z : (v.z > maxV.z ? maxV.z : v.z),
        v.w < minV.w ? minV.w : (v.w > maxV.w ? maxV.w : v.w),
    };
}

[[nodiscard]] constexpr double4 Abs(double4 v) {
    return {v.x < 0 ? -v.x : v.x, v.y < 0 ? -v.y : v.y, v.z < 0 ? -v.z : v.z, v.w < 0 ? -v.w : v.w};
}

[[nodiscard]] inline double4 Floor(double4 v) {
    return {Floor(v.x), Floor(v.y), Floor(v.z), Floor(v.w)};
}

[[nodiscard]] inline double4 Ceil(double4 v) {
    return {Ceil(v.x), Ceil(v.y), Ceil(v.z), Ceil(v.w)};
}

[[nodiscard]] inline double4 Round(double4 v) {
    return {Round(v.x), Round(v.y), Round(v.z), Round(v.w)};
}

[[nodiscard]] inline double4 Sqrt(double4 v) {
    return {Sqrt(v.x), Sqrt(v.y), Sqrt(v.z), Sqrt(v.w)};
}

[[nodiscard]] inline double4 Pow(double4 base, double exponent) {
    return {Pow(base.x, exponent), Pow(base.y, exponent), Pow(base.z, exponent),
            Pow(base.w, exponent)};
}

[[nodiscard]] inline double4 Pow(double4 base, double4 exponent) {
    return {Pow(base.x, exponent.x), Pow(base.y, exponent.y), Pow(base.z, exponent.z),
            Pow(base.w, exponent.w)};
}

[[nodiscard]] inline double4 Exp(double4 v) {
    return {Exp(v.x), Exp(v.y), Exp(v.z), Exp(v.w)};
}

[[nodiscard]] inline double4 Exp2(double4 v) {
    return {Exp2(v.x), Exp2(v.y), Exp2(v.z), Exp2(v.w)};
}

[[nodiscard]] inline double4 Log(double4 v) {
    return {Log(v.x), Log(v.y), Log(v.z), Log(v.w)};
}

[[nodiscard]] inline double4 Log2(double4 v) {
    return {Log2(v.x), Log2(v.y), Log2(v.z), Log2(v.w)};
}

[[nodiscard]] inline double4 Log10(double4 v) {
    return {Log10(v.x), Log10(v.y), Log10(v.z), Log10(v.w)};
}

[[nodiscard]] inline double4 Sin(double4 v) {
    return {Sin(v.x), Sin(v.y), Sin(v.z), Sin(v.w)};
}

[[nodiscard]] inline double4 Cos(double4 v) {
    return {Cos(v.x), Cos(v.y), Cos(v.z), Cos(v.w)};
}

[[nodiscard]] inline double4 Tan(double4 v) {
    return {Tan(v.x), Tan(v.y), Tan(v.z), Tan(v.w)};
}

// Conversion
[[nodiscard]] constexpr float4 ToFloat4(double4 v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z),
            static_cast<float>(v.w)};
}

[[nodiscard]] constexpr double4 ToDouble4(float4 v) {
    return {static_cast<double>(v.x), static_cast<double>(v.y), static_cast<double>(v.z),
            static_cast<double>(v.w)};
}

} // namespace duct::math
