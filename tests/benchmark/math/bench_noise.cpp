#include "bench_utils.h"

#include "engine/core/math/math.h"

#include <gtest/gtest.h>

// Register flush environment once per process (§4.4).
static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

TEST(NoiseBenchmark, PrintsTiming) {
    using duct::math::PerlinNoise2D;
    using duct::math::SimplexNoise2D;
    using duct::math::TryDomainWarp2D;
    using duct::math::TryDomainWarp3D;
    using duct::math::TryFBM2D;
    using duct::math::TryRidgedNoise2D;
    using duct::math::TryRidgedNoise3D;
    using duct::math::WorleyNoise2D;

    constexpr int kIterations = 5000;

    {
        const auto perlinResult = duct::bench::Measure<8>(kIterations, [&](int iters) {
            double cs = 0.0;
            for (int n = 0; n < iters; ++n) {
                float x = static_cast<float>(n) * 0.1F;
                float y = static_cast<float>(n) * 0.07F;
                cs += static_cast<double>(PerlinNoise2D(x, y, 42));
            }
            return cs;
        });
        duct::bench::PrintResult("PerlinNoise2D", perlinResult);
        duct::bench::Record("PerlinNoise2D", "noise", perlinResult, kIterations);
    }

    {
        const auto simplexResult = duct::bench::Measure<8>(kIterations, [&](int iters) {
            double cs = 0.0;
            for (int n = 0; n < iters; ++n) {
                float x = static_cast<float>(n) * 0.1F;
                float y = static_cast<float>(n) * 0.07F;
                cs += static_cast<double>(SimplexNoise2D(x, y, 42));
            }
            return cs;
        });
        duct::bench::PrintResult("SimplexNoise2D", simplexResult);
        duct::bench::Record("SimplexNoise2D", "noise", simplexResult, kIterations);
    }

    {
        const auto worleyResult = duct::bench::Measure<8>(kIterations, [&](int iters) {
            double cs = 0.0;
            for (int n = 0; n < iters; ++n) {
                float x = static_cast<float>(n) * 0.1F;
                float y = static_cast<float>(n) * 0.07F;
                cs += static_cast<double>(WorleyNoise2D(x, y, 42));
            }
            return cs;
        });
        duct::bench::PrintResult("WorleyNoise2D", worleyResult);
        duct::bench::Record("WorleyNoise2D", "noise", worleyResult, kIterations);
    }

    // FBM and Ridged variants use kIterations/5 = 1000.
    {
        const auto fbmResult = duct::bench::Measure<8>(kIterations / 5, [&](int iters) {
            double cs = 0.0;
            for (int n = 0; n < iters; ++n) {
                float x = static_cast<float>(n) * 0.02F;
                float y = static_cast<float>(n) * 0.015F;
                cs += static_cast<double>(TryFBM2D(x, y, 6, 2.0F, 0.5F, 42).Unwrap());
            }
            return cs;
        });
        duct::bench::PrintResult("FBM2D (6oct)", fbmResult);
        duct::bench::Record("FBM2D (6oct)", "noise", fbmResult, kIterations / 5);
    }

    {
        const auto ridged2DResult = duct::bench::Measure<8>(kIterations / 5, [&](int iters) {
            double checksum = 0.0;
            for (int n = 0; n < iters; ++n) {
                float x = static_cast<float>(n) * 0.02F;
                float y = static_cast<float>(n) * 0.015F;
                checksum +=
                    static_cast<double>(TryRidgedNoise2D(x, y, 6, 2.0F, 0.5F, 1.0F, 42).Unwrap());
            }
            return checksum;
        });
        duct::bench::PrintResult("RidgedNoise2D", ridged2DResult);
        duct::bench::Record("RidgedNoise2D", "noise", ridged2DResult, kIterations / 5);
    }

    {
        const auto ridged3DResult = duct::bench::Measure<8>(kIterations / 5, [&](int iters) {
            double checksum = 0.0;
            for (int n = 0; n < iters; ++n) {
                float x = static_cast<float>(n) * 0.02F;
                float y = static_cast<float>(n) * 0.015F;
                float z = static_cast<float>(n) * 0.011F;
                checksum += static_cast<double>(
                    TryRidgedNoise3D(x, y, z, 6, 2.0F, 0.5F, 1.0F, 42).Unwrap());
            }
            return checksum;
        });
        duct::bench::PrintResult("RidgedNoise3D", ridged3DResult);
        duct::bench::Record("RidgedNoise3D", "noise", ridged3DResult, kIterations / 5);
    }

    {
        const auto domainWarp2DResult = duct::bench::Measure<8>(kIterations, [&](int iters) {
            double checksum = 0.0;
            for (int n = 0; n < iters; ++n) {
                float x = static_cast<float>(n) * 0.1F;
                float y = static_cast<float>(n) * 0.07F;
                checksum += static_cast<double>(TryDomainWarp2D(x, y, 0.75F, 42).Unwrap());
            }
            return checksum;
        });
        duct::bench::PrintResult("DomainWarp2D", domainWarp2DResult);
        duct::bench::Record("DomainWarp2D", "noise", domainWarp2DResult, kIterations);
    }

    {
        const auto domainWarp3DResult = duct::bench::Measure<8>(kIterations, [&](int iters) {
            double checksum = 0.0;
            for (int n = 0; n < iters; ++n) {
                float x = static_cast<float>(n) * 0.1F;
                float y = static_cast<float>(n) * 0.07F;
                float z = static_cast<float>(n) * 0.03F;
                checksum += static_cast<double>(TryDomainWarp3D(x, y, z, 0.75F, 42).Unwrap());
            }
            return checksum;
        });
        duct::bench::PrintResult("DomainWarp3D", domainWarp3DResult);
        duct::bench::Record("DomainWarp3D", "noise", domainWarp3DResult, kIterations);
    }
}
