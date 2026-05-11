#pragma once

#include "constants.h"
#include "elementary.h"
#include "vec3.h"

namespace duct::math {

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
    return Sqrt(Dot(value, value));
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
    return {Floor(v.x), Floor(v.y), Floor(v.z)};
}

[[nodiscard]] inline double3 Ceil(double3 v) {
    return {Ceil(v.x), Ceil(v.y), Ceil(v.z)};
}

[[nodiscard]] inline double3 Round(double3 v) {
    return {Round(v.x), Round(v.y), Round(v.z)};
}

[[nodiscard]] inline double3 Sqrt(double3 v) {
    return {Sqrt(v.x), Sqrt(v.y), Sqrt(v.z)};
}

[[nodiscard]] inline double3 Pow(double3 base, double exponent) {
    return {Pow(base.x, exponent), Pow(base.y, exponent), Pow(base.z, exponent)};
}

[[nodiscard]] inline double3 Pow(double3 base, double3 exponent) {
    return {Pow(base.x, exponent.x), Pow(base.y, exponent.y), Pow(base.z, exponent.z)};
}

[[nodiscard]] inline double3 Exp(double3 v) {
    return {Exp(v.x), Exp(v.y), Exp(v.z)};
}

[[nodiscard]] inline double3 Exp2(double3 v) {
    return {Exp2(v.x), Exp2(v.y), Exp2(v.z)};
}

[[nodiscard]] inline double3 Log(double3 v) {
    return {Log(v.x), Log(v.y), Log(v.z)};
}

[[nodiscard]] inline double3 Log2(double3 v) {
    return {Log2(v.x), Log2(v.y), Log2(v.z)};
}

[[nodiscard]] inline double3 Log10(double3 v) {
    return {Log10(v.x), Log10(v.y), Log10(v.z)};
}

[[nodiscard]] inline double3 Sin(double3 v) {
    return {Sin(v.x), Sin(v.y), Sin(v.z)};
}

[[nodiscard]] inline double3 Cos(double3 v) {
    return {Cos(v.x), Cos(v.y), Cos(v.z)};
}

[[nodiscard]] inline double3 Tan(double3 v) {
    return {Tan(v.x), Tan(v.y), Tan(v.z)};
}

[[nodiscard]] inline bool Refract(double3 i, double3 n, double eta, double3& result) {
    double cosI = Dot(i, n);
    double sinT2 = eta * eta * (1.0 - cosI * cosI);
    if (sinT2 > 1.0) {
        return false;
    }
    double cosT = Sqrt(1.0 - sinT2);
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
    return Acos(cosTheta);
}

// Conversion
[[nodiscard]] constexpr float3 ToFloat3(double3 v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

[[nodiscard]] constexpr double3 ToDouble3(float3 v) {
    return {static_cast<double>(v.x), static_cast<double>(v.y), static_cast<double>(v.z)};
}

} // namespace duct::math
