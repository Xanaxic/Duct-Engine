#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>
#include <limits>

TEST(Epsilon, CoversBehavior) {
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
    EXPECT_TRUE(NearlyEqual(1.0F, 1.0F));
    EXPECT_TRUE(NearlyEqual(0.0F, 0.0F));
    EXPECT_TRUE(!NearlyEqual(1.0F, 2.0F));
    // Very close values
    EXPECT_TRUE(NearlyEqual(1.0F, 1.0F + 1e-7F));
    // Zero vs epsilon
    EXPECT_TRUE(NearlyEqual(0.0F, 1e-7F));
    EXPECT_TRUE(!NearlyEqual(0.0F, 0.1F));
    // Relative comparison for large values
    EXPECT_TRUE(NearlyEqual(1000.0F, 1000.1F, 1e-6F, 1e-3F));
    EXPECT_TRUE(!NearlyEqual(1000.0F, 1001.0F, 1e-6F, 1e-4F));
    EXPECT_TRUE(NearlyEqual(-1000.0F, -1000.1F, 1e-6F, 1e-3F));
    EXPECT_TRUE(NearlyEqual(std::numeric_limits<float>::infinity(),
                            std::numeric_limits<float>::infinity()));
    EXPECT_TRUE(NearlyEqual(-std::numeric_limits<float>::infinity(),
                            -std::numeric_limits<float>::infinity()));
    EXPECT_TRUE(!NearlyEqual(std::numeric_limits<float>::infinity(), 1.0F));
    EXPECT_TRUE(!NearlyEqual(std::numeric_limits<float>::quiet_NaN(),
                             std::numeric_limits<float>::quiet_NaN()));

    // --- NearlyEqual (double) ---
    EXPECT_TRUE(NearlyEqual(1.0, 1.0));
    EXPECT_TRUE(!NearlyEqual(1.0, 1.0 + 1e-5));
    EXPECT_TRUE(NearlyEqual(1.0, 1.0 + 1e-13));
    EXPECT_TRUE(NearlyEqual(std::numeric_limits<double>::infinity(),
                            std::numeric_limits<double>::infinity()));
    EXPECT_TRUE(NearlyEqual(-std::numeric_limits<double>::infinity(),
                            -std::numeric_limits<double>::infinity()));
    EXPECT_TRUE(!NearlyEqual(std::numeric_limits<double>::infinity(), 1.0));
    EXPECT_TRUE(!NearlyEqual(std::numeric_limits<double>::quiet_NaN(),
                             std::numeric_limits<double>::quiet_NaN()));

    // --- NearlyEqual (vector) ---
    EXPECT_TRUE(NearlyEqual(float2{1, 2}, float2{1, 2}));
    EXPECT_TRUE(!NearlyEqual(float2{1, 2}, float2{1, 3}));
    EXPECT_TRUE(NearlyEqual(float3{1, 2, 3}, float3{1, 2, 3}));
    EXPECT_TRUE(!NearlyEqual(float3{1, 2, 3}, float3{1, 2, 4}));
    EXPECT_TRUE(NearlyEqual(float4{1, 2, 3, 4}, float4{1, 2, 3, 4}));
    EXPECT_TRUE(NearlyEqual(double2{1.0, 2.0}, double2{1.0, 2.0 + 1e-13}));
    EXPECT_TRUE(NearlyEqual(double3{1.0, 2.0, 3.0}, double3{1.0, 2.0, 3.0}));
    EXPECT_TRUE(!NearlyEqual(double4{1.0, 2.0, 3.0, 4.0}, double4{1.0, 2.0, 3.0, 4.1}));

    // --- NearlyEqual (matrix) ---
    float3x3 m3a = float3x3::Identity();
    float3x3 m3b = float3x3::Identity();
    EXPECT_TRUE(NearlyEqual(m3a, m3b));
    m3b.m[0][0] += 0.1F;
    EXPECT_TRUE(!NearlyEqual(m3a, m3b));

    float4x4 m4a = float4x4::Identity();
    float4x4 m4b = float4x4::Identity();
    EXPECT_TRUE(NearlyEqual(m4a, m4b));
    m4b.m[2][1] += 0.5F;
    EXPECT_TRUE(!NearlyEqual(m4a, m4b));

    // --- NearlyEqual (quaternion — antipodal equivalence) ---
    Quat q1 = Quat::Identity();
    Quat q2 = -q1;
    EXPECT_TRUE(NearlyEqual(q1, q2)); // q and -q represent same rotation

    Quat q3 = Quat::FromAxisAngle(float3{0, 1, 0}, 1.0F);
    EXPECT_TRUE(!NearlyEqual(q1, q3));

    // --- Saturate ---
    EXPECT_TRUE(Saturate(0.5F) == 0.5F);
    EXPECT_TRUE(Saturate(1.5F) == 1.0F);
    EXPECT_TRUE(Saturate(-0.5F) == 0.0F);
    EXPECT_TRUE(Saturate(0.0F) == 0.0F);
    EXPECT_TRUE(Saturate(1.0F) == 1.0F);

    // --- SafeAcos ---
    float acosInRange = SafeAcos(0.0F);
    EXPECT_TRUE(acosInRange > 0.0F);
    EXPECT_TRUE(std::abs(SafeAcos(1.0F) - 0.0F) < 1e-6F);
    EXPECT_TRUE(std::abs(SafeAcos(-1.0F) - duct::math::kPi) < 1e-6F);
    EXPECT_TRUE(std::abs(SafeAcos(-0.5F) - (2.0F * duct::math::kPi / 3.0F)) < 1e-5F);
    float acosClamped = SafeAcos(2.0F);
    EXPECT_TRUE(acosClamped == 0.0F); // acos(1) = 0
    float acosNegClamped = SafeAcos(-2.0F);
    EXPECT_TRUE(std::abs(acosNegClamped - duct::math::kPi) < 1e-6F);

    // --- SafeSqrt ---
    EXPECT_TRUE(SafeSqrt(4.0F) == 2.0F);
    EXPECT_TRUE(SafeSqrt(0.0F) == 0.0F);
    EXPECT_TRUE(SafeSqrt(-1.0F) == 0.0F); // clamped to 0
    EXPECT_TRUE(std::isnan(SafeSqrt(std::numeric_limits<float>::quiet_NaN())));
    EXPECT_TRUE(std::isnan(SafeSqrt(-std::numeric_limits<float>::infinity())));

    // --- Explicit safe division helpers ---
    EXPECT_TRUE(SafeRcp(4.0F) == 0.25F);
    EXPECT_TRUE(SafeRcp(0.0F, 7.0F) == 7.0F);
    EXPECT_TRUE(SafeRcp(0.0F, 7.0F, -1.0F) == 7.0F);
    EXPECT_TRUE(SafeRcp(0.0, 7.0, std::numeric_limits<double>::quiet_NaN()) == 7.0);
    EXPECT_TRUE(SafeRcp(std::numeric_limits<float>::infinity(), 7.0F) == 7.0F);
    EXPECT_TRUE(SafeDiv(10.0F, 2.0F) == 5.0F);
    EXPECT_TRUE(SafeDiv(10.0F, 0.0F, -1.0F) == -1.0F);
    EXPECT_TRUE(SafeDiv(10.0F, 0.0F, -1.0F, -1.0F) == -1.0F);
    EXPECT_TRUE(SafeDiv(10.0, 2.0) == 5.0);
    EXPECT_TRUE(SafeDiv(10.0, 0.0, -2.0) == -2.0);
    EXPECT_TRUE(SafeDiv(10.0, 0.0, -2.0, std::numeric_limits<double>::quiet_NaN()) == -2.0);

    // --- IsFinite ---
    EXPECT_TRUE(IsFinite(1.0F));
    EXPECT_TRUE(IsFinite(0.0F));
    EXPECT_TRUE(IsFinite(-1.0F));
    EXPECT_TRUE(!IsFinite(std::numeric_limits<float>::infinity()));
    EXPECT_TRUE(!IsFinite(-std::numeric_limits<float>::infinity()));
    EXPECT_TRUE(!IsFinite(std::numeric_limits<float>::quiet_NaN()));

    EXPECT_TRUE(IsFinite(float2{1, 2}));
    EXPECT_TRUE(!IsFinite(float2{std::numeric_limits<float>::infinity(), 0}));

    EXPECT_TRUE(IsFinite(float3{1, 2, 3}));
    EXPECT_TRUE(!IsFinite(float3{0, std::numeric_limits<float>::quiet_NaN(), 0}));

    EXPECT_TRUE(IsFinite(float4{1, 2, 3, 4}));
    EXPECT_TRUE(IsFinite(double2{1.0, 2.0}));
    EXPECT_TRUE(!IsFinite(double2{1.0, std::numeric_limits<double>::quiet_NaN()}));
    EXPECT_TRUE(IsFinite(double3{1.0, 2.0, 3.0}));
    EXPECT_TRUE(!IsFinite(double4{1.0, 2.0, 3.0, std::numeric_limits<double>::infinity()}));

    EXPECT_TRUE(IsNaN(std::numeric_limits<float>::quiet_NaN()));
    EXPECT_TRUE(IsNaN(float3{0, std::numeric_limits<float>::quiet_NaN(), 0}));
    EXPECT_TRUE(IsNaN(double4{0.0, 1.0, std::numeric_limits<double>::quiet_NaN(), 2.0}));
    EXPECT_TRUE(!IsNaN(float4{1, 2, 3, 4}));

    EXPECT_TRUE(IsInf(std::numeric_limits<float>::infinity()));
    EXPECT_TRUE(IsInf(float2{std::numeric_limits<float>::infinity(), 0}));
    EXPECT_TRUE(IsInf(double3{0.0, -std::numeric_limits<double>::infinity(), 0.0}));
    EXPECT_TRUE(!IsInf(float3{1, 2, 3}));

    EXPECT_TRUE(IsFinite(Quat::Identity()));
    EXPECT_TRUE(!IsFinite(Quat{0, 0, std::numeric_limits<float>::infinity(), 1}));
    EXPECT_TRUE(IsInf(Quat{0, 0, std::numeric_limits<float>::infinity(), 1}));
    EXPECT_TRUE(IsNaN(Quat{0, std::numeric_limits<float>::quiet_NaN(), 0, 1}));

    EXPECT_TRUE(IsFinite(float3x3::Identity()));
    m3a.m[1][2] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_TRUE(!IsFinite(m3a));
    EXPECT_TRUE(IsNaN(m3a));

    EXPECT_TRUE(IsFinite(float4x4::Identity()));
    m4a.m[2][3] = std::numeric_limits<float>::infinity();
    EXPECT_TRUE(!IsFinite(m4a));
    EXPECT_TRUE(IsInf(m4a));

    // --- IsNormalized ---
    EXPECT_TRUE(IsNormalized(float3{1, 0, 0}));
    EXPECT_TRUE(IsNormalized(float3{0, 1, 0}));
    EXPECT_TRUE(!IsNormalized(float3{2, 0, 0}));
    EXPECT_TRUE(!IsNormalized(float3{0, 0, 0}));

    EXPECT_TRUE(IsNormalized(Quat::Identity()));
    EXPECT_TRUE(!IsNormalized(Quat{2, 0, 0, 0}));

    // --- Explicit normalization choices ---
    EXPECT_TRUE((NormalizeOr(float3{0, 0, 0}, float3{0, 1, 0}) == float3{0, 1, 0}));
    EXPECT_TRUE(NearlyEqual(NormalizeOr(float3{0, 3, 0}, float3{1, 0, 0}), float3{0, 1, 0}));
    EXPECT_TRUE((NormalizeOr(double2{0.0, 0.0}, double2{1.0, 0.0}) == double2{1.0, 0.0}));

    auto normalized = TryNormalize(float3{0, 0, 5});
    ASSERT_TRUE(normalized.IsOk());
    EXPECT_TRUE(NearlyEqual(normalized.Unwrap(), float3{0, 0, 1}));

    auto zeroNormalize = TryNormalize(float3{0, 0, 0});
    ASSERT_TRUE(zeroNormalize.IsErr());
    EXPECT_TRUE(zeroNormalize.GetError().Code() == ErrorCode::InvalidData);

    auto nonFiniteNormalize =
        TryNormalize(double3{1.0, std::numeric_limits<double>::quiet_NaN(), 0.0});
    ASSERT_TRUE(nonFiniteNormalize.IsErr());
    EXPECT_TRUE(nonFiniteNormalize.GetError().Code() == ErrorCode::InvalidData);

    const double huge = std::numeric_limits<double>::max();
    EXPECT_TRUE(
        (NormalizeOr(double3{huge, huge, huge}, double3{0.0, 1.0, 0.0}) == double3{0.0, 1.0, 0.0}));
    auto overflowNormalize = TryNormalize(double3{huge, huge, huge});
    ASSERT_TRUE(overflowNormalize.IsErr());
    EXPECT_TRUE(overflowNormalize.GetError().Code() == ErrorCode::InvalidData);
}
