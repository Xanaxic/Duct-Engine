#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>
#include <limits>

int main() {
    using duct::ErrorCode;
    using duct::math::double2;
    using duct::math::double3;
    using duct::math::double4;
    using duct::math::float2;
    using duct::math::float3;
    using duct::math::float3x3;
    using duct::math::float4;
    using duct::math::float4x4;
    using duct::math::IsFinite;
    using duct::math::IsInf;
    using duct::math::IsNaN;
    using duct::math::IsNormalized;
    using duct::math::NearlyEqual;
    using duct::math::NormalizeOr;
    using duct::math::Quat;
    using duct::math::SafeAcos;
    using duct::math::SafeDiv;
    using duct::math::SafeRcp;
    using duct::math::SafeSqrt;
    using duct::math::Saturate;
    using duct::math::TryNormalize;

    // --- NearlyEqual (scalar) ---
    assert(NearlyEqual(1.0F, 1.0F));
    assert(NearlyEqual(0.0F, 0.0F));
    assert(!NearlyEqual(1.0F, 2.0F));
    // Very close values
    assert(NearlyEqual(1.0F, 1.0F + 1e-7F));
    // Zero vs epsilon
    assert(NearlyEqual(0.0F, 1e-7F));
    assert(!NearlyEqual(0.0F, 0.1F));
    // Relative comparison for large values
    assert(NearlyEqual(1000.0F, 1000.1F, 1e-6F, 1e-3F));
    assert(!NearlyEqual(1000.0F, 1001.0F, 1e-6F, 1e-4F));
    assert(NearlyEqual(-1000.0F, -1000.1F, 1e-6F, 1e-3F));
    assert(NearlyEqual(std::numeric_limits<float>::infinity(),
                       std::numeric_limits<float>::infinity()));
    assert(NearlyEqual(-std::numeric_limits<float>::infinity(),
                       -std::numeric_limits<float>::infinity()));
    assert(!NearlyEqual(std::numeric_limits<float>::infinity(), 1.0F));
    assert(!NearlyEqual(std::numeric_limits<float>::quiet_NaN(),
                        std::numeric_limits<float>::quiet_NaN()));

    // --- NearlyEqual (double) ---
    assert(NearlyEqual(1.0, 1.0));
    assert(!NearlyEqual(1.0, 1.0 + 1e-5));
    assert(NearlyEqual(1.0, 1.0 + 1e-13));
    assert(NearlyEqual(std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::infinity()));
    assert(NearlyEqual(-std::numeric_limits<double>::infinity(),
                       -std::numeric_limits<double>::infinity()));
    assert(!NearlyEqual(std::numeric_limits<double>::infinity(), 1.0));
    assert(!NearlyEqual(std::numeric_limits<double>::quiet_NaN(),
                        std::numeric_limits<double>::quiet_NaN()));

    // --- NearlyEqual (vector) ---
    assert(NearlyEqual(float2{1, 2}, float2{1, 2}));
    assert(!NearlyEqual(float2{1, 2}, float2{1, 3}));
    assert(NearlyEqual(float3{1, 2, 3}, float3{1, 2, 3}));
    assert(!NearlyEqual(float3{1, 2, 3}, float3{1, 2, 4}));
    assert(NearlyEqual(float4{1, 2, 3, 4}, float4{1, 2, 3, 4}));
    assert(NearlyEqual(double2{1.0, 2.0}, double2{1.0, 2.0 + 1e-13}));
    assert(NearlyEqual(double3{1.0, 2.0, 3.0}, double3{1.0, 2.0, 3.0}));
    assert(!NearlyEqual(double4{1.0, 2.0, 3.0, 4.0}, double4{1.0, 2.0, 3.0, 4.1}));

    // --- NearlyEqual (matrix) ---
    float3x3 m3a = float3x3::Identity();
    float3x3 m3b = float3x3::Identity();
    assert(NearlyEqual(m3a, m3b));
    m3b.m[0][0] += 0.1F;
    assert(!NearlyEqual(m3a, m3b));

    float4x4 m4a = float4x4::Identity();
    float4x4 m4b = float4x4::Identity();
    assert(NearlyEqual(m4a, m4b));
    m4b.m[2][1] += 0.5F;
    assert(!NearlyEqual(m4a, m4b));

    // --- NearlyEqual (quaternion — antipodal equivalence) ---
    Quat q1 = Quat::Identity();
    Quat q2 = -q1;
    assert(NearlyEqual(q1, q2)); // q and -q represent same rotation

    Quat q3 = Quat::FromAxisAngle(float3{0, 1, 0}, 1.0F);
    assert(!NearlyEqual(q1, q3));

    // --- Saturate ---
    assert(Saturate(0.5F) == 0.5F);
    assert(Saturate(1.5F) == 1.0F);
    assert(Saturate(-0.5F) == 0.0F);
    assert(Saturate(0.0F) == 0.0F);
    assert(Saturate(1.0F) == 1.0F);

    // --- SafeAcos ---
    float acosInRange = SafeAcos(0.0F);
    assert(acosInRange > 0.0F);
    assert(std::abs(SafeAcos(1.0F) - 0.0F) < 1e-6F);
    assert(std::abs(SafeAcos(-1.0F) - duct::math::kPi) < 1e-6F);
    assert(std::abs(SafeAcos(-0.5F) - (2.0F * duct::math::kPi / 3.0F)) < 1e-5F);
    float acosClamped = SafeAcos(2.0F);
    assert(acosClamped == 0.0F); // acos(1) = 0
    float acosNegClamped = SafeAcos(-2.0F);
    assert(std::abs(acosNegClamped - duct::math::kPi) < 1e-6F);

    // --- SafeSqrt ---
    assert(SafeSqrt(4.0F) == 2.0F);
    assert(SafeSqrt(0.0F) == 0.0F);
    assert(SafeSqrt(-1.0F) == 0.0F); // clamped to 0
    assert(std::isnan(SafeSqrt(std::numeric_limits<float>::quiet_NaN())));
    assert(std::isnan(SafeSqrt(-std::numeric_limits<float>::infinity())));

    // --- Explicit safe division helpers ---
    assert(SafeRcp(4.0F) == 0.25F);
    assert(SafeRcp(0.0F, 7.0F) == 7.0F);
    assert(SafeRcp(std::numeric_limits<float>::infinity(), 7.0F) == 7.0F);
    assert(SafeDiv(10.0F, 2.0F) == 5.0F);
    assert(SafeDiv(10.0F, 0.0F, -1.0F) == -1.0F);
    assert(SafeDiv(10.0, 2.0) == 5.0);
    assert(SafeDiv(10.0, 0.0, -2.0) == -2.0);

    // --- IsFinite ---
    assert(IsFinite(1.0F));
    assert(IsFinite(0.0F));
    assert(IsFinite(-1.0F));
    assert(!IsFinite(std::numeric_limits<float>::infinity()));
    assert(!IsFinite(-std::numeric_limits<float>::infinity()));
    assert(!IsFinite(std::numeric_limits<float>::quiet_NaN()));

    assert(IsFinite(float2{1, 2}));
    assert(!IsFinite(float2{std::numeric_limits<float>::infinity(), 0}));

    assert(IsFinite(float3{1, 2, 3}));
    assert(!IsFinite(float3{0, std::numeric_limits<float>::quiet_NaN(), 0}));

    assert(IsFinite(float4{1, 2, 3, 4}));
    assert(IsFinite(double2{1.0, 2.0}));
    assert(!IsFinite(double2{1.0, std::numeric_limits<double>::quiet_NaN()}));
    assert(IsFinite(double3{1.0, 2.0, 3.0}));
    assert(!IsFinite(double4{1.0, 2.0, 3.0, std::numeric_limits<double>::infinity()}));

    assert(IsNaN(std::numeric_limits<float>::quiet_NaN()));
    assert(IsNaN(float3{0, std::numeric_limits<float>::quiet_NaN(), 0}));
    assert(IsNaN(double4{0.0, 1.0, std::numeric_limits<double>::quiet_NaN(), 2.0}));
    assert(!IsNaN(float4{1, 2, 3, 4}));

    assert(IsInf(std::numeric_limits<float>::infinity()));
    assert(IsInf(float2{std::numeric_limits<float>::infinity(), 0}));
    assert(IsInf(double3{0.0, -std::numeric_limits<double>::infinity(), 0.0}));
    assert(!IsInf(float3{1, 2, 3}));

    assert(IsFinite(Quat::Identity()));
    assert(!IsFinite(Quat{0, 0, std::numeric_limits<float>::infinity(), 1}));
    assert(IsInf(Quat{0, 0, std::numeric_limits<float>::infinity(), 1}));
    assert(IsNaN(Quat{0, std::numeric_limits<float>::quiet_NaN(), 0, 1}));

    assert(IsFinite(float3x3::Identity()));
    m3a.m[1][2] = std::numeric_limits<float>::quiet_NaN();
    assert(!IsFinite(m3a));
    assert(IsNaN(m3a));

    assert(IsFinite(float4x4::Identity()));
    m4a.m[2][3] = std::numeric_limits<float>::infinity();
    assert(!IsFinite(m4a));
    assert(IsInf(m4a));

    // --- IsNormalized ---
    assert(IsNormalized(float3{1, 0, 0}));
    assert(IsNormalized(float3{0, 1, 0}));
    assert(!IsNormalized(float3{2, 0, 0}));
    assert(!IsNormalized(float3{0, 0, 0}));

    assert(IsNormalized(Quat::Identity()));
    assert(!IsNormalized(Quat{2, 0, 0, 0}));

    // --- Explicit normalization choices ---
    assert((NormalizeOr(float3{0, 0, 0}, float3{0, 1, 0}) == float3{0, 1, 0}));
    assert(NearlyEqual(NormalizeOr(float3{0, 3, 0}, float3{1, 0, 0}), float3{0, 1, 0}));
    assert((NormalizeOr(double2{0.0, 0.0}, double2{1.0, 0.0}) == double2{1.0, 0.0}));

    auto normalized = TryNormalize(float3{0, 0, 5});
    assert(normalized.IsOk());
    assert(NearlyEqual(normalized.Unwrap(), float3{0, 0, 1}));

    auto zeroNormalize = TryNormalize(float3{0, 0, 0});
    assert(zeroNormalize.IsErr());
    assert(zeroNormalize.GetError() == ErrorCode::InvalidData);

    auto nonFiniteNormalize =
        TryNormalize(double3{1.0, std::numeric_limits<double>::quiet_NaN(), 0.0});
    assert(nonFiniteNormalize.IsErr());
    assert(nonFiniteNormalize.GetError() == ErrorCode::InvalidData);

    const double huge = std::numeric_limits<double>::max();
    assert(
        (NormalizeOr(double3{huge, huge, huge}, double3{0.0, 1.0, 0.0}) == double3{0.0, 1.0, 0.0}));
    auto overflowNormalize = TryNormalize(double3{huge, huge, huge});
    assert(overflowNormalize.IsErr());
    assert(overflowNormalize.GetError() == ErrorCode::InvalidData);

    return 0;
}
