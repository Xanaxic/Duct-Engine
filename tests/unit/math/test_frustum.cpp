#include "engine/core/math/math.h"

#include <cassert>

int main() {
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
    const float4x4 projection = float4x4::Perspective(kHalfPi, 1.0F, zNear, zFar);
    const float4x4 view = float4x4::LookAt(float3{0.0F, 0.0F, 0.0F},
                                           float3{0.0F, 0.0F, -1.0F},
                                           float3{0.0F, 1.0F, 0.0F});
    const auto frustum = BuildFrustumFromViewProjection(projection * view);

    assert(ClassifySphereFrustum(Sphere{{0.0F, 0.0F, -0.05F}, 0.01F}, frustum) ==
           FrustumTest::Outside);
    assert(ClassifySphereFrustum(Sphere{{0.0F, 0.0F, -zNear}, 0.0F}, frustum) !=
           FrustumTest::Outside);
    assert(ClassifySphereFrustum(Sphere{{0.0F, 0.0F, -1.0F}, 0.25F}, frustum) !=
           FrustumTest::Outside);
    assert(ClassifySphereFrustum(Sphere{{0.0F, 0.0F, -11.0F}, 0.25F}, frustum) ==
           FrustumTest::Outside);

    assert(ClassifyAABBFrustum(AABB{{-0.1F, -0.1F, -0.08F}, {0.1F, 0.1F, -0.04F}},
                               frustum) == FrustumTest::Outside);
    assert(ClassifyAABBFrustum(AABB{{-0.5F, -0.5F, -2.0F}, {0.5F, 0.5F, -1.0F}},
                               frustum) != FrustumTest::Outside);

    return 0;
}