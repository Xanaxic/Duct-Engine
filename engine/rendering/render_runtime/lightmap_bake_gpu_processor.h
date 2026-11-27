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

struct LightmapBakeBlock {
    std::uint32_t receiver = 0, seedLo = 0, seedHi = 0;
    std::uint32_t receiverW = 0, receiverH = 0, originX = 0, originY = 0;
    std::uint32_t width = 0, height = 0, coreX = 0, coreY = 0;
    std::uint32_t coreW = 0, coreH = 0;
};

struct LightmapBakeGpuProgress {
    std::uint32_t percent;
    std::uint64_t traceTexels;
    std::uint32_t traceDispatches, submittedFrames;
    double traceNs = 0.0, denoiseExportNs = 0.0, filterGpuNs = 0.0, readbackNs = 0.0;
};

struct LightmapWorkspaceBytes {
    std::uint64_t deviceLocal = 0;
    std::uint64_t transfer = 0;
};

// The processor borrows the ray scene and reuses one bounded work allocation across blocks.
class LightmapBakeGpuProcessor final {
  public:
    ~LightmapBakeGpuProcessor();
    [[nodiscard]] static auto RequiredWorkspace(const rhi::Device& device,
                                                std::uint32_t maxWorkEdge,
                                                std::uint32_t maxCoreEdge = 0)
        -> Result<LightmapWorkspaceBytes>;
    [[nodiscard]] static auto Create(RayBakeGpuScene& scene, const shader::Package& package,
                                     std::uint32_t maxWorkEdge, std::uint32_t fixedPairs = 64,
                                     std::uint32_t maxCoreEdge = 0)
        -> Result<std::unique_ptr<LightmapBakeGpuProcessor>>;
    [[nodiscard]] auto BeginBlock(LightmapBakeBlock block, std::span<const std::byte> texels)
        -> Result<void>;
    [[nodiscard]] auto Append(frame_graph::Graph& graph, rhi::FrameResourceContext frame)
        -> Result<void>;
    [[nodiscard]] auto FinishFrame(std::optional<rhi::GpuRetirementToken> submitted)
        -> Result<void>;
    // Invalid readback is terminal and leaves no completed atlas. Shutdown still retires resources.
    [[nodiscard]] auto Poll() -> Result<void>;
    [[nodiscard]] auto IsComplete() const noexcept -> bool;
    [[nodiscard]] auto Progress() const noexcept -> LightmapBakeGpuProgress;
    // Tight core rows, L0 followed by L1, valid until BeginBlock or shutdown.
    [[nodiscard]] auto CorePixels() const noexcept -> std::span<const std::byte>;
    void Cancel() noexcept;
    void NotifyUntrackableSubmission() noexcept;
    [[nodiscard]] auto Shutdown() -> Result<void>;

  private:
    struct Impl;
    explicit LightmapBakeGpuProcessor(gpu_runtime::Runtime& gpu, RayBakeGpuScene& scene);
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::render_runtime
