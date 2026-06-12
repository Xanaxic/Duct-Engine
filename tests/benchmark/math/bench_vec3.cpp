#include "engine/core/math/math.h"

#include "bench_utils.h"

#include <gtest/gtest.h>

// Register flush environment once per process (§4.4).
static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

TEST(Vec3Benchmark, PrintsTiming) {
    using duct::math::Cross;
    using duct::math::Dot;
    using duct::math::float3;
    using duct::math::Normalize;

    constexpr int kIterations = 1'000'000;
    constexpr size_t kBatches = 7;

    const float3 a{1.0F, 2.0F, 3.0F};
    const float3 b{4.0F, 5.0F, 6.0F};

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const float3 lhs = a + float3{1.0e-4F * static_cast<float>(i & 31), 0.0F, 0.0F};
                const float3 rhs = b - float3{0.0F, 5.0e-5F * static_cast<float>(i & 15), 0.0F};
                checksum += Dot(lhs, rhs);
            }
            return checksum;
        });
        duct::bench::PrintResult("float3 dot", summary);
        duct::bench::Record("float3 dot", "vec3", summary, kIterations);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const float3 lhs = a + float3{0.0F, 1.0e-4F * static_cast<float>(i & 31), 0.0F};
                const float3 rhs = b + float3{0.0F, 0.0F, 5.0e-5F * static_cast<float>(i & 15)};
                const float3 result = Cross(lhs, rhs);
                checksum += result.x + result.y * 0.5 + result.z * 0.25;
            }
            return checksum;
        });
        duct::bench::PrintResult("float3 cross", summary);
        duct::bench::Record("float3 cross", "vec3", summary, kIterations);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const float3 value = a + float3{1.0e-4F * static_cast<float>(i & 15),
                                                2.0e-4F * static_cast<float>(i & 7), 0.0F};
                const float3 result = Normalize(value);
                checksum += result.x + result.y * 0.5 + result.z * 0.25;
            }
            return checksum;
        });
        duct::bench::PrintResult("float3 norm", summary);
        duct::bench::Record("float3 norm", "vec3", summary, kIterations);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const float t = static_cast<float>(i & 255) / 255.0F;
                const float3 result = duct::math::Lerp(a, b, t);
                checksum += result.x + result.y * 0.5 + result.z * 0.25;
            }
            return checksum;
        });
        duct::bench::PrintResult("float3 lerp", summary);
        duct::bench::Record("float3 lerp", "vec3", summary, kIterations);
    }
}
