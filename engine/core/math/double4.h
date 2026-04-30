#pragma once

#include "constants.h"
#include "vec4.h"

#include <cmath>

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
    return std::sqrt(Dot(value, value));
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
    return {std::floor(v.x), std::floor(v.y), std::floor(v.z), std::floor(v.w)};
}

[[nodiscard]] inline double4 Ceil(double4 v) {
    return {std::ceil(v.x), std::ceil(v.y), std::ceil(v.z), std::ceil(v.w)};
}

[[nodiscard]] inline double4 Round(double4 v) {
    return {std::round(v.x), std::round(v.y), std::round(v.z), std::round(v.w)};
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
