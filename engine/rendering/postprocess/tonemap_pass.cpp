#include "tonemap_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/postprocess/exposure_pass.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/shader_system/shader_types.h"

#include <array>
#include <cstdint>
#include <string>
#include <utility>

namespace duct::postprocess {

namespace {

constexpr log::Category kLogCategory{"Tonemap"};

[[nodiscard]] auto IsDefinedFormat(rhi::Format format) noexcept -> bool {
    return format != rhi::Format::Undefined;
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
    const rhi::ShaderBytecodeFormat expectedFormat =
        shader::ExpectedBytecodeFormatForBackend(backend);
    if (expectedFormat == rhi::ShaderBytecodeFormat::Undefined) {
        return Result<rhi::ShaderModuleDesc>::Err(ErrorCode::InvalidData,
                                                  std::string(label) + ": unsupported RHI backend",
                                                  duct::ErrorSubsystem::Rendering);
    }
    if (shader.format != expectedFormat) {
        return Result<rhi::ShaderModuleDesc>::Err(
            ErrorCode::InvalidData,
            std::string(label) + ": shader bytecode format does not match RHI backend",
            duct::ErrorSubsystem::Rendering);
    }
    auto desc = MakeTonemapShaderDesc(shader, expectedStage, label);
    DUCT_TRY(rhi::Validate(desc));
    return Result<rhi::ShaderModuleDesc>::Ok(desc);
}

[[nodiscard]] auto ValidateTonemapInput(const TonemapPassDesc& desc) -> Result<void> {
    if (desc.hdrInput.resource == frame_graph::kInvalidResourceHandle &&
        !desc.hdrInput.texture.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: hdrInput requires a declared resource or texture",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.hdrInput.width == 0 || desc.hdrInput.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: hdrInput dimensions are zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.ldrOutput.width == 0 || desc.ldrOutput.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: ldrOutput dimensions are zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.hdrInput.width != desc.ldrOutput.width ||
        desc.hdrInput.height != desc.ldrOutput.height) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: input and output dimensions must match",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsDefinedFormat(desc.hdrInput.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: hdrInput format is undefined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsDefinedFormat(desc.ldrOutput.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AddTonemapPass: ldrOutput format is undefined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.hdrInput.resource == frame_graph::kInvalidResourceHandle &&
        desc.hdrInput.initialState == rhi::ResourceState::Undefined) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: imported hdrInput texture requires a concrete initial state",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.ldrOutput.resource == frame_graph::kInvalidResourceHandle &&
        desc.ldrOutput.initialState == rhi::ResourceState::Undefined) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: imported ldrOutput target requires a concrete initial state",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.ldrOutput.resource == frame_graph::kInvalidResourceHandle &&
        !desc.ldrOutput.texture.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: presentation ldrOutput must be imported by the caller",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto MakeFrameGraphTextureDesc(const Image& image, const char* debugName)
    -> frame_graph::TextureDesc {
    return frame_graph::TextureDesc{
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

[[nodiscard]] auto ResolveInputResource(frame_graph::Builder& builder, const Image& image)
    -> Result<frame_graph::ResourceHandle> {
    if (image.resource != frame_graph::kInvalidResourceHandle) {
        if (!builder.IsResourceDeclared(image.resource)) {
            return Result<frame_graph::ResourceHandle>::Err(
                ErrorCode::InvalidData,
                "AddTonemapPass: hdrInput frame graph resource is not declared",
                duct::ErrorSubsystem::Rendering);
        }
        return Result<frame_graph::ResourceHandle>::Ok(image.resource);
    }

    return Result<frame_graph::ResourceHandle>::Ok(builder.ImportTexture(
        "TonemapHDRInput", image.texture, MakeFrameGraphTextureDesc(image, "TonemapHDRInput")));
}

[[nodiscard]] auto ResolveOutputResource(frame_graph::Builder& builder, const Image& image)
    -> Result<frame_graph::ResourceHandle> {
    if (image.resource != frame_graph::kInvalidResourceHandle) {
        if (!builder.IsResourceDeclared(image.resource)) {
            return Result<frame_graph::ResourceHandle>::Err(
                ErrorCode::InvalidData,
                "AddTonemapPass: ldrOutput frame graph resource is not declared",
                duct::ErrorSubsystem::Rendering);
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
        "AddTonemapPass: presentation ldrOutput must be imported by the caller",
        duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto HasTonemapResources(const TonemapPassResources& resources) noexcept -> bool {
    return resources.vertexShader.IsValid() || resources.fragmentShader.IsValid() ||
           resources.bindGroupLayout.IsValid() || resources.sceneColorSampler.IsValid() ||
           resources.pipelineLayout.IsValid() || resources.pipeline.IsValid();
}

} // namespace

auto CreateTonemapProgram(gpu_runtime::Runtime& runtime, const TonemapPassCreateDesc& desc)
    -> Result<TonemapPassResources> {
    if (desc.outputFormat == rhi::Format::Undefined) {
        return Result<TonemapPassResources>::Err(
            ErrorCode::InvalidData, "CreateTonemapPassResources: output format is undefined",
            duct::ErrorSubsystem::Rendering);
    }

    auto& device = runtime.GetDevice();
    auto vertexShaderDesc = ValidateTonemapShader(desc.vertexShader, rhi::ShaderStage::Vertex,
                                                  device.GetBackend(), "tonemap vertex shader");
    if (vertexShaderDesc.IsErr()) {
        return Result<TonemapPassResources>::Err(std::move(vertexShaderDesc).TakeError());
    }
    auto fragmentShaderDesc = ValidateTonemapShader(desc.fragmentShader, rhi::ShaderStage::Fragment,
                                                    device.GetBackend(), "tonemap fragment shader");
    if (fragmentShaderDesc.IsErr()) {
        return Result<TonemapPassResources>::Err(std::move(fragmentShaderDesc).TakeError());
    }

    TonemapPassResources resources;
    resources.outputFormat = desc.outputFormat;
    resources.autoExposure = desc.autoExposure;
    resources.hasBloom = desc.hasBloom;

    auto vertexShader = device.CreateShaderModule(vertexShaderDesc.Unwrap());
    if (vertexShader.IsErr()) {
        return Result<TonemapPassResources>::Err(std::move(vertexShader).TakeError());
    }
    resources.vertexShader = vertexShader.Unwrap();

    auto fail = [&runtime, &device, &resources](Error error) -> Result<TonemapPassResources> {
        if (device.IsDeviceLost()) {
            const auto abandonedRecordCount =
                static_cast<std::uint32_t>(resources.vertexShader.IsValid()) +
                static_cast<std::uint32_t>(resources.fragmentShader.IsValid()) +
                static_cast<std::uint32_t>(resources.bindGroupLayout.IsValid()) +
                static_cast<std::uint32_t>(resources.sceneColorSampler.IsValid()) +
                static_cast<std::uint32_t>(resources.pipelineLayout.IsValid()) +
                static_cast<std::uint32_t>(resources.pipeline.IsValid());
            DUCT_LOG_ERROR(kLogCategory,
                           "device lost: abandoning %u partially created tonemap records",
                           abandonedRecordCount);
            resources = {};
            return Result<TonemapPassResources>::Err(std::move(error));
        }
        auto token = device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                          "tonemap_resource_create_failure");
        if (token.IsErr()) {
            error = std::move(error).WithRelated(std::move(token).TakeError().WithContext(
                "Tonemap cleanup retirement token creation failed"));
            return Result<TonemapPassResources>::Err(std::move(error));
        }
        auto cleanup = DestroyTonemapPassResources(runtime, resources, token.Unwrap());
        if (cleanup.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(cleanup).TakeError().WithContext("Tonemap resource cleanup failed"));
        }
        return Result<TonemapPassResources>::Err(std::move(error));
    };

    auto fragmentShader = device.CreateShaderModule(fragmentShaderDesc.Unwrap());
    if (fragmentShader.IsErr()) {
        return fail(std::move(fragmentShader).TakeError());
    }
    resources.fragmentShader = fragmentShader.Unwrap();

    const std::array<rhi::BindGroupLayoutEntry, 3> bindings{{
        {.binding = 0,
         .type = rhi::BindingType::CombinedImageSampler,
         .stages = rhi::ShaderStageMask::Fragment},
        {.binding = 1,
         .type = rhi::BindingType::ReadOnlyStorageBuffer,
         .stages = rhi::ShaderStageMask::Fragment},
        {.binding = 2,
         .type = rhi::BindingType::CombinedImageSampler,
         .stages = rhi::ShaderStageMask::Fragment},
    }};
    rhi::BindGroupLayoutDesc bindGroupLayoutDesc;
    const std::array selected{bindings[0], bindings[desc.autoExposure ? 1 : 2], bindings[2]};
    bindGroupLayoutDesc.bindings =
        std::span{selected}.first(1U + desc.autoExposure + desc.hasBloom);
    bindGroupLayoutDesc.debugName = "tonemap_bind_group_layout";
    auto bindGroupLayout = device.CreateBindGroupLayout(bindGroupLayoutDesc);
    if (bindGroupLayout.IsErr()) {
        return fail(std::move(bindGroupLayout).TakeError());
    }
    resources.bindGroupLayout = bindGroupLayout.Unwrap();

    rhi::SamplerDesc samplerDesc;
    samplerDesc.minFilter = rhi::FilterMode::Linear;
    samplerDesc.magFilter = rhi::FilterMode::Linear;
    samplerDesc.addressU = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressV = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressW = rhi::AddressMode::ClampToEdge;
    samplerDesc.debugName = "tonemap_scene_color_sampler";
    auto sampler = runtime.AcquireSampler(samplerDesc);
    if (sampler.IsErr()) {
        return fail(std::move(sampler).TakeError());
    }
    resources.sceneColorSampler = sampler.Unwrap();

    std::array<rhi::BindGroupLayoutHandle, 1> bindGroupLayouts{resources.bindGroupLayout};
    rhi::PushConstantRange exposureRange;
    exposureRange.stages = rhi::ShaderStageMask::Fragment;
    exposureRange.offset = 0;
    exposureRange.size = sizeof(std::uint32_t) + (desc.autoExposure ? 0 : sizeof(float)) +
                         (desc.hasBloom ? sizeof(float) : 0);
    std::array<rhi::PushConstantRange, 1> pushConstants{exposureRange};

    rhi::PipelineLayoutDesc pipelineLayoutDesc;
    pipelineLayoutDesc.bindGroupLayouts = bindGroupLayouts;
    pipelineLayoutDesc.pushConstantRanges = pushConstants;
    pipelineLayoutDesc.debugName = "tonemap_pipeline_layout";
    auto pipelineLayout = device.CreatePipelineLayout(pipelineLayoutDesc);
    if (pipelineLayout.IsErr()) {
        return fail(std::move(pipelineLayout).TakeError());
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
        return fail(std::move(pipeline).TakeError());
    }
    resources.pipeline = pipeline.Unwrap();

    return Result<TonemapPassResources>::Ok(resources);
}

auto CreateTonemapInputBinding(gpu_runtime::Runtime& runtime, const TonemapPassResources& program,
                               const char* debugName) -> Result<TonemapInputBinding> {
    DUCT_TRY_ASSIGN(auto group,
                    runtime.AllocateBindGroup({.layout = program.bindGroupLayout,
                                               .scope = gpu_runtime::DescriptorScope::Global,
                                               .kind = gpu_runtime::DescriptorKind::SampledTexture,
                                               .debugName = debugName}));
    return Result<TonemapInputBinding>::Ok(
        {.bindGroup = group, .autoExposure = program.autoExposure});
}

auto CreateTonemapPassResources(gpu_runtime::Runtime& runtime, const TonemapPassCreateDesc& desc)
    -> Result<StandaloneTonemapPass> {
    DUCT_TRY_ASSIGN(auto program, CreateTonemapProgram(runtime, desc));
    auto input = CreateTonemapInputBinding(runtime, program, "tonemap_bind_group");
    if (input.IsOk())
        return Result<StandaloneTonemapPass>::Ok({program, input.Unwrap()});

    auto error = std::move(input).TakeError();
    if (!runtime.GetDevice().IsDeviceLost()) {
        auto cleanup = runtime.GetDevice()
                           .IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                          "tonemap_input_create_failure")
                           .AndThen([&](auto token) {
                               return DestroyTonemapPassResources(runtime, program, token);
                           });
        if (cleanup.IsErr())
            error = std::move(error).WithRelated(std::move(cleanup).TakeError());
    } else {
        DUCT_LOG_ERROR(kLogCategory, "device lost: abandoning tonemap program");
    }
    return Result<StandaloneTonemapPass>::Err(std::move(error));
}

auto BindTonemapPassInput(gpu_runtime::Runtime& runtime, const TonemapPassResources& resources,
                          TonemapInputBinding& input, rhi::TextureHandle sceneColor,
                          rhi::BufferHandle exposure, rhi::TextureHandle bloom) -> Result<void> {
    if (!sceneColor.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BindTonemapPassInput: sceneColor texture is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!input.bindGroup.IsValid() || !resources.sceneColorSampler.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BindTonemapPassInput: tonemap resources are invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (resources.autoExposure != exposure.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Tonemap exposure binding mismatch",
                                 ErrorSubsystem::Rendering);
    }
    if (resources.hasBloom != bloom.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Tonemap Bloom binding mismatch",
                                 ErrorSubsystem::Rendering);
    }
    if (input.boundSceneColor == sceneColor && input.boundExposure == exposure &&
        input.boundBloom == bloom) {
        return Result<void>::Ok();
    }

    const std::array<rhi::BindGroupWrite, 3> writes{{
        rhi::BindGroupWrite{
            .bindGroup = input.bindGroup,
            .binding = 0,
            .type = rhi::BindingType::CombinedImageSampler,
            .image =
                rhi::CombinedImageSamplerBinding{
                    .texture = sceneColor,
                    .sampler = resources.sceneColorSampler,
                },
        },
        {.bindGroup = input.bindGroup,
         .binding = 1,
         .type = rhi::BindingType::ReadOnlyStorageBuffer,
         .buffer = {.buffer = exposure, .range = kExposureBufferBytes, .stride = 4}},
        {.bindGroup = input.bindGroup,
         .binding = 2,
         .type = rhi::BindingType::CombinedImageSampler,
         .image = {.texture = bloom, .sampler = resources.sceneColorSampler}},
    }};
    const std::array selected{writes[0], writes[exposure.IsValid() ? 1 : 2], writes[2]};
    auto updateResult = runtime.UpdateBindGroup(
        std::span{selected}.first(1U + exposure.IsValid() + bloom.IsValid()));
    if (updateResult.IsErr()) {
        return updateResult;
    }
    input.boundSceneColor = sceneColor;
    input.boundExposure = exposure;
    input.boundBloom = bloom;
    return Result<void>::Ok();
}

auto DestroyTonemapPassResources(gpu_runtime::Runtime& runtime, TonemapPassResources& resources,
                                 rhi::GpuRetirementToken completedToken) -> Result<void> {
    if (!HasTonemapResources(resources)) {
        resources.outputFormat = rhi::Format::Undefined;
        return Result<void>::Ok();
    }
    if (!completedToken.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DestroyTonemapPassResources: completed retirement token must be valid",
            duct::ErrorSubsystem::Rendering);
    }

