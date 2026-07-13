#pragma once

#include "../error/result.h"
#include "constants.h"
#include "double2.h"
#include "double3.h"
#include "double4.h"
#include "elementary.h"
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

[[nodiscard]] inline bool IsNaN(float value) {
    return std::isnan(value);
}

[[nodiscard]] inline bool IsNaN(double value) {
    return std::isnan(value);
}

[[nodiscard]] inline bool IsInf(float value) {
    return std::isinf(value);
}

[[nodiscard]] inline bool IsInf(double value) {
    return std::isinf(value);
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
    return Acos(Clamp(value, -1.0F, 1.0F));
}

[[nodiscard]] inline float SafeSqrt(float value) {
    if (!IsFinite(value)) {
        return Sqrt(value);
    }
    return Sqrt(value > 0.0F ? value : 0.0F);
}

[[nodiscard]] inline float SafeRcp(float value, float fallback = 0.0F, float epsilon = kEpsilon) {
    if (!IsFinite(value) || value == 0.0F || Abs(value) <= epsilon) {
        return fallback;
    }
    return 1.0F / value;
}

[[nodiscard]] inline double SafeRcp(double value, double fallback = 0.0,
                                    double epsilon = kEpsilonD) {
    if (!IsFinite(value) || value == 0.0 || Abs(value) <= epsilon) {
        return fallback;
    }
    return 1.0 / value;
}

[[nodiscard]] inline float SafeDiv(float numerator, float denominator, float fallback = 0.0F,
                                   float epsilon = kEpsilon) {
    if (!IsFinite(denominator) || denominator == 0.0F || Abs(denominator) <= epsilon) {
        return fallback;
    }
    return numerator / denominator;
}

[[nodiscard]] inline double SafeDiv(double numerator, double denominator, double fallback = 0.0,
                                    double epsilon = kEpsilonD) {
    if (!IsFinite(denominator) || denominator == 0.0 || Abs(denominator) <= epsilon) {
        return fallback;
    }
    return numerator / denominator;
}

