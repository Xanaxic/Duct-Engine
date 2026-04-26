#pragma once

#include "constants.h"
#include "vec3.h"

#include <cmath>

namespace duct {
namespace math {

// Catmull-Rom spline interpolation.
// t in [0,1] interpolates between p1 and p2.
// alpha: 0 = uniform (default), 0.5 = centripetal, 1 = chordal.
[[nodiscard]] inline float CatmullRom(float p0, float p1, float p2, float p3, float t,
                                      float alpha = 0.0F) {
    if (alpha <= 0.0F) {
        // Uniform parameterization (original fast path)
        float t2 = t * t;
        float t3 = t2 * t;
        return 0.5F *
               ((2.0F * p1) + (-p0 + p2) * t + (2.0F * p0 - 5.0F * p1 + 4.0F * p2 - p3) * t2 +
                (-p0 + 3.0F * p1 - 3.0F * p2 + p3) * t3);
    }

    float d01 = std::pow(std::abs(p1 - p0), alpha);
    float d12 = std::pow(std::abs(p2 - p1), alpha);
    float d23 = std::pow(std::abs(p3 - p2), alpha);

    if (d01 < kEpsilon)
        d01 = kEpsilon;
    if (d12 < kEpsilon)
        d12 = kEpsilon;
    if (d23 < kEpsilon)
        d23 = kEpsilon;

    float denom01 = d01 + d12;
    float denom12 = d12 + d23;
    if (denom01 < kEpsilon)
        denom01 = kEpsilon;
    if (denom12 < kEpsilon)
        denom12 = kEpsilon;

    float m1 = ((p2 - p1) * d01 + (p1 - p0) * d12) / denom01;
    float m2 = ((p3 - p2) * d12 + (p2 - p1) * d23) / denom12;

    // Hermite basis with tangent weights (m1, m2 are chord-scaled)
    float t2 = t * t;
    float t3 = t2 * t;
    return (2.0F * t3 - 3.0F * t2 + 1.0F) * p1 + (t3 - 2.0F * t2 + t) * m1 +
           (-2.0F * t3 + 3.0F * t2) * p2 + (t3 - t2) * m2;
}

[[nodiscard]] inline float3 CatmullRom(float3 p0, float3 p1, float3 p2, float3 p3, float t,
                                       float alpha = 0.0F) {
    if (alpha <= 0.0F) {
        return {
            CatmullRom(p0.x, p1.x, p2.x, p3.x, t, 0.0F),
            CatmullRom(p0.y, p1.y, p2.y, p3.y, t, 0.0F),
            CatmullRom(p0.z, p1.z, p2.z, p3.z, t, 0.0F),
        };
    }

    float d01 = std::pow(Distance(p0, p1), alpha);
    float d12 = std::pow(Distance(p1, p2), alpha);
    float d23 = std::pow(Distance(p2, p3), alpha);

    if (d01 < kEpsilon)
        d01 = kEpsilon;
    if (d12 < kEpsilon)
        d12 = kEpsilon;
    if (d23 < kEpsilon)
        d23 = kEpsilon;

    float denom01 = d01 + d12;
    float denom12 = d12 + d23;
    if (denom01 < kEpsilon)
        denom01 = kEpsilon;
    if (denom12 < kEpsilon)
        denom12 = kEpsilon;

    float3 m1 = ((p2 - p1) * d01 + (p1 - p0) * d12) / denom01;
    float3 m2 = ((p3 - p2) * d12 + (p2 - p1) * d23) / denom12;

    float t2 = t * t;
    float t3 = t2 * t;
    return (2.0F * t3 - 3.0F * t2 + 1.0F) * p1 + (t3 - 2.0F * t2 + t) * m1 +
           (-2.0F * t3 + 3.0F * t2) * p2 + (t3 - t2) * m2;
}

// Cubic Bezier: p0=start, p1=control1, p2=control2, p3=end, t in [0,1]
[[nodiscard]] constexpr float CubicBezier(float p0, float p1, float p2, float p3, float t) {
    float u = 1.0F - t;
    float u2 = u * u;
    float u3 = u2 * u;
    float t2 = t * t;
    float t3 = t2 * t;
    return u3 * p0 + 3.0F * u2 * t * p1 + 3.0F * u * t2 * p2 + t3 * p3;
}

[[nodiscard]] constexpr float3 CubicBezier(float3 p0, float3 p1, float3 p2, float3 p3, float t) {
    return {
        CubicBezier(p0.x, p1.x, p2.x, p3.x, t),
        CubicBezier(p0.y, p1.y, p2.y, p3.y, t),
        CubicBezier(p0.z, p1.z, p2.z, p3.z, t),
    };
}

// Cubic Bezier derivative (velocity along curve)
[[nodiscard]] constexpr float CubicBezierDerivative(float p0, float p1, float p2, float p3,
                                                    float t) {
    float u = 1.0F - t;
    return 3.0F * u * u * (p1 - p0) + 6.0F * u * t * (p2 - p1) + 3.0F * t * t * (p3 - p2);
}

// Hermite spline: p0=start, m0=tangent at start, p1=end, m1=tangent at end, t in [0,1]
[[nodiscard]] constexpr float Hermite(float p0, float m0, float p1, float m1, float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return (2.0F * t3 - 3.0F * t2 + 1.0F) * p0 + (t3 - 2.0F * t2 + t) * m0 +
           (-2.0F * t3 + 3.0F * t2) * p1 + (t3 - t2) * m1;
}

[[nodiscard]] constexpr float3 Hermite(float3 p0, float3 m0, float3 p1, float3 m1, float t) {
    return {
        Hermite(p0.x, m0.x, p1.x, m1.x, t),
        Hermite(p0.y, m0.y, p1.y, m1.y, t),
        Hermite(p0.z, m0.z, p1.z, m1.z, t),
    };
}

} // namespace math
} // namespace duct
