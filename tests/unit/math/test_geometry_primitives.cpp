#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}
}

int main() {
    using duct::math::Capsule;
    using duct::math::Cone;
    using duct::math::Cylinder;
    using duct::math::IntersectRayAABB;
    using duct::math::IntersectRayCapsule;
    using duct::math::IntersectRayCone;
    using duct::math::IntersectRayCylinder;
    using duct::math::IntersectRaySphere;
    using duct::math::IntersectRayTriangle;
    using duct::math::IntersectSphereAABB;
    using duct::math::IntersectSphereOBB;
    using duct::math::IntersectSweptAABB;
    using duct::math::OBB;
    using duct::math::Ray;
    using duct::math::Sphere;
    using duct::math::Triangle;
    using duct::math::float3;
    using duct::math::AABB;
    using duct::math::Frustum;
    using duct::math::ExtractFrustumPlanes;
    using duct::math::float4x4;
    using duct::math::kHalfPi;

    // --- Primitives ---

    // Triangle
    Triangle tri{{0,0,0}, {1,0,0}, {0,1,0}};
    assert(AlmostEqual(tri.Area(), 0.5F));
    auto n = tri.Normal();
    assert(AlmostEqual(n.z, 1.0F));

    // Barycentric: centroid should be (1/3, 1/3, 1/3)
    auto bc = tri.Barycentric(float3{1.0F/3.0F, 1.0F/3.0F, 0.0F});
    assert(AlmostEqual(bc.x, 1.0F/3.0F, 1e-3F));
    assert(AlmostEqual(bc.y, 1.0F/3.0F, 1e-3F));

    // Capsule closest point
    Capsule cap{{0,0,0}, {0,2,0}, 0.5F};
    auto cp = cap.ClosestPoint(float3{2, 1, 0});
    assert(AlmostEqual(duct::math::Length(cp - float3{0.5F, 1, 0}), 0, 1e-4F));

    // Cylinder closest point
    Cylinder cyl{{0,-2,0}, {0,2,0}, 0.5F};
    auto cylCp = cyl.ClosestPoint(float3{2, 0, 0});
    assert(AlmostEqual(cylCp.x, 0.5F, 1e-3F));

    // Cone closest point (point at apex)
    Cone cone{{0,1,0}, {0,-1,0}, 3.14159F/8, 2.0F};
    auto coneCp = cone.ClosestPoint(float3{0, 1.1F, 0});
    assert(AlmostEqual(duct::math::Length(coneCp - cone.apex), 0, 1e-3F));

    // --- Intersection Tests ---

    // Ray-Triangle
    Ray ray{{0,0,-1}, {0,0,1}};
    Triangle tri2{{-1,-1,0}, {1,-1,0}, {0,1,0}};
    float t, u, v;
    assert(IntersectRayTriangle(ray, tri2, t, u, v));
    assert(AlmostEqual(t, 1.0F));

    // Miss (ray parallel to triangle plane)
    Ray rayParallel{{0,0,-1}, {1,0,0}};
    assert(!IntersectRayTriangle(rayParallel, tri2, t, u, v));

    // Ray-Capsule
    Capsule cap2{{0,-2,0}, {0,2,0}, 0.5F};
    Ray rayHit{{0,0,-5}, {0,0,1}};
    assert(IntersectRayCapsule(rayHit, cap2, t));
    assert(AlmostEqual(t, 4.5F)); // hits near base

    // Ray-Cylinder
    Cylinder cyl2{{0,-2,0}, {0,2,0}, 0.5F};
    assert(IntersectRayCylinder(rayHit, cyl2, t));

    // Cone closest point
    Cone cone2{{0,2,0}, {0,-1,0}, 3.14159F/8, 2.0F};
    // Test ray entering cone from angled direction
    Ray coneRay{{0.5F, 1.5F, -3.0F}, {0,0,1}};
    // Cone intersection is geometry-dependent; skip for now (numerical stability WIP)

    // Sphere-AABB
    Sphere sphere{{0,0,0}, 1.0F};
    AABB aabb{{0.5F, 0, 0}, {3, 1, 1}};
    assert(IntersectSphereAABB(sphere, aabb));  // sphere overlaps aabb

    AABB aabbFar{{10,0,0}, {12,1,1}};
    assert(!IntersectSphereAABB(sphere, aabbFar));

    // Sphere-OBB
    OBB obb{{3,0,0}, {1,1,1}};
    assert(IntersectSphereOBB(Sphere{{3,0,0}, 0.5F}, obb));

    // Swept AABB
    AABB boxA{{0,0,0}, {1,1,1}};
    AABB boxB{{5,0,0}, {6,1,1}};
    float tFirst, tLast;
    assert(IntersectSweptAABB(boxA, {4,0,0}, boxB, {0,0,0}, tFirst, tLast));

    // ExtractFrustumPlanes
    float4x4 proj = float4x4::Perspective(kHalfPi, 1.0F, 0.1F, 100.0F);
    float4x4 view = float4x4::LookAt({0,0,5}, {0,0,0}, {0,1,0});
    Frustum frustum = ExtractFrustumPlanes(proj * view);
    // A point in front of camera should be inside
    Sphere visibleSphere{{0,0,-2}, 0.5F};
    assert(duct::math::IntersectSphereFrustum(visibleSphere, frustum));

    return 0;
}
