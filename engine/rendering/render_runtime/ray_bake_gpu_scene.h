#pragma once

#include "ray_bake_scene_layout.h"

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"

#include <memory>
#include <optional>
#include <span>

namespace duct::render_runtime {

class Instance;

inline constexpr std::size_t kHardwarePrepareBottomsPerStep = 8;
inline constexpr std::uint64_t kHardwarePrepareUploadBytesPerStep = 8ULL * 1024 * 1024;

struct RayBakeHardwareBuildStats {
    std::uint64_t blasBytes = 0, tlasBytes = 0, scratchBytes = 0;
    std::size_t uniqueBlas = 0, instances = 0;
    double blasNs = 0.0, tlasNs = 0.0, maxBlasNs = 0.0;
};

// Owner-thread, one runtime. Consumers must outlive their recorded work and release their
// bindings before the scene is shut down.
class RayBakeGpuScene final {
  public:
    RayBakeGpuScene(const RayBakeGpuScene&) = delete;
    auto operator=(const RayBakeGpuScene&) -> RayBakeGpuScene& = delete;
    ~RayBakeGpuScene();
    [[nodiscard]] static auto Create(gpu_runtime::Runtime& gpu, std::span<const BakeUint4> packed,
                                     std::span<const std::uint32_t> maskAlpha = {})
        -> Result<std::unique_ptr<RayBakeGpuScene>>;
    [[nodiscard]] static auto
    CreateHardware(gpu_runtime::Runtime& gpu, Instance& renderer, std::span<const BakeUint4> packed,
                   std::span<const RayBakeHardwareInstance> instances, std::uint64_t workBytes,
                   std::span<const std::uint32_t> maskAlpha = {})
        -> Result<std::unique_ptr<RayBakeGpuScene>>;
    [[nodiscard]] auto
    PrepareHardwareStep(std::size_t maxBottoms = kHardwarePrepareBottomsPerStep,
                        std::uint64_t maxUploadBytes = kHardwarePrepareUploadBytesPerStep)
        -> Result<bool>;
    [[nodiscard]] auto IsHardwarePrepared() const noexcept -> bool;
    [[nodiscard]] auto AppendHardwareBuild(frame_graph::Builder& graph) -> Result<bool>;
    void RecordBuildSubmission(rhi::GpuRetirementToken submitted) noexcept;
    [[nodiscard]] auto PollHardwareBuild() -> Result<bool>;
    [[nodiscard]] auto HardwareBuildStats() const noexcept -> RayBakeHardwareBuildStats;
    [[nodiscard]] auto Import(frame_graph::Builder& graph) const -> frame_graph::ResourceHandle;
    [[nodiscard]] auto GetRuntime() const noexcept -> gpu_runtime::Runtime& { return gpu_; }
    [[nodiscard]] auto MaskAlphaUploads() const noexcept -> std::uint32_t {
        return maskAlphaUploads_;
    }
    [[nodiscard]] auto HasStorage() const noexcept -> bool { return buffer_.IsValid(); }
    [[nodiscard]] auto TraceLayout() const noexcept -> std::span<const rhi::BindGroupLayoutEntry>;
    [[nodiscard]] auto BindTrace(rhi::BindGroupHandle group, rhi::BufferHandle work,
                                 std::uint64_t workBytes) -> Result<void>;
    struct TraceResources {
        frame_graph::ResourceHandle scene, alpha, tlas;
    };
    [[nodiscard]] auto ImportTrace(frame_graph::Builder& graph) const -> Result<TraceResources>;
    [[nodiscard]] auto ReadTrace(frame_graph::Builder& graph, const TraceResources& trace) const
        -> Result<void>;
    void RecordSubmission(rhi::GpuRetirementToken submitted) noexcept;
    void NotifyUntrackableSubmission() noexcept;
    [[nodiscard]] auto Shutdown() -> Result<void>;

  private:
    RayBakeGpuScene(gpu_runtime::Runtime& gpu, std::uint64_t bytes);

    struct Hardware;
    std::unique_ptr<Hardware> hardware_;
    [[nodiscard]] auto HardwareTlas() const noexcept -> rhi::AccelerationStructureHandle;
    [[nodiscard]] auto ImportHardwareTrace(frame_graph::Builder& graph) const
        -> Result<frame_graph::ResourceHandle>;
    [[nodiscard]] auto ImportMaskAlpha(frame_graph::Builder& graph) const
        -> frame_graph::ResourceHandle;
    [[nodiscard]] auto ReleaseBuildInputs(rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] static auto
    CreateStorage(gpu_runtime::Runtime& gpu, std::span<const BakeUint4> packed,
                  std::span<const std::uint32_t> maskAlpha, RayBakeBackend backend)
        -> Result<std::unique_ptr<RayBakeGpuScene>>;

    gpu_runtime::Runtime& gpu_;
    const std::uint64_t bytes_;
    rhi::BufferHandle buffer_{};
    rhi::BufferHandle maskAlpha_{};
    std::uint64_t maskAlphaBytes_ = 0;
    std::uint32_t maskAlphaUploads_ = 0;
    std::optional<rhi::GpuRetirementToken> lastUse_;
    bool traceUsed_ = false;
    bool untrackable_ = false;
};

} // namespace duct::render_runtime
