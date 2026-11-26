#pragma once

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"

#include <memory>
#include <optional>
#include <vector>

namespace duct::shader {
struct Package;
}

namespace duct::render_runtime {

// The owner retains all six face-major mip chains until the processor and consumers retire.
struct LightingBakeGpuRequest {
    std::size_t cube = 0;
    std::uint32_t probe = 0;
    std::uint32_t samples = 256;
    std::span<const rhi::TextureHandle> reflection;
};

// Owner-thread GPU processing. AppendFace copies graph-scoped capture radiance into a bounded
// six-face pool. AppendProcess may follow the last face in the SAME graph, without a CPU wait.
// Three fixed batch slots retain independent capture and validation storage. AppendReadback
// seals the current batch after its last AppendProcess; baked reflection export belongs to its
// owner. FinishFrame is mandatory on submitted AND aborted frames. Poll never waits; Shutdown waits
// only this owner's submissions and must precede GPU-runtime destruction.
class LightingBakeGpuProcessor final {
  public:
    ~LightingBakeGpuProcessor();
    LightingBakeGpuProcessor(const LightingBakeGpuProcessor&) = delete;
    auto operator=(const LightingBakeGpuProcessor&) -> LightingBakeGpuProcessor& = delete;
    [[nodiscard]] static auto Create(gpu_runtime::Runtime& gpu, const shader::Package& package,
                                     std::uint32_t size, std::uint32_t capacity,
                                     const LightingBakeGpuProcessor* sharedProgram = nullptr)
        -> Result<std::unique_ptr<LightingBakeGpuProcessor>>;
    [[nodiscard]] auto AppendFace(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                  std::size_t cube, std::uint32_t face,
                                  frame_graph::ResourceHandle source) -> Result<void>;
    [[nodiscard]] auto AppendProcess(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                     rhi::GpuRetirementToken rollback,
                                     const LightingBakeGpuRequest& request) -> Result<void>;
    [[nodiscard]] auto AppendReadback(frame_graph::Graph& graph) -> Result<void>;
    [[nodiscard]] auto Restart() -> Result<void>;
    [[nodiscard]] auto IsComplete() const noexcept -> bool;
    [[nodiscard]] auto FinishFrame(std::optional<rhi::GpuRetirementToken> submitted)
        -> Result<void>;
    [[nodiscard]] auto Poll() -> Result<std::vector<std::uint32_t>>;
    [[nodiscard]] auto ReadyForBatch() const noexcept -> bool;
    void Cancel() noexcept;
    void NotifyUntrackableSubmission() noexcept;
    [[nodiscard]] auto Shutdown(std::optional<rhi::GpuRetirementToken> unusedResources = {})
        -> Result<void>;

  private:
    struct Impl;
    explicit LightingBakeGpuProcessor(gpu_runtime::Runtime& gpu);
    std::unique_ptr<Impl> impl_;
};
} // namespace duct::render_runtime