// ---------------------------------------------------------------------------
// Uniform epsilon comparison (absolute + relative)
// ---------------------------------------------------------------------------

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: (a, b, absEpsilon, relEpsilon)
// are semantically distinct; absEpsilon/relEpsilon have different default values and units
[[nodiscard]] constexpr bool NearlyEqual(float a, float b, float absEpsilon = kEpsilon,
                                         float relEpsilon = kEpsilon) {
    if (a == b) {
        return true;
    }
    if (a != a || b != b || Abs(a) == kInfinity || Abs(b) == kInfinity) {
        return false;
    }

    const float diff = a > b ? a - b : b - a;
    if (diff <= absEpsilon) {
        return true;
    }
    const float absA = Abs(a);
    const float absB = Abs(b);
    const float maxAbs = absA > absB ? absA : absB;
    return diff <= relEpsilon * maxAbs;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: same as float overload; double
// absEpsilon/relEpsilon are semantically distinct epsilon roles
[[nodiscard]] constexpr bool NearlyEqual(double a, double b, double absEpsilon = kEpsilonD,
                                         double relEpsilon = kEpsilonD) {
    if (a == b) {
        return true;
    }
    if (a != a || b != b || Abs(a) == kInfinityD || Abs(b) == kInfinityD) {
        return false;
    }

    const double diff = a > b ? a - b : b - a;
    if (diff <= absEpsilon) {
        return true;
    }
    const double absA = Abs(a);
    const double absB = Abs(b);
    const double maxAbs = absA > absB ? absA : absB;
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

[[nodiscard]] constexpr bool NearlyEqual(double2 a, double2 b, double absEpsilon = kEpsilonD,
                                         double relEpsilon = kEpsilonD) {
    return NearlyEqual(a.x, b.x, absEpsilon, relEpsilon) &&
           NearlyEqual(a.y, b.y, absEpsilon, relEpsilon);
}

[[nodiscard]] constexpr bool NearlyEqual(double3 a, double3 b, double absEpsilon = kEpsilonD,
                                         double relEpsilon = kEpsilonD) {
    return NearlyEqual(a.x, b.x, absEpsilon, relEpsilon) &&
           NearlyEqual(a.y, b.y, absEpsilon, relEpsilon) &&
           NearlyEqual(a.z, b.z, absEpsilon, relEpsilon);
}

[[nodiscard]] constexpr bool NearlyEqual(double4 a, double4 b, double absEpsilon = kEpsilonD,
                                         double relEpsilon = kEpsilonD) {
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

[[nodiscard]] inline bool IsFinite(double2 v) {
    return IsFinite(v.x) && IsFinite(v.y);
}

[[nodiscard]] inline bool IsFinite(double3 v) {
    return IsFinite(v.x) && IsFinite(v.y) && IsFinite(v.z);
}

[[nodiscard]] inline bool IsFinite(double4 v) {
    return IsFinite(v.x) && IsFinite(v.y) && IsFinite(v.z) && IsFinite(v.w);
}

[[nodiscard]] inline bool IsFinite(Quat q) {
    return IsFinite(q.x) && IsFinite(q.y) && IsFinite(q.z) && IsFinite(q.w);
}

[[nodiscard]] inline bool IsNaN(float2 v) {
    return IsNaN(v.x) || IsNaN(v.y);
}

[[nodiscard]] inline bool IsNaN(float3 v) {
    return IsNaN(v.x) || IsNaN(v.y) || IsNaN(v.z);
}

[[nodiscard]] inline bool IsNaN(float4 v) {
    return IsNaN(v.x) || IsNaN(v.y) || IsNaN(v.z) || IsNaN(v.w);
}

[[nodiscard]] inline bool IsNaN(double2 v) {
    return IsNaN(v.x) || IsNaN(v.y);
}

[[nodiscard]] inline bool IsNaN(double3 v) {
    return IsNaN(v.x) || IsNaN(v.y) || IsNaN(v.z);
}

[[nodiscard]] inline bool IsNaN(double4 v) {
    return IsNaN(v.x) || IsNaN(v.y) || IsNaN(v.z) || IsNaN(v.w);
}

[[nodiscard]] inline bool IsNaN(Quat q) {
    return IsNaN(q.x) || IsNaN(q.y) || IsNaN(q.z) || IsNaN(q.w);
}

[[nodiscard]] inline bool IsInf(float2 v) {
    return IsInf(v.x) || IsInf(v.y);
}

[[nodiscard]] inline bool IsInf(float3 v) {
    return IsInf(v.x) || IsInf(v.y) || IsInf(v.z);
}

[[nodiscard]] inline bool IsInf(float4 v) {
    return IsInf(v.x) || IsInf(v.y) || IsInf(v.z) || IsInf(v.w);
}

[[nodiscard]] inline bool IsInf(double2 v) {
    return IsInf(v.x) || IsInf(v.y);
}

[[nodiscard]] inline bool IsInf(double3 v) {
    return IsInf(v.x) || IsInf(v.y) || IsInf(v.z);
}

[[nodiscard]] inline bool IsInf(double4 v) {
    return IsInf(v.x) || IsInf(v.y) || IsInf(v.z) || IsInf(v.w);
}

[[nodiscard]] inline bool IsInf(Quat q) {
    return IsInf(q.x) || IsInf(q.y) || IsInf(q.z) || IsInf(q.w);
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

[[nodiscard]] inline bool IsNaN(const float3x3& matrix) {
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 3; ++row) {
            if (IsNaN(matrix.m[column][row])) {
                return true;
            }
        }
    }
    return false;
}

[[nodiscard]] inline bool IsNaN(const float4x4& matrix) {
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            if (IsNaN(matrix.m[column][row])) {
                return true;
            }
        }
    }
    return false;
}

[[nodiscard]] inline bool IsInf(const float3x3& matrix) {
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 3; ++row) {
            if (IsInf(matrix.m[column][row])) {
                return true;
            }
        }
    }
    return false;
}

