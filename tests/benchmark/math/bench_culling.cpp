#include "bench_utils.h"

#include "engine/core/math/math.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

// Register flush environment once per process (§4.4).
static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

TEST(CullingBenchmark, PrintsTiming) {
    using duct::math::AABB;
    using duct::math::Frustum;
    using duct::math::Plane;
    using duct::math::Sphere;
    using duct::math::TryCullAABBs;
    using duct::math::TryCullSpheres;

    constexpr size_t kCount = 10000;
    std::vector<AABB> aabbs(kCount);
    std::vector<Sphere> spheres(kCount);
    std::vector<uint8_t> mask(kCount);

    constexpr size_t kGridX = 25;
    constexpr size_t kGridY = 20;
    constexpr size_t kGridZ = 20;
    constexpr size_t kChecksumIndex = 6234;
    static_assert(kGridX * kGridY * kGridZ == kCount);

    // Generate a compact 3D grid that exercises all frustum planes.
    for (size_t i = 0; i < kCount; ++i) {
        float cx = static_cast<float>(i % kGridX) * 2.0F - 24.0F;
        float cy = static_cast<float>((i / kGridX) % kGridY) * 2.0F - 20.0F;
        float cz = static_cast<float>(i / (kGridX * kGridY)) * 2.0F - 20.0F;
        aabbs[i] = AABB{{cx, cy, cz}, {cx + 1.0F, cy + 1.0F, cz + 1.0F}};
        spheres[i] = Sphere{{cx + 0.5F, cy + 0.5F, cz + 0.5F}, 0.5F};
    }

    Frustum f{};
    f.planes[0] = {{1, 0, 0}, 10};
    f.planes[1] = {{-1, 0, 0}, 10};
    f.planes[2] = {{0, 1, 0}, 10};
    f.planes[3] = {{0, -1, 0}, 10};
    f.planes[4] = {{0, 0, 1}, 10};
    f.planes[5] = {{0, 0, -1}, 10};

    constexpr int kIterations = 100;

    {
        const auto aabbResult = duct::bench::Measure<8>(kIterations, [&](int iters) {
            double cs = 0.0;
            for (int n = 0; n < iters; ++n) {
                TryCullAABBs(aabbs, f, mask).Unwrap();
                cs += static_cast<double>(mask[kChecksumIndex]);
            }
            return cs;
        });
        duct::bench::PrintResult("CullAABBs 10K", aabbResult);
        duct::bench::Record("CullAABBs 10K", "culling", aabbResult, kIterations);
    }

    {
        const auto sphereResult = duct::bench::Measure<8>(kIterations, [&](int iters) {
            double cs = 0.0;
            for (int n = 0; n < iters; ++n) {
                TryCullSpheres(spheres, f, mask).Unwrap();
                cs += static_cast<double>(mask[kChecksumIndex]);
            }
            return cs;
        });
        duct::bench::PrintResult("CullSpheres 10K", sphereResult);
        duct::bench::Record("CullSpheres 10K", "culling", sphereResult, kIterations);
    }
}
