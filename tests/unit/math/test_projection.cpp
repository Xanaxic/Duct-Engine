#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}
} // namespace

TEST(Projection, CoversBehavior) {
    using duct::math::AABB;
    using duct::math::ComputeProjectedAABB;
    using duct::math::ComputeScreenRadius;
    using duct::math::ExtractFrustumCorners;
    using duct::math::float2;
    using duct::math::float3;
    using duct::math::float4;
    using duct::math::float4x4;
    using duct::math::Frustum;
    using duct::math::kHalfPi;
    using duct::math::ProjectWorldToClip;
    using duct::math::ProjectWorldToNDC;
    using duct::math::ProjectWorldToScreen;
    using duct::math::Quat;
    using duct::math::Ray;
    using duct::math::Sphere;
    using duct::math::TryComputeScreenRadius;
    using duct::math::TryExtractFrustumCorners;
    using duct::math::TryProjectWorldToScreen;
    using duct::math::TryUnprojectScreenToWorldRay;
    using duct::math::UnprojectScreenToWorldRay;

    // Build a simple view-projection matrix
    float4x4 proj = float4x4::Perspective(kHalfPi, 1.0F, 0.1F, 100.0F);
    float4x4 view = float4x4::LookAt({0, 0, 5}, {0, 0, 0}, {0, 1, 0});
    float4x4 viewProj = proj * view;

    // ProjectWorldToClip
    float4 clip = ProjectWorldToClip(float3{0, 0, -2}, viewProj);
    EXPECT_TRUE(std::abs(clip.w) > 0.0F);

    // ProjectWorldToNDC — center of view should be near origin
    float2 ndc = ProjectWorldToNDC(float3{0, 0, -2}, viewProj);
    EXPECT_TRUE(AlmostEqual(ndc.x, 0.0F, 0.1F) && AlmostEqual(ndc.y, 0.0F, 0.1F));

    // ProjectWorldToScreen
    float2 screen = ProjectWorldToScreen(float3{0, 0, -2}, viewProj, 1920, 1080);
    EXPECT_TRUE(screen.x > 0 && screen.x < 1920);
    EXPECT_TRUE(screen.y > 0 && screen.y < 1080);

    float2 screenUp = ProjectWorldToScreen(float3{0, 1, -2}, viewProj, 1920, 1080);
    float2 screenDown = ProjectWorldToScreen(float3{0, -1, -2}, viewProj, 1920, 1080);
    EXPECT_TRUE(screenUp.y < screen.y);
    EXPECT_TRUE(screenDown.y > screen.y);

    EXPECT_TRUE(TryProjectWorldToScreen(float3{0, 0, -2}, viewProj, 0.0F, 1080).IsErr());

    // Unproject and verify ray origin is near camera, direction toward scene
    float4x4 invViewProj = (viewProj).Inverse();
    Ray ray = UnprojectScreenToWorldRay(screen.x, screen.y, invViewProj, 1920, 1080);
    // Camera at z=5 looking at origin, ray should point toward -Z
    EXPECT_TRUE(ray.direction.z < 0.0F);
    // Origin should be near the camera's near plane
    EXPECT_TRUE(ray.origin.z > 0.0F && ray.origin.z < 6.0F);
    EXPECT_TRUE(TryUnprojectScreenToWorldRay(screen.x, screen.y, invViewProj, 1920, 0.0F).IsErr());

    // ComputeScreenRadius
    float radius = ComputeScreenRadius(Sphere{{0, 0, -2}, 0.5F}, viewProj, 1080);
    EXPECT_TRUE(radius > 0.0F);
    EXPECT_TRUE(TryComputeScreenRadius(Sphere{{0, 0, -2}, 0.5F}, viewProj, 0.0F).IsErr());

    // ComputeProjectedAABB
    AABB box{{-0.5F, -0.5F, -2.5F}, {0.5F, 0.5F, -1.5F}};
    AABB projected = ComputeProjectedAABB(box, viewProj, 1920, 1080);
    EXPECT_TRUE(projected.min.x < projected.max.x);
    EXPECT_TRUE(projected.min.y < projected.max.y);

    // ExtractFrustumCorners
    float3 corners[8];
    ExtractFrustumCorners(invViewProj, corners);
    EXPECT_TRUE(TryExtractFrustumCorners(invViewProj, nullptr).IsErr());
    // All near corners should have Z > far corners (world +Z is forward)
    for (int i = 0; i < 4; ++i) {
        EXPECT_TRUE(corners[i].z > corners[i + 4].z ||
                    std::abs(corners[i].z - corners[i + 4].z) < 1e-3F);
    }
}
