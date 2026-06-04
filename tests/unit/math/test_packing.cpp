#include "engine/core/math/math.h"

#include <cmath>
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