[[nodiscard]] inline bool IsInf(const float4x4& matrix) {
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            if (IsInf(matrix.m[column][row])) {
                return true;
            }
        }
    }
    return false;
}

[[nodiscard]] inline bool IsNormalized(float3 v, float epsilon = kEpsilon) {
    float len2 = LengthSquared(v);
    return NearlyEqual(len2, 1.0F, epsilon);
}

[[nodiscard]] inline bool IsNormalized(Quat q, float epsilon = kEpsilon) {
    float len2 = Dot(q, q);
    return NearlyEqual(len2, 1.0F, epsilon);
}

[[nodiscard]] inline float2 NormalizeOr(float2 value, float2 fallback, float epsilon = kEpsilon) {
    const float length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return fallback;
    }
    return value / length;
}

[[nodiscard]] inline float3 NormalizeOr(float3 value, float3 fallback, float epsilon = kEpsilon) {
    const float length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return fallback;
    }
    return value / length;
}

[[nodiscard]] inline float4 NormalizeOr(float4 value, float4 fallback, float epsilon = kEpsilon) {
    const float length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return fallback;
    }
    return value / length;
}

[[nodiscard]] inline double2 NormalizeOr(double2 value, double2 fallback,
                                         double epsilon = kEpsilonD) {
    const double length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return fallback;
    }
    return value / length;
}

[[nodiscard]] inline double3 NormalizeOr(double3 value, double3 fallback,
                                         double epsilon = kEpsilonD) {
    const double length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return fallback;
    }
    return value / length;
}

[[nodiscard]] inline double4 NormalizeOr(double4 value, double4 fallback,
                                         double epsilon = kEpsilonD) {
    const double length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return fallback;
    }
    return value / length;
}

[[nodiscard]] inline Result<float2> TryNormalize(float2 value, float epsilon = kEpsilon) {
    const float length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return Result<float2>::Err(ErrorCode::InvalidData, "Cannot normalize degenerate float2",
                                   duct::ErrorSubsystem::Core);
    }
    return Result<float2>::Ok(value / length);
}

[[nodiscard]] inline Result<float3> TryNormalize(float3 value, float epsilon = kEpsilon) {
    const float length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return Result<float3>::Err(ErrorCode::InvalidData, "Cannot normalize degenerate float3",
                                   duct::ErrorSubsystem::Core);
    }
    return Result<float3>::Ok(value / length);
}

[[nodiscard]] inline Result<float4> TryNormalize(float4 value, float epsilon = kEpsilon) {
    const float length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return Result<float4>::Err(ErrorCode::InvalidData, "Cannot normalize degenerate float4",
                                   duct::ErrorSubsystem::Core);
    }
    return Result<float4>::Ok(value / length);
}

[[nodiscard]] inline Result<double2> TryNormalize(double2 value, double epsilon = kEpsilonD) {
    const double length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return Result<double2>::Err(ErrorCode::InvalidData, "Cannot normalize degenerate double2",
                                    duct::ErrorSubsystem::Core);
    }
    return Result<double2>::Ok(value / length);
}

[[nodiscard]] inline Result<double3> TryNormalize(double3 value, double epsilon = kEpsilonD) {
    const double length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return Result<double3>::Err(ErrorCode::InvalidData, "Cannot normalize degenerate double3",
                                    duct::ErrorSubsystem::Core);
    }
    return Result<double3>::Ok(value / length);
}

[[nodiscard]] inline Result<double4> TryNormalize(double4 value, double epsilon = kEpsilonD) {
    const double length = Length(value);
    if (!IsFinite(value) || !IsFinite(length) || length <= epsilon) {
        return Result<double4>::Err(ErrorCode::InvalidData, "Cannot normalize degenerate double4",
                                    duct::ErrorSubsystem::Core);
    }
    return Result<double4>::Ok(value / length);
}

} // namespace duct::math
