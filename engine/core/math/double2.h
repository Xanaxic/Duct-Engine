#pragma once

#include "constants.h"
#include "elementary.h"
#include "vec2.h"

namespace duct::math {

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
    return Sqrt(Dot(value, value));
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
    return {Floor(v.x), Floor(v.y)};
}

[[nodiscard]] inline double2 Ceil(double2 v) {
    return {Ceil(v.x), Ceil(v.y)};
}

[[nodiscard]] inline double2 Round(double2 v) {
    return {Round(v.x), Round(v.y)};
}

[[nodiscard]] inline double2 Sqrt(double2 v) {
    return {Sqrt(v.x), Sqrt(v.y)};
}

[[nodiscard]] inline double2 Pow(double2 base, double exponent) {
    return {Pow(base.x, exponent), Pow(base.y, exponent)};
}

[[nodiscard]] inline double2 Pow(double2 base, double2 exponent) {
    return {Pow(base.x, exponent.x), Pow(base.y, exponent.y)};
}

[[nodiscard]] inline double2 Exp(double2 v) {
    return {Exp(v.x), Exp(v.y)};
}

[[nodiscard]] inline double2 Exp2(double2 v) {
    return {Exp2(v.x), Exp2(v.y)};
}

[[nodiscard]] inline double2 Log(double2 v) {
    return {Log(v.x), Log(v.y)};
}

[[nodiscard]] inline double2 Log2(double2 v) {
    return {Log2(v.x), Log2(v.y)};
}

[[nodiscard]] inline double2 Log10(double2 v) {
    return {Log10(v.x), Log10(v.y)};
}

[[nodiscard]] inline double2 Sin(double2 v) {
    return {Sin(v.x), Sin(v.y)};
}

[[nodiscard]] inline double2 Cos(double2 v) {
    return {Cos(v.x), Cos(v.y)};
}

[[nodiscard]] inline double2 Tan(double2 v) {
    return {Tan(v.x), Tan(v.y)};
}

// Conversion
[[nodiscard]] constexpr float2 ToFloat2(double2 v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y)};
}

[[nodiscard]] constexpr double2 ToDouble2(float2 v) {
    return {static_cast<double>(v.x), static_cast<double>(v.y)};
}

} // namespace duct::math
