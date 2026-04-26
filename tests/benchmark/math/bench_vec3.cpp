#include "engine/core/math/math.h"

#include <chrono>
#include <cstdio>

int main() {
    using duct::math::Cross;
    using duct::math::Dot;
    using duct::math::Normalize;
    using duct::math::float3;

    constexpr int kIterations = 5'000'000;

    const float3 a{1.0F, 2.0F, 3.0F};
    const float3 b{4.0F, 5.0F, 6.0F};

    // Dot product
    {
        const auto start = std::chrono::high_resolution_clock::now();
        float sum = 0.0F;
        for (int i = 0; i < kIterations; ++i) {
            sum += Dot(a, b);
        }
        const auto end = std::chrono::high_resolution_clock::now();
        const auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
        const double nsPerOp = static_cast<double>(duration.count()) / kIterations;
        const double opsPerSec = 1.0e9 / nsPerOp;

        std::printf("float3 dot:   %8.2f ns/op  %10.0f ops/sec  (sum=%f)\n",
            nsPerOp, opsPerSec, static_cast<double>(sum));
    }

    // Cross product
    {
        const auto start = std::chrono::high_resolution_clock::now();
        float3 accumulator{};
        for (int i = 0; i < kIterations; ++i) {
            accumulator = Cross(a, b);
        }
        const auto end = std::chrono::high_resolution_clock::now();
        const auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
        const double nsPerOp = static_cast<double>(duration.count()) / kIterations;
        const double opsPerSec = 1.0e9 / nsPerOp;

        std::printf("float3 cross: %8.2f ns/op  %10.0f ops/sec  (accum=%f)\n",
            nsPerOp, opsPerSec, static_cast<double>(accumulator.x));
    }

    // Normalize
    {
        const auto start = std::chrono::high_resolution_clock::now();
        float3 accumulator{};
        for (int i = 0; i < kIterations; ++i) {
            accumulator = Normalize(a);
        }
        const auto end = std::chrono::high_resolution_clock::now();
        const auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
        const double nsPerOp = static_cast<double>(duration.count()) / kIterations;
        const double opsPerSec = 1.0e9 / nsPerOp;

        std::printf("float3 norm:  %8.2f ns/op  %10.0f ops/sec  (accum=%f)\n",
            nsPerOp, opsPerSec, static_cast<double>(accumulator.x));
    }

    // Lerp
    {
        const auto start = std::chrono::high_resolution_clock::now();
        float3 accumulator{};
        for (int i = 0; i < kIterations; ++i) {
            accumulator = duct::math::Lerp(a, b, 0.5F);
        }
        const auto end = std::chrono::high_resolution_clock::now();
        const auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
        const double nsPerOp = static_cast<double>(duration.count()) / kIterations;
        const double opsPerSec = 1.0e9 / nsPerOp;

        std::printf("float3 lerp:  %8.2f ns/op  %10.0f ops/sec  (accum=%f)\n",
            nsPerOp, opsPerSec, static_cast<double>(accumulator.x));
    }

    return 0;
}
