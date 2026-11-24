#pragma once

#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/rhi/rhi_presentation.h"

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

class CasPass final {
  public:
    [[nodiscard]] auto Append(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                              frame_graph::Graph& graph, const render::ColorGraphBinding& color,
                              rhi::FrameResourceContext frame, float sharpness)
        -> Result<render::ColorGraphBinding>;
    void ObserveOff(const render::OutputId& output) noexcept;
    [[nodiscard]] auto EndFrame(gpu_runtime::Runtime& gpu, bool submitted,
                                rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto RetireView(gpu_runtime::Runtime& gpu, const render::OutputId& output,
                                  rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto HasResources() const noexcept -> bool { return bindings_.IsValid(); }

  private:
    struct Slot {
        rhi::BufferHandle uniform{};
        rhi::BindGroupHandle group{};
        rhi::TextureHandle input{}, output{};
    };
    struct View {
        std::vector<Slot> slots;
        bool off = false;
    };

    [[nodiscard]] auto Prepare(gpu_runtime::Runtime& gpu, const shader::Library& shaders)
        -> Result<void>;
    [[nodiscard]] auto Record(gpu_runtime::Runtime& gpu, Slot& slot,
                              frame_graph::ExecuteContext& execution, render::Extent2D extent,
                              frame_graph::ResourceHandle input,
                              frame_graph::ResourceHandle output) const -> Result<void>;
    [[nodiscard]] static auto Retire(gpu_runtime::Runtime& gpu, View& view,
                                     rhi::GpuRetirementToken token) -> Result<void>;

    rhi::BindGroupLayoutHandle bindings_{};
    rhi::PipelineHandle layout_{}, pipeline_{};
    rhi::ShaderHandle shader_{};
    rhi::SamplerHandle point_{};
    std::uint64_t uniformBytes_ = 0;
    std::unordered_map<std::string, View> views_;
};

} // namespace duct::postprocess
