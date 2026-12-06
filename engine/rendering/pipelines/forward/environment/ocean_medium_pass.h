#pragma once
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/postprocess/taa_pass.h"
#include <map>

namespace duct::gpu_runtime {
class Runtime;
}
namespace duct::render_pipeline_forward {
struct OceanReceiverFrame;
struct OceanDrawBatch;
class OceanMediumPass {
  public:
    auto Prepare(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                 std::array<rhi::BindGroupLayoutHandle, 3> layouts, rhi::ShaderHandle screenVertex,
                 rhi::Format hdr, rhi::Format depth, rhi::BindGroupHandle& group) -> Result<void>;
    auto Bind(gpu_runtime::Runtime& gpu, const frame_graph::Physicalization& images,
              const OceanReceiverFrame& frame, rhi::SamplerHandle point) -> Result<void>;
    auto Record(rhi::CommandList& commands, rhi::BindGroupHandle frame, rhi::BindGroupHandle water,
                rhi::BindGroupHandle environment, rhi::BindGroupHandle boundary) const
        -> Result<void>;
    auto AppendHistory(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                       rhi::ShaderHandle vertex, frame_graph::Builder& graph,
                       const render::OutputId& output, render::Extent2D extent,
                       const render::ExposureHistoryContext& camera, render::FrameSerial serial,
                       const OceanDrawBatch* water, const rhi::BindGroupHandle& frame,
                       const rhi::BindGroupHandle& env) -> Result<postprocess::TaaBoundary>;
    void EndFrame(bool submitted);
    auto RetireHistory(gpu_runtime::Runtime& gpu, std::string_view output,
                       rhi::GpuRetirementToken token) -> Result<void>;
    void Destroy(rhi::Device& device);

  private:
    struct Page {
        rhi::TextureHandle image{};
        render::Extent2D extent{};
        render::FrameSerial produced{};
    };
    struct History {
        Page pages[2];
        unsigned read = 0;
        render::ExposureHistoryKey key{}, nextKey{};
        bool valid = false;
        std::optional<bool> pending;
        render::FrameSerial serial{};
    };
    std::map<std::string, History, std::less<>> history_;
    rhi::ShaderHandle classShader_{};
    rhi::PipelineHandle classPipeline_{};
    rhi::BindGroupLayoutHandle bindings_{};
    rhi::PipelineHandle layout_{}, pipeline_{};
    rhi::ShaderHandle fragment_{};
};
} // namespace duct::render_pipeline_forward
