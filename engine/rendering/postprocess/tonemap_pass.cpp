#include "tonemap_pass.h"

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <array>
#include <string>
#include <utility>

namespace duct::postprocess {

namespace {

[[nodiscard]] auto IsDefinedFormat(rhi::Format format) noexcept -> bool {
    return format != rhi::Format::Undefined;
}

[[nodiscard]] auto ExpectedShaderFormatForBackend(rhi::Backend backend) noexcept
    -> rhi::ShaderBytecodeFormat {
    switch (backend) {
    case rhi::Backend::Vulkan:
        return rhi::ShaderBytecodeFormat::Spirv;
    case rhi::Backend::D3D12:
        return rhi::ShaderBytecodeFormat::Dxil;
    }
    return rhi::ShaderBytecodeFormat::Undefined;
}

[[nodiscard]] auto MakeTonemapShaderDesc(const ShaderBytecodeView& shader,
                                         rhi::ShaderStage expectedStage,
                                         const char* fallbackDebugName) -> rhi::ShaderModuleDesc {
    rhi::ShaderModuleDesc desc;
    desc.format = shader.format;
    desc.stage = expectedStage;
    desc.bytecode = shader.bytecode;
    desc.entryPoint = shader.entryPoint;
    desc.debugName = shader.debugName == nullptr ? fallbackDebugName : shader.debugName;
    return desc;
}

[[nodiscard]] auto ValidateTonemapShader(const ShaderBytecodeView& shader,
                                         rhi::ShaderStage expectedStage, rhi::Backend backend,
                                         const char* label) -> Result<rhi::ShaderModuleDesc> {
    const rhi::ShaderBytecodeFormat expectedFormat = ExpectedShaderFormatForBackend(backend);
    if (expectedFormat == rhi::ShaderBytecodeFormat::Undefined) {
        return Result<rhi::ShaderModuleDesc>::Err(ErrorCode::InvalidData,
                                                  std::string(label) + ": unsupported RHI backend");
    }
    if (shader.format != expectedFormat) {
        return Result<rhi::ShaderModuleDesc>::Err(
            ErrorCode::InvalidData,
            std::string(label) + ": shader bytecode format does not match RHI backend");
    }
    auto desc = MakeTonemapShaderDesc(shader, expectedStage, label);
    auto validation = rhi::Validate(desc);
    if (validation.IsErr()) {
        return Result<rhi::ShaderModuleDesc>::Err(validation.GetError(),
                                                  std::string(validation.GetMessage()));
    }
    return Result<rhi::ShaderModuleDesc>::Ok(desc);
}

[[nodiscard]] auto ValidateTonemapInput(const TonemapPassDesc& desc) -> Result<void> {
    if (!desc.hdrInput.texture.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: hdrInput texture is invalid");
    }
    if (desc.hdrInput.width == 0 || desc.hdrInput.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: hdrInput dimensions are zero");
    }
    if (desc.ldrOutput.width == 0 || desc.ldrOutput.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: ldrOutput dimensions are zero");
    }
    if (desc.hdrInput.width != desc.ldrOutput.width ||
        desc.hdrInput.height != desc.ldrOutput.height) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: input and output dimensions must match");
    }
    if (!IsDefinedFormat(desc.hdrInput.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: hdrInput format is undefined");
    }
    if (!IsDefinedFormat(desc.ldrOutput.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: ldrOutput format is undefined");
    }
    if (desc.hdrInput.resource == frame_graph::kInvalidResourceHandle &&
        desc.hdrInput.initialState == rhi::ResourceState::Undefined) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: imported hdrInput texture requires a concrete initial state");
    }
    if (desc.ldrOutput.resource == frame_graph::kInvalidResourceHandle &&
        desc.ldrOutput.initialState == rhi::ResourceState::Undefined) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: imported ldrOutput target requires a concrete initial state");
    }
    if (desc.ldrOutput.resource == frame_graph::kInvalidResourceHandle &&
        !desc.ldrOutput.texture.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: swapchain ldrOutput must be imported by the caller");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto MakeFrameGraphTextureDesc(const PostProcessImage& image, const char* debugName)
    -> frame_graph::FrameGraphTextureDesc {
    return frame_graph::FrameGraphTextureDesc{
        .width = image.width,
        .height = image.height,
        .format = image.format,
        .initialState = image.initialState,
        .debugName = debugName,
        .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
        .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
        .outputKind = frame_graph::FrameOutputKind::Offscreen,
        .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame,
    };
}

[[nodiscard]] auto ResolveInputResource(frame_graph::FrameGraphBuilder& builder,
                                        const PostProcessImage& image)
    -> Result<frame_graph::ResourceHandle> {
    if (image.resource != frame_graph::kInvalidResourceHandle) {
        if (!builder.IsResourceDeclared(image.resource)) {
            return Result<frame_graph::ResourceHandle>::Err(
                ErrorCode::InvalidData,
                "AddTonemapPass: hdrInput frame graph resource is not declared");
        }
        return Result<frame_graph::ResourceHandle>::Ok(image.resource);
    }

    return Result<frame_graph::ResourceHandle>::Ok(builder.ImportTexture(
        "TonemapHDRInput", image.texture, MakeFrameGraphTextureDesc(image, "TonemapHDRInput")));
}

[[nodiscard]] auto ResolveOutputResource(frame_graph::FrameGraphBuilder& builder,
                                         const PostProcessImage& image)
    -> Result<frame_graph::ResourceHandle> {
    if (image.resource != frame_graph::kInvalidResourceHandle) {
        if (!builder.IsResourceDeclared(image.resource)) {
            return Result<frame_graph::ResourceHandle>::Err(
                ErrorCode::InvalidData,
                "AddTonemapPass: ldrOutput frame graph resource is not declared");
        }
        return Result<frame_graph::ResourceHandle>::Ok(image.resource);
    }
    if (image.texture.IsValid()) {
        return Result<frame_graph::ResourceHandle>::Ok(
            builder.ImportTexture("TonemapLDROutput", image.texture,
                                  MakeFrameGraphTextureDesc(image, "TonemapLDROutput")));
    }
    return Result<frame_graph::ResourceHandle>::Err(
        ErrorCode::InvalidData,
        "AddTonemapPass: swapchain ldrOutput must be imported by the caller");
}

[[nodiscard]] auto HasTonemapPassResources(const TonemapPassResources& resources) noexcept -> bool {
    return resources.vertexShader.IsValid() || resources.fragmentShader.IsValid() ||
           resources.bindGroupLayout.IsValid() || resources.bindGroup.IsValid() ||
           resources.sceneColorSampler.IsValid() || resources.pipelineLayout.IsValid() ||
           resources.pipeline.IsValid();
}

} // namespace

auto CreateTonemapPassResources(gpu_runtime::GpuRuntime& runtime, const TonemapPassCreateDesc& desc)
    -> Result<TonemapPassResources> {
    if (desc.outputFormat == rhi::Format::Undefined) {
        return Result<TonemapPassResources>::Err(
            ErrorCode::InvalidData, "CreateTonemapPassResources: output format is undefined");
    }

    auto& device = runtime.GetDevice();
    auto vertexShaderDesc = ValidateTonemapShader(desc.vertexShader, rhi::ShaderStage::Vertex,
                                                  device.GetBackend(), "tonemap vertex shader");
    if (vertexShaderDesc.IsErr()) {
        return Result<TonemapPassResources>::Err(vertexShaderDesc.GetError(),
                                                 std::string(vertexShaderDesc.GetMessage()));
    }
    auto fragmentShaderDesc = ValidateTonemapShader(desc.fragmentShader, rhi::ShaderStage::Fragment,
                                                    device.GetBackend(), "tonemap fragment shader");
    if (fragmentShaderDesc.IsErr()) {
        return Result<TonemapPassResources>::Err(fragmentShaderDesc.GetError(),
                                                 std::string(fragmentShaderDesc.GetMessage()));
    }

    TonemapPassResources resources;
    resources.outputFormat = desc.outputFormat;

    auto vertexShader = device.CreateShaderModule(vertexShaderDesc.Unwrap());
    if (vertexShader.IsErr()) {
        return Result<TonemapPassResources>::Err(vertexShader.GetError(),
                                                 std::string(vertexShader.GetMessage()));
    }
    resources.vertexShader = vertexShader.Unwrap();

    auto fail = [&runtime, &device,
                 &resources](ErrorCode error, std::string message) -> Result<TonemapPassResources> {
        auto token = device.IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
            rhi::GpuQueueClass::Graphics, "tonemap_resource_create_failure");
        if (token.IsErr()) {
            return Result<TonemapPassResources>::Err(
                token.GetError(),
                message + "; cleanup retirement token failed: " + std::string(token.GetMessage()));
        }
        auto cleanup = DestroyTonemapPassResources(runtime, resources, token.Unwrap());
        if (cleanup.IsErr()) {
            return Result<TonemapPassResources>::Err(
                cleanup.GetError(),
                message + "; cleanup failed: " + std::string(cleanup.GetMessage()));
        }
        return Result<TonemapPassResources>::Err(error, std::move(message));
    };

