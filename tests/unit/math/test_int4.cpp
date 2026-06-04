#include "engine/core/math/math.h"

#include <gtest/gtest.h>

TEST(Int4, CoversBehavior) {
    using duct::math::Abs;
    using duct::math::Clamp;
    using duct::math::Dot;
    using duct::math::int4;
    using duct::math::LengthSquared;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::ToFloat4;
    using duct::math::ToInt4;

    // Basic construction and operators
    int4 a{1, 2, 3, 4}, b{5, 6, 7, 8};

    const int4 sum = a + b;
    EXPECT_TRUE(sum.x == 6 && sum.y == 8 && sum.z == 10 && sum.w == 12);

    const int4 diff = b - a;
    EXPECT_TRUE(diff.x == 4 && diff.y == 4 && diff.z == 4 && diff.w == 4);

    const int4 scaled = a * 2;
    EXPECT_TRUE(scaled.x == 2 && scaled.y == 4 && scaled.z == 6 && scaled.w == 8);

    const int4 divided = a / 1;
    EXPECT_TRUE(divided.x == 1 && divided.y == 2 && divided.z == 3 && divided.w == 4);

    // Compound assignment
    int4 v{1, 2, 3, 4};
    v += int4{5, 6, 7, 8};
    EXPECT_TRUE(v.x == 6 && v.y == 8 && v.z == 10 && v.w == 12);

    v -= int4{1, 1, 1, 1};
    EXPECT_TRUE(v.x == 5 && v.y == 7 && v.z == 9 && v.w == 11);

    v *= 2;
    EXPECT_TRUE(v.x == 10 && v.y == 14 && v.z == 18 && v.w == 22);

    v /= 2;
    EXPECT_TRUE(v.x == 5 && v.y == 7 && v.z == 9 && v.w == 11);

    // Unary negation
    const int4 neg = -int4{1, -2, 3, -4};
    EXPECT_TRUE(neg.x == -1 && neg.y == 2 && neg.z == -3 && neg.w == 4);

    // Equality
    EXPECT_TRUE((int4{1, 2, 3, 4} == int4{1, 2, 3, 4}));
    EXPECT_TRUE((int4{1, 2, 3, 4} != int4{1, 2, 3, 5}));
    EXPECT_TRUE((!(int4{1, 2, 3, 4} != int4{1, 2, 3, 4})));

    // Dot
    EXPECT_TRUE(Dot(int4{1, 2, 3, 4}, int4{5, 6, 7, 8}) == 70);

    // Min / Max / Clamp / Abs
    EXPECT_TRUE((Min(int4{1, 5, 3, 8}, int4{3, 2, 4, 6}) == int4{1, 2, 3, 6}));
    EXPECT_TRUE((Max(int4{1, 5, 3, 8}, int4{3, 2, 4, 6}) == int4{3, 5, 4, 8}));
    EXPECT_TRUE(
        (Clamp(int4{0, 10, 5, 20}, int4{2, 2, 2, 2}, int4{5, 5, 5, 5}) == int4{2, 5, 5, 5}));
    EXPECT_TRUE((Abs(int4{-1, 2, -3, 4}) == int4{1, 2, 3, 4}));

    // LengthSquared
    EXPECT_TRUE(LengthSquared(int4{1, 2, 2, 0}) == 9);

    // Conversion
    EXPECT_TRUE(ToFloat4(int4{1, 2, 3, 4}).x == 1.0F);
    EXPECT_TRUE(ToFloat4(int4{1, 2, 3, 4}).y == 2.0F);
    EXPECT_TRUE(ToFloat4(int4{1, 2, 3, 4}).z == 3.0F);
    EXPECT_TRUE(ToFloat4(int4{1, 2, 3, 4}).w == 4.0F);
    EXPECT_TRUE((ToInt4(ToFloat4(int4{5, 6, 7, 8})) == int4{5, 6, 7, 8}));
}
