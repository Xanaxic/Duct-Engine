#pragma once

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace duct::shader {
struct Package;
}

namespace duct::render_runtime {

class RayBakeGpuScene;

struct LightmapBakeTile {
    std::uint32_t x, y, size;
};

struct LightmapBakeGpuProgress {
    std::uint32_t percent, skippedTraceTiles, totalTraceTiles, submittedFrames;
    double traceNs = 0.0, denoiseExportNs = 0.0;
};

// Each half-page texel has four uint4 records in row order. Create copies texels and borrows
// the GPU scene, which must outlive the processor. Frame calls are owner-thread only;
// FinishFrame must also see aborted frames.
class LightmapBakeGpuProcessor final {
  public:
    ~LightmapBakeGpuProcessor();
    [[nodiscard]] static auto RequiredWorkBytes(const rhi::DeviceLimits& limits,
                                                std::span<const LightmapBakeTile> tiles)
        -> Result<std::uint64_t>;
    [[nodiscard]] static auto Create(RayBakeGpuScene& scene, const shader::Package& package,
                                     std::span<const std::byte> texels, std::uint32_t width,
                                     std::uint32_t height, std::span<const LightmapBakeTile> tiles,
                                     std::uint32_t totalPairs = 64)
        -> Result<std::unique_ptr<LightmapBakeGpuProcessor>>;
    [[nodiscard]] auto Append(frame_graph::Graph& graph, rhi::FrameResourceContext frame)
        -> Result<void>;
    [[nodiscard]] auto FinishFrame(std::optional<rhi::GpuRetirementToken> submitted)
        -> Result<void>;
    // Invalid readback is terminal and leaves no completed atlas. Shutdown still retires resources.
    [[nodiscard]] auto Poll() -> Result<void>;
    [[nodiscard]] auto IsComplete() const noexcept -> bool;
    [[nodiscard]] auto CompletedTiles() const noexcept -> std::uint32_t;
    [[nodiscard]] auto Progress() const noexcept -> LightmapBakeGpuProgress;
    [[nodiscard]] auto TakePixels() -> std::vector<std::byte>;
    void Cancel() noexcept;
    void NotifyUntrackableSubmission() noexcept;
    [[nodiscard]] auto Shutdown() -> Result<void>;

  private:
    struct Impl;
    explicit LightmapBakeGpuProcessor(gpu_runtime::Runtime& gpu, RayBakeGpuScene& scene);
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::render_runtime
