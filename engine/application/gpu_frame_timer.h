#pragma once

#include "engine/application/gpu_frame_timing.h"
#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <vector>

namespace duct::app {

// Application owns this across product transactions. Destruction follows its existing GPU
// retirement boundary. Auxiliary pools are allocated only when a batch uses their lane.
class GpuFrameTimer final {
  public:
    static auto Create(rhi::Device& device, std::uint32_t framesInFlight)
        -> Result<std::unique_ptr<GpuFrameTimer>>;
    ~GpuFrameTimer();
    auto PrepareFrame(rhi::FrameResourceContext frame) -> Result<void>;
    auto BeginFrame(rhi::FrameResourceContext frame, rhi::CommandList& commandList)
        -> Result<frame_graph::PassTimestamps>;
    auto EndFrame(rhi::FrameResourceContext frame, rhi::CommandList& commandList) -> Result<void>;
    auto BeginBatch(rhi::FrameResourceContext frame, const frame_graph::QueueBatch& batch,
                    rhi::CommandList& commandList)
        -> Result<std::optional<frame_graph::PassTimestamps>>;
    auto EndBatch(rhi::FrameResourceContext frame, rhi::CommandList& commandList) -> Result<void>;
    void CommitBatch(rhi::FrameResourceContext frame, std::uint32_t batchId, rhi::QueuePoint point,
                     std::uint32_t timelineWaits) noexcept;
    void CommitFrame(rhi::FrameResourceContext frame, std::uint32_t passes,
                     std::uint32_t timelineWaits) noexcept;
    auto Latest() const noexcept -> const GpuFrameTiming& { return latest_; }

  private:
    GpuFrameTimer(rhi::Device& device, rhi::TimestampQueryPoolHandle pool,
                  std::uint32_t framesInFlight);
    // Detailed profiling covers the Bake's 72-face frames in the same fixed query ring.
    // Ordinary frames retain the original query budget; excess always reports truncation.
    static constexpr std::uint32_t kPassCapacity = 1024;
    static constexpr std::uint32_t kDefaultPassLimit = 64;
    static constexpr std::uint32_t kBatchQueryCapacity =
        2 * rhi::TimestampSegmentLength(kPassCapacity);
    struct Batch {
        rhi::GpuQueueClass queue = rhi::GpuQueueClass::Graphics;
        rhi::QueuePoint point;
        std::uint32_t first = 0;
        std::uint32_t passLimit = 0;
        std::uint32_t passCount = 0;
        std::vector<frame_graph::PassTimingMetadata> passes;
        std::optional<rhi::TimestampClock> clock;
        bool truncated = false;
        bool sampled = false;
    };
    struct Slot {
        std::uint64_t serial = 0;
        std::uint32_t passLimit = 0;
        std::vector<frame_graph::PassTimingMetadata> passes;
        std::optional<rhi::TimestampClock> clock;
        bool truncated = false;
        bool recorded = false;
        std::vector<Batch> batches;
        std::array<std::uint32_t, rhi::kGpuQueueCount> batchQueries{};
        std::array<GpuQueueTiming, rhi::kGpuQueueCount> queues{};
    };
    rhi::Device& device_;
    rhi::TimestampQueryPoolHandle pool_;
    std::vector<Slot> slots_;
    std::vector<std::uint64_t> ticks_;
    std::array<rhi::TimestampQueryPoolHandle, rhi::kGpuQueueCount> batchPools_{};
    GpuFrameTiming latest_;
    // Optional diagnostics requested through DUCT_GPU_TIMING_CSV; no extra queries or waits.
    std::ofstream capture_;
    std::filesystem::path queueCapturePath_;
    std::ofstream queueCapture_;
    void CaptureLatest();
    void CaptureQueues(std::int64_t observed);
    auto CollectBatches(Slot& slot, GpuFrameTiming& completed, GpuBatchTiming main) -> Result<void>;
#ifdef DUCT_ENABLE_PROFILING
    auto InitializeTracy() -> Result<void>;
    std::uint64_t tracyInitialCpuNs_ = 0;
    std::uint8_t tracyContext_ = 0;
    bool tracyEnabled_ = false;
    struct TracyClock {
        std::uint64_t cpuNs = 0;
        std::uint64_t ticks = 0;
        std::int64_t unwrappedTicks = 0;
        std::uint8_t context = 0;
    };
    std::array<std::optional<TracyClock>, rhi::kGpuQueueCount> tracyQueues_;
    void InitializeBatchTrace(rhi::GpuQueueClass queue, const rhi::TimestampClock& clock,
                              rhi::TimestampCapabilities caps);
    void TraceBatch(const Batch& batch, std::span<const std::uint64_t> ticks,
                    rhi::TimestampCapabilities caps);
#endif
};

} // namespace duct::app
