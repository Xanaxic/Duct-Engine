#pragma once
#include "engine/rendering/pipelines/forward/lighting/forward_hiz_pass.h"

namespace duct::render_pipeline_forward {
struct OceanDrawBatch;

struct OceanSSRSlot {
    ForwardPyramidSlot depthMips, colorMips;
    rhi::BindGroupHandle prepare{}, trace{}, resolve{};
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
    ForwardHiZPass hiz_;
    ForwardPyramidReduction color_;
    ForwardComputeProgram trace_, resolve_;
    rhi::BindGroupLayoutHandle prepareBindings_{};
    rhi::PipelineHandle prepareLayout_{}, prepare_{};
    rhi::ShaderHandle fragment_{};
    rhi::SamplerHandle colorSampler_{};
    auto Ensure(gpu_runtime::Runtime& gpu, const shader::Library& shaders, const OceanSSRDraw& draw)
        -> Result<void>;
};
} // namespace duct::render_pipeline_forward
