#include "engine/core/math/math.h"

#include <gtest/gtest.h>

TEST(Int3, CoversBehavior) {
    using duct::math::Abs;
    using duct::math::Clamp;
    using duct::math::Dot;
    using duct::math::int3;
    using duct::math::LengthSquared;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::ToFloat3;
    using duct::math::ToInt3;

    // Basic construction and operators
    int3 a{1, 2, 3}, b{4, 5, 6};

    const int3 sum = a + b;
    EXPECT_TRUE(sum.x == 5 && sum.y == 7 && sum.z == 9);

    const int3 diff = b - a;
    EXPECT_TRUE(diff.x == 3 && diff.y == 3 && diff.z == 3);

    const int3 scaled = a * 2;
    EXPECT_TRUE(scaled.x == 2 && scaled.y == 4 && scaled.z == 6);

    const int3 divided = a / 1;
    EXPECT_TRUE(divided.x == 1 && divided.y == 2 && divided.z == 3);

    // Compound assignment
    int3 v{1, 2, 3};
    v += int3{4, 5, 6};
    EXPECT_TRUE(v.x == 5 && v.y == 7 && v.z == 9);

    v -= int3{1, 1, 1};
    EXPECT_TRUE(v.x == 4 && v.y == 6 && v.z == 8);

    v *= 2;
    EXPECT_TRUE(v.x == 8 && v.y == 12 && v.z == 16);

    v /= 2;
    EXPECT_TRUE(v.x == 4 && v.y == 6 && v.z == 8);

    // Unary negation
    const int3 neg = -int3{1, -2, 3};
    EXPECT_TRUE(neg.x == -1 && neg.y == 2 && neg.z == -3);

    // Equality
    EXPECT_TRUE((int3{1, 2, 3} == int3{1, 2, 3}));
    EXPECT_TRUE((int3{1, 2, 3} != int3{1, 2, 4}));
    EXPECT_TRUE((!(int3{1, 2, 3} != int3{1, 2, 3})));

    // Dot
    EXPECT_TRUE(Dot(int3{1, 2, 3}, int3{4, 5, 6}) == 32);

    // Min / Max / Clamp / Abs
    EXPECT_TRUE((Min(int3{1, 5, 3}, int3{3, 2, 4}) == int3{1, 2, 3}));
    EXPECT_TRUE((Max(int3{1, 5, 3}, int3{3, 2, 4}) == int3{3, 5, 4}));
    EXPECT_TRUE((Clamp(int3{0, 10, 5}, int3{2, 2, 2}, int3{5, 5, 5}) == int3{2, 5, 5}));
    EXPECT_TRUE((Abs(int3{-1, 2, -3}) == int3{1, 2, 3}));

    // LengthSquared
    EXPECT_TRUE(LengthSquared(int3{1, 2, 2}) == 9);

    // Conversion
    EXPECT_TRUE(ToFloat3(int3{1, 2, 3}).x == 1.0F);
    EXPECT_TRUE(ToFloat3(int3{1, 2, 3}).y == 2.0F);
    EXPECT_TRUE(ToFloat3(int3{1, 2, 3}).z == 3.0F);
    EXPECT_TRUE((ToInt3(ToFloat3(int3{4, 5, 6})) == int3{4, 5, 6}));
}
