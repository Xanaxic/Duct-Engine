#pragma once

#include "constants.h"
#include "vec3.h"

#include <cmath>

namespace duct {
namespace math {

struct double3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    constexpr double3() = default;
    constexpr double3(double xValue, double yValue, double zValue)
        : x(xValue), y(yValue), z(zValue) {}
};

[[nodiscard]] constexpr double3 operator+(double3 lhs, double3 rhs) {
    return {lhs.x + rhs.x, lhs.y + rhs.y, lhs.z + rhs.z};
}

[[nodiscard]] constexpr double3 operator-(double3 lhs, double3 rhs) {
    return {lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z};
}

[[nodiscard]] constexpr double3 operator*(double3 lhs, double scalar) {
    return {lhs.x * scalar, lhs.y * scalar, lhs.z * scalar};
}

[[nodiscard]] constexpr double3 operator*(double scalar, double3 rhs) {
    return rhs * scalar;
}

[[nodiscard]] constexpr double3 operator/(double3 lhs, double scalar) {
    return {lhs.x / scalar, lhs.y / scalar, lhs.z / scalar};
}

constexpr double3& operator+=(double3& lhs, double3 rhs) {
    lhs.x += rhs.x;
    lhs.y += rhs.y;
    lhs.z += rhs.z;
    return lhs;
}

constexpr double3& operator-=(double3& lhs, double3 rhs) {
    lhs.x -= rhs.x;
    lhs.y -= rhs.y;
    lhs.z -= rhs.z;
    return lhs;
}

constexpr double3& operator*=(double3& lhs, double scalar) {
    lhs.x *= scalar;
    lhs.y *= scalar;
    lhs.z *= scalar;
    return lhs;
}

constexpr double3& operator/=(double3& lhs, double scalar) {
    lhs.x /= scalar;
    lhs.y /= scalar;
    lhs.z /= scalar;
    return lhs;
}

[[nodiscard]] constexpr double3 operator-(double3 value) {
    return {-value.x, -value.y, -value.z};
}

[[nodiscard]] constexpr bool operator==(double3 lhs, double3 rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z;
}

[[nodiscard]] constexpr bool operator!=(double3 lhs, double3 rhs) {
    return !(lhs == rhs);
}

[[nodiscard]] constexpr double Dot(double3 lhs, double3 rhs) {
    return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z;
}

[[nodiscard]] constexpr double3 Cross(double3 lhs, double3 rhs) {
    return {lhs.y * rhs.z - lhs.z * rhs.y, lhs.z * rhs.x - lhs.x * rhs.z,
        lhs.x * rhs.y - lhs.y * rhs.x};
}

[[nodiscard]] inline double Length(double3 value) {
    return std::sqrt(Dot(value, value));
}

[[nodiscard]] inline double3 Normalize(double3 value) {
    const double length = Length(value);
    if (length <= kEpsilonD) {
        return {0.0, 0.0, 0.0};
    }
    return value / length;
}

[[nodiscard]] constexpr double3 Lerp(double3 a, double3 b, double t) {
    return a + (b - a) * t;
}

[[nodiscard]] constexpr double3 Reflect(double3 incident, double3 normal) {
    return incident - 2.0 * Dot(incident, normal) * normal;
}

[[nodiscard]] constexpr double LengthSquared(double3 value) {
    return Dot(value, value);
}

[[nodiscard]] inline double Distance(double3 a, double3 b) {
    return Length(b - a);
}

[[nodiscard]] constexpr double DistanceSquared(double3 a, double3 b) {
    return LengthSquared(b - a);
}

[[nodiscard]] constexpr double3 Min(double3 a, double3 b) {
    return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z};
}

[[nodiscard]] constexpr double3 Max(double3 a, double3 b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z};
}

[[nodiscard]] constexpr double3 Clamp(double3 v, double3 minV, double3 maxV) {
    return {
        v.x < minV.x ? minV.x : (v.x > maxV.x ? maxV.x : v.x),
        v.y < minV.y ? minV.y : (v.y > maxV.y ? maxV.y : v.y),
        v.z < minV.z ? minV.z : (v.z > maxV.z ? maxV.z : v.z),
    };
}

[[nodiscard]] constexpr double3 Abs(double3 v) {
    return {v.x < 0 ? -v.x : v.x, v.y < 0 ? -v.y : v.y, v.z < 0 ? -v.z : v.z};
}

[[nodiscard]] inline double3 Floor(double3 v) {
    return {std::floor(v.x), std::floor(v.y), std::floor(v.z)};
}

[[nodiscard]] inline double3 Ceil(double3 v) {
    return {std::ceil(v.x), std::ceil(v.y), std::ceil(v.z)};
}

[[nodiscard]] inline double3 Round(double3 v) {
    return {std::round(v.x), std::round(v.y), std::round(v.z)};
}

[[nodiscard]] inline bool Refract(double3 i, double3 n, double eta, double3& result) {
    double cosI = Dot(i, n);
    double sinT2 = eta * eta * (1.0 - cosI * cosI);
    if (sinT2 > 1.0) {
        return false;
    }
    double cosT = std::sqrt(1.0 - sinT2);
    result = eta * i - (eta * cosI + cosT) * n;
    return true;
}

[[nodiscard]] inline double AngleBetween(double3 a, double3 b) {
    double cosTheta = Dot(Normalize(a), Normalize(b));
    if (cosTheta < -1.0) {
        cosTheta = -1.0;
    } else if (cosTheta > 1.0) {
        cosTheta = 1.0;
    }
    return std::acos(cosTheta);
}

// Conversion
[[nodiscard]] constexpr float3 ToFloat3(double3 v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

[[nodiscard]] constexpr double3 ToDouble3(float3 v) {
    return {static_cast<double>(v.x), static_cast<double>(v.y), static_cast<double>(v.z)};
}

} // namespace math
} // namespace duct
