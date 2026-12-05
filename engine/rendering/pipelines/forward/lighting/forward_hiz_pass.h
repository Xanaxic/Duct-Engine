#pragma once
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"

namespace duct::gpu_runtime {
class Runtime;
}
namespace duct::render_pipeline_forward {

// One descriptor group per mip and in-flight view. Textures belong to the frame graph.
struct ForwardPyramidSlot {
    std::vector<rhi::BindGroupHandle> groups;
    auto Retire(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token) -> Result<void>;
};

struct ForwardPyramidReduction {
    ForwardComputeProgram base, reduce;
    auto Append(frame_graph::Builder& graph, gpu_runtime::Runtime& gpu, ForwardPyramidSlot& slot,
                frame_graph::TextureDesc desc, frame_graph::ResourceHandle source,
                frame_graph::ResourceHandle maskColor, rhi::SamplerHandle point, std::string name)
        -> Result<frame_graph::ResourceHandle>;
    void Destroy(rhi::Device& device) noexcept;
};

class ForwardHiZPass {
  public:
    auto Append(frame_graph::Builder& graph, gpu_runtime::Runtime& gpu,
                const shader::Library& shaders, ForwardPyramidSlot& slot,
                frame_graph::ResourceHandle opaqueDepth, unsigned width, unsigned height,
                rhi::SamplerHandle point, std::string_view output)
        -> Result<frame_graph::ResourceHandle>;
    void Destroy(rhi::Device& device) noexcept { reduction_.Destroy(device); }

  private:
    ForwardPyramidReduction reduction_;
};
} // namespace duct::render_pipeline_forward