    auto fragmentShader = device.CreateShaderModule(fragmentShaderDesc.Unwrap());
    if (fragmentShader.IsErr()) {
        return fail(fragmentShader.GetError(), std::string(fragmentShader.GetMessage()));
    }
    resources.fragmentShader = fragmentShader.Unwrap();

    std::array<rhi::BindGroupLayoutEntry, 1> bindings{{
        {.binding = 0,
         .type = rhi::BindingType::CombinedImageSampler,
         .stages = rhi::ShaderStageMask::Fragment},
    }};
    rhi::BindGroupLayoutDesc bindGroupLayoutDesc;
    bindGroupLayoutDesc.bindings = bindings;
    bindGroupLayoutDesc.debugName = "tonemap_bind_group_layout";
    auto bindGroupLayout = device.CreateBindGroupLayout(bindGroupLayoutDesc);
    if (bindGroupLayout.IsErr()) {
        return fail(bindGroupLayout.GetError(), std::string(bindGroupLayout.GetMessage()));
    }
    resources.bindGroupLayout = bindGroupLayout.Unwrap();

    auto bindGroup = runtime.AllocateBindGroup(gpu_runtime::RuntimeBindGroupDesc{
        .layout = resources.bindGroupLayout,
        .scope = gpu_runtime::DescriptorScope::Global,
        .kind = gpu_runtime::DescriptorKind::SampledTexture,
        .debugName = "tonemap_bind_group",
    });
    if (bindGroup.IsErr()) {
        return fail(bindGroup.GetError(), std::string(bindGroup.GetMessage()));
    }
    resources.bindGroup = bindGroup.Unwrap();

