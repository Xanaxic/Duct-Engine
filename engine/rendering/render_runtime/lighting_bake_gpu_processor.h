#pragma once

#include "engine/core/math/vec3.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_assets/environment/irradiance_probe_relocation.h"

#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace duct::shader {
struct Package;
}

namespace duct::render_runtime {

enum class LightingBakeGpuOperation { Relocation, Irradiance, SkyVisibility, Reflection };

// The frame owner retains these initialized images until the processor and all consumers retire.
// Coordinates select a tile in an existing atlas. Reflection targets are initially undefined
// face-major 2D mip chains, written completely before any consumer can use them.
struct LightingBakeGpuTile {
    rhi::TextureHandle texture{};
    std::uint32_t width = 0, height = 0, x = 0, y = 0;
    frame_graph::ResourceHandle image = frame_graph::kInvalidResourceHandle;
    rhi::BufferHandle mirror{};
    frame_graph::ResourceHandle storage = frame_graph::kInvalidResourceHandle;
    std::uint64_t offset = 0;
    std::uint32_t rowPitch = 0;
};
struct LightingBakeGpuRequest {
    LightingBakeGpuOperation operation = LightingBakeGpuOperation::Irradiance;
    std::size_t cube = 0;
    std::uint32_t probe = 0;
    float maxDistance = 1;
    math::float3 offset{};
    std::uint32_t samples = 256;
    bool includeGeometry = true;
    // Exact frozen closed-geometry classification at the final quantized capture position.
    bool invalidProbe = false;
    std::array<LightingBakeGpuTile, 3> irradiance;
    std::span<const rhi::TextureHandle> reflection;
};

struct LightingBakeGpuStatistics {
    std::uint32_t probe = 0;
    render_assets::IrradianceProbeStatistics visibility;
};

// Owner-thread GPU processing. AppendFace copies graph-scoped capture radiance into a bounded
// six-face pool. AppendProcess may follow the last face in the SAME graph, without a CPU wait.
// Three fixed batch slots retain independent capture and statistics storage. AppendReadback
// seals the current batch after its last AppendProcess; complete atlas export belongs to its owner.
// FinishFrame is mandatory on submitted AND aborted frames. Poll never waits; Shutdown waits
// only this owner's submissions and must precede GPU-runtime destruction.
class LightingBakeGpuProcessor final {
  public:
    ~LightingBakeGpuProcessor();
    LightingBakeGpuProcessor(const LightingBakeGpuProcessor&) = delete;
    auto operator=(const LightingBakeGpuProcessor&) -> LightingBakeGpuProcessor& = delete;
    [[nodiscard]] static auto
    Create(gpu_runtime::Runtime& gpu, const shader::Package& package, std::uint32_t size,
           std::uint32_t capacity,
           LightingBakeGpuOperation operation = LightingBakeGpuOperation::Irradiance,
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
    [[nodiscard]] auto Poll() -> Result<std::vector<LightingBakeGpuStatistics>>;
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
