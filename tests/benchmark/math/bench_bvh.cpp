#include "bench_utils.h"

#include "engine/core/math/math.h"

#include <gtest/gtest.h>

#include <vector>

// Register flush environment once per process (§4.4).
static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

TEST(BvhBenchmark, PrintsTiming) {
    using duct::math::AABB;
    using duct::math::BuildBVH;
    using duct::math::BVHPrimitive;
    using duct::math::Frustum;
    using duct::math::IntersectRayBVH;
    using duct::math::QueryFrustumBVH;
    using duct::math::Ray;

    constexpr int kPrimCount = 1000;
    constexpr int kGridWidth = 10;
    std::vector<BVHPrimitive> primitives(kPrimCount);
    for (int i = 0; i < kPrimCount; ++i) {
        float cx = static_cast<float>(i % kGridWidth) * 0.5F;
        float cy = static_cast<float>((i / kGridWidth) % kGridWidth) * 0.5F;
        float cz = static_cast<float>(i / (kGridWidth * kGridWidth)) * 0.5F;
        primitives[i] = {AABB{{cx, cy, cz}, {cx + 0.4F, cy + 0.4F, cz + 0.4F}},
                         static_cast<uint32_t>(i)};
    }

    auto [nodes, sortedPrims] = BuildBVH(std::move(primitives));

    // BVH build — iterations=20
    {
        const auto buildResult = duct::bench::Measure<8>(20, [&](int iters) {
            double cs = 0.0;
            for (int n = 0; n < iters; ++n) {
                std::vector<BVHPrimitive> copy = sortedPrims;
                auto [n2, p2] = BuildBVH(std::move(copy));
                cs += static_cast<double>(n2.size());
            }
            return cs;
        });
        duct::bench::PrintResult("BVH Build 1K", buildResult);
        duct::bench::Record("BVH Build 1K", "bvh", buildResult, 20);
    }

    // BVH ray query — iterations=500
    Ray ray{{2.25F, 2.25F, -2.0F}, {0, 0, 1}};
    {
        const auto rayResult = duct::bench::Measure<8>(500, [&](int iters) {
            double cs = 0.0;
            float t = 0.0F;
            uint32_t id = 0;
            for (int n = 0; n < iters; ++n) {
                if (IntersectRayBVH(ray, nodes, sortedPrims, t, id))
                    cs += t;
            }
            return cs;
        });
        duct::bench::PrintResult("BVH RayQuery", rayResult);
        duct::bench::Record("BVH RayQuery", "bvh", rayResult, 500);
    }

    // BVH frustum query — iterations=500
    Frustum f{};
    f.planes[0] = {{1, 0, 0}, 5};
    f.planes[1] = {{-1, 0, 0}, 5};
    f.planes[2] = {{0, 1, 0}, 5};
    f.planes[3] = {{0, -1, 0}, 5};
    f.planes[4] = {{0, 0, 1}, 5};
    f.planes[5] = {{0, 0, -1}, 5};

    {
        const auto frustumResult = duct::bench::Measure<8>(500, [&](int iters) {
            double cs = 0.0;
            for (int n = 0; n < iters; ++n) {
                uint32_t count = 0;
                QueryFrustumBVH(nodes, sortedPrims, f, [&](uint32_t) { ++count; });
                cs += static_cast<double>(count);
            }
            return cs;
        });
        duct::bench::PrintResult("BVH FrustumQuery", frustumResult);
        duct::bench::Record("BVH FrustumQuery", "bvh", frustumResult, 500);
    }
}
