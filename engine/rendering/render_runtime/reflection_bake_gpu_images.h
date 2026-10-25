#pragma once

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_runtime/reflection_cube_encoder.h"

namespace duct::render_runtime {

// Filtered complete quality tiers, not raw captures. Face/mip images feed the existing encoder
// directly. Complete FP16 previews retain their existing cancellation contract. Publication
// reads BC6H from the encoder, never reuploads the exported FP16 preview.
class ReflectionBakeGpuImages final {
  public:
    ~ReflectionBakeGpuImages();
    ReflectionBakeGpuImages(const ReflectionBakeGpuImages&) = delete;
    auto operator=(const ReflectionBakeGpuImages&) -> ReflectionBakeGpuImages& = delete;
    [[nodiscard]] static auto
    Create(gpu_runtime::Runtime& gpu,
           std::span<const resource::ReflectionProbeResourceDesc> metadata, std::uint32_t size,
           std::uint32_t tiers) -> Result<std::unique_ptr<ReflectionBakeGpuImages>>;
    [[nodiscard]] auto Targets(std::uint32_t tier, std::size_t probe) const
        -> std::span<const rhi::TextureHandle>;
    [[nodiscard]] auto Sources(std::uint32_t tier) const -> std::vector<GpuReflectionProbe>;
    [[nodiscard]] auto RequestExport(std::uint32_t tier) -> Result<void>;
    [[nodiscard]] auto AppendExport(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                    rhi::GpuRetirementToken rollback) -> Result<void>;
    [[nodiscard]] auto FinishFrame(rhi::FrameResourceContext frame,
                                   std::optional<rhi::GpuRetirementToken> submitted)
        -> Result<void>;
    void MarkUsed(rhi::FrameResourceContext frame, rhi::GpuRetirementToken submitted) noexcept;
    [[nodiscard]] auto Poll() -> Result<void>;
    [[nodiscard]] auto TakeExport() -> std::vector<resource::ReflectionProbeData>;
    void Cancel() noexcept;
    void NotifyUntrackableSubmission() noexcept;
    [[nodiscard]] auto Shutdown() -> Result<void>;

  private:
    struct Impl;
    explicit ReflectionBakeGpuImages(gpu_runtime::Runtime& gpu);
    std::unique_ptr<Impl> impl_;
};
} // namespace duct::render_runtime
