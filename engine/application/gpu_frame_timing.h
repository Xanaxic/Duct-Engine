#pragma once

#include "engine/core/profiler/profile_owner.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "engine/rendering/rhi/rhi_timestamp.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::app {

enum class GpuTimingStatus : std::uint8_t { Unavailable, Waiting, Ready };

[[nodiscard]] inline auto GpuTimingQueueName(rhi::GpuQueueClass queue) noexcept
    -> std::string_view {
    constexpr std::array<std::string_view, rhi::kGpuQueueCount> names{"Graphics", "Compute",
                                                                      "Copy"};
    return names[rhi::QueueIndex(queue)];
}

struct GpuPassTiming {
    std::string name;
    double gpuNs = 0.0;
    double startNs = 0.0;
    profiler::Owner owner = profiler::Owner::Scene;
    std::string displayName;
};

struct GpuQueueTiming {
    std::uint32_t batchCount = 0;
    std::uint32_t passCount = 0;
    std::uint32_t timelineWaitCount = 0;
    std::uint32_t signalCount = 0;
    rhi::TimestampCapabilities timestamps{};
    std::optional<double> measuredPassNs;
    std::optional<std::uint64_t> calibrationDeviationNs;
    std::string_view fallbackReason;
};

struct GpuBatchTiming {
    rhi::GpuQueueClass queue = rhi::GpuQueueClass::Graphics;
    std::optional<double> startCpuNs;
    std::uint64_t deviationNs = 0;
    double durationNs = 0;
    std::vector<GpuPassTiming> passes;
};

struct GpuQueueCoverage {
    double spanNs = 0.0;
    double overlapNs = 0.0;
};

// Union of measured batch intervals. Only time common to at least two distinct lanes
// after shrinking each interval by its independent calibration uncertainty counts as overlap.
[[nodiscard]] inline auto MeasureGpuQueueCoverage(std::span<const GpuBatchTiming> batches)
    -> std::optional<GpuQueueCoverage> {
    struct Event {
        double time;
        std::size_t queue;
        int change;
    };
    std::vector<Event> coverage, certain;
    for (const auto& batch : batches) {
        if (!batch.startCpuNs)
            return std::nullopt;
        const auto begin = *batch.startCpuNs;
        const auto end = begin + batch.durationNs;
        const auto uncertainty = static_cast<double>(batch.deviationNs);
        const auto lane = rhi::QueueIndex(batch.queue);
        coverage.push_back({begin, lane, 1});
        coverage.push_back({end, lane, -1});
        if (end - begin > 2.0 * uncertainty) {
            certain.push_back({begin + uncertainty, lane, 1});
            certain.push_back({end - uncertainty, lane, -1});
        }
    }
    const auto sweep = [](std::vector<Event>& events, int minLanes) {
        std::ranges::sort(events, {}, &Event::time);
        std::array<int, rhi::kGpuQueueCount> depth{};
        int lanes = 0;
        double sum = 0, previous = 0;
        for (const auto& event : events) {
            if (lanes >= minLanes)
                sum += event.time - previous;
            const bool before = depth[event.queue] > 0;
            depth[event.queue] += event.change;
            lanes += static_cast<int>(depth[event.queue] > 0) - static_cast<int>(before);
            previous = event.time;
        }
        return sum;
    };
    return GpuQueueCoverage{sweep(coverage, 1), sweep(certain, 2)};
}

struct GpuFrameTiming {
    GpuTimingStatus status = GpuTimingStatus::Unavailable;
    std::uint64_t frameSerial = 0;
    double frameGpuNs = 0.0;
    std::vector<GpuPassTiming> passes;
    double unattributedGpuNs = 0.0;
    bool truncated = false;
    std::uint32_t passLimit = 0;
    std::optional<std::uint64_t> gpuStartCpuNs;
    // passes and the legacy summary above describe only the presentation Graphics batch.
    std::array<GpuQueueTiming, rhi::kGpuQueueCount> queues{};
    std::vector<GpuBatchTiming> auxiliaryBatches;
    std::optional<double> multiQueueSpanNs;
    std::optional<double> overlapNs;
};

} // namespace duct::app
