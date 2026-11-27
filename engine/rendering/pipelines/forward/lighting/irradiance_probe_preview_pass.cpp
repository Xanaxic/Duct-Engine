#include "irradiance_probe_preview_pass.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/shader_system/shader_library.h"

namespace duct::render_pipeline_forward {
auto IrradianceProbePreviewPass::Create(rhi::Device& device, const shader::Library& shaders,
                                        rhi::BindGroupLayoutHandle frameLayout, rhi::Format color,
                                        rhi::Format depth)
    -> Result<std::unique_ptr<IrradianceProbePreviewPass>> {
    auto pass = std::unique_ptr<IrradianceProbePreviewPass>(new IrradianceProbePreviewPass());
    pass->device_ = &device;
    const shader::VariantKey key{.shader = {"scene_renderer.irradiance_probe_preview"},
                                 .variant = "default",
                                 .entryPoint = {"main"}};
    DUCT_TRY_ASSIGN(auto vertex,
                    shaders.FindVariantStage(key, shader::Stage::Vertex, device.GetBackend()));
    DUCT_TRY_ASSIGN(auto fragment,
                    shaders.FindVariantStage(key, shader::Stage::Fragment, device.GetBackend()));
    DUCT_TRY_ASSIGN(pass->vertex_, LoadShaderModule(device, vertex, "irradiance_probe_preview_vs"));
    DUCT_TRY_ASSIGN(pass->fragment_,
                    LoadShaderModule(device, fragment, "irradiance_probe_preview_ps"));
    DUCT_TRY_ASSIGN(pass->layout_,
                    device.CreatePipelineLayout({.bindGroupLayouts = std::span{&frameLayout, 1},
                                                 .debugName = "irradiance_probe_preview_layout"}));
    rhi::GraphicsPipelineDesc desc;
    desc.vertexShader = pass->vertex_;
    desc.fragmentShader = pass->fragment_;
    desc.pipelineLayout = pass->layout_;
    desc.colorAttachmentFormat = color;
    desc.depthStencil = {.depthTestEnable = true,
                         .depthWriteEnable = true,
                         .depthCompareOp = rhi::CompareOp::LessOrEqual,
                         .depthAttachmentFormat = depth};
    desc.debugName = "irradiance_probe_preview";
    DUCT_TRY_ASSIGN(pass->pipeline_, device.CreateGraphicsPipeline(desc));
    return Result<std::unique_ptr<IrradianceProbePreviewPass>>::Ok(std::move(pass));
}
IrradianceProbePreviewPass::~IrradianceProbePreviewPass() {
    if (!device_ || device_->IsDeviceLost())
        return;
    device_->DestroyGraphicsPipeline(pipeline_);
    device_->DestroyPipelineLayout(layout_);
    device_->DestroyShaderModule(vertex_);
    device_->DestroyShaderModule(fragment_);
}
auto IrradianceProbePreviewPass::Record(rhi::CommandList& commands, rhi::BindGroupHandle frame,
                                        std::uint32_t count) -> Result<void> {
    if (count == 0)
        return Result<void>::Ok();
    DUCT_TRY(commands.SetPipeline(pipeline_));
    DUCT_TRY(commands.SetBindGroup(0, layout_, frame));
    return commands.Draw(6, count);
}
} // namespace duct::render_pipeline_forward
