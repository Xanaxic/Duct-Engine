#include "engine/core/math/math.h"

#include "bench_utils.h"

#include <gtest/gtest.h>

#include <cstdio>

TEST(Mat4Benchmark, PrintsTiming) {
    using duct::math::float3;
    using duct::math::float4;
    using duct::math::float4x4;
    using duct::math::kHalfPi;
    using duct::math::Quat;

    constexpr int kIterations = 250'000;
    constexpr size_t kBatches = 7;

    const float4x4 a = float4x4::TRS(float3{1.0F, 2.0F, 3.0F},
                                     Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, kHalfPi),
                                     float3{2.0F, 1.0F, 0.5F});

    const float4x4 b = float4x4::Perspective(kHalfPi, 16.0F / 9.0F, 0.1F, 100.0F);

    duct::bench::PrintResult("mat4*mat4",
                             duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
                                 double checksum = 0.0;
                                 for (int i = 0; i < iterations; ++i) {
                                     float4x4 lhs = a;
                                     float4x4 rhs = b;
                                     lhs.m[3][0] += 1.0e-4F * static_cast<float>(i & 31);
                                     lhs.m[3][1] -= 5.0e-5F * static_cast<float>(i & 15);
                                     rhs.m[0][0] += 1.0e-6F * static_cast<float>((i & 7) - 3);
                                     const float4x4 result = lhs * rhs;
                                     checksum += result.m[i & 3][(i >> 2) & 3];
                                 }
                                 return checksum;
                             }));

    duct::bench::PrintResult(
        "mat4*vec4", duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                float4x4 lhs = a;
                lhs.m[3][2] += 1.0e-4F * static_cast<float>(i & 63);
                const float4 v{1.0F + 1.0e-4F * static_cast<float>(i & 15), 2.0F,
                               3.0F - 1.0e-4F * static_cast<float>(i & 7), 1.0F};
                const float4 result = lhs * v;
                checksum += result.x + result.y * 0.5 + result.z * 0.25 + result.w * 0.125;
            }
            return checksum;
        }));

    duct::bench::PrintResult("mat4 det",
                             duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
                                 double checksum = 0.0;
                                 for (int i = 0; i < iterations; ++i) {
                                     float4x4 matrix = a;
                                     matrix.m[0][0] += 1.0e-5F * static_cast<float>((i & 15) - 7);
                                     matrix.m[1][1] -= 2.0e-5F * static_cast<float>(i & 7);
                                     checksum += matrix.Determinant();
                                 }
                                 return checksum;
                             }));

    duct::bench::PrintResult("mat4 inv",
                             duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
                                 double checksum = 0.0;
                                 for (int i = 0; i < iterations; ++i) {
                                     float4x4 matrix = a;
                                     matrix.m[3][0] += 1.0e-4F * static_cast<float>(i & 31);
                                     matrix.m[0][0] += 5.0e-6F * static_cast<float>((i & 7) - 3);
                                     const float4x4 inverse = matrix.Inverse();
                                     checksum += inverse.m[(i + 1) & 3][i & 3];
                                 }
                                 return checksum;
                             }));
}
