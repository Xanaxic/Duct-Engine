#include "engine/core/math/math.h"

#include <algorithm>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace {

[[nodiscard]] bool AlmostEqual(float lhs, float rhs, float epsilon) {
    return std::abs(lhs - rhs) <= epsilon;
}

void TestFastTrigonometry() {
    using duct::math::kHalfPi;
    using duct::math::kPi;
    using duct::math::kTwoPi;
    using duct::math::fast::FastAcos;
    using duct::math::fast::FastAsin;
    using duct::math::fast::FastAtan;
    using duct::math::fast::FastAtan2;
    using duct::math::fast::FastCos;
    using duct::math::fast::FastSin;
    using duct::math::fast::FastSinCos;
    using duct::math::fast::FastTan;

    for (int i = -64; i <= 64; ++i) {
        const float radians = static_cast<float>(i) * kTwoPi / 32.0F;
        EXPECT_TRUE(AlmostEqual(FastSin(radians), std::sin(radians), 1.5e-3F));
        EXPECT_TRUE(AlmostEqual(FastCos(radians), std::cos(radians), 1.5e-3F));

        float sinValue = 0.0F;
        float cosValue = 0.0F;
        FastSinCos(radians, sinValue, cosValue);
        EXPECT_TRUE(AlmostEqual(sinValue, FastSin(radians), 1.0e-6F));
        EXPECT_TRUE(AlmostEqual(cosValue, FastCos(radians), 1.0e-6F));
    }

    for (int i = -12; i <= 12; ++i) {
        const float radians = static_cast<float>(i) * 0.1F;
        EXPECT_TRUE(AlmostEqual(FastTan(radians), std::tan(radians), 6.0e-3F));
    }
    EXPECT_TRUE(FastTan(std::nextafter(kHalfPi, 0.0F)) > 0.0F);
    EXPECT_TRUE(FastTan(std::nextafter(kHalfPi, kPi)) < 0.0F);

    for (int i = -16; i <= 16; ++i) {
        const float value = static_cast<float>(i) / 16.0F;
        EXPECT_TRUE(AlmostEqual(FastAtan(value), std::atan(value), 4.0e-3F));
        EXPECT_TRUE(AlmostEqual(FastAsin(value), std::asin(value), 5.0e-3F));
        EXPECT_TRUE(AlmostEqual(FastAcos(value), std::acos(value), 5.0e-3F));
    }

    EXPECT_TRUE(AlmostEqual(FastAtan2(1.0F, -1.0F), std::atan2(1.0F, -1.0F), 4.0e-3F));
    EXPECT_TRUE(AlmostEqual(FastAtan2(-1.0F, -1.0F), std::atan2(-1.0F, -1.0F), 4.0e-3F));
    EXPECT_TRUE(AlmostEqual(FastSin(kPi), 0.0F, 1.5e-3F));
}

void TestFastRootsAndVectors() {
    using duct::math::float3;
    using duct::math::float4;
    using duct::math::NearlyEqual;
    using duct::math::fast::FastCos;
    using duct::math::fast::FastInvSqrt;
    using duct::math::fast::FastNormalize;
    using duct::math::fast::FastSin;
    using duct::math::fast::FastSqrt;

    EXPECT_TRUE(AlmostEqual(FastInvSqrt(4.0F), 0.5F, 1.0e-3F));
    EXPECT_TRUE(FastInvSqrt(0.0F) == duct::math::kInfinity);
    EXPECT_TRUE(FastInvSqrt(duct::math::kInfinity) == 0.0F);
    EXPECT_TRUE(std::isnan(FastInvSqrt(std::numeric_limits<float>::quiet_NaN())));
    EXPECT_TRUE(AlmostEqual(FastSqrt(9.0F), 3.0F, 6.0e-3F));
    EXPECT_TRUE(FastSqrt(0.0F) == 0.0F);
    EXPECT_TRUE(FastSqrt(duct::math::kInfinity) == duct::math::kInfinity);
    EXPECT_TRUE(std::isnan(FastSqrt(std::numeric_limits<float>::quiet_NaN())));
    EXPECT_TRUE(std::isnan(FastInvSqrt(-1.0F)));
    EXPECT_TRUE(std::isnan(FastSqrt(-1.0F)));

    const float3 normalized = FastNormalize(float3{0.0F, 3.0F, 4.0F});
    EXPECT_TRUE(AlmostEqual(duct::math::Length(normalized), 1.0F, 2.0e-3F));
    EXPECT_TRUE((FastNormalize(float3{}) == float3{}));

    const float3 smallNormalized = FastNormalize(float3{1.0e-4F, 0.0F, 0.0F});
    EXPECT_TRUE(AlmostEqual(duct::math::Length(smallNormalized), 1.0F, 2.0e-3F));

    const float3 sinValues = FastSin(float3{0.0F, duct::math::kHalfPi, duct::math::kPi});
    EXPECT_TRUE(NearlyEqual(sinValues, float3{0.0F, 1.0F, 0.0F}, 1.5e-3F, 1.5e-3F));

    const float4 cosValues = FastCos(float4{0.0F, duct::math::kHalfPi, duct::math::kPi, 0.0F});
    EXPECT_TRUE(NearlyEqual(cosValues, float4{1.0F, 0.0F, -1.0F, 1.0F}, 1.5e-3F, 1.5e-3F));
}

void TestFastErrorSweep() {
    using duct::math::fast::FastAcos;
    using duct::math::fast::FastAsin;
    using duct::math::fast::FastAtan;
    using duct::math::fast::FastCos;
    using duct::math::fast::FastSin;

    float maxSinError = 0.0F;
    float maxCosError = 0.0F;
    for (int i = -256; i <= 256; ++i) {
        const float radians = static_cast<float>(i) * 0.03125F;
        maxSinError = std::max(maxSinError, std::abs(FastSin(radians) - std::sin(radians)));
        maxCosError = std::max(maxCosError, std::abs(FastCos(radians) - std::cos(radians)));
    }
    EXPECT_TRUE(maxSinError <= 1.6e-3F);
    EXPECT_TRUE(maxCosError <= 1.6e-3F);

    float maxAtanError = 0.0F;
    float maxAsinError = 0.0F;
    float maxAcosError = 0.0F;
    for (int i = -64; i <= 64; ++i) {
        const float value = static_cast<float>(i) / 16.0F;
        maxAtanError = std::max(maxAtanError, std::abs(FastAtan(value) - std::atan(value)));

        const float unitValue = static_cast<float>(i) / 64.0F;
        maxAsinError = std::max(maxAsinError, std::abs(FastAsin(unitValue) - std::asin(unitValue)));
        maxAcosError = std::max(maxAcosError, std::abs(FastAcos(unitValue) - std::acos(unitValue)));
    }
    EXPECT_TRUE(maxAtanError <= 4.0e-3F);
    EXPECT_TRUE(maxAsinError <= 5.0e-3F);
    EXPECT_TRUE(maxAcosError <= 5.0e-3F);
}

} // namespace

TEST(FastMath, CoversBehavior) {
    TestFastTrigonometry();
    TestFastRootsAndVectors();
    TestFastErrorSweep();
}
