#pragma once

#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace duct::frame_graph {
class Graph;
}
namespace duct::shader {
struct Package;
}

namespace duct::render_runtime {
// Metadata has no CPU pixels. Face-major complete mip chains are real initialized RGBA16F 2D
// images retained by the caller until encoder retirement; StartGpu validates their actual shape.
struct GpuReflectionProbe {
    resource::ReflectionProbeData metadata;
    std::span<const rhi::TextureHandle> images;
};

// Owner-thread final-publication encoder. Start runs outside a frame; AppendCommands joins the
// ordinary frame graph. FinishFrame is mandatory for both submitted and aborted frames. Poll
// never waits; Shutdown is outside a frame and precedes destruction of the GPU runtime.
// Output scratch and tickets fit the shared readback budget. Full occupancy defers recording;
// completed chunks stay private until the entire probe set validates and retires successfully.
class ReflectionCubeEncoder final {
  public:
    explicit ReflectionCubeEncoder(gpu_runtime::Runtime& gpu);
    ~ReflectionCubeEncoder();
    ReflectionCubeEncoder(const ReflectionCubeEncoder&) = delete;
    auto operator=(const ReflectionCubeEncoder&) -> ReflectionCubeEncoder& = delete;
    [[nodiscard]] static auto Create(gpu_runtime::Runtime& gpu, const shader::Package& package)
        -> Result<std::unique_ptr<ReflectionCubeEncoder>>;
    [[nodiscard]] auto Start(std::span<const resource::ReflectionProbeData> sources)
        -> Result<void>;
    [[nodiscard]] auto StartGpu(std::span<const GpuReflectionProbe> sources) -> Result<void>;
    [[nodiscard]] auto AppendCommands(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                      rhi::GpuRetirementToken rollback) -> Result<void>;
    [[nodiscard]] auto FinishFrame(std::optional<rhi::GpuRetirementToken> submitted)
        -> Result<void>;
    [[nodiscard]] auto Poll() -> Result<void>;
    void Cancel() noexcept { cancelled_ = true; }
    void NotifyUntrackableSubmission() noexcept {
        untrackable_ = true;
        Cancel();
    }
    [[nodiscard]] auto IsRetired() const noexcept -> bool {
        return images_.empty() && !blocks_.IsValid() && !readback_.IsValid();
    }
    [[nodiscard]] auto TakeResults() -> std::vector<resource::ReflectionProbeData>;
    [[nodiscard]] auto Shutdown() -> Result<void>;

  private:
    [[nodiscard]] auto StartSources(std::span<const resource::ReflectionProbeData> sources,
                                    std::span<const rhi::TextureHandle> images) -> Result<void>;
    [[nodiscard]] auto Retire(rhi::GpuRetirementToken token) -> Result<void>;
    struct Image {
        rhi::TextureHandle texture{};
        rhi::BindGroupHandle group{};
        std::uint32_t extent = 0;
        std::size_t probe = 0, byteOffset = 0;
        bool owned = true;
    };
    struct BlockRange {
        std::size_t image = 0;
        std::uint32_t firstBlock = 0, blockCount = 0, outputOffset = 0;
    };
    gpu_runtime::Runtime& gpu_;
    rhi::ShaderHandle shader_{};
    rhi::BindGroupLayoutHandle groupLayout_{};
    rhi::PipelineHandle layout_{}, pipeline_{};
    rhi::SamplerHandle sampler_{};
    std::vector<Image> images_;
    std::vector<resource::ReflectionProbeData> sources_, results_;
    std::vector<resource::ReflectionProbeResourceDesc> assembling_;
    std::vector<BlockRange> ranges_;
    rhi::BufferHandle blocks_{}, readback_{};
    gpu_runtime::ReadbackTicket ticket_{};
    std::optional<rhi::GpuRetirementToken> submitted_, lastUse_;
    rhi::GpuRetirementToken rollback_{};
    rhi::FrameResourceContext frame_{};
    std::uint64_t blockCapacityBytes_ = 0, chunkBytes_ = 0;
    std::size_t nextImage_ = 0;
    std::uint32_t nextBlock_ = 0;
    bool blocksUsed_ = false, planned_ = false, recorded_ = false, cancelled_ = false,
         untrackable_ = false;
};
} // namespace duct::render_runtime
