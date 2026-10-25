#include "engine/core/math/math.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <gtest/gtest.h>

TEST(Packing, CoversBehavior) {
    using duct::math::float2;
    using duct::math::float3;
    using duct::math::float4;
    using duct::math::FloatToHalfBits;
    using duct::math::HalfBitsToFloat;
    using duct::math::Length;
    using duct::math::PackNormalOctahedral;
    using duct::math::PackUnorm4x8;
    using duct::math::UnpackNormalOctahedral;
    using duct::math::UnpackUnorm4x8;

    // PackUnorm4x8 / UnpackUnorm4x8 round-trip
    float4 original{0.0F, 0.5F, 0.75F, 1.0F};
    uint32_t packed = PackUnorm4x8(original);
    float4 unpacked = UnpackUnorm4x8(packed);
    EXPECT_TRUE(std::abs(unpacked.x - 0.0F) < 0.01F);
    EXPECT_TRUE(std::abs(unpacked.y - 0.5F) < 0.01F);
    EXPECT_TRUE(std::abs(unpacked.w - 1.0F) < 0.01F);

    // Clamp out-of-range inputs
    uint32_t clamped = PackUnorm4x8({-0.5F, 1.5F, 0, 1});
    float4 unclamped = UnpackUnorm4x8(clamped);
    EXPECT_TRUE(std::abs(unclamped.x - 0.0F) < 0.01F); // clamped to 0
    EXPECT_TRUE(std::abs(unclamped.y - 1.0F) < 0.01F); // clamped to 1

    // Half-float round-trip
    float hfValues[] = {0.0F, 1.0F, -1.0F, 0.5F, 2.0F, 65504.0F};
    for (float v : hfValues) {
        uint16_t bits = FloatToHalfBits(v);
        float recovered = HalfBitsToFloat(bits);
        EXPECT_TRUE(std::abs(recovered - v) / std::max(1.0F, std::abs(v)) < 0.001F);
    }
    float smallestSubnormal = HalfBitsToFloat(0x0001U);
    EXPECT_TRUE(smallestSubnormal > 0.0F);
    EXPECT_TRUE(smallestSubnormal < HalfBitsToFloat(0x0400U));

    // Octahedral normal encoding round-trip
    float3 normals[] = {
        {1, 0, 0},
        {0, 1, 0},
        {0, 0, 1},
        {-1, 0, 0},
        {0, -1, 0},
        {0, 0, -1},
        {0.577F, 0.577F, 0.577F}, // (1,1,1)/sqrt(3)
    };
    for (float3 n : normals) {
        float2 packedOct = PackNormalOctahedral(n);
        float3 recovered = UnpackNormalOctahedral(packedOct);
        float dot = duct::math::Dot(n, recovered);
        EXPECT_TRUE(dot > 0.99F); // high precision round-trip
    }
}

namespace {
using namespace duct;
TEST(Packing, SharedOctahedralDefinitionRoundTripsAxesSeamsAndOffAxisDirections) {
    for (auto p : {math::float3{1, 0, 0},
                   {-1, 0, 0},
                   {0, 1, 0},
                   {0, -1, 0},
                   {0, 0, 1},
                   {0, 0, -1},
                   {1, -2, 3},
                   {-3, 4, -5},
                   {0, -1, -2}}) {
        const auto result = math::UnpackNormalOctahedral(math::PackNormalOctahedral(p));
        const auto expected = math::Normalize(p);
        EXPECT_NEAR(result.x, expected.x, 1e-6F);
        EXPECT_NEAR(result.y, expected.y, 1e-6F);
        EXPECT_NEAR(result.z, expected.z, 1e-6F);
    }
}
TEST(Packing, Fp16SignedDistanceAndStoredMomentsStayBelowOnePercentRelativeError) {
    float worstMean = 0, worstSquare = 0;
    for (unsigned h = math::FloatToHalfBits(.5F); h < math::FloatToHalfBits(30); ++h) {
        const float lo = math::HalfBitsToFloat(static_cast<std::uint16_t>(h));
        const float hi = math::HalfBitsToFloat(static_cast<std::uint16_t>(h + 1));
        const float mid = (lo + hi) * .5F;
        for (float s : {lo, std::nextafter(mid, lo), std::nextafter(mid, hi), hi})
            for (float sign : {-1.0F, 1.0F}) {
                const float quantized = math::HalfBitsToFloat(math::FloatToHalfBits(sign * s));
                const float distance = std::min(std::abs(quantized) / 30, 1.0F);
                const math::float2 value{distance, distance * distance};
                const float first = math::HalfBitsToFloat(math::FloatToHalfBits(value.x));
                const float second = math::HalfBitsToFloat(math::FloatToHalfBits(value.y));
                const float reference = s / 30;
                worstMean = std::max(worstMean, std::abs(first - reference) / reference);
                worstSquare = std::max(worstSquare, std::abs(second - reference * reference) /
                                                        (reference * reference));
            }
    }
    std::printf("[GI_FP16] maxRelativeMean=%.9f maxRelativeSecondMoment=%.9f\n", worstMean,
                worstSquare);
    EXPECT_LT(worstMean, .01F);
    EXPECT_LT(worstSquare, .01F);
}
} // namespace