    rhi::SamplerDesc samplerDesc;
    samplerDesc.minFilter = rhi::FilterMode::Linear;
    samplerDesc.magFilter = rhi::FilterMode::Linear;
    samplerDesc.addressU = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressV = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressW = rhi::AddressMode::ClampToEdge;
    samplerDesc.debugName = "tonemap_scene_color_sampler";
    auto sampler = runtime.AcquireSampler(samplerDesc);
    if (sampler.IsErr()) {
        return fail(sampler.GetError(), std::string(sampler.GetMessage()));
    }
    resources.sceneColorSampler = sampler.Unwrap();

    std::array<rhi::BindGroupLayoutHandle, 1> bindGroupLayouts{resources.bindGroupLayout};
    rhi::PushConstantRange exposureRange;
    exposureRange.stages = rhi::ShaderStageMask::Fragment;
    exposureRange.offset = 0;
    exposureRange.size = sizeof(float);
    std::array<rhi::PushConstantRange, 1> pushConstants{exposureRange};

    rhi::PipelineLayoutDesc pipelineLayoutDesc;
    pipelineLayoutDesc.bindGroupLayouts = bindGroupLayouts;
    pipelineLayoutDesc.pushConstantRanges = pushConstants;
    pipelineLayoutDesc.debugName = "tonemap_pipeline_layout";
    auto pipelineLayout = device.CreatePipelineLayout(pipelineLayoutDesc);
    if (pipelineLayout.IsErr()) {
        return fail(pipelineLayout.GetError(), std::string(pipelineLayout.GetMessage()));
    }
    resources.pipelineLayout = pipelineLayout.Unwrap();

    rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = resources.vertexShader;
    pipelineDesc.fragmentShader = resources.fragmentShader;
    pipelineDesc.pipelineLayout = resources.pipelineLayout;
    pipelineDesc.colorAttachmentFormat = desc.outputFormat;
    pipelineDesc.topology = rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.debugName = "tonemap_pipeline";
    auto pipeline = device.CreateGraphicsPipeline(pipelineDesc);
    if (pipeline.IsErr()) {
        return fail(pipeline.GetError(), std::string(pipeline.GetMessage()));
    }
    resources.pipeline = pipeline.Unwrap();

    return Result<TonemapPassResources>::Ok(resources);
}

auto BindTonemapPassInput(gpu_runtime::GpuRuntime& runtime, TonemapPassResources& resources,
                          rhi::TextureHandle sceneColor) -> Result<void> {
    if (!sceneColor.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BindTonemapPassInput: sceneColor texture is invalid");
    }
    if (!resources.bindGroup.IsValid() || !resources.sceneColorSampler.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BindTonemapPassInput: tonemap resources are invalid");
    }
    if (resources.boundSceneColor == sceneColor) {
        return Result<void>::Ok();
    }

    std::array<rhi::BindGroupWrite, 1> writes{{
        rhi::BindGroupWrite{
            .bindGroup = resources.bindGroup,
            .binding = 0,
            .type = rhi::BindingType::CombinedImageSampler,
            .image =
                rhi::CombinedImageSamplerBinding{
                    .texture = sceneColor,
                    .sampler = resources.sceneColorSampler,
                },
        },
    }};
    auto updateResult = runtime.UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        return updateResult;
    }
    resources.boundSceneColor = sceneColor;
    return Result<void>::Ok();
}

