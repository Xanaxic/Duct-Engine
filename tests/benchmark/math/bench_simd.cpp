#include "engine/core/math/math.h"

#include "bench_utils.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <vector>

// Register flush environment once per process (§4.4).
static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

TEST(SimdBenchmark, PrintsTiming) {
    using duct::math::float3;
    using duct::math::float4;
    using duct::math::float4x4;
    using duct::math::kHalfPi;
    using duct::math::Quat;
    using duct::math::simd::BackendName;
    using duct::math::simd::DetectBackend;
    using duct::math::simd::GetSelectedBackend;
    using duct::math::simd::InitSIMD;

    InitSIMD();

    constexpr int kIterations = 250'000;
    constexpr size_t kBatches = 7;

    const float4x4 a = float4x4::TRS(float3{1.0F, 2.0F, 3.0F},
                                     Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, kHalfPi),
                                     float3{2.0F, 1.0F, 0.5F});

    const float4x4 b = float4x4::Perspective(kHalfPi, 16.0F / 9.0F, 0.1F, 100.0F);
    const float4 v{1.0F, 2.0F, 3.0F, 1.0F};
    std::vector<float3> points(4096);
    std::vector<float3> outPoints(points.size());
    for (size_t i = 0; i < points.size(); ++i) {
        points[i] = float3{
            static_cast<float>(i & 31) * 0.25F,
            static_cast<float>((i >> 5) & 31) * -0.125F,
            static_cast<float>((i >> 10) & 15) * 0.5F,
        };
    }

    std::printf("SIMD detected=%s selected=%s\n", BackendName(DetectBackend()),
                BackendName(GetSelectedBackend()));

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                float4x4 lhs = a;
                float4x4 rhs = b;
                lhs.m[3][0] += 1.0e-4F * static_cast<float>(i & 31);
                rhs.m[0][0] += 1.0e-6F * static_cast<float>((i & 7) - 3);
                const float4x4 result = duct::math::simd::Multiply(lhs, rhs);
                checksum += result.m[i & 3][(i >> 2) & 3];
            }
            return checksum;
        });
        duct::bench::PrintResult("simd m4*m4", summary);
        duct::bench::Record("simd m4*m4", "simd", summary, kIterations);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                float4x4 lhs = a;
                float4x4 rhs = b;
                lhs.m[3][0] += 1.0e-4F * static_cast<float>(i & 31);
                rhs.m[0][0] += 1.0e-6F * static_cast<float>((i & 7) - 3);
                const float4x4 result = lhs * rhs;
                checksum += result.m[i & 3][(i >> 2) & 3];
            }
            return checksum;
        });
        duct::bench::PrintResult("scalar m4*m4", summary);
        duct::bench::Record("scalar m4*m4", "simd", summary, kIterations);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                float4x4 lhs = a;
                lhs.m[3][2] += 1.0e-4F * static_cast<float>(i & 63);
                const float4 sample =
                    float4{v.x + 1.0e-4F * static_cast<float>(i & 15), v.y, v.z, v.w};
                const float4 result = duct::math::simd::Multiply(lhs, sample);
                checksum += result.x + result.y * 0.5 + result.z * 0.25 + result.w * 0.125;
            }
            return checksum;
        });
        duct::bench::PrintResult("simd m4*v4", summary);
        duct::bench::Record("simd m4*v4", "simd", summary, kIterations);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                float4x4 lhs = a;
                lhs.m[3][2] += 1.0e-4F * static_cast<float>(i & 63);
                const float4 sample =
                    float4{v.x + 1.0e-4F * static_cast<float>(i & 15), v.y, v.z, v.w};
                const float4 result = lhs * sample;
                checksum += result.x + result.y * 0.5 + result.z * 0.25 + result.w * 0.125;
            }
            return checksum;
        });
        duct::bench::PrintResult("scalar m4*v4", summary);
        duct::bench::Record("scalar m4*v4", "simd", summary, kIterations);
    }

    // NOTE: "simd points" and "scalar points" use iterations=1000, not kIterations=250000.
    // This is the per-case iterations difference that §4.1 requires per-case recording for.
    {
        const auto summary = duct::bench::Measure<kBatches>(1000, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                duct::math::simd::TransformPoints(a, points, outPoints);
                checksum += outPoints[static_cast<size_t>(i) & (outPoints.size() - 1U)].x;
            }
            return checksum;
        });
        duct::bench::PrintResult("simd points", summary);
        duct::bench::Record("simd points", "simd", summary, 1000);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(1000, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                duct::math::simd::scalar::TransformPoints(a, points, outPoints);
                checksum += outPoints[static_cast<size_t>(i) & (outPoints.size() - 1U)].x;
            }
            return checksum;
        });
        duct::bench::PrintResult("scalar points", summary);
        duct::bench::Record("scalar points", "simd", summary, 1000);
    }

    const auto recordUnaryBenchmark = [&](const char* label, auto&& sample) {
        const auto summary =
            duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    checksum += sample(i);
                }
                return checksum;
            });
        duct::bench::PrintResult(label, summary);
        duct::bench::Record(label, "simd", summary, kIterations);
    };

    recordUnaryBenchmark("fast sin", [](int i) {
        const float radians = 0.001F * static_cast<float>(i & 8191);
        return duct::math::fast::FastSin(radians);
    });
    recordUnaryBenchmark("std sin", [](int i) {
        const float radians = 0.001F * static_cast<float>(i & 8191);
        return duct::math::Sin(radians);
    });
    recordUnaryBenchmark("fast cos", [](int i) {
        const float radians = 0.001F * static_cast<float>(i & 8191);
        return duct::math::fast::FastCos(radians);
    });
    recordUnaryBenchmark("std cos", [](int i) {
        const float radians = 0.001F * static_cast<float>(i & 8191);
        return duct::math::Cos(radians);
    });
    recordUnaryBenchmark("fast tan", [](int i) {
        const float radians = -0.5F + 0.001F * static_cast<float>(i & 1023);
        return duct::math::fast::FastTan(radians);
    });
    recordUnaryBenchmark("std tan", [](int i) {
        const float radians = -0.5F + 0.001F * static_cast<float>(i & 1023);
        return duct::math::Tan(radians);
    });
    recordUnaryBenchmark("fast atan", [](int i) {
        const float value = -4.0F + 0.001F * static_cast<float>(i & 8191);
        return duct::math::fast::FastAtan(value);
    });
    recordUnaryBenchmark("std atan", [](int i) {
        const float value = -4.0F + 0.001F * static_cast<float>(i & 8191);
        return duct::math::Atan(value);
    });
    recordUnaryBenchmark("fast atan2", [](int i) {
        const float y = -4.0F + 0.001F * static_cast<float>(i & 8191);
        const float x = 0.5F + 0.0005F * static_cast<float>((i * 7) & 8191);
        return duct::math::fast::FastAtan2(y, x);
    });
    recordUnaryBenchmark("std atan2", [](int i) {
        const float y = -4.0F + 0.001F * static_cast<float>(i & 8191);
        const float x = 0.5F + 0.0005F * static_cast<float>((i * 7) & 8191);
        return duct::math::Atan2(y, x);
    });
    recordUnaryBenchmark("fast asin", [](int i) {
        const float value = -1.0F + 2.0F * static_cast<float>(i & 2047) / 2047.0F;
        return duct::math::fast::FastAsin(value);
    });
    recordUnaryBenchmark("std asin", [](int i) {
        const float value = -1.0F + 2.0F * static_cast<float>(i & 2047) / 2047.0F;
        return duct::math::Asin(value);
    });
    recordUnaryBenchmark("fast acos", [](int i) {
        const float value = -1.0F + 2.0F * static_cast<float>(i & 2047) / 2047.0F;
        return duct::math::fast::FastAcos(value);
    });
    recordUnaryBenchmark("std acos", [](int i) {
        const float value = -1.0F + 2.0F * static_cast<float>(i & 2047) / 2047.0F;
        return duct::math::Acos(value);
    });
    recordUnaryBenchmark("fast invsqrt", [](int i) {
        const float value = 0.001F + 0.001F * static_cast<float>((i & 8191) + 1);
        return duct::math::fast::FastInvSqrt(value);
    });
    recordUnaryBenchmark("std invsqrt", [](int i) {
        const float value = 0.001F + 0.001F * static_cast<float>((i & 8191) + 1);
        return duct::math::InvSqrt(value);
    });
    recordUnaryBenchmark("fast sqrt", [](int i) {
        const float value = 0.001F + 0.001F * static_cast<float>((i & 8191) + 1);
        return duct::math::fast::FastSqrt(value);
    });
    recordUnaryBenchmark("std sqrt", [](int i) {
        const float value = 0.001F + 0.001F * static_cast<float>((i & 8191) + 1);
        return duct::math::Sqrt(value);
    });

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const float scale = 0.001F * static_cast<float>((i & 1023) + 1);
                const float3 value{scale, scale * 2.0F, scale * -3.0F};
                checksum += duct::math::fast::FastNormalize(value).x;
            }
            return checksum;
        });
        duct::bench::PrintResult("fast normalize", summary);
        duct::bench::Record("fast normalize", "simd", summary, kIterations);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const float scale = 0.001F * static_cast<float>((i & 1023) + 1);
                const float3 value{scale, scale * 2.0F, scale * -3.0F};
                checksum += duct::math::Normalize(value).x;
            }
            return checksum;
        });
        duct::bench::PrintResult("std normalize", summary);
        duct::bench::Record("std normalize", "simd", summary, kIterations);
    }
}
