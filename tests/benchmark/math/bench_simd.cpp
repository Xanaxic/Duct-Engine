#include "engine/core/math/math.h"

#include <chrono>
#include <cstdio>

int main() {
    using duct::math::Quat;
    using duct::math::float3;
    using duct::math::float4;
    using duct::math::float4x4;
    using duct::math::kHalfPi;
    using duct::math::simd::InitSIMD;

    InitSIMD();

    constexpr int kIterations = 1'000'000;

    float4x4 a = float4x4::TRS(
        float3{1.0F, 2.0F, 3.0F},
        Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, kHalfPi),
        float3{2.0F, 1.0F, 0.5F});

    float4x4 b = float4x4::Perspective(kHalfPi, 16.0F / 9.0F, 0.1F, 100.0F);

    // SIMD mat4*mat4
    {
        const auto start = std::chrono::high_resolution_clock::now();
        float4x4 accumulator{};
        for (int i = 0; i < kIterations; ++i) {
            accumulator = duct::math::simd::Multiply(a, b);
        }
        const auto end = std::chrono::high_resolution_clock::now();
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
        std::printf("SIMD mat4*mat4:  %8.2f ns/op  %10.0f ops/sec\n",
            static_cast<double>(ns) / kIterations, 1.0e9 * kIterations / ns);
    }

    // Scalar mat4*mat4 (for comparison)
    {
        const auto start = std::chrono::high_resolution_clock::now();
        float4x4 accumulator{};
        for (int i = 0; i < kIterations; ++i) {
            accumulator = a * b;
        }
        const auto end = std::chrono::high_resolution_clock::now();
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
        std::printf("SCLR mat4*mat4:  %8.2f ns/op  %10.0f ops/sec\n",
            static_cast<double>(ns) / kIterations, 1.0e9 * kIterations / ns);
    }

    // SIMD mat4*vec4
    float4 v{1,2,3,1};
    {
        const auto start = std::chrono::high_resolution_clock::now();
        float4 accumulator{};
        for (int i = 0; i < kIterations; ++i) {
            accumulator = duct::math::simd::Multiply(a, v);
        }
        const auto end = std::chrono::high_resolution_clock::now();
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
        std::printf("SIMD mat4*vec4:  %8.2f ns/op  %10.0f ops/sec\n",
            static_cast<double>(ns) / kIterations, 1.0e9 * kIterations / ns);
    }

    return 0;
}
