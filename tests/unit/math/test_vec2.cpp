#include "engine/core/math/math.h"

#include <gtest/gtest.h>

static bool AlmostEqual(float a, float b) {
    return std::abs(a - b) < 1.0e-5F;
}

TEST(Vec2, CoversBehavior) {
    using duct::math::Abs;
    using duct::math::Ceil;
    using duct::math::Clamp;
    using duct::math::Distance;
    using duct::math::DistanceSquared;
    using duct::math::Dot;
    using duct::math::float2;
    using duct::math::Floor;
    using duct::math::Length;
    using duct::math::LengthSquared;
    using duct::math::Lerp;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::Normalize;
    using duct::math::Round;

    const float2 a{1.0F, 2.0F};
    const float2 b{3.0F, 4.0F};

    const float2 sum = a + b;
    EXPECT_TRUE(sum.x == 4.0F && sum.y == 6.0F);

    const float2 diff = b - a;
    EXPECT_TRUE(diff.x == 2.0F && diff.y == 2.0F);

    EXPECT_TRUE(Dot(a, b) == 11.0F);
    EXPECT_TRUE(Length(float2{3.0F, 4.0F}) == 5.0F);

    const float2 n = Normalize(float2{0.0F, 5.0F});
    EXPECT_TRUE(n.x == 0.0F && n.y == 1.0F);

    const float2 mid = Lerp(a, b, 0.5F);
    EXPECT_TRUE(mid.x == 2.0F && mid.y == 3.0F);

    // Unary negation
    const float2 neg = -float2{1.0F, -2.0F};
    EXPECT_TRUE(neg.x == -1.0F && neg.y == 2.0F);

    // Equality
    EXPECT_TRUE((float2{1.0F, 2.0F} == float2{1.0F, 2.0F}));
    EXPECT_TRUE((float2{1.0F, 2.0F} != float2{1.0F, 3.0F}));
    EXPECT_TRUE((!(float2{1.0F, 2.0F} != float2{1.0F, 2.0F})));

    // Compound assignment
    float2 v{1.0F, 2.0F};
    v += float2{3.0F, 4.0F};
    EXPECT_TRUE((v == float2{4.0F, 6.0F}));

    v -= float2{1.0F, 1.0F};
    EXPECT_TRUE((v == float2{3.0F, 5.0F}));

    v *= 2.0F;
    EXPECT_TRUE((v == float2{6.0F, 10.0F}));

    v /= 2.0F;
    EXPECT_TRUE((v == float2{3.0F, 5.0F}));

    // LengthSquared
    EXPECT_TRUE(LengthSquared(float2{3.0F, 4.0F}) == 25.0F);

    // Distance
    EXPECT_TRUE(AlmostEqual(Distance(float2{0, 0}, float2{3, 4}), 5.0F));

    // DistanceSquared
    EXPECT_TRUE(DistanceSquared(float2{0, 0}, float2{3, 4}) == 25.0F);

    // Min / Max
    EXPECT_TRUE((Min(float2{1, 5}, float2{3, 2}) == float2{1, 2}));
    EXPECT_TRUE((Max(float2{1, 5}, float2{3, 2}) == float2{3, 5}));

    // Clamp
    EXPECT_TRUE((Clamp(float2{0, 10}, float2{2, 2}, float2{5, 5}) == float2{2, 5}));

    // Abs
    EXPECT_TRUE((Abs(float2{-1, 2}) == float2{1, 2}));

    // Floor / Ceil / Round
    EXPECT_TRUE((Floor(float2{1.7F, -1.2F}) == float2{1.0F, -2.0F}));
    EXPECT_TRUE((Ceil(float2{1.7F, -1.2F}) == float2{2.0F, -1.0F}));
    EXPECT_TRUE((Round(float2{1.7F, 1.2F}) == float2{2.0F, 1.0F}));
}
