#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

namespace {

bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-4F) {
    return std::abs(lhs - rhs) <= epsilon;
}

duct::math::Frustum MakeBoxFrustum() {
    duct::math::Frustum frustum{};
    frustum.planes[0] = {{0.0F, 0.0F, -1.0F}, -1.0F};
    frustum.planes[1] = {{0.0F, 0.0F, 1.0F}, 10.0F};
    frustum.planes[2] = {{1.0F, 0.0F, 0.0F}, 1.0F};
    frustum.planes[3] = {{-1.0F, 0.0F, 0.0F}, 1.0F};
    frustum.planes[4] = {{0.0F, -1.0F, 0.0F}, 1.0F};
    frustum.planes[5] = {{0.0F, 1.0F, 0.0F}, 1.0F};
    return frustum;
}

} // namespace

TEST(Geometry, CoversBehavior) {
    using duct::math::AABB;
    using duct::math::float3;
    using duct::math::Frustum;
    using duct::math::IntersectAABBFrustum;
    using duct::math::IntersectRayAABB;
    using duct::math::IntersectRaySphere;
    using duct::math::IntersectSphereFrustum;
    using duct::math::Ray;
    using duct::math::Sphere;

    const Ray ray{{0.0F, 0.0F, 0.0F}, {1.0F, 0.0F, 0.0F}};
    const AABB hitBox{{2.0F, -1.0F, -1.0F}, {4.0F, 1.0F, 1.0F}};

    float tMin = 0.0F;
    float tMax = 0.0F;
    EXPECT_TRUE(IntersectRayAABB(ray, hitBox, tMin, tMax));
    EXPECT_TRUE(AlmostEqual(tMin, 2.0F));
    EXPECT_TRUE(AlmostEqual(tMax, 4.0F));

    const AABB missBox{{-4.0F, -1.0F, -1.0F}, {-2.0F, 1.0F, 1.0F}};
    EXPECT_TRUE(!IntersectRayAABB(ray, missBox, tMin, tMax));

    const Sphere sphere{{0.0F, 0.0F, -5.0F}, 1.0F};
    float t = 0.0F;
    EXPECT_TRUE(IntersectRaySphere(Ray{{0.0F, 0.0F, 0.0F}, {0.0F, 0.0F, -1.0F}}, sphere, t));
    EXPECT_TRUE(AlmostEqual(t, 4.0F));

    const Frustum frustum = MakeBoxFrustum();
    EXPECT_TRUE(IntersectSphereFrustum(Sphere{{0.0F, 0.0F, -2.0F}, 0.5F}, frustum));
    EXPECT_TRUE(!IntersectSphereFrustum(Sphere{{5.0F, 0.0F, -2.0F}, 0.5F}, frustum));

    EXPECT_TRUE(IntersectAABBFrustum(AABB{{-0.5F, -0.5F, -3.0F}, {0.5F, 0.5F, -2.0F}}, frustum));
    EXPECT_TRUE(!IntersectAABBFrustum(AABB{{3.0F, -0.5F, -3.0F}, {4.0F, 0.5F, -2.0F}}, frustum));

    // --- AABB helper functions ---
    using duct::math::AABBFromPoints;
    using duct::math::Center;
    using duct::math::Contains;
    using duct::math::Expand;
    using duct::math::Extents;
    using duct::math::SphereFromAABB;
    using duct::math::SurfaceArea;
    using duct::math::TransformAABB;
    using duct::math::Union;
    using duct::math::Volume;

    AABB box{{0, 0, 0}, {2, 4, 6}};

    // Center
    float3 center = Center(box);
    EXPECT_TRUE(AlmostEqual(center.x, 1) && AlmostEqual(center.y, 2) && AlmostEqual(center.z, 3));

    // Extents
    float3 extents = Extents(box);
    EXPECT_TRUE(AlmostEqual(extents.x, 1) && AlmostEqual(extents.y, 2) &&
                AlmostEqual(extents.z, 3));

    // SurfaceArea
    float sa = SurfaceArea(box);
    EXPECT_TRUE(AlmostEqual(sa, 2.0F * (2 * 4 + 4 * 6 + 2 * 6)));

    // Volume
    float vol = Volume(box);
    EXPECT_TRUE(AlmostEqual(vol, 48.0F));

    // Union
    AABB boxA{{0, 0, 0}, {1, 1, 1}};
    AABB boxB{{2, 2, 2}, {3, 3, 3}};
    AABB merged = Union(boxA, boxB);
    EXPECT_TRUE(AlmostEqual(merged.min.x, 0) && AlmostEqual(merged.max.x, 3));

    // Expand
    AABB expanded = Expand(boxA, float3{1, 1, 1});
    EXPECT_TRUE(AlmostEqual(expanded.min.x, -1) && AlmostEqual(expanded.max.x, 2));

    // Contains
    EXPECT_TRUE(Contains(box, float3{1, 2, 3}));
    EXPECT_TRUE(Contains(box, float3{0, 0, 0}));
    EXPECT_TRUE(!Contains(box, float3{-1, 0, 0}));
    EXPECT_TRUE(!Contains(box, float3{3, 0, 0}));

    // TransformAABB
    duct::math::float4x4 translate =
        duct::math::float4x4::TRS(float3{5, 0, 0}, duct::math::Quat::Identity(), float3{1, 1, 1});
    AABB translated = TransformAABB(translate, boxA);
    EXPECT_TRUE(AlmostEqual(translated.min.x, 5) && AlmostEqual(translated.max.x, 6));

    // SphereFromAABB
    Sphere s = SphereFromAABB(boxA);
    EXPECT_TRUE(AlmostEqual(s.center.x, 0.5F));

    // AABBFromPoints
    float3 pts[] = {{0, 0, 0}, {1, 2, 3}, {-1, 0, 2}};
    AABB fromPts = AABBFromPoints(pts, 3);
    EXPECT_TRUE(AlmostEqual(fromPts.min.x, -1) && AlmostEqual(fromPts.max.x, 1));
    EXPECT_TRUE(AlmostEqual(fromPts.max.y, 2));
}
