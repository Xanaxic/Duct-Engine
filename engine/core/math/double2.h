#pragma once

#include "constants.h"
#include "vec2.h"

#include <cmath>

namespace duct {
namespace math {

struct double2 {
    double x = 0.0;
    double y = 0.0;

    constexpr double2() = default;
    constexpr double2(double xValue, double yValue) : x(xValue), y(yValue) {}
};

[[nodiscard]] constexpr double2 operator+(double2 lhs, double2 rhs) {
    return {lhs.x + rhs.x, lhs.y + rhs.y};
}

[[nodiscard]] constexpr double2 operator-(double2 lhs, double2 rhs) {
    return {lhs.x - rhs.x, lhs.y - rhs.y};
}

[[nodiscard]] constexpr double2 operator*(double2 lhs, double scalar) {
    return {lhs.x * scalar, lhs.y * scalar};
}

[[nodiscard]] constexpr double2 operator*(double scalar, double2 rhs) {
    return rhs * scalar;
}

[[nodiscard]] constexpr double2 operator/(double2 lhs, double scalar) {
    return {lhs.x / scalar, lhs.y / scalar};
}

constexpr double2& operator+=(double2& lhs, double2 rhs) {
    lhs.x += rhs.x;
    lhs.y += rhs.y;
    return lhs;
}

constexpr double2& operator-=(double2& lhs, double2 rhs) {
    lhs.x -= rhs.x;
    lhs.y -= rhs.y;
    return lhs;
}

constexpr double2& operator*=(double2& lhs, double scalar) {
    lhs.x *= scalar;
    lhs.y *= scalar;
    return lhs;
}

constexpr double2& operator/=(double2& lhs, double scalar) {
    lhs.x /= scalar;
    lhs.y /= scalar;
    return lhs;
}

[[nodiscard]] constexpr double2 operator-(double2 value) {
    return {-value.x, -value.y};
}

[[nodiscard]] constexpr bool operator==(double2 lhs, double2 rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y;
}

[[nodiscard]] constexpr bool operator!=(double2 lhs, double2 rhs) {
    return !(lhs == rhs);
}

[[nodiscard]] constexpr double Dot(double2 lhs, double2 rhs) {
    return lhs.x * rhs.x + lhs.y * rhs.y;
}

[[nodiscard]] inline double Length(double2 value) {
    return std::sqrt(Dot(value, value));
}

[[nodiscard]] inline double2 Normalize(double2 value) {
    const double length = Length(value);
    if (length <= kEpsilonD) {
        return {0.0, 0.0};
    }
    return value / length;
}

[[nodiscard]] constexpr double2 Lerp(double2 a, double2 b, double t) {
    return a + (b - a) * t;
}

[[nodiscard]] constexpr double LengthSquared(double2 value) {
    return Dot(value, value);
}

[[nodiscard]] inline double Distance(double2 a, double2 b) {
    return Length(b - a);
}

[[nodiscard]] constexpr double DistanceSquared(double2 a, double2 b) {
    return LengthSquared(b - a);
}

[[nodiscard]] constexpr double2 Min(double2 a, double2 b) {
    return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y};
}

[[nodiscard]] constexpr double2 Max(double2 a, double2 b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y};
}

[[nodiscard]] constexpr double2 Clamp(double2 v, double2 minV, double2 maxV) {
    return {
        v.x < minV.x ? minV.x : (v.x > maxV.x ? maxV.x : v.x),
        v.y < minV.y ? minV.y : (v.y > maxV.y ? maxV.y : v.y),
    };
}

[[nodiscard]] constexpr double2 Abs(double2 v) {
    return {v.x < 0 ? -v.x : v.x, v.y < 0 ? -v.y : v.y};
}

[[nodiscard]] inline double2 Floor(double2 v) {
    return {std::floor(v.x), std::floor(v.y)};
}

[[nodiscard]] inline double2 Ceil(double2 v) {
    return {std::ceil(v.x), std::ceil(v.y)};
}

[[nodiscard]] inline double2 Round(double2 v) {
    return {std::round(v.x), std::round(v.y)};
}

// Conversion
[[nodiscard]] constexpr float2 ToFloat2(double2 v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y)};
}

[[nodiscard]] constexpr double2 ToDouble2(float2 v) {
    return {static_cast<double>(v.x), static_cast<double>(v.y)};
}

} // namespace math
} // namespace duct
