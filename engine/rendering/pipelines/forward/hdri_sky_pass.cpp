#include "engine/rendering/pipelines/forward/hdri_sky_pass.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"

#include <utility>

namespace duct::render_pipeline_forward {

auto HdriSkyPass::Create(rhi::RHIDevice& device, const shader::ShaderPackage& vertexPackage,
                         const shader::ShaderPackage& fragmentPackage,
                         rhi::PipelineHandle pipelineLayout, rhi::Format colorFormat,
                         rhi::Format depthFormat) -> Result<std::unique_ptr<HdriSkyPass>> {
    auto pass = std::unique_ptr<HdriSkyPass>(new HdriSkyPass());
    pass->device_ = &device;

    auto failError = [&device, &pass](Error error) -> Result<std::unique_ptr<HdriSkyPass>> {
        device.WaitIdle();
        pass.reset();
        return Result<std::unique_ptr<HdriSkyPass>>::Err(std::move(error));
    };

    auto vertexResult = LoadForwardShaderModule(device, vertexPackage, "skybox_vert");
    if (vertexResult.IsErr()) {
        return failError(std::move(vertexResult).TakeError());
    }
    pass->vertexShader_ = vertexResult.Unwrap();

    auto fragmentResult = LoadForwardShaderModule(device, fragmentPackage, "skybox_frag");
    if (fragmentResult.IsErr()) {
        return failError(std::move(fragmentResult).TakeError());
    }
    pass->fragmentShader_ = fragmentResult.Unwrap();

    rhi::GraphicsPipelineDesc skyboxDesc;
    skyboxDesc.vertexShader = pass->vertexShader_;
    skyboxDesc.fragmentShader = pass->fragmentShader_;
    skyboxDesc.pipelineLayout = pipelineLayout;
    skyboxDesc.colorAttachmentFormat = colorFormat;
    skyboxDesc.topology = rhi::PrimitiveTopology::TriangleList;
    skyboxDesc.depthStencil.depthAttachmentFormat = depthFormat;
    skyboxDesc.debugName = "scene_skybox_pipeline";

    auto pipelineResult = device.CreateGraphicsPipeline(skyboxDesc);
    if (pipelineResult.IsErr()) {
        return failError(std::move(pipelineResult).TakeError());
    }
    pass->pipeline_ = pipelineResult.Unwrap();
    return Result<std::unique_ptr<HdriSkyPass>>::Ok(std::move(pass));
}

HdriSkyPass::~HdriSkyPass() {
    Destroy();
}

void HdriSkyPass::Destroy() noexcept {
    if (device_ == nullptr) {
        return;
    }
    device_->DestroyGraphicsPipeline(pipeline_);
    pipeline_.Reset();
    device_->DestroyShaderModule(fragmentShader_);
    fragmentShader_.Reset();
    device_->DestroyShaderModule(vertexShader_);
    vertexShader_.Reset();
    device_ = nullptr;
}

auto HdriSkyPass::Record(rhi::RHICommandList& commandList) -> Result<void> {
    if (!pipeline_.IsValid()) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Forward HDRI sky pass is not created",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto pipelineSet = commandList.SetPipeline(pipeline_);
    if (pipelineSet.IsErr()) {
        return pipelineSet;
    }
    return commandList.Draw(3);
}

} // namespace duct::render_pipeline_forward
