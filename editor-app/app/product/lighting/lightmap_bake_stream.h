#pragma once

#include "engine/rendering/render_runtime/lightmap_bake_gpu_processor.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "lightmap_receiver_raster.h"

namespace duct::jobs {
class JobSystem;
}

namespace duct::editor {

struct PackedLightmapScene;
class ResourceLease;

// Owns one GPU work block, one prefetched CPU block and one staged output file. The completed
// source takes a lease on the file; releasing or cancelling an unpublished stream cannot affect the
// mounted atlas.
class LightmapBakeStream final {
  public:
    ~LightmapBakeStream();
    [[nodiscard]] static auto ChooseCore(const rhi::Device& device,
                                         const PackedLightmapScene& input) -> Result<std::uint32_t>;
    [[nodiscard]] static auto
    Create(PackedLightmapScene input, jobs::JobSystem& jobs, render_runtime::RayBakeGpuScene& scene,
           const shader::Package& package, std::uint32_t pairs, std::uint32_t core,
           core::AssetId sceneId, std::string revision)
        -> Result<std::unique_ptr<LightmapBakeStream>>;
    [[nodiscard]] auto Poll() -> Result<void>;
    [[nodiscard]] auto Append(frame_graph::Graph& graph, rhi::FrameResourceContext frame)
        -> Result<void>;
    [[nodiscard]] auto FinishFrame(std::optional<rhi::GpuRetirementToken> submitted)
        -> Result<void>;
    [[nodiscard]] auto Shutdown() -> Result<void>;
    [[nodiscard]] auto IsComplete() const noexcept -> bool;
    [[nodiscard]] auto Progress() const noexcept -> render_runtime::LightmapBakeGpuProgress;
    [[nodiscard]] auto CompletedTiles() const noexcept -> std::uint32_t;
    [[nodiscard]] auto TotalTiles() const noexcept -> std::uint32_t;
    [[nodiscard]] auto TakeResult() -> resource::LightmapResourceDesc;
    [[nodiscard]] auto TakeReceiverMeshes() -> ResourceLease;
    void Cancel() noexcept;
    void NotifyUntrackableSubmission() noexcept;

  private:
    struct Impl;
    explicit LightmapBakeStream(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
