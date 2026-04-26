#include "engine/core/math/math.h"

#include <chrono>
#include <cstdio>

int main() {
    using duct::math::Quat;
    using duct::math::float3;
    using duct::math::float4x4;
    using duct::math::kHalfPi;

    constexpr int kIterations = 1'000'000;

    const float4x4 a = float4x4::TRS(
        float3{1.0F, 2.0F, 3.0F},
        Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, kHalfPi),
        float3{2.0F, 1.0F, 0.5F});

    const float4x4 b = float4x4::Perspective(kHalfPi, 16.0F / 9.0F, 0.1F, 100.0F);

    // mat4 * mat4
    {
        const auto start = std::chrono::high_resolution_clock::now();
        float4x4 accumulator{};
        for (int i = 0; i < kIterations; ++i) {
            accumulator = a * b;
        }
        const auto end = std::chrono::high_resolution_clock::now();
        const auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
        const double nsPerOp = static_cast<double>(duration.count()) / kIterations;
        const double opsPerSec = 1.0e9 / nsPerOp;

        std::printf("mat4*mat4:  %8.2f ns/op  %10.0f ops/sec  (accum=%f)\n",
            nsPerOp, opsPerSec, static_cast<double>(accumulator.m[0][0]));
    }

    // mat4 * vec4
    {
        using duct::math::float4;
        const float4 v{1.0F, 2.0F, 3.0F, 1.0F};

        const auto start = std::chrono::high_resolution_clock::now();
        float4 accumulator{};
        for (int i = 0; i < kIterations; ++i) {
            accumulator = a * v;
        }
        const auto end = std::chrono::high_resolution_clock::now();
        const auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
        const double nsPerOp = static_cast<double>(duration.count()) / kIterations;
        const double opsPerSec = 1.0e9 / nsPerOp;

        std::printf("mat4*vec4:  %8.2f ns/op  %10.0f ops/sec  (accum=%f)\n",
            nsPerOp, opsPerSec, static_cast<double>(accumulator.x));
    }

    // Determinant
    {
        const auto start = std::chrono::high_resolution_clock::now();
        float sum = 0.0F;
        for (int i = 0; i < kIterations; ++i) {
            sum += a.Determinant();
        }
        const auto end = std::chrono::high_resolution_clock::now();
        const auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
        const double nsPerOp = static_cast<double>(duration.count()) / kIterations;
        const double opsPerSec = 1.0e9 / nsPerOp;

        std::printf("mat4 det:   %8.2f ns/op  %10.0f ops/sec  (sum=%f)\n",
            nsPerOp, opsPerSec, static_cast<double>(sum));
    }

    // Inverse
    {
        const auto start = std::chrono::high_resolution_clock::now();
        float4x4 accumulator{};
        for (int i = 0; i < kIterations; ++i) {
            accumulator = a.Inverse();
        }
        const auto end = std::chrono::high_resolution_clock::now();
        const auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
        const double nsPerOp = static_cast<double>(duration.count()) / kIterations;
        const double opsPerSec = 1.0e9 / nsPerOp;

        std::printf("mat4 inv:   %8.2f ns/op  %10.0f ops/sec  (accum=%f)\n",
            nsPerOp, opsPerSec, static_cast<double>(accumulator.m[0][0]));
    }

    return 0;
}
