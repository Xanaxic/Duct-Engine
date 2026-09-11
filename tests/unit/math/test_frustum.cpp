#include "engine/core/math/math.h"

#include <gtest/gtest.h>

TEST(Frustum, CoversBehavior) {
    using duct::math::AABB;
    using duct::math::BuildFrustumFromViewProjection;
    using duct::math::ClassifyAABBFrustum;
    using duct::math::ClassifySphereFrustum;
    using duct::math::float3;
    using duct::math::float4x4;
    using duct::math::FrustumTest;
    using duct::math::kHalfPi;
    using duct::math::Sphere;

    const float zNear = 0.1F;
    const float zFar = 10.0F;
    const float4x4 projection = float4x4::TryPerspective(kHalfPi, 1.0F, zNear, zFar).Unwrap();
    const float4x4 view = float4x4::TryLookAt(float3{0.0F, 0.0F, 0.0F}, float3{0.0F, 0.0F, -1.0F},
                                              float3{0.0F, 1.0F, 0.0F})
                              .Unwrap();
    const auto frustum = BuildFrustumFromViewProjection(projection * view);

    EXPECT_TRUE(ClassifySphereFrustum(Sphere{{0.0F, 0.0F, -0.05F}, 0.01F}, frustum) ==
                FrustumTest::Outside);
    EXPECT_TRUE(ClassifySphereFrustum(Sphere{{0.0F, 0.0F, -zNear}, 0.0F}, frustum) !=
                FrustumTest::Outside);
    EXPECT_TRUE(ClassifySphereFrustum(Sphere{{0.0F, 0.0F, -1.0F}, 0.25F}, frustum) !=
                FrustumTest::Outside);
    EXPECT_TRUE(ClassifySphereFrustum(Sphere{{0.0F, 0.0F, -11.0F}, 0.25F}, frustum) ==
                FrustumTest::Outside);

    EXPECT_TRUE(ClassifyAABBFrustum(AABB{{-0.1F, -0.1F, -0.08F}, {0.1F, 0.1F, -0.04F}}, frustum) ==
                FrustumTest::Outside);
    EXPECT_TRUE(ClassifyAABBFrustum(AABB{{-0.5F, -0.5F, -2.0F}, {0.5F, 0.5F, -1.0F}}, frustum) !=
                FrustumTest::Outside);
}