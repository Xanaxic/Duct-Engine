#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

static bool AlmostEqual(double a, double b) {
    return std::abs(a - b) < 1.0e-12;
}

TEST(Double2, CoversBehavior) {
    using duct::math::Abs;
    using duct::math::Ceil;
    using duct::math::Clamp;
    using duct::math::Distance;
    using duct::math::DistanceSquared;
    using duct::math::Dot;
    using duct::math::double2;
    using duct::math::Floor;
    using duct::math::LengthSquared;
    using duct::math::Lerp;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::Normalize;
    using duct::math::Round;
    using duct::math::ToDouble2;
    using duct::math::ToFloat2;

    const double2 a{1.0, 2.0};
    const double2 b{3.0, 4.0};

    // Arithmetic
    const double2 sum = a + b;
    EXPECT_TRUE(sum.x == 4.0 && sum.y == 6.0);
    const double2 diff = b - a;
    EXPECT_TRUE(diff.x == 2.0 && diff.y == 2.0);
    EXPECT_TRUE(Dot(a, b) == 11.0);
    EXPECT_TRUE(AlmostEqual(Length(double2{3.0, 4.0}), 5.0));

    const double2 n = Normalize(double2{0.0, 5.0});
    EXPECT_TRUE(AlmostEqual(n.x, 0.0) && AlmostEqual(n.y, 1.0));

    const double2 mid = Lerp(a, b, 0.5);
    EXPECT_TRUE(mid.x == 2.0 && mid.y == 3.0);

    // Unary negation
    const double2 neg = -double2{1.0, -2.0};
    EXPECT_TRUE(neg.x == -1.0 && neg.y == 2.0);

    // Equality
    EXPECT_TRUE((double2{1.0, 2.0} == double2{1.0, 2.0}));
    EXPECT_TRUE((double2{1.0, 2.0} != double2{1.0, 3.0}));

    // Compound assignment
    double2 v{1.0, 2.0};
    v += double2{3.0, 4.0};
    EXPECT_TRUE((v == double2{4.0, 6.0}));
    v -= double2{1.0, 1.0};
    EXPECT_TRUE((v == double2{3.0, 5.0}));
    v *= 2.0;
    EXPECT_TRUE((v == double2{6.0, 10.0}));
    v /= 2.0;
    EXPECT_TRUE((v == double2{3.0, 5.0}));

    // Utility functions
    EXPECT_TRUE(LengthSquared(double2{3.0, 4.0}) == 25.0);
    EXPECT_TRUE(AlmostEqual(Distance(double2{0, 0}, double2{3, 4}), 5.0));
    EXPECT_TRUE(DistanceSquared(double2{0, 0}, double2{3, 4}) == 25.0);

    // Min/Max/Clamp/Abs
    EXPECT_TRUE((Min(double2{1, 5}, double2{3, 2}) == double2{1, 2}));
    EXPECT_TRUE((Max(double2{1, 5}, double2{3, 2}) == double2{3, 5}));
    EXPECT_TRUE((Clamp(double2{0, 10}, double2{2, 2}, double2{5, 5}) == double2{2, 5}));
    EXPECT_TRUE((Abs(double2{-1, 2}) == double2{1, 2}));

    // Floor/Ceil/Round
    EXPECT_TRUE((Floor(double2{1.7, -1.2}) == double2{1.0, -2.0}));
    EXPECT_TRUE((Ceil(double2{1.7, -1.2}) == double2{2.0, -1.0}));
    EXPECT_TRUE((Round(double2{1.7, 1.2}) == double2{2.0, 1.0}));

    // Conversion round-trip
    auto f2 = ToFloat2(double2{1.0, 2.0});
    EXPECT_TRUE(f2.x == 1.0F && f2.y == 2.0F);
    auto d2 = ToDouble2(f2);
    EXPECT_TRUE(d2.x == 1.0 && d2.y == 2.0);
}