    auto& device = runtime.GetDevice();
    if (!device.IsGpuProgressRetired(completedToken.progress)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DestroyTonemapPassResources: retirement token must already be completed",
            duct::ErrorSubsystem::Rendering);
    }

    if (resources.pipeline.IsValid()) {
        device.DestroyGraphicsPipeline(resources.pipeline);
        resources.pipeline.Reset();
    }
    if (resources.pipelineLayout.IsValid()) {
        device.DestroyPipelineLayout(resources.pipelineLayout);
        resources.pipelineLayout.Reset();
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

auto DestroyTonemapPassResources(gpu_runtime::Runtime& runtime, StandaloneTonemapPass& pass,
                                 rhi::GpuRetirementToken completedToken) -> Result<void> {
    auto& input = pass.input;
    if (input.bindGroup.IsValid()) {
        if (!completedToken.IsValid() ||
            !runtime.GetDevice().IsGpuProgressRetired(completedToken.progress)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Tonemap input retirement token must already be completed",
                                     ErrorSubsystem::Rendering);
        }
        DUCT_TRY(runtime.RetireBindGroup(input.bindGroup, completedToken));
        input = {};
    }
    return DestroyTonemapPassResources(runtime, pass.program, completedToken);
}

auto AddTonemapPass(frame_graph::Graph& graph, const TonemapPassResources& resources,
                    TonemapInputBinding& input, const TonemapPassDesc& desc) -> Result<Image> {
    auto validation = ValidateTonemapInput(desc);
    if (validation.IsErr()) {
        return Result<Image>::Err(std::move(validation).TakeError());
    }
    if (!resources.pipeline.IsValid() || !resources.pipelineLayout.IsValid() ||
        !input.bindGroup.IsValid() || !resources.sceneColorSampler.IsValid()) {
        return Result<Image>::Err(ErrorCode::InvalidData,
                                  "AddTonemapPass: tonemap resources are invalid",
                                  duct::ErrorSubsystem::Rendering);
    }
    if (desc.hdrInput.resource == frame_graph::kInvalidResourceHandle &&
        input.boundSceneColor != desc.hdrInput.texture) {
        return Result<Image>::Err(ErrorCode::InvalidData,
                                  "AddTonemapPass: hdrInput texture is not bound",
                                  duct::ErrorSubsystem::Rendering);
    }
    if (resources.outputFormat != desc.ldrOutput.format) {
        return Result<Image>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: tonemap output format does not match resource pipeline format",
            duct::ErrorSubsystem::Rendering);
    }

    if (resources.hasBloom != (desc.bloomTexture != frame_graph::kInvalidResourceHandle)) {
        return Result<Image>::Err(ErrorCode::InvalidData, "Tonemap Bloom resource mismatch",
                                  ErrorSubsystem::Rendering);
    }

    auto& builder = graph.GetBuilder();
    auto hdrResourceResult = ResolveInputResource(builder, desc.hdrInput);
    if (hdrResourceResult.IsErr()) {
        return Result<Image>::Err(std::move(hdrResourceResult).TakeError());
    }
    auto ldrResourceResult = ResolveOutputResource(builder, desc.ldrOutput);
    if (ldrResourceResult.IsErr()) {
        return Result<Image>::Err(std::move(ldrResourceResult).TakeError());
    }
    const auto hdrResource = hdrResourceResult.Unwrap();
    const auto ldrResource = ldrResourceResult.Unwrap();
    if (hdrResource == ldrResource) {
        return Result<Image>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: hdrInput and ldrOutput must not be the same frame graph resource",
            duct::ErrorSubsystem::Rendering);
    }

    auto passResult = builder.BeginPass(
        desc.passName, frame_graph::PassType::Graphics,
        [&input, pipeline = resources.pipeline, layout = resources.pipelineLayout,
         automatic = resources.autoExposure, bloom = resources.hasBloom, desc, hdrResource,
         ldrResource](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto hdrTexture = ctx.ResolveTexture(hdrResource, frame_graph::FrameAccessIntent::Read);
            if (hdrTexture.IsErr()) {
                return duct::PropagateError(std::move(hdrTexture).TakeError(),
                                            "Tonemap pass HDR input resolve failed");
            }
            if (input.boundSceneColor != hdrTexture.Unwrap()) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Tonemap pass resolved HDR input is not bound to the tonemap bind group",
                    duct::ErrorSubsystem::Rendering);
            }
            if (bloom) {
                DUCT_TRY_ASSIGN(
                    const auto resolved,
                    ctx.ResolveTexture(desc.bloomTexture, frame_graph::FrameAccessIntent::Read));
                if (input.boundBloom != resolved)
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Tonemap pass resolved Bloom texture is not bound",
                                             ErrorSubsystem::Rendering);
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
                    return duct::PropagateError(std::move(ldrTexture).TakeError(),
                                                "Tonemap pass LDR output resolve failed");
                }
                renderingInfo.colorAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::Texture;
                renderingInfo.colorAttachment.target.texture = ldrTexture.Unwrap();
            } else {
                auto presentationTarget = ctx.ResolvePresentationTarget(
                    ldrResource, frame_graph::FrameAccessIntent::Write);
                if (presentationTarget.IsErr()) {
                    return duct::PropagateError(std::move(presentationTarget).TakeError(),
                                                "Tonemap presentation output resolve failed");
                }
                renderingInfo.colorAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::PresentationTarget;
                renderingInfo.colorAttachment.target.presentationTarget =
                    presentationTarget.Unwrap();
            }
            auto finalState = ctx.ResolveAttachmentFinalState(ldrResource);
            if (finalState.IsErr()) {
                return duct::PropagateError(std::move(finalState).TakeError(),
                                            "Tonemap pass final state resolve failed");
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

            auto selected = ctx.commandList.SetPipeline(pipeline);
            if (selected.IsErr()) {
                return failInPass(selected);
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
            const std::uint32_t displayTransform = desc.applyDisplayTransform ? 1U : 0U;
            const struct {
                float exposure;
                std::uint32_t applyDisplayTransform;
                float bloomScale;
            } params{desc.exposure, displayTransform, desc.bloomScale};
            const auto exposureBytes =
                std::as_bytes(std::span{&params, 1})
                    .subspan(automatic ? sizeof(float) : 0,
                             sizeof(displayTransform) + (!automatic + bloom) * sizeof(float));
            auto pushResult = ctx.commandList.PushConstants(layout, rhi::ShaderStageMask::Fragment,
                                                            0, exposureBytes);
            if (pushResult.IsErr()) {
                return failInPass(pushResult);
            }
            auto bindResult = ctx.commandList.SetBindGroup(0, layout, input.bindGroup);
            if (bindResult.IsErr()) {
                return failInPass(bindResult);
            }
            auto drawResult = ctx.commandList.Draw(3);
            if (drawResult.IsErr()) {
                return failInPass(drawResult);
            }
            return ctx.commandList.EndRendering();
        },
        {.displayName = "Tonemap"});
    if (passResult.IsErr()) {
        return Result<Image>::Err(std::move(passResult).TakeError());
    }

    auto readResult = builder.Read(hdrResource, rhi::ResourceState::ShaderRead,
                                   frame_graph::FrameAccessStage::FragmentShader,
                                   frame_graph::FrameQueueIntent::Graphics);
    if (readResult.IsErr()) {
        return Result<Image>::Err(std::move(readResult).TakeError());
    }
    if (resources.autoExposure) {
        DUCT_TRY(builder.Read(desc.exposureBuffer, rhi::ResourceState::ShaderRead,
                              frame_graph::FrameAccessStage::FragmentShader,
                              frame_graph::FrameQueueIntent::Graphics));
    }
    if (resources.hasBloom) {
        DUCT_TRY(builder.Read(desc.bloomTexture, rhi::ResourceState::ShaderRead,
                              frame_graph::FrameAccessStage::FragmentShader,
                              frame_graph::FrameQueueIntent::Graphics));
    }
    auto attachmentResult =
        builder.SetColorAttachment(ldrResource, rhi::LoadOp::DontCare, rhi::StoreOp::Store);
    if (attachmentResult.IsErr()) {
        return Result<Image>::Err(std::move(attachmentResult).TakeError());
    }

    auto output = desc.ldrOutput;
    output.resource = ldrResource;
    return Result<Image>::Ok(output);
}

} // namespace duct::postprocess
