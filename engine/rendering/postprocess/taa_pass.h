#pragma once

#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_presentation.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::frame_graph {
class Graph;
struct ExecuteContext;
} // namespace duct::frame_graph
namespace duct::gpu_runtime {
class Runtime;
}
namespace duct::shader {
class Library;
}

namespace duct::postprocess {

struct TaaBoundary {
    frame_graph::ResourceHandle current = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle previous = frame_graph::kInvalidResourceHandle;
    bool Active() const noexcept {
        return current != frame_graph::kInvalidResourceHandle ||
               previous != frame_graph::kInvalidResourceHandle;
    }
};
// Color history is owned by the post chain, independently of AO or camera state.
class TaaPass final {
  public:
    [[nodiscard]] auto FrameIndex(const render::OutputId& output, render::Extent2D extent,
                                  const render::ExposureHistoryContext& context) noexcept
        -> std::uint32_t;
    [[nodiscard]] auto Append(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                              frame_graph::Graph& graph, const render::ColorGraphBinding& color,
                              const render::DepthGraphBinding& depth,
                              frame_graph::ResourceHandle motion, rhi::FrameResourceContext frame,
                              const render::ExposureHistoryContext& context,
                              TaaBoundary boundary = {}) -> Result<render::ColorGraphBinding>;
    void ObserveOff(const render::OutputId& output) noexcept;
    [[nodiscard]] auto EndFrame(gpu_runtime::Runtime& gpu, bool submitted,
                                rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto RetireView(gpu_runtime::Runtime& gpu, const render::OutputId& output,
                                  rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto HasResources() const noexcept -> bool {
        return bindings_.IsValid() || boundaryBindings_.IsValid();
    }

  private:
    friend class PostChain;
    struct Images {
        render::Extent2D extent{};
        std::array<rhi::TextureHandle, 2> texture{};
        std::array<render::FrameSerial, 2> produced{};
        std::uint32_t read = 0;
    };
    struct Slot {
        rhi::BufferHandle uniforms{};
        rhi::BindGroupHandle group{}, boundaryGroup{};
        std::array<rhi::TextureHandle, 8> bound[2]{};
    };
    struct Pending {
        render::ExposureHistoryKey key;
        render::FrameSerial serial;
        std::uint32_t write = 0;
        std::uint32_t nextIndex = 0;
        bool replace = false;
    };
    struct View {
        Images history, replacement;
        std::vector<Slot> slots;
        std::optional<render::ExposureHistoryKey> key;
        std::optional<Pending> pending;
        rhi::GpuRetirementToken lastUse{};
        std::uint32_t nextIndex = 0;
        bool off = false;
    };

    [[nodiscard]] auto
    Prepare(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
            rhi::detail::PipelineCreationMode mode = rhi::detail::PipelineCreationMode::Demand,
            bool masked = false) -> Result<void>;
    [[nodiscard]] auto Record(gpu_runtime::Runtime& gpu, Slot& slot,
                              frame_graph::ExecuteContext& execution, render::Extent2D extent,
                              const std::array<frame_graph::ResourceHandle, 6>& resources,
                              TaaBoundary boundary) const -> Result<void>;
    [[nodiscard]] static auto RetireImages(gpu_runtime::Runtime& gpu, Images& images,
                                           rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] static auto Retire(gpu_runtime::Runtime& gpu, View& view,
                                     rhi::GpuRetirementToken token) -> Result<void>;

    rhi::BindGroupLayoutHandle boundaryBindings_{};
    rhi::PipelineHandle boundaryLayout_{}, boundaryPipeline_{};
    rhi::ShaderHandle boundaryShader_{};
    rhi::BindGroupLayoutHandle bindings_{};
    rhi::PipelineHandle layout_{}, pipeline_{};
    rhi::ShaderHandle shader_{};
    rhi::SamplerHandle point_{}, linear_{};
    std::uint64_t uniformBytes_ = 0;
    std::unordered_map<std::string, View> views_;
};

} // namespace duct::postprocess
