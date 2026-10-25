#pragma once

#include "engine/core/profiler/profile_owner.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace duct::app {

enum class GpuTimingStatus : std::uint8_t { Unavailable, Waiting, Ready };

struct GpuPassTiming {
    std::string name;
    double gpuNs = 0.0;
    double startNs = 0.0;
    profiler::Owner owner = profiler::Owner::Scene;
    std::string displayName;
};

struct GpuFrameTiming {
    GpuTimingStatus status = GpuTimingStatus::Unavailable;
    std::uint64_t frameSerial = 0;
    double frameGpuNs = 0.0;
    std::vector<GpuPassTiming> passes;
    double unattributedGpuNs = 0.0;
    bool truncated = false;
    std::uint32_t passLimit = 0;
    std::optional<std::uint64_t> gpuStartCpuNs;
};

} // namespace duct::app
