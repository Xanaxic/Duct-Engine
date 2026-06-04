#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

TEST(Angle, CoversBehavior) {
    using duct::math::DegreesToRadians;
    using duct::math::kPi;
    using duct::math::kPiD;
    using duct::math::RadiansToDegrees;
    using duct::math::SinCos;

    // Degrees ↔ Radians
    EXPECT_TRUE(std::abs(DegreesToRadians(0.0F) - 0.0F) < 1e-6F);
    EXPECT_TRUE(std::abs(DegreesToRadians(180.0F) - kPi) < 1e-6F);
    EXPECT_TRUE(std::abs(DegreesToRadians(360.0F) - 2.0F * kPi) < 1e-6F);
    EXPECT_TRUE(std::abs(DegreesToRadians(90.0F) - kPi / 2.0F) < 1e-6F);
    EXPECT_TRUE(std::abs(DegreesToRadians(180.0) - kPiD) < 1e-12);

    EXPECT_TRUE(std::abs(RadiansToDegrees(0.0F) - 0.0F) < 1e-6F);
    EXPECT_TRUE(std::abs(RadiansToDegrees(kPi) - 180.0F) < 1e-6F);
    EXPECT_TRUE(std::abs(RadiansToDegrees(2.0F * kPi) - 360.0F) < 1e-6F);
    EXPECT_TRUE(std::abs(RadiansToDegrees(kPiD) - 180.0) < 1e-12);

    // Round-trip
    EXPECT_TRUE(std::abs(RadiansToDegrees(DegreesToRadians(45.0F)) - 45.0F) < 1e-4F);

    // SinCos
    float s = 0.0F;
    float c = 0.0F;
    SinCos(0.0F, s, c);
    EXPECT_TRUE(std::abs(s - 0.0F) < 1e-6F);
    EXPECT_TRUE(std::abs(c - 1.0F) < 1e-6F);

    SinCos(kPi / 2.0F, s, c);
    EXPECT_TRUE(std::abs(s - 1.0F) < 1e-6F);
    EXPECT_TRUE(std::abs(c - 0.0F) < 1e-6F);

    double sd = 0.0;
    double cd = 0.0;
    SinCos(kPiD / 2.0, sd, cd);
    EXPECT_TRUE(std::abs(sd - 1.0) < 1e-12);
    EXPECT_TRUE(std::abs(cd - 0.0) < 1e-12);
}
