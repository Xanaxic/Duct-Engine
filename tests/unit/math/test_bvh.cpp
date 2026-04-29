#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>
#include <vector>

int main() {
    using duct::math::AABB;
    using duct::math::BuildBVH;
    using duct::math::BVHPrimitive;
    using duct::math::ClassifyAABBFrustum;
    using duct::math::Frustum;
    using duct::math::FrustumTest;
    using duct::math::IntersectRayAABB;
    using duct::math::IntersectRayBVH;
    using duct::math::QueryFrustumBVH;
    using duct::math::Ray;

    // Build a BVH with 8 primitives in a 2x2x2 grid
    std::vector<BVHPrimitive> prims;
    for (int z = 0; z < 2; ++z) {
        for (int y = 0; y < 2; ++y) {
            for (int x = 0; x < 2; ++x) {
                float fx = static_cast<float>(x);
                float fy = static_cast<float>(y);
                float fz = static_cast<float>(z);
                prims.push_back({
                    AABB{{fx, fy, fz}, {fx + 1.0F, fy + 1.0F, fz + 1.0F}},
                    static_cast<uint32_t>(x + y * 2 + z * 4),
                });
            }
        }
    }

    auto [nodes, sortedPrims] = BuildBVH(std::move(prims));
    assert(!nodes.empty());
    assert(sortedPrims.size() == 8);
        assert(nodes[0].bounds.min.x <= 0.0F && nodes[0].bounds.min.y <= 0.0F &&
            nodes[0].bounds.min.z <= 0.0F);
        assert(nodes[0].bounds.max.x >= 2.0F && nodes[0].bounds.max.y >= 2.0F &&
            nodes[0].bounds.max.z >= 2.0F);

    // Ray query: shoot a ray through the center of the grid
    Ray ray{{0.5F, 0.5F, -1.0F}, {0.0F, 0.0F, 1.0F}};
    float t = 0;
    uint32_t id = 0xFFFFFFFF;
    bool hit = IntersectRayBVH(ray, nodes, sortedPrims, t, id);
    assert(hit);
    assert(t >= 1.0F); // first box at z=0, ray starts at z=-1
    assert(id < 8);

    // Ray miss: shoot upward from below
    Ray missRay{{0.5F, 0.5F, -1.0F}, {1.0F, 0.0F, 0.0F}};
    assert(!IntersectRayBVH(missRay, nodes, sortedPrims, t, id));

    // Frustum query: box frustum covering [0.5, 1.5]³ (should see ~8 boxes)
    Frustum f{};
    f.planes[0] = {{ 1,  0,  0}, 0.5F};  // Left:   x >= -0.5
    f.planes[1] = {{-1,  0,  0}, 1.5F};  // Right:  x <=  1.5
    f.planes[2] = {{ 0,  1,  0}, 0.5F};  // Bottom: y >= -0.5
    f.planes[3] = {{ 0, -1,  0}, 1.5F};  // Top:    y <=  1.5
    f.planes[4] = {{ 0,  0,  1}, 0.5F};  // Near:   z >= -0.5
    f.planes[5] = {{ 0,  0, -1}, 1.5F};  // Far:    z <=  1.5

    uint32_t visibleCount = 0;
    QueryFrustumBVH(nodes, sortedPrims, f, [&](uint32_t) { ++visibleCount; });
    assert(visibleCount > 0 && visibleCount <= 8);

    uint32_t bruteVisibleCount = 0;
    for (const BVHPrimitive& prim : sortedPrims) {
        if (ClassifyAABBFrustum(prim.bounds, f) != FrustumTest::Outside) {
            ++bruteVisibleCount;
        }
    }
    assert(visibleCount == bruteVisibleCount);

    // Empty BVH
    auto [emptyNodes, emptyPrims] = BuildBVH({});
    assert(emptyNodes.empty());

    // Single primitive BVH
    std::vector<BVHPrimitive> single = {{{AABB{{0, 0, 0}, {1, 1, 1}}}, 42}};
    auto [sn, sp] = BuildBVH(std::move(single));
    assert(!sn.empty());
    assert(sn[0].isLeaf && sn[0].primitiveCount == 1);

    // Verify brute-force equivalence: BVH ray query should match exhaustive search
    std::vector<BVHPrimitive> randomPrims;
    for (int i = 0; i < 50; ++i) {
        float cx = static_cast<float>(i % 10) * 0.5F;
        float cy = static_cast<float>((i / 10) % 10) * 0.5F;
        randomPrims.push_back({AABB{{cx, cy, -3}, {cx + 0.4F, cy + 0.4F, 0}}, static_cast<uint32_t>(i)});
    }
    auto [randNodes, randPrims] = BuildBVH(std::move(randomPrims));
    Ray testRay{{1, 1, -10}, {0, 0, 1}};
    float bvhT = 0;
    uint32_t bvhId = 0xFFFFFFFF;
    bool bvhHit = IntersectRayBVH(testRay, randNodes, randPrims, bvhT, bvhId);

    float bruteT = std::numeric_limits<float>::max();
    uint32_t bruteId = 0xFFFFFFFF;
    bool bruteHit = false;
    for (size_t i = 0; i < randPrims.size(); ++i) {
        float pt0 = 0.0F;
        float pt1 = 0.0F;
        if (IntersectRayAABB(testRay, randPrims[i].bounds, pt0, pt1)) {
            if (pt0 < bruteT) {
                bruteT = pt0;
                bruteId = randPrims[i].id;
                bruteHit = true;
            }
        }
    }
    assert(bvhHit == bruteHit);
    if (bvhHit) {
        assert(bvhId == bruteId);
        assert(std::abs(bvhT - bruteT) < 1e-4F);
    }

    return 0;
}
