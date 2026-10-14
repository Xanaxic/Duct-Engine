#pragma once

#include "engine/core/error/assert.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <span>
#include <vector>

namespace duct::tests::rendering {

struct FrameTimingStatistics {
    double average = 0.0;
    double p50 = 0.0;
    double p99 = 0.0;
    double maximum = 0.0;
    double slowestOnePercentAverage = 0.0;
    double onePercentLowFps = 0.0;
};

// Input is a non-empty set of finite, non-negative millisecond measurements. Percentiles use
// nearest rank; the slowest 1% contains ceil(n / 100) samples, including one when n < 100.
[[nodiscard]] inline auto SummarizeFrameTimings(std::span<const double> samples)
    -> FrameTimingStatistics {
    DUCT_ASSERT(!samples.empty(), "Timing statistics require measured frames");
    std::vector<double> sorted(samples.begin(), samples.end());
    std::sort(sorted.begin(), sorted.end());
    const auto count = sorted.size();
    const auto rank = [count](double percentile) {
        return static_cast<std::size_t>(std::ceil(percentile * static_cast<double>(count))) - 1;
    };
    const auto slowCount = count / 100 + (count % 100 != 0 ? 1 : 0);
    const double slowAverage =
        std::accumulate(sorted.end() - static_cast<std::ptrdiff_t>(slowCount), sorted.end(), 0.0) /
        static_cast<double>(slowCount);
    return {.average =
                std::accumulate(sorted.begin(), sorted.end(), 0.0) / static_cast<double>(count),
            .p50 = sorted[rank(0.50)],
            .p99 = sorted[rank(0.99)],
            .maximum = sorted.back(),
            .slowestOnePercentAverage = slowAverage,
            .onePercentLowFps = slowAverage > 0 ? 1000.0 / slowAverage : 0.0};
}

} // namespace duct::tests::rendering