auto DestroyTonemapPassResources(gpu_runtime::GpuRuntime& runtime, TonemapPassResources& resources,
                                 rhi::GpuRetirementToken completedToken) -> Result<void> {
    if (!HasTonemapPassResources(resources)) {
        resources.outputFormat = rhi::Format::Undefined;
        return Result<void>::Ok();
    }
    if (!completedToken.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DestroyTonemapPassResources: completed retirement token must be valid");
    }

    auto& device = runtime.GetDevice();
    if (!device.IsGpuProgressRetired(completedToken.progress)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DestroyTonemapPassResources: retirement token must already be completed");
    }

    if (resources.pipeline.IsValid()) {
        device.DestroyGraphicsPipeline(resources.pipeline);
        resources.pipeline.Reset();
    }
    if (resources.pipelineLayout.IsValid()) {
        device.DestroyPipelineLayout(resources.pipelineLayout);
        resources.pipelineLayout.Reset();
    }
    resources.boundSceneColor.Reset();
    if (resources.bindGroup.IsValid()) {
        auto retired = runtime.RetireBindGroup(resources.bindGroup, completedToken);
        if (retired.IsErr()) {
            return retired;
        }
        resources.bindGroup.Reset();
    }
    if (resources.sceneColorSampler.IsValid()) {
        auto released = runtime.ReleaseSampler(resources.sceneColorSampler, completedToken);
        if (released.IsErr()) {
            return released;
        }
        resources.sceneColorSampler.Reset();
    }
    runtime.CollectRetired();
    if (resources.bindGroupLayout.IsValid()) {
        device.DestroyBindGroupLayout(resources.bindGroupLayout);
        resources.bindGroupLayout.Reset();
    }
    if (resources.fragmentShader.IsValid()) {
        device.DestroyShaderModule(resources.fragmentShader);
        resources.fragmentShader.Reset();
    }
    if (resources.vertexShader.IsValid()) {
        device.DestroyShaderModule(resources.vertexShader);
        resources.vertexShader.Reset();
    }
    resources.outputFormat = rhi::Format::Undefined;
    return Result<void>::Ok();
}

