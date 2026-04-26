#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>

namespace duct::bench {

struct BenchmarkSummary {
    double bestNsPerOp = 0.0;
    double medianNsPerOp = 0.0;
    double worstNsPerOp = 0.0;
    double checksum = 0.0;
};

inline void Consume(double value) {
    static volatile double sink = 0.0;
    sink += value;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

template <size_t BatchCount, typename Fn>
[[nodiscard]] BenchmarkSummary Measure(int iterations, Fn&& batchFn) {
    static_assert(BatchCount > 0);

    const int warmupIterations = iterations > 10 ? iterations / 10 : 1;
    Consume(batchFn(warmupIterations));

    std::array<double, BatchCount> samples{};
    double checksum = 0.0;

    for (size_t batch = 0; batch < BatchCount; ++batch) {
        std::atomic_signal_fence(std::memory_order_seq_cst);
        const auto start = std::chrono::steady_clock::now();
        const double batchChecksum = batchFn(iterations);
        const auto end = std::chrono::steady_clock::now();
        std::atomic_signal_fence(std::memory_order_seq_cst);

        samples[batch] = static_cast<double>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count());
        checksum += batchChecksum;
        Consume(batchChecksum);
    }

    std::sort(samples.begin(), samples.end());
    return {
        samples.front() / static_cast<double>(iterations),
        samples[BatchCount / 2] / static_cast<double>(iterations),
        samples.back() / static_cast<double>(iterations),
        checksum,
    };
}

inline void PrintResult(const char* label, const BenchmarkSummary& summary) {
    const double opsPerSecond = summary.medianNsPerOp > 0.0 ? 1.0e9 / summary.medianNsPerOp : 0.0;
    std::printf("%-16s median %8.2f ns/op  %10.0f ops/sec  best %8.2f  worst %8.2f  checksum=%0.6f\n",
                label, summary.medianNsPerOp, opsPerSecond, summary.bestNsPerOp,
                summary.worstNsPerOp, summary.checksum);
}

} // namespace duct::bench