#pragma once

#include "constants.h"
#include "mat3.h"
#include "mat4.h"
#include "quat.h"
#include "vec2.h"
#include "vec3.h"
#include "vec4.h"

#include <cmath>

namespace duct::math {

// ---------------------------------------------------------------------------
// Scalar classification & safe math
// ---------------------------------------------------------------------------

[[nodiscard]] inline bool IsFinite(float value) {
    return std::isfinite(value);
}

[[nodiscard]] inline bool IsFinite(double value) {
    return std::isfinite(value);
}

[[nodiscard]] constexpr float Abs(float value) {
    return value < 0.0F ? -value : value;
}

[[nodiscard]] constexpr double Abs(double value) {
    return value < 0.0 ? -value : value;
}

[[nodiscard]] constexpr float Clamp(float value, float minValue, float maxValue) {
    return value < minValue ? minValue : (value > maxValue ? maxValue : value);
}

[[nodiscard]] constexpr float Saturate(float value) {
    return value < 0.0F ? 0.0F : (value > 1.0F ? 1.0F : value);
}

[[nodiscard]] inline float SafeAcos(float value) {
    return std::acos(Clamp(value, -1.0F, 1.0F));
}

[[nodiscard]] inline float SafeSqrt(float value) {
    return std::sqrt(value > 0.0F ? value : 0.0F);
}

// ---------------------------------------------------------------------------
// Uniform epsilon comparison (absolute + relative)
// ---------------------------------------------------------------------------

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
[[nodiscard]] constexpr bool NearlyEqual(float a, float b, float absEpsilon = kEpsilon,
                                         float relEpsilon = kEpsilon) {
    float diff = a > b ? a - b : b - a;
    if (diff <= absEpsilon) {
        return true;
    }
    float absA = Abs(a);
    float absB = Abs(b);
    float maxAbs = absA > absB ? absA : absB;
    return diff <= relEpsilon * maxAbs;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
[[nodiscard]] constexpr bool NearlyEqual(double a, double b, double absEpsilon = kEpsilonD,
                                         double relEpsilon = kEpsilonD) {
    double diff = a > b ? a - b : b - a;
    if (diff <= absEpsilon) {
        return true;
    }
    double absA = Abs(a);
    double absB = Abs(b);
    double maxAbs = absA > absB ? absA : absB;
    return diff <= relEpsilon * maxAbs;
}

// ---------------------------------------------------------------------------
// Vector epsilon comparison (element-wise)
// ---------------------------------------------------------------------------

[[nodiscard]] constexpr bool NearlyEqual(float2 a, float2 b, float absEpsilon = kEpsilon,
                                         float relEpsilon = kEpsilon) {
    return NearlyEqual(a.x, b.x, absEpsilon, relEpsilon) &&
           NearlyEqual(a.y, b.y, absEpsilon, relEpsilon);
}

[[nodiscard]] constexpr bool NearlyEqual(float3 a, float3 b, float absEpsilon = kEpsilon,
                                         float relEpsilon = kEpsilon) {
    return NearlyEqual(a.x, b.x, absEpsilon, relEpsilon) &&
           NearlyEqual(a.y, b.y, absEpsilon, relEpsilon) &&
           NearlyEqual(a.z, b.z, absEpsilon, relEpsilon);
}

[[nodiscard]] constexpr bool NearlyEqual(float4 a, float4 b, float absEpsilon = kEpsilon,
                                         float relEpsilon = kEpsilon) {
    return NearlyEqual(a.x, b.x, absEpsilon, relEpsilon) &&
           NearlyEqual(a.y, b.y, absEpsilon, relEpsilon) &&
           NearlyEqual(a.z, b.z, absEpsilon, relEpsilon) &&
           NearlyEqual(a.w, b.w, absEpsilon, relEpsilon);
}

// ---------------------------------------------------------------------------
// Matrix epsilon comparison (element-wise)
// ---------------------------------------------------------------------------

[[nodiscard]] constexpr bool NearlyEqual(const float3x3& a, const float3x3& b,
                                         float absEpsilon = kEpsilon, float relEpsilon = kEpsilon) {
    for (int col = 0; col < 3; ++col) {
        for (int row = 0; row < 3; ++row) {
            if (!NearlyEqual(a.m[col][row], b.m[col][row], absEpsilon, relEpsilon)) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] constexpr bool NearlyEqual(const float4x4& a, const float4x4& b,
                                         float absEpsilon = kEpsilon, float relEpsilon = kEpsilon) {
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            if (!NearlyEqual(a.m[col][row], b.m[col][row], absEpsilon, relEpsilon)) {
                return false;
            }
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Quaternion epsilon comparison
// ---------------------------------------------------------------------------

[[nodiscard]] constexpr bool NearlyEqual(Quat a, Quat b, float absEpsilon = kEpsilon,
                                         float relEpsilon = kEpsilon) {
    // Account for antipodal equivalence: q and -q represent the same rotation.
    bool direct = NearlyEqual(a.x, b.x, absEpsilon, relEpsilon) &&
                  NearlyEqual(a.y, b.y, absEpsilon, relEpsilon) &&
                  NearlyEqual(a.z, b.z, absEpsilon, relEpsilon) &&
                  NearlyEqual(a.w, b.w, absEpsilon, relEpsilon);
    if (direct)
        return true;
    return NearlyEqual(a.x, -b.x, absEpsilon, relEpsilon) &&
           NearlyEqual(a.y, -b.y, absEpsilon, relEpsilon) &&
           NearlyEqual(a.z, -b.z, absEpsilon, relEpsilon) &&
           NearlyEqual(a.w, -b.w, absEpsilon, relEpsilon);
}

// ---------------------------------------------------------------------------
// Vector classification
// ---------------------------------------------------------------------------

[[nodiscard]] inline bool IsFinite(float2 v) {
    return IsFinite(v.x) && IsFinite(v.y);
}

[[nodiscard]] inline bool IsFinite(float3 v) {
    return IsFinite(v.x) && IsFinite(v.y) && IsFinite(v.z);
}

[[nodiscard]] inline bool IsFinite(float4 v) {
    return IsFinite(v.x) && IsFinite(v.y) && IsFinite(v.z) && IsFinite(v.w);
}

[[nodiscard]] inline bool IsFinite(Quat q) {
    return IsFinite(q.x) && IsFinite(q.y) && IsFinite(q.z) && IsFinite(q.w);
}

[[nodiscard]] inline bool IsFinite(const float3x3& matrix) {
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 3; ++row) {
            if (!IsFinite(matrix.m[column][row])) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] inline bool IsFinite(const float4x4& matrix) {
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            if (!IsFinite(matrix.m[column][row])) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] inline bool IsNormalized(float3 v, float epsilon = kEpsilon) {
    float len2 = LengthSquared(v);
    return NearlyEqual(len2, 1.0F, epsilon);
}

[[nodiscard]] inline bool IsNormalized(Quat q, float epsilon = kEpsilon) {
    float len2 = Dot(q, q);
    return NearlyEqual(len2, 1.0F, epsilon);
}

} // namespace duct::math
