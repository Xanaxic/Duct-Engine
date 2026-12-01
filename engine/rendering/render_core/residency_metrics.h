#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"

#include <cstdint>
#include <optional>

namespace duct::render {

enum class MaterialStreamingWait : std::uint8_t {
    None,
    BudgetUnavailable,
    Pressure,
    Headroom,
    Candidates,
    SourceBackoff
};

struct MaterialStreamingMetrics {
    struct Failure {
        core::AssetId asset;
        core::ArtifactId artifact;
        std::uint32_t mip;
        std::uint32_t row;
        ErrorCode error;
    };
    std::uint32_t streamCount = 0;
    std::uint32_t tailOnlyCount = 0;
    std::uint32_t partialCount = 0;
    std::uint32_t fullCount = 0;
    std::uint32_t upgradeInFlight = 0;
    std::uint32_t downgradePending = 0;
    std::uint32_t capacityLimitedCount = 0;
    std::uint64_t activePayloadBytes = 0;
    // Additional physical tail payload; excluded here when the active image is the tail.
    std::uint64_t pinnedTailBytes = 0;
    std::uint64_t candidateAllocationEstimate = 0;
    std::uint64_t retiringAllocationEstimate = 0;
    std::uint64_t targetPayloadBytes = 0;
    std::uint64_t ioReservedBytes = 0;
    std::uint64_t diskBytesRead = 0;
    std::uint64_t ringFootprintBytes = 0;
    std::uint64_t gpuOverlapCopyBytes = 0;
    std::uint64_t budgetRevision = 0;
    rhi::GpuMemoryPressureLevel pressure = rhi::GpuMemoryPressureLevel::Normal;
    bool budgetAvailable = false;
    std::uint64_t headroomBytes = 0;
    std::uint64_t candidateCapBytes = 0;
    std::uint64_t scheduledReliefBytes = 0;
    std::uint64_t confirmedReliefBytes = 0;
    std::uint64_t upgradeCount = 0;
    std::uint64_t downgradeCount = 0;
    std::uint64_t releasedAllocationEstimate = 0;
    std::uint64_t discardedGenerationCount = 0;
    MaterialStreamingWait waiting = MaterialStreamingWait::None;
    std::optional<Failure> lastFailure;
};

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
    MaterialStreamingMetrics materialStreaming{};
    // Highest frame index applied by the owner, including normal-pressure frames.
    std::uint64_t appliedFrameIndex = 0;
};

} // namespace duct::render
