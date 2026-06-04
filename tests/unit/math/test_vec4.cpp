#include "engine/core/math/math.h"

#include <gtest/gtest.h>

static bool AlmostEqual(float a, float b) {
    return std::abs(a - b) < 1.0e-5F;
}

TEST(Vec4, CoversBehavior) {
    using duct::math::Abs;
    using duct::math::Ceil;
    using duct::math::Clamp;
    using duct::math::Distance;
    using duct::math::DistanceSquared;
    using duct::math::Dot;
    using duct::math::float4;
    using duct::math::Floor;
    using duct::math::LengthSquared;
    using duct::math::Lerp;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::Normalize;
    using duct::math::Round;

    const float4 a{1.0F, 2.0F, 3.0F, 4.0F};
    const float4 b{2.0F, 3.0F, 4.0F, 5.0F};

    const float4 sum = a + b;
    EXPECT_TRUE(sum.x == 3.0F && sum.y == 5.0F && sum.z == 7.0F && sum.w == 9.0F);

    const float4 scaled = a * 2.0F;
    EXPECT_TRUE(scaled.x == 2.0F && scaled.y == 4.0F && scaled.z == 6.0F && scaled.w == 8.0F);

    EXPECT_TRUE(Dot(a, b) == 40.0F);

    const float4 normalized = Normalize(float4{0.0F, 0.0F, 0.0F, 2.0F});
    EXPECT_TRUE(normalized.x == 0.0F && normalized.y == 0.0F && normalized.z == 0.0F &&
                normalized.w == 1.0F);

    const float4 midpoint =
        Lerp(float4{0.0F, 0.0F, 0.0F, 0.0F}, float4{2.0F, 2.0F, 2.0F, 2.0F}, 0.5F);
    EXPECT_TRUE(midpoint.x == 1.0F && midpoint.y == 1.0F && midpoint.z == 1.0F &&
                midpoint.w == 1.0F);

    // Unary negation
    const float4 neg = -float4{1.0F, -2.0F, 3.0F, -4.0F};
    EXPECT_TRUE(neg.x == -1.0F && neg.y == 2.0F && neg.z == -3.0F && neg.w == 4.0F);

    // Equality
    EXPECT_TRUE((float4{1.0F, 2.0F, 3.0F, 4.0F} == float4{1.0F, 2.0F, 3.0F, 4.0F}));
    EXPECT_TRUE((float4{1.0F, 2.0F, 3.0F, 4.0F} != float4{1.0F, 2.0F, 3.0F, 5.0F}));
    EXPECT_TRUE((!(float4{1.0F, 2.0F, 3.0F, 4.0F} != float4{1.0F, 2.0F, 3.0F, 4.0F})));

    // Compound assignment
    float4 v{1.0F, 2.0F, 3.0F, 4.0F};
    v += float4{5.0F, 6.0F, 7.0F, 8.0F};
    EXPECT_TRUE((v == float4{6.0F, 8.0F, 10.0F, 12.0F}));

    v -= float4{1.0F, 1.0F, 1.0F, 1.0F};
    EXPECT_TRUE((v == float4{5.0F, 7.0F, 9.0F, 11.0F}));

    v *= 2.0F;
    EXPECT_TRUE((v == float4{10.0F, 14.0F, 18.0F, 22.0F}));

    v /= 2.0F;
    EXPECT_TRUE((v == float4{5.0F, 7.0F, 9.0F, 11.0F}));

    // LengthSquared
    EXPECT_TRUE(LengthSquared(float4{1.0F, 2.0F, 2.0F, 0.0F}) == 9.0F);

    // Distance
    EXPECT_TRUE(AlmostEqual(Distance(float4{0, 0, 0, 0}, float4{1, 2, 2, 0}), 3.0F));

    // DistanceSquared
    EXPECT_TRUE(DistanceSquared(float4{0, 0, 0, 0}, float4{1, 2, 2, 0}) == 9.0F);

    // Min / Max
    EXPECT_TRUE((Min(float4{1, 5, 3, 8}, float4{3, 2, 4, 6}) == float4{1, 2, 3, 6}));
    EXPECT_TRUE((Max(float4{1, 5, 3, 8}, float4{3, 2, 4, 6}) == float4{3, 5, 4, 8}));

    // Clamp
    EXPECT_TRUE((Clamp(float4{0, 10, 5, 20}, float4{2, 2, 2, 2}, float4{5, 5, 5, 5}) ==
                 float4{2, 5, 5, 5}));

    // Abs
    EXPECT_TRUE((Abs(float4{-1, 2, -3, 4}) == float4{1, 2, 3, 4}));

    // Floor / Ceil / Round
    EXPECT_TRUE((Floor(float4{1.7F, -1.2F, 2.5F, -3.1F}) == float4{1.0F, -2.0F, 2.0F, -4.0F}));
    EXPECT_TRUE((Ceil(float4{1.7F, -1.2F, 2.5F, -3.1F}) == float4{2.0F, -1.0F, 3.0F, -3.0F}));
    EXPECT_TRUE((Round(float4{1.7F, 1.2F, 1.5F, 1.0F}) == float4{2.0F, 1.0F, 2.0F, 1.0F}));
}
