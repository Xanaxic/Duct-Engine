#pragma once
#include "engine/rendering/pipelines/forward/lighting/forward_hiz_pass.h"

namespace duct::render_pipeline_forward {
struct OceanDrawBatch;

struct OceanSSRSlot {
    ForwardPyramidSlot depthMips, colorMips;
    std::array<rhi::BindGroupHandle, 2> prepare{};
    rhi::BindGroupHandle trace{}, resolve{};
    auto Retire(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token) -> Result<void>;
};

struct OceanSSRDraw {
    rhi::BindGroupLayoutHandle frameLayout;
    const rhi::BindGroupHandle& frame;
    rhi::ShaderHandle vertex;
    rhi::BufferHandle vertices, indices, instances, uniform;
    std::uint64_t instanceBytes, uniformBytes;
    unsigned instanceStride, indexCount;
    rhi::SamplerHandle point, waves;
    rhi::TextureHandle normalFallback;
};

class OceanSSRPass {
  public:
    auto Append(frame_graph::Builder& graph, gpu_runtime::Runtime& gpu,
                const shader::Library& shaders, OceanSSRSlot& slot, OceanDrawBatch& batch,
                const OceanSSRDraw& draw, unsigned width, unsigned height, std::string_view output)
        -> Result<void>;
    auto Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token) -> Result<void>;

  private:
    ForwardPyramidReduction color_;
    ForwardComputeProgram trace_, resolve_;
    std::array<rhi::BindGroupLayoutHandle, 2> prepareBindings_{};
    std::array<rhi::PipelineHandle, 2> prepareLayout_{}, prepare_{};
    std::array<rhi::ShaderHandle, 2> fragment_{};
    rhi::SamplerHandle colorSampler_{};
    auto Ensure(gpu_runtime::Runtime& gpu, const shader::Library& shaders, const OceanSSRDraw& draw,
                bool split) -> Result<void>;
};
} // namespace duct::render_pipeline_forward
