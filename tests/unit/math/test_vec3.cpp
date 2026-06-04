#include "engine/core/math/math.h"

#include <gtest/gtest.h>

static bool AlmostEqual(float a, float b) {
    return std::abs(a - b) < 1.0e-5F;
}

TEST(Vec3, CoversBehavior) {
    using duct::math::Abs;
    using duct::math::AngleBetween;
    using duct::math::Ceil;
    using duct::math::Clamp;
    using duct::math::Cross;
    using duct::math::Distance;
    using duct::math::DistanceSquared;
    using duct::math::Dot;
    using duct::math::float3;
    using duct::math::Floor;
    using duct::math::kHalfPi;
    using duct::math::LengthSquared;
    using duct::math::Lerp;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::Normalize;
    using duct::math::Reflect;
    using duct::math::Refract;
    using duct::math::Round;

    const float3 xAxis{1.0F, 0.0F, 0.0F};
    const float3 yAxis{0.0F, 1.0F, 0.0F};
    const float3 zAxis = Cross(xAxis, yAxis);
    EXPECT_TRUE(zAxis.x == 0.0F && zAxis.y == 0.0F && zAxis.z == 1.0F);

    EXPECT_TRUE(Dot(xAxis, yAxis) == 0.0F);

    const float3 normalized = Normalize(float3{0.0F, 3.0F, 0.0F});
    EXPECT_TRUE(normalized.x == 0.0F && normalized.y == 1.0F && normalized.z == 0.0F);

    const float3 reflected = Reflect(float3{1.0F, -1.0F, 0.0F}, float3{0.0F, 1.0F, 0.0F});
    EXPECT_TRUE(reflected.x == 1.0F && reflected.y == 1.0F && reflected.z == 0.0F);

    const float3 lerped = Lerp(float3{0.0F, 0.0F, 0.0F}, float3{2.0F, 4.0F, 6.0F}, 0.5F);
    EXPECT_TRUE(lerped.x == 1.0F && lerped.y == 2.0F && lerped.z == 3.0F);

    // Unary negation
    const float3 neg = -float3{1.0F, -2.0F, 3.0F};
    EXPECT_TRUE(neg.x == -1.0F && neg.y == 2.0F && neg.z == -3.0F);

    // Equality
    EXPECT_TRUE((float3{1.0F, 2.0F, 3.0F} == float3{1.0F, 2.0F, 3.0F}));
    EXPECT_TRUE((float3{1.0F, 2.0F, 3.0F} != float3{1.0F, 2.0F, 4.0F}));
    EXPECT_TRUE((!(float3{1.0F, 2.0F, 3.0F} != float3{1.0F, 2.0F, 3.0F})));

    // Compound assignment
    float3 v{1.0F, 2.0F, 3.0F};
    v += float3{4.0F, 5.0F, 6.0F};
    EXPECT_TRUE((v == float3{5.0F, 7.0F, 9.0F}));

    v -= float3{1.0F, 1.0F, 1.0F};
    EXPECT_TRUE((v == float3{4.0F, 6.0F, 8.0F}));

    v *= 2.0F;
    EXPECT_TRUE((v == float3{8.0F, 12.0F, 16.0F}));

    v /= 2.0F;
    EXPECT_TRUE((v == float3{4.0F, 6.0F, 8.0F}));

    // LengthSquared
    EXPECT_TRUE(LengthSquared(float3{1.0F, 2.0F, 2.0F}) == 9.0F);

    // Distance
    EXPECT_TRUE(AlmostEqual(Distance(float3{0, 0, 0}, float3{1, 2, 2}), 3.0F));

    // DistanceSquared
    EXPECT_TRUE(DistanceSquared(float3{0, 0, 0}, float3{1, 2, 2}) == 9.0F);

    // Min / Max
    EXPECT_TRUE((Min(float3{1, 5, 3}, float3{3, 2, 4}) == float3{1, 2, 3}));
    EXPECT_TRUE((Max(float3{1, 5, 3}, float3{3, 2, 4}) == float3{3, 5, 4}));

    // Clamp
    EXPECT_TRUE((Clamp(float3{0, 10, 5}, float3{2, 2, 2}, float3{5, 5, 5}) == float3{2, 5, 5}));

    // Abs
    EXPECT_TRUE((Abs(float3{-1, 2, -3}) == float3{1, 2, 3}));

    // Floor / Ceil / Round
    EXPECT_TRUE((Floor(float3{1.7F, -1.2F, 2.5F}) == float3{1.0F, -2.0F, 2.0F}));
    EXPECT_TRUE((Ceil(float3{1.7F, -1.2F, 2.5F}) == float3{2.0F, -1.0F, 3.0F}));
    EXPECT_TRUE((Round(float3{1.7F, 1.2F, 1.5F}) == float3{2.0F, 1.0F, 2.0F}));

    // Refract entering denser medium (air->glass, eta = 0.667)
    float3 result;
    bool ok = Refract(Normalize(float3{1, -1, 0}), float3{0, 1, 0}, 0.667F, result);
    EXPECT_TRUE(ok);
    // Total internal reflection (from glass to air at grazing angle)
    ok = Refract(Normalize(float3{0.9F, -1.0F, 0}), float3{0, 1, 0}, 1.5F, result);
    EXPECT_TRUE(!ok);

    // AngleBetween
    float angle = AngleBetween(float3{1, 0, 0}, float3{0, 1, 0});
    EXPECT_TRUE(AlmostEqual(angle, kHalfPi));
}
