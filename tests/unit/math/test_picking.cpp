#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}
} // namespace

int main() {
    using duct::math::BuildPickingRay;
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
    assert(AlmostEqual(Length(p1 - p2), 0.0F, 1e-3F));

    // ClosestPointRayRay: parallel rays
    Ray r3{{0, 0, 0}, {1, 0, 0}};
    Ray r4{{0, 2, 0}, {1, 0, 0}};
    ClosestPointRayRay(r3, r4, t1, t2);
    p1 = r3.origin + r3.direction * t1;
    p2 = r4.origin + r4.direction * t2;
    assert(AlmostEqual(Length(p1 - p2), 2.0F, 1e-3F));

    // ClosestPointSegmentSegment
    float tA = 0.0F;
    float tB = 0.0F;
    ClosestPointSegmentSegment({0, 0, 0}, {2, 0, 0}, {1, -1, 0}, {1, 1, 0}, tA, tB);
    assert(AlmostEqual(tA, 0.5F));
    assert(AlmostEqual(tB, 0.5F));

    // IntersectRayPlane
    Ray planeRay{{0, 0, -5}, {0, 0, 1}};
    Plane plane{{0, 0, 1}, -1};
    float t = 0.0F;
    assert(IntersectRayPlane(planeRay, plane, t));
    assert(AlmostEqual(t, 6.0F));

    // IntersectRayDisk
    Ray diskRay{{0, 0, -5}, {0, 0, 1}};
    float3 diskCenter{0, 0, 0};
    float3 diskNormal{0, 0, 1};
    assert(IntersectRayDisk(diskRay, diskCenter, diskNormal, 0.5F, t));
    assert(AlmostEqual(t, 5.0F));

    // Miss disk (outside radius)
    Ray missDiskRay{{2, 0, -5}, {0, 0, 1}};
    assert(!IntersectRayDisk(missDiskRay, diskCenter, diskNormal, 0.5F, t));

    // DistancePointRay
    float dist = DistancePointRay(float3{0, 2, 0}, Ray{{0, 0, 0}, {1, 0, 0}});
    assert(AlmostEqual(dist, 2.0F));

    // BuildPickingRay
    float4x4 proj = float4x4::Perspective(kHalfPi, 1.0F, 0.1F, 100.0F);
    float4x4 view = float4x4::LookAt({0, 0, 5}, {0, 0, 0}, {0, 1, 0});
    float4x4 invVP = (proj * view).Inverse();
    Ray pickRay = BuildPickingRay(960, 540, invVP, 1920, 1080);
    // Should point roughly toward -Z
    assert(pickRay.direction.z < 0.0F);

    Ray topRay = BuildPickingRay(960, 0, invVP, 1920, 1080);
    Ray bottomRay = BuildPickingRay(960, 1080, invVP, 1920, 1080);
    assert(topRay.direction.y > bottomRay.direction.y);
    assert(TryBuildPickingRay(960, 540, invVP, 0.0F, 1080.0F).IsErr());

    return 0;
}
