#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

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

int main() {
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
    assert(IntersectRayAABB(ray, hitBox, tMin, tMax));
    assert(AlmostEqual(tMin, 2.0F));
    assert(AlmostEqual(tMax, 4.0F));

    const AABB missBox{{-4.0F, -1.0F, -1.0F}, {-2.0F, 1.0F, 1.0F}};
    assert(!IntersectRayAABB(ray, missBox, tMin, tMax));

    const Sphere sphere{{0.0F, 0.0F, -5.0F}, 1.0F};
    float t = 0.0F;
    assert(IntersectRaySphere(Ray{{0.0F, 0.0F, 0.0F}, {0.0F, 0.0F, -1.0F}}, sphere, t));
    assert(AlmostEqual(t, 4.0F));

    const Frustum frustum = MakeBoxFrustum();
    assert(IntersectSphereFrustum(Sphere{{0.0F, 0.0F, -2.0F}, 0.5F}, frustum));
    assert(!IntersectSphereFrustum(Sphere{{5.0F, 0.0F, -2.0F}, 0.5F}, frustum));

    assert(IntersectAABBFrustum(AABB{{-0.5F, -0.5F, -3.0F}, {0.5F, 0.5F, -2.0F}}, frustum));
    assert(!IntersectAABBFrustum(AABB{{3.0F, -0.5F, -3.0F}, {4.0F, 0.5F, -2.0F}}, frustum));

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
    assert(AlmostEqual(center.x, 1) && AlmostEqual(center.y, 2) && AlmostEqual(center.z, 3));

    // Extents
    float3 extents = Extents(box);
    assert(AlmostEqual(extents.x, 1) && AlmostEqual(extents.y, 2) && AlmostEqual(extents.z, 3));

    // SurfaceArea
    float sa = SurfaceArea(box);
    assert(AlmostEqual(sa, 2.0F * (2 * 4 + 4 * 6 + 2 * 6)));

    // Volume
    float vol = Volume(box);
    assert(AlmostEqual(vol, 48.0F));

    // Union
    AABB boxA{{0, 0, 0}, {1, 1, 1}};
    AABB boxB{{2, 2, 2}, {3, 3, 3}};
    AABB merged = Union(boxA, boxB);
    assert(AlmostEqual(merged.min.x, 0) && AlmostEqual(merged.max.x, 3));

    // Expand
    AABB expanded = Expand(boxA, float3{1, 1, 1});
    assert(AlmostEqual(expanded.min.x, -1) && AlmostEqual(expanded.max.x, 2));

    // Contains
    assert(Contains(box, float3{1, 2, 3}));
    assert(Contains(box, float3{0, 0, 0}));
    assert(!Contains(box, float3{-1, 0, 0}));
    assert(!Contains(box, float3{3, 0, 0}));

    // TransformAABB
    duct::math::float4x4 translate =
        duct::math::float4x4::TRS(float3{5, 0, 0}, duct::math::Quat::Identity(), float3{1, 1, 1});
    AABB translated = TransformAABB(translate, boxA);
    assert(AlmostEqual(translated.min.x, 5) && AlmostEqual(translated.max.x, 6));

    // SphereFromAABB
    Sphere s = SphereFromAABB(boxA);
    assert(AlmostEqual(s.center.x, 0.5F));

    // AABBFromPoints
    float3 pts[] = {{0, 0, 0}, {1, 2, 3}, {-1, 0, 2}};
    AABB fromPts = AABBFromPoints(pts, 3);
    assert(AlmostEqual(fromPts.min.x, -1) && AlmostEqual(fromPts.max.x, 1));
    assert(AlmostEqual(fromPts.max.y, 2));

    return 0;
}
