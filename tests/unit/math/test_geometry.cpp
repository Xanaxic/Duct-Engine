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
    using duct::math::Frustum;
    using duct::math::IntersectAABBFrustum;
    using duct::math::IntersectRayAABB;
    using duct::math::IntersectRaySphere;
    using duct::math::IntersectSphereFrustum;
    using duct::math::Ray;
    using duct::math::Sphere;
    using duct::math::float3;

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

    return 0;
}
