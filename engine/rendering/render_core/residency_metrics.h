#pragma once

#include <cstdint>

namespace duct::render {

// A value snapshot shared by residency, pipeline diagnostics and runtime consumers.
// Recomputing current usage never resets the lifetime counters.
struct ResidencyMetrics {
    struct Usage {
        std::uint32_t meshCount = 0;
        std::uint32_t textureCount = 0;
        std::uint32_t materialCount = 0;
        std::uint32_t environmentCount = 0;
        std::uint64_t meshBytes = 0;
        std::uint64_t textureBytes = 0;
        std::uint64_t materialBytes = 0;
        std::uint64_t environmentBytes = 0;
        std::uint64_t residentBytes = 0;
        std::uint64_t uploadBytes = 0;
    };

    struct Counters {
        std::uint32_t failedRequests = 0;
        std::uint64_t evictionsPerformed = 0;
        std::uint64_t evictedBytes = 0;
        std::uint64_t unloadedResourceReleases = 0;
        std::uint32_t deviceLostInvalidationCount = 0;
    };

    Usage current{};
    Counters cumulative{};
    // Highest frame index applied by the owner, including normal-pressure frames.
    std::uint64_t appliedFrameIndex = 0;
};

} // namespace duct::render