auto AddTonemapPass(frame_graph::FrameGraph& graph, TonemapPassResources& resources,
                    const TonemapPassDesc& desc) -> Result<PostProcessImage> {
    auto validation = ValidateTonemapInput(desc);
    if (validation.IsErr()) {
        return Result<PostProcessImage>::Err(validation.GetError(),
                                             std::string(validation.GetMessage()));
    }
    if (!resources.pipeline.IsValid() || !resources.pipelineLayout.IsValid() ||
        !resources.bindGroup.IsValid() || !resources.sceneColorSampler.IsValid()) {
        return Result<PostProcessImage>::Err(ErrorCode::InvalidData,
                                             "AddTonemapPass: tonemap resources are invalid");
    }
    if (resources.boundSceneColor != desc.hdrInput.texture) {
        return Result<PostProcessImage>::Err(ErrorCode::InvalidData,
                                             "AddTonemapPass: hdrInput texture is not bound");
    }
    if (resources.outputFormat != desc.ldrOutput.format) {
        return Result<PostProcessImage>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: tonemap output format does not match resource pipeline format");
    }

    auto& builder = graph.GetBuilder();
    auto hdrResourceResult = ResolveInputResource(builder, desc.hdrInput);
    if (hdrResourceResult.IsErr()) {
        return Result<PostProcessImage>::Err(hdrResourceResult.GetError(),
                                             std::string(hdrResourceResult.GetMessage()));
    }
    auto ldrResourceResult = ResolveOutputResource(builder, desc.ldrOutput);
    if (ldrResourceResult.IsErr()) {
        return Result<PostProcessImage>::Err(ldrResourceResult.GetError(),
                                             std::string(ldrResourceResult.GetMessage()));
    }
    const auto hdrResource = hdrResourceResult.Unwrap();
    const auto ldrResource = ldrResourceResult.Unwrap();
    if (hdrResource == ldrResource) {
        return Result<PostProcessImage>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: hdrInput and ldrOutput must not be the same frame graph resource");
    }

    auto passResult = builder.BeginPass(
        "tonemap", frame_graph::PassType::Graphics,
        [&resources, desc, hdrResource,
         ldrResource](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto hdrTexture = ctx.ResolveTexture(hdrResource, frame_graph::FrameAccessIntent::Read);
            if (hdrTexture.IsErr()) {
                return Result<void>::Err(hdrTexture.GetError(),
                                         "Tonemap pass HDR input resolve failed: " +
                                             std::string(hdrTexture.GetMessage()));
            }
            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.format = desc.ldrOutput.format;
            renderingInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::DontCare;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            if (desc.ldrOutput.texture.IsValid()) {
                auto ldrTexture =
                    ctx.ResolveTexture(ldrResource, frame_graph::FrameAccessIntent::Write);
                if (ldrTexture.IsErr()) {
                    return Result<void>::Err(ldrTexture.GetError(),
                                             "Tonemap pass LDR output resolve failed: " +
                                                 std::string(ldrTexture.GetMessage()));
                }
                renderingInfo.colorAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::Texture;
                renderingInfo.colorAttachment.target.texture = ldrTexture.Unwrap();
            } else {
                renderingInfo.colorAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::Swapchain;
            }
            auto finalState = ctx.ResolveAttachmentFinalState(ldrResource);
            if (finalState.IsErr()) {
                return Result<void>::Err(finalState.GetError(),
                                         "Tonemap pass final state resolve failed: " +
                                             std::string(finalState.GetMessage()));
            }
            renderingInfo.colorAttachment.finalState = finalState.Unwrap();
            renderingInfo.renderWidth = desc.ldrOutput.width;
            renderingInfo.renderHeight = desc.ldrOutput.height;
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto begin = ctx.commandList.BeginRendering(renderingInfo);
            if (begin.IsErr()) {
                return begin;
            }

            // After BeginRendering succeeds, any failure must still close the
            // rendering scope before propagating, or the command list is left in
            // an open-pass state (Vulkan validation error / corrupt frame).
            auto failInPass = [&ctx](Result<void> r) -> Result<void> {
                if (r.IsErr()) {
                    (void)ctx.commandList.EndRendering();
                }
                return r;
            };

            auto pipeline = ctx.commandList.SetPipeline(resources.pipeline);
            if (pipeline.IsErr()) {
                return failInPass(pipeline);
            }
            rhi::Viewport viewport{0.0F,
                                   0.0F,
                                   static_cast<float>(desc.ldrOutput.width),
                                   static_cast<float>(desc.ldrOutput.height),
                                   0.0F,
                                   1.0F};
            auto viewportResult = ctx.commandList.SetViewport(viewport);
            if (viewportResult.IsErr()) {
                return failInPass(viewportResult);
            }
            rhi::ScissorRect scissor{0, 0, desc.ldrOutput.width, desc.ldrOutput.height};
            auto scissorResult = ctx.commandList.SetScissor(scissor);
            if (scissorResult.IsErr()) {
                return failInPass(scissorResult);
            }
            const float exposure = desc.exposure;
            auto exposureBytes = std::as_bytes(std::span{&exposure, 1});
            auto pushResult = ctx.commandList.PushConstants(
                resources.pipelineLayout, rhi::ShaderStageMask::Fragment, 0, exposureBytes);
            if (pushResult.IsErr()) {
                return failInPass(pushResult);
            }
            auto bindResult =
                ctx.commandList.SetBindGroup(0, resources.pipelineLayout, resources.bindGroup);
            if (bindResult.IsErr()) {
                return failInPass(bindResult);
            }
            auto drawResult = ctx.commandList.Draw(3);
            if (drawResult.IsErr()) {
                return failInPass(drawResult);
            }
            return ctx.commandList.EndRendering();
        });
    if (passResult.IsErr()) {
        return Result<PostProcessImage>::Err(passResult.GetError(),
                                             std::string(passResult.GetMessage()));
    }

    auto readResult = builder.Read(hdrResource, rhi::ResourceState::ShaderRead,
                                   frame_graph::FrameAccessStage::FragmentShader,
                                   frame_graph::FrameQueueIntent::Graphics);
    if (readResult.IsErr()) {
        return Result<PostProcessImage>::Err(readResult.GetError(),
                                             std::string(readResult.GetMessage()));
    }
    auto attachmentResult =
        builder.SetColorAttachment(ldrResource, rhi::LoadOp::DontCare, rhi::StoreOp::Store);
    if (attachmentResult.IsErr()) {
        return Result<PostProcessImage>::Err(attachmentResult.GetError(),
                                             std::string(attachmentResult.GetMessage()));
    }

    auto output = desc.ldrOutput;
    output.resource = ldrResource;
    return Result<PostProcessImage>::Ok(output);
}

} // namespace duct::postprocess
