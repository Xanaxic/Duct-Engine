#include "engine/core/math/math.h"

#include <gtest/gtest.h>

TEST(Int2, CoversBehavior) {
    using duct::math::Abs;
    using duct::math::Clamp;
    using duct::math::Dot;
    using duct::math::int2;
    using duct::math::LengthSquared;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::ToFloat2;
    using duct::math::ToInt2;

    // Basic construction and operators
    int2 a{1, 2}, b{3, 4};

    const int2 sum = a + b;
    EXPECT_TRUE(sum.x == 4 && sum.y == 6);

    const int2 diff = b - a;
    EXPECT_TRUE(diff.x == 2 && diff.y == 2);

    EXPECT_TRUE(a.x * 2 == 2 && a.y * 2 == 4);
    EXPECT_TRUE(a.x / 1 == 1 && a.y / 1 == 2);

    // Compound assignment
    int2 v{1, 2};
    v += int2{3, 4};
    EXPECT_TRUE(v.x == 4 && v.y == 6);

    v -= int2{1, 1};
    EXPECT_TRUE(v.x == 3 && v.y == 5);

    v *= 2;
    EXPECT_TRUE(v.x == 6 && v.y == 10);

    v /= 2;
    EXPECT_TRUE(v.x == 3 && v.y == 5);

    // Unary negation
    const int2 neg = -int2{1, -2};
    EXPECT_TRUE(neg.x == -1 && neg.y == 2);

    // Equality
    EXPECT_TRUE((int2{1, 2} == int2{1, 2}));
    EXPECT_TRUE((int2{1, 2} != int2{1, 3}));
    EXPECT_TRUE((!(int2{1, 2} != int2{1, 2})));

    // Dot
    EXPECT_TRUE(Dot(int2{1, 2}, int2{3, 4}) == 11);

    // Min / Max / Clamp / Abs
    EXPECT_TRUE((Min(int2{1, 5}, int2{3, 2}) == int2{1, 2}));
    EXPECT_TRUE((Max(int2{1, 5}, int2{3, 2}) == int2{3, 5}));
    EXPECT_TRUE((Clamp(int2{0, 10}, int2{2, 2}, int2{5, 5}) == int2{2, 5}));
    EXPECT_TRUE((Abs(int2{-1, 2}) == int2{1, 2}));

    // LengthSquared
    EXPECT_TRUE(LengthSquared(int2{3, 4}) == 25);

    // Conversion
    EXPECT_TRUE(ToFloat2(int2{1, 2}).x == 1.0F);
    EXPECT_TRUE(ToFloat2(int2{1, 2}).y == 2.0F);
    EXPECT_TRUE((ToInt2(ToFloat2(int2{3, 4})) == int2{3, 4}));
}
