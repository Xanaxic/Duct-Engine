#pragma once

#include "engine/rendering/render_runtime/lighting_bake_gpu_processor.h"
#include "engine/rendering/scene_renderer/render_irradiance_volume.h"

namespace duct::render_runtime {

// One complete-round destination. The padded buffer mirrors GPU-written tiles, so round cloning
// and complete-tier export never transition images that Forward is concurrently sampling.
// Clone owns independent images; Poll drops its copy source after initialization retires. The
// geometry supplied to Create remains borrowed through the destination's last use and shutdown.
class IrradianceBakeGpuVolume final {
  public:
    ~IrradianceBakeGpuVolume();
    IrradianceBakeGpuVolume(const IrradianceBakeGpuVolume&) = delete;
    auto operator=(const IrradianceBakeGpuVolume&) -> IrradianceBakeGpuVolume& = delete;
    [[nodiscard]] static auto Create(gpu_runtime::Runtime& gpu,
                                     const resource::IrradianceVolumeResourceDesc& seed,
                                     std::shared_ptr<IrradianceBakeGpuVolume> geometry = {})
        -> Result<std::shared_ptr<IrradianceBakeGpuVolume>>;
    [[nodiscard]] static auto Create(gpu_runtime::Runtime& gpu,
                                     std::span<const resource::IrradianceVolumeResourceDesc> seeds,
                                     std::shared_ptr<IrradianceBakeGpuVolume> geometry = {})
        -> Result<std::shared_ptr<IrradianceBakeGpuVolume>>;
    [[nodiscard]] static auto Clone(std::shared_ptr<IrradianceBakeGpuVolume> source)
        -> Result<std::shared_ptr<IrradianceBakeGpuVolume>>;
    [[nodiscard]] auto View() const noexcept -> const scene_renderer::GpuIrradianceVolume&;
    [[nodiscard]] auto AppendPrepare(frame_graph::Graph& graph) -> Result<void>;
    [[nodiscard]] auto Tiles(frame_graph::Graph& graph, std::uint32_t skyIndex)
        -> std::array<LightingBakeGpuTile, 3>;
    void RequestExport() noexcept;
    [[nodiscard]] auto AppendExport(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                    rhi::GpuRetirementToken rollback) -> Result<void>;
    [[nodiscard]] auto FinishFrame(rhi::FrameResourceContext frame,
                                   std::optional<rhi::GpuRetirementToken> submitted)
        -> Result<void>;
    void MarkUsed(rhi::FrameResourceContext frame, rhi::GpuRetirementToken submitted) noexcept;
    [[nodiscard]] auto Poll() -> Result<void>;
    [[nodiscard]] auto TakeExports() -> std::vector<resource::IrradianceVolumeData>;
    [[nodiscard]] auto TakeExport() -> resource::IrradianceVolumeData;
    void Cancel() noexcept;
    void NotifyUntrackableSubmission() noexcept;
    [[nodiscard]] auto Shutdown() -> Result<void>;

  private:
    struct Impl;
    explicit IrradianceBakeGpuVolume(gpu_runtime::Runtime& gpu);
    std::unique_ptr<Impl> impl_;
};
} // namespace duct::render_runtime
