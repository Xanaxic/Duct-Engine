#include "engine/core/math/epsilon.h"
#include "engine/core/math/sampling.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <limits>

namespace {

void TestLowDiscrepancySequences() {
    using duct::ErrorCode;
    using duct::math::float2;
    using duct::math::NearlyEqual;
    using duct::math::RadicalInverseBase2;
    using duct::math::TryHalton2D;
    using duct::math::TryHammersley2D;
    using duct::math::TryRadicalInverse;

    EXPECT_TRUE(NearlyEqual(RadicalInverseBase2(0U), 0.0F));
    EXPECT_TRUE(NearlyEqual(RadicalInverseBase2(1U), 0.5F));
    EXPECT_TRUE(NearlyEqual(RadicalInverseBase2(2U), 0.25F));
    EXPECT_TRUE(NearlyEqual(TryRadicalInverse(5U, 3U).Unwrap(), 7.0F / 9.0F));
    EXPECT_TRUE(RadicalInverseBase2(std::numeric_limits<std::uint32_t>::max()) < 1.0F);

    EXPECT_TRUE(NearlyEqual(TryHalton2D(1U, 2U, 3U).Unwrap(), float2{0.5F, 1.0F / 3.0F}));
    EXPECT_TRUE(NearlyEqual(TryHalton2D(2U, 2U, 3U).Unwrap(), float2{0.25F, 2.0F / 3.0F}));
    EXPECT_TRUE(TryHalton2D(1U, 1U, 3U).GetError().Code() == ErrorCode::InvalidData);

    EXPECT_TRUE(NearlyEqual(TryHammersley2D(0U, 4U).Unwrap(), float2{0.0F, 0.0F}));
    EXPECT_TRUE(NearlyEqual(TryHammersley2D(1U, 4U).Unwrap(), float2{0.25F, 0.5F}));
    EXPECT_TRUE(NearlyEqual(TryHammersley2D(2U, 4U).Unwrap(), float2{0.5F, 0.25F}));
    EXPECT_TRUE(NearlyEqual(TryHammersley2D(3U, 4U).Unwrap(), float2{0.75F, 0.75F}));
    const std::uint32_t maxCount = std::numeric_limits<std::uint32_t>::max();
    EXPECT_TRUE(TryHammersley2D(maxCount - 1U, maxCount).Unwrap().x < 1.0F);

    EXPECT_TRUE(TryRadicalInverse(0U, 1U).GetError().Code() == ErrorCode::InvalidData);
    EXPECT_TRUE(TryHammersley2D(4U, 4U).GetError().Code() == ErrorCode::InvalidData);
    EXPECT_TRUE(TryHammersley2D(0U, 0U).GetError().Code() == ErrorCode::InvalidData);
}

void TestGeometricSamples() {
    using duct::math::float2;
    using duct::math::float3;
    using duct::math::NearlyEqual;
    using duct::math::SampleCosineHemisphere;
    using duct::math::SampleUniformDiskConcentric;
    using duct::math::SampleUniformHemisphere;
    using duct::math::SampleUniformSphere;

    const float2 centerDisk = SampleUniformDiskConcentric(float2{0.5F, 0.5F});
    EXPECT_TRUE((centerDisk == float2{0.0F, 0.0F}));

    const float2 disk = SampleUniformDiskConcentric(float2{1.0F, 0.5F});
    EXPECT_TRUE(NearlyEqual(duct::math::LengthSquared(disk), 1.0F));

    const float3 cosine = SampleCosineHemisphere(float2{0.5F, 0.5F});
    EXPECT_TRUE(NearlyEqual(cosine, float3{0.0F, 0.0F, 1.0F}));

    const float3 sphere = SampleUniformSphere(float2{0.5F, 0.0F});
    EXPECT_TRUE(NearlyEqual(duct::math::LengthSquared(sphere), 1.0F));
    EXPECT_TRUE(NearlyEqual(sphere.z, 0.0F));

    const float3 hemisphere = SampleUniformHemisphere(float2{1.0F, 0.25F});
    EXPECT_TRUE(NearlyEqual(duct::math::LengthSquared(hemisphere), 1.0F));
    EXPECT_TRUE(hemisphere.z >= 0.0F);
}

} // namespace

TEST(Sampling, CoversBehavior) {
    TestLowDiscrepancySequences();
    TestGeometricSamples();
}
