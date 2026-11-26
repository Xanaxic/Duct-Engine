#pragma once

#include "ray_bake_scene_layout.h"

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"

#include <memory>
#include <optional>
#include <span>

namespace duct::render_runtime {

// Owner-thread, one runtime. Consumers must outlive their recorded work and release their
// bindings before the scene is shut down. The scene owns only the immutable trace buffer.
class RayBakeGpuScene final {
  public:
    RayBakeGpuScene(const RayBakeGpuScene&) = delete;
    auto operator=(const RayBakeGpuScene&) -> RayBakeGpuScene& = delete;
    ~RayBakeGpuScene();
    [[nodiscard]] static auto Create(gpu_runtime::Runtime& gpu, std::span<const BakeUint4> packed)
        -> Result<std::unique_ptr<RayBakeGpuScene>>;
    [[nodiscard]] auto Import(frame_graph::Builder& graph) const -> frame_graph::ResourceHandle;
    void RecordSubmission(rhi::GpuRetirementToken submitted) noexcept;
    void NotifyUntrackableSubmission() noexcept;
    [[nodiscard]] auto Shutdown() -> Result<void>;

  private:
    friend class LightmapBakeGpuProcessor;
    RayBakeGpuScene(gpu_runtime::Runtime& gpu, std::uint64_t bytes) : gpu_(gpu), bytes_(bytes) {}

    gpu_runtime::Runtime& gpu_;
    const std::uint64_t bytes_;
    rhi::BufferHandle buffer_{};
    std::optional<rhi::GpuRetirementToken> lastUse_;
    bool untrackable_ = false;
};

} // namespace duct::render_runtime
