#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace duct::app {

enum class GpuTimingStatus : std::uint8_t { Unavailable, Waiting, Ready };

struct GpuPassTiming {
    std::string name;
    double gpuNs = 0.0;
};

struct GpuFrameTiming {
    GpuTimingStatus status = GpuTimingStatus::Unavailable;
    std::uint64_t frameSerial = 0;
    double frameGpuNs = 0.0;
    std::vector<GpuPassTiming> passes;
    double unattributedGpuNs = 0.0;
    bool truncated = false;
};

} // namespace duct::app
