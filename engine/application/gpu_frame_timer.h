#pragma once

#include "engine/application/gpu_frame_timing.h"
#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <fstream>
#include <memory>
#include <optional>
#include <vector>

namespace duct::app {

// Application owns this across product transactions. Destruction follows its existing GPU
// retirement boundary; the timer never waits for a frame or owns a second query pool.
class GpuFrameTimer final {
  public:
    static auto Create(rhi::Device& device, std::uint32_t framesInFlight)
        -> Result<std::unique_ptr<GpuFrameTimer>>;
    ~GpuFrameTimer();
    auto BeginFrame(rhi::FrameResourceContext frame, rhi::CommandList& commandList)
        -> Result<frame_graph::PassTimestamps>;
    auto EndFrame(rhi::FrameResourceContext frame, rhi::CommandList& commandList) -> Result<void>;
    auto Latest() const noexcept -> const GpuFrameTiming& { return latest_; }

  private:
    GpuFrameTimer(rhi::Device& device, rhi::TimestampQueryPoolHandle pool,
                  std::uint32_t framesInFlight);
    // Detailed profiling covers the Bake's 72-face frames in the same fixed query ring.
    // Ordinary frames retain the original query budget; excess always reports truncation.
    static constexpr std::uint32_t kPassCapacity = 1024;
    static constexpr std::uint32_t kDefaultPassLimit = 64;
    struct Slot {
        std::uint64_t serial = 0;
        std::uint32_t passLimit = 0;
        std::vector<frame_graph::PassTimingMetadata> passes;
        std::optional<rhi::TimestampClock> clock;
        bool truncated = false;
        bool recorded = false;
    };
    rhi::Device& device_;
    rhi::TimestampQueryPoolHandle pool_;
    std::vector<Slot> slots_;
    std::vector<std::uint64_t> ticks_;
    GpuFrameTiming latest_;
    // Optional diagnostics requested through DUCT_GPU_TIMING_CSV; no extra queries or waits.
    std::ofstream capture_;
    void CaptureLatest();
#ifdef DUCT_ENABLE_PROFILING
    auto InitializeTracy() -> Result<void>;
    std::uint64_t tracyInitialCpuNs_ = 0;
    std::uint8_t tracyContext_ = 0;
    bool tracyEnabled_ = false;
#endif
};

} // namespace duct::app
