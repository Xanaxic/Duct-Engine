#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}
} // namespace

TEST(GeometryPrimitives, CoversBehavior) {
    using duct::math::AABB;
    using duct::math::Capsule;
    using duct::math::Cone;
    using duct::math::Cylinder;
    using duct::math::ExtractFrustumPlanes;
    using duct::math::float3;
    using duct::math::float4x4;
    using duct::math::Frustum;
    using duct::math::IntersectRayAABB;
    using duct::math::IntersectRayCapsule;
    using duct::math::IntersectRayCone;
    using duct::math::IntersectRayCylinder;
    using duct::math::IntersectRaySphere;
    using duct::math::IntersectRayTriangle;
    using duct::math::IntersectSphereAABB;
    using duct::math::IntersectSphereOBB;
    using duct::math::IntersectSweptAABB;
    using duct::math::kHalfPi;
    using duct::math::OBB;
    using duct::math::Ray;
    using duct::math::Sphere;
    using duct::math::Triangle;

    // --- Primitives ---

    // Triangle
    Triangle tri{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    EXPECT_TRUE(AlmostEqual(tri.Area(), 0.5F));
    auto n = tri.Normal();
    EXPECT_TRUE(AlmostEqual(n.z, 1.0F));
    auto triPlaneCp = tri.ClosestPoint(float3{0.25F, 0.25F, 2.0F});
    EXPECT_TRUE(AlmostEqual(triPlaneCp.x, 0.25F));
    EXPECT_TRUE(AlmostEqual(triPlaneCp.y, 0.25F));
    EXPECT_TRUE(AlmostEqual(triPlaneCp.z, 0.0F));

    // Barycentric: centroid should be (1/3, 1/3, 1/3)
    auto bc = tri.Barycentric(float3{1.0F / 3.0F, 1.0F / 3.0F, 0.0F});
    EXPECT_TRUE(AlmostEqual(bc.x, 1.0F / 3.0F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(bc.y, 1.0F / 3.0F, 1e-3F));

    // Capsule closest point
    Capsule cap{{0, 0, 0}, {0, 2, 0}, 0.5F};
    auto cp = cap.ClosestPoint(float3{2, 1, 0});
    EXPECT_TRUE(AlmostEqual(duct::math::Length(cp - float3{0.5F, 1, 0}), 0, 1e-4F));
    auto capInside = cap.ClosestPoint(float3{0.25F, 1.0F, 0.0F});
    EXPECT_TRUE(AlmostEqual(capInside.x, 0.25F));
    EXPECT_TRUE(AlmostEqual(capInside.y, 1.0F));

    Capsule sphereCap{{0, 0, 0}, {0, 0, 0}, 1.0F};
    auto sphereCapCp = sphereCap.ClosestPoint(float3{2, 0, 0});
    EXPECT_TRUE(AlmostEqual(sphereCapCp.x, 1.0F));

    // Cylinder closest point
    Cylinder cyl{{0, -2, 0}, {0, 2, 0}, 0.5F};
    auto cylCp = cyl.ClosestPoint(float3{2, 0, 0});
    EXPECT_TRUE(AlmostEqual(cylCp.x, 0.5F, 1e-3F));
    auto cylCapCp = cyl.ClosestPoint(float3{0.25F, 3.0F, 0.0F});
    EXPECT_TRUE(AlmostEqual(cylCapCp.x, 0.25F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(cylCapCp.y, 2.0F, 1e-3F));

    // Cone closest point (point at apex)
    Cone cone{{0, 1, 0}, {0, -1, 0}, 3.14159F / 8, 2.0F};
    auto coneCp = cone.ClosestPoint(float3{0, 1.1F, 0});
    EXPECT_TRUE(AlmostEqual(duct::math::Length(coneCp - cone.apex), 0, 1e-3F));
    auto coneCapCp = cone.ClosestPoint(float3{0.2F, -2.0F, 0.0F});
    EXPECT_TRUE(AlmostEqual(coneCapCp.y, -1.0F, 1e-3F));

    // --- Intersection Tests ---

    // Ray-Triangle
    Ray ray{{0, 0, -1}, {0, 0, 1}};
    Triangle tri2{{-1, -1, 0}, {1, -1, 0}, {0, 1, 0}};
    float t = 0.0F;
    float u = 0.0F;
    float v = 0.0F;
    EXPECT_TRUE(IntersectRayTriangle(ray, tri2, t, u, v));
    EXPECT_TRUE(AlmostEqual(t, 1.0F));

    // Miss (ray parallel to triangle plane)
    Ray rayParallel{{0, 0, -1}, {1, 0, 0}};
    EXPECT_TRUE(!IntersectRayTriangle(rayParallel, tri2, t, u, v));

    // Ray-Capsule
    Capsule cap2{{0, -2, 0}, {0, 2, 0}, 0.5F};
    Ray rayHit{{0, 0, -5}, {0, 0, 1}};
    EXPECT_TRUE(IntersectRayCapsule(rayHit, cap2, t));
    EXPECT_TRUE(AlmostEqual(t, 4.5F)); // hits near base
    Ray capsuleAxisRay{{0, -5, 0}, {0, 1, 0}};
    EXPECT_TRUE(IntersectRayCapsule(capsuleAxisRay, cap2, t));
    EXPECT_TRUE(AlmostEqual(t, 2.5F));

    // Ray-Cylinder
    Cylinder cyl2{{0, -2, 0}, {0, 2, 0}, 0.5F};
    EXPECT_TRUE(IntersectRayCylinder(rayHit, cyl2, t));
    Ray cylinderCapRay{{0, 3, 0}, {0, -1, 0}};
    EXPECT_TRUE(IntersectRayCylinder(cylinderCapRay, cyl2, t));
    EXPECT_TRUE(AlmostEqual(t, 1.0F));

    // Ray-Cone
    Cone cone2{{0, 2, 0}, {0, -1, 0}, 3.14159F / 8, 2.0F};
    Ray coneRay{{0, 3, 0}, {0, -1, 0}};
    EXPECT_TRUE(IntersectRayCone(coneRay, cone2, t));
    EXPECT_TRUE(AlmostEqual(t, 1.0F));

    // Sphere-AABB
    Sphere sphere{{0, 0, 0}, 1.0F};
    AABB aabb{{0.5F, 0, 0}, {3, 1, 1}};
    EXPECT_TRUE(IntersectSphereAABB(sphere, aabb)); // sphere overlaps aabb

    AABB aabbFar{{10, 0, 0}, {12, 1, 1}};
    EXPECT_TRUE(!IntersectSphereAABB(sphere, aabbFar));

    // OBB::FromAABB
    AABB sourceAabb{{-2, -3, -4}, {4, 6, 8}};
    OBB obbFromAabb = OBB::FromAABB(sourceAabb);
    EXPECT_TRUE(AlmostEqual(obbFromAabb.center.x, 1.0F));
    EXPECT_TRUE(AlmostEqual(obbFromAabb.center.y, 1.5F));
    EXPECT_TRUE(AlmostEqual(obbFromAabb.center.z, 2.0F));
    EXPECT_TRUE(AlmostEqual(obbFromAabb.extents.x, 3.0F));
    EXPECT_TRUE(AlmostEqual(obbFromAabb.extents.y, 4.5F));
    EXPECT_TRUE(AlmostEqual(obbFromAabb.extents.z, 6.0F));

    // Sphere-OBB
    OBB obb{{3, 0, 0}, {1, 1, 1}};
    EXPECT_TRUE(IntersectSphereOBB(Sphere{{3, 0, 0}, 0.5F}, obb));

    // Swept AABB
    AABB boxA{{0, 0, 0}, {1, 1, 1}};
    AABB boxB{{5, 0, 0}, {6, 1, 1}};
    float tFirst = 0.0F;
    float tLast = 0.0F;
    EXPECT_TRUE(IntersectSweptAABB(boxA, {4, 0, 0}, boxB, {0, 0, 0}, tFirst, tLast));

    // ExtractFrustumPlanes
    float4x4 proj = float4x4::TryPerspective(kHalfPi, 1.0F, 0.1F, 100.0F).Unwrap();
    float4x4 view = float4x4::TryLookAt({0, 0, 5}, {0, 0, 0}, {0, 1, 0}).Unwrap();
    Frustum frustum = ExtractFrustumPlanes(proj * view);
    // A point in front of camera should be inside
    Sphere visibleSphere{{0, 0, -2}, 0.5F};
    EXPECT_TRUE(duct::math::IntersectSphereFrustum(visibleSphere, frustum));
    Sphere tooNearSphere{{0, 0, 4.95F}, 0.005F};
    EXPECT_TRUE(!duct::math::IntersectSphereFrustum(tooNearSphere, frustum));
    Sphere tooFarSphere{{0, 0, -200.0F}, 0.5F};
    EXPECT_TRUE(!duct::math::IntersectSphereFrustum(tooFarSphere, frustum));
}
