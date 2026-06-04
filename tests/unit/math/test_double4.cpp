#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

static bool AlmostEqual(double a, double b) {
    return std::abs(a - b) < 1.0e-12;
}

TEST(Double4, CoversBehavior) {
    using duct::math::Abs;
    using duct::math::Ceil;
    using duct::math::Clamp;
    using duct::math::Distance;
    using duct::math::DistanceSquared;
    using duct::math::Dot;
    using duct::math::double4;
    using duct::math::Floor;
    using duct::math::LengthSquared;
    using duct::math::Lerp;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::Normalize;
    using duct::math::Round;
    using duct::math::ToDouble4;
    using duct::math::ToFloat4;

    const double4 a{1.0, 2.0, 3.0, 4.0};
    const double4 b{2.0, 3.0, 4.0, 5.0};

    const double4 sum = a + b;
    EXPECT_TRUE(sum.x == 3.0 && sum.y == 5.0 && sum.z == 7.0 && sum.w == 9.0);

    const double4 scaled = a * 2.0;
    EXPECT_TRUE(scaled.x == 2.0 && scaled.y == 4.0 && scaled.z == 6.0 && scaled.w == 8.0);

    EXPECT_TRUE(Dot(a, b) == 40.0);

    const double4 normalized = Normalize(double4{0.0, 0.0, 0.0, 2.0});
    EXPECT_TRUE(AlmostEqual(normalized.x, 0.0) && AlmostEqual(normalized.y, 0.0) &&
                AlmostEqual(normalized.z, 0.0) && AlmostEqual(normalized.w, 1.0));

    // Unary negation
    const double4 neg = -double4{1.0, -2.0, 3.0, -4.0};
    EXPECT_TRUE(neg.x == -1.0 && neg.y == 2.0 && neg.z == -3.0 && neg.w == 4.0);

    // Equality
    EXPECT_TRUE((double4{1.0, 2.0, 3.0, 4.0} == double4{1.0, 2.0, 3.0, 4.0}));
    EXPECT_TRUE((double4{1.0, 2.0, 3.0, 4.0} != double4{1.0, 2.0, 3.0, 5.0}));

    // Compound assignment
    double4 v{1.0, 2.0, 3.0, 4.0};
    v += double4{5.0, 6.0, 7.0, 8.0};
    EXPECT_TRUE((v == double4{6.0, 8.0, 10.0, 12.0}));
    v -= double4{1.0, 1.0, 1.0, 1.0};
    EXPECT_TRUE((v == double4{5.0, 7.0, 9.0, 11.0}));
    v *= 2.0;
    EXPECT_TRUE((v == double4{10.0, 14.0, 18.0, 22.0}));
    v /= 2.0;
    EXPECT_TRUE((v == double4{5.0, 7.0, 9.0, 11.0}));

    // Utility functions
    EXPECT_TRUE(LengthSquared(double4{1.0, 2.0, 2.0, 0.0}) == 9.0);
    EXPECT_TRUE(AlmostEqual(Distance(double4{0, 0, 0, 0}, double4{1, 2, 2, 0}), 3.0));
    EXPECT_TRUE((Min(double4{1, 5, 3, 8}, double4{3, 2, 4, 6}) == double4{1, 2, 3, 6}));
    EXPECT_TRUE((Max(double4{1, 5, 3, 8}, double4{3, 2, 4, 6}) == double4{3, 5, 4, 8}));
    EXPECT_TRUE((Clamp(double4{0, 10, 5, 20}, double4{2, 2, 2, 2}, double4{5, 5, 5, 5}) ==
                 double4{2, 5, 5, 5}));
    EXPECT_TRUE((Abs(double4{-1, 2, -3, 4}) == double4{1, 2, 3, 4}));

    EXPECT_TRUE((Floor(double4{1.7, -1.2, 2.5, -3.1}) == double4{1.0, -2.0, 2.0, -4.0}));
    EXPECT_TRUE((Ceil(double4{1.7, -1.2, 2.5, -3.1}) == double4{2.0, -1.0, 3.0, -3.0}));
    EXPECT_TRUE((Round(double4{1.7, 1.2, 1.5, 1.0}) == double4{2.0, 1.0, 2.0, 1.0}));

    // Conversion round-trip
    auto f4 = ToFloat4(double4{1.0, 2.0, 3.0, 4.0});
    EXPECT_TRUE(f4.x == 1.0F && f4.y == 2.0F && f4.z == 3.0F && f4.w == 4.0F);
    auto d4 = ToDouble4(f4);
    EXPECT_TRUE(d4.x == 1.0 && d4.y == 2.0 && d4.z == 3.0 && d4.w == 4.0);
}
