#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}
} // namespace

TEST(Picking, CoversBehavior) {
    using duct::math::ClosestPointRayRay;
    using duct::math::ClosestPointSegmentSegment;
    using duct::math::DistancePointRay;
    using duct::math::float3;
    using duct::math::float4x4;
    using duct::math::IntersectRayDisk;
    using duct::math::IntersectRayPlane;
    using duct::math::kHalfPi;
    using duct::math::Length;
    using duct::math::Plane;
    using duct::math::Ray;
    using duct::math::TryBuildPickingRay;

    // ClosestPointRayRay: intersecting rays
    Ray r1{{0, 0, 0}, {1, 0, 0}};
    Ray r2{{0, 1, 0}, {1, -1, 0}};
    float t1 = 0.0F;
    float t2 = 0.0F;
    ClosestPointRayRay(r1, r2, t1, t2);
    float3 p1 = r1.origin + r1.direction * t1;
    float3 p2 = r2.origin + r2.direction * t2;
    EXPECT_TRUE(AlmostEqual(Length(p1 - p2), 0.0F, 1e-3F));

    // ClosestPointRayRay: parallel rays
    Ray r3{{0, 0, 0}, {1, 0, 0}};
    Ray r4{{0, 2, 0}, {1, 0, 0}};
    ClosestPointRayRay(r3, r4, t1, t2);
    p1 = r3.origin + r3.direction * t1;
    p2 = r4.origin + r4.direction * t2;
    EXPECT_TRUE(AlmostEqual(Length(p1 - p2), 2.0F, 1e-3F));

    // ClosestPointSegmentSegment
    float tA = 0.0F;
    float tB = 0.0F;
    ClosestPointSegmentSegment({0, 0, 0}, {2, 0, 0}, {1, -1, 0}, {1, 1, 0}, tA, tB);
    EXPECT_TRUE(AlmostEqual(tA, 0.5F));
    EXPECT_TRUE(AlmostEqual(tB, 0.5F));

    // IntersectRayPlane
    Ray planeRay{{0, 0, -5}, {0, 0, 1}};
    Plane plane{{0, 0, 1}, -1};
    float t = 0.0F;
    EXPECT_TRUE(IntersectRayPlane(planeRay, plane, t));
    EXPECT_TRUE(AlmostEqual(t, 6.0F));

    // IntersectRayDisk
    Ray diskRay{{0, 0, -5}, {0, 0, 1}};
    float3 diskCenter{0, 0, 0};
    float3 diskNormal{0, 0, 1};
    EXPECT_TRUE(IntersectRayDisk(diskRay, diskCenter, diskNormal, 0.5F, t));
    EXPECT_TRUE(AlmostEqual(t, 5.0F));

    // Miss disk (outside radius)
    Ray missDiskRay{{2, 0, -5}, {0, 0, 1}};
    EXPECT_TRUE(!IntersectRayDisk(missDiskRay, diskCenter, diskNormal, 0.5F, t));

    // DistancePointRay
    float dist = DistancePointRay(float3{0, 2, 0}, Ray{{0, 0, 0}, {1, 0, 0}});
    EXPECT_TRUE(AlmostEqual(dist, 2.0F));

    // BuildPickingRay
    float4x4 proj = float4x4::TryPerspective(kHalfPi, 1.0F, 0.1F, 100.0F).Unwrap();
    float4x4 view = float4x4::TryLookAt({0, 0, 5}, {0, 0, 0}, {0, 1, 0}).Unwrap();
    float4x4 invVP = (proj * view).TryInverse().Unwrap();
    Ray pickRay = TryBuildPickingRay(960, 540, invVP, 1920, 1080).Unwrap();
    // Should point roughly toward -Z
    EXPECT_TRUE(pickRay.direction.z < 0.0F);

    Ray topRay = TryBuildPickingRay(960, 0, invVP, 1920, 1080).Unwrap();
    Ray bottomRay = TryBuildPickingRay(960, 1080, invVP, 1920, 1080).Unwrap();
    EXPECT_TRUE(topRay.direction.y > bottomRay.direction.y);
    EXPECT_TRUE(TryBuildPickingRay(960, 540, invVP, 0.0F, 1080.0F).IsErr());
}
