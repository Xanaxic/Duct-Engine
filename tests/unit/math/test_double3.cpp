#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

static bool AlmostEqual(double a, double b) {
    return std::abs(a - b) < 1.0e-12;
}

TEST(Double3, CoversBehavior) {
    using duct::math::Abs;
    using duct::math::AngleBetween;
    using duct::math::Ceil;
    using duct::math::Clamp;
    using duct::math::Cross;
    using duct::math::Distance;
    using duct::math::DistanceSquared;
    using duct::math::Dot;
    using duct::math::double3;
    using duct::math::Floor;
    using duct::math::kPi;
    using duct::math::LengthSquared;
    using duct::math::Lerp;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::Normalize;
    using duct::math::Reflect;
    using duct::math::Refract;
    using duct::math::Round;
    using duct::math::ToDouble3;
    using duct::math::ToFloat3;
    const double kHalfPiD = 3.14159265358979323846 / 2.0;

    const double3 xAxis{1.0, 0.0, 0.0};
    const double3 yAxis{0.0, 1.0, 0.0};

    const double3 zAxis = Cross(xAxis, yAxis);
    EXPECT_TRUE(zAxis.x == 0.0 && zAxis.y == 0.0 && zAxis.z == 1.0);

    EXPECT_TRUE(Dot(xAxis, yAxis) == 0.0);

    const double3 normalized = Normalize(double3{0.0, 3.0, 0.0});
    EXPECT_TRUE(AlmostEqual(normalized.x, 0.0) && AlmostEqual(normalized.y, 1.0));

    const double3 reflected = Reflect(double3{1.0, -1.0, 0.0}, double3{0.0, 1.0, 0.0});
    EXPECT_TRUE(reflected.x == 1.0 && reflected.y == 1.0 && reflected.z == 0.0);

    // Unary negation
    const double3 neg = -double3{1.0, -2.0, 3.0};
    EXPECT_TRUE(neg.x == -1.0 && neg.y == 2.0 && neg.z == -3.0);

    // Equality
    EXPECT_TRUE((double3{1.0, 2.0, 3.0} == double3{1.0, 2.0, 3.0}));
    EXPECT_TRUE((double3{1.0, 2.0, 3.0} != double3{1.0, 2.0, 4.0}));

    // Compound assignment
    double3 v{1.0, 2.0, 3.0};
    v += double3{4.0, 5.0, 6.0};
    EXPECT_TRUE((v == double3{5.0, 7.0, 9.0}));
    v -= double3{1.0, 1.0, 1.0};
    EXPECT_TRUE((v == double3{4.0, 6.0, 8.0}));
    v *= 2.0;
    EXPECT_TRUE((v == double3{8.0, 12.0, 16.0}));
    v /= 2.0;
    EXPECT_TRUE((v == double3{4.0, 6.0, 8.0}));

    // Utility functions
    EXPECT_TRUE(LengthSquared(double3{1.0, 2.0, 2.0}) == 9.0);
    EXPECT_TRUE(AlmostEqual(Distance(double3{0, 0, 0}, double3{1, 2, 2}), 3.0));
    EXPECT_TRUE((Min(double3{1, 5, 3}, double3{3, 2, 4}) == double3{1, 2, 3}));
    EXPECT_TRUE((Max(double3{1, 5, 3}, double3{3, 2, 4}) == double3{3, 5, 4}));
    EXPECT_TRUE((Clamp(double3{0, 10, 5}, double3{2, 2, 2}, double3{5, 5, 5}) == double3{2, 5, 5}));
    EXPECT_TRUE((Abs(double3{-1, 2, -3}) == double3{1, 2, 3}));

    EXPECT_TRUE((Floor(double3{1.7, -1.2, 2.5}) == double3{1.0, -2.0, 2.0}));
    EXPECT_TRUE((Ceil(double3{1.7, -1.2, 2.5}) == double3{2.0, -1.0, 3.0}));
    EXPECT_TRUE((Round(double3{1.7, 1.2, 1.5}) == double3{2.0, 1.0, 2.0}));

    // Refract
    double3 result;
    bool ok = Refract(Normalize(double3{1, -1, 0}), double3{0, 1, 0}, 0.667, result);
    EXPECT_TRUE(ok);
    ok = Refract(Normalize(double3{0.9, -1.0, 0}), double3{0, 1, 0}, 1.5, result);
    EXPECT_TRUE(!ok);

    // AngleBetween
    double angle = AngleBetween(double3{1, 0, 0}, double3{0, 1, 0});
    EXPECT_TRUE(AlmostEqual(angle, kHalfPiD));

    // Conversion round-trip
    auto f3 = ToFloat3(double3{1.0, 2.0, 3.0});
    EXPECT_TRUE(f3.x == 1.0F && f3.y == 2.0F && f3.z == 3.0F);
    auto d3 = ToDouble3(f3);
    EXPECT_TRUE(d3.x == 1.0 && d3.y == 2.0 && d3.z == 3.0);
}
