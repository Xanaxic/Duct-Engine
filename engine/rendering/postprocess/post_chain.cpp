#include "engine/rendering/postprocess/post_chain.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <cstdint>
#include <utility>

namespace duct::postprocess {

namespace {

constexpr log::Category kLogCategory{"PostChain"};

[[nodiscard]] auto HasTonemapResources(const TonemapPassResources& resources) noexcept -> bool {
    return resources.vertexShader.IsValid() || resources.fragmentShader.IsValid() ||
           resources.bindGroupLayout.IsValid() || resources.bindGroup.IsValid() ||
           resources.sceneColorSampler.IsValid() || resources.pipelineLayout.IsValid() ||
           resources.pipeline.IsValid();
}

[[nodiscard]] auto IssueCompletedRetirementToken(gpu_runtime::Runtime* gpuRuntime,
                                                 const char* debugName)
    -> Result<rhi::GpuRetirementToken> {
    if (gpuRuntime == nullptr) {
        return Result<rhi::GpuRetirementToken>::Err(
            ErrorCode::InvalidData, "PostChain: missing GpuRuntime for resource retirement",
            duct::ErrorSubsystem::Rendering);
    }
    return gpuRuntime->GetDevice().IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                                 debugName);
}

[[nodiscard]] auto RetireTonemapResources(gpu_runtime::Runtime* gpuRuntime,
                                          TonemapPassResources& resources, const char* debugName)
    -> Result<void> {
    if (!HasTonemapResources(resources)) {
        resources.outputFormat = rhi::Format::Undefined;
        return Result<void>::Ok();
    }
    if (gpuRuntime != nullptr && gpuRuntime->GetDevice().IsDeviceLost()) {
        const auto abandonedRecordCount =
            static_cast<std::uint32_t>(resources.vertexShader.IsValid()) +
            static_cast<std::uint32_t>(resources.fragmentShader.IsValid()) +
            static_cast<std::uint32_t>(resources.bindGroupLayout.IsValid()) +
            static_cast<std::uint32_t>(resources.bindGroup.IsValid()) +
            static_cast<std::uint32_t>(resources.sceneColorSampler.IsValid()) +
            static_cast<std::uint32_t>(resources.pipelineLayout.IsValid()) +
            static_cast<std::uint32_t>(resources.pipeline.IsValid());
        DUCT_LOG_ERROR(kLogCategory, "device lost: abandoning %u tonemap records (%s)",
                       abandonedRecordCount, debugName);
        resources = {};
        return Result<void>::Ok();
    }
    return IssueCompletedRetirementToken(gpuRuntime, debugName).AndThen([&](auto token) {
        return DestroyTonemapPassResources(*gpuRuntime, resources, token);
    });
}

[[nodiscard]] auto DisplayDomainForOutput(const render::ColorGraphBinding& displayColor)
    -> Result<void> {
    switch (displayColor.colorDomain) {
    case render::ColorDomain::DisplayAcesUnorm:
    case render::ColorDomain::DisplaySwapchainSrgb:
        return Result<void>::Ok();
    case render::ColorDomain::SceneLinearHdr:
        break;
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "PostChain display target has color domain '" +
                                 std::string(render::ColorDomainName(displayColor.colorDomain)) +
                                 "', expected a display color domain",
                             duct::ErrorSubsystem::Rendering);
}

} // namespace

auto PostChain::Configure(const PostChainConfig& config) -> Result<void> {
    if (config.gpuRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "PostChain::Configure requires GpuRuntime",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (config.tonemapVertexShader.bytecode.empty() ||
        config.tonemapFragmentShader.bytecode.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PostChain requires tonemap shader bytecode",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (config.tonemapVertexShader.format == rhi::ShaderBytecodeFormat::Undefined ||
        config.tonemapFragmentShader.format == rhi::ShaderBytecodeFormat::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PostChain requires tonemap shader formats",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (config.tonemapVertexShader.entryPoint == nullptr ||
        config.tonemapVertexShader.entryPoint[0] == '\0' ||
        config.tonemapFragmentShader.entryPoint == nullptr ||
        config.tonemapFragmentShader.entryPoint[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "PostChain requires tonemap entry points",
                                 duct::ErrorSubsystem::Rendering);
    }

    gpuRuntime_ = config.gpuRuntime;
    tonemapVertexShaderFormat_ = config.tonemapVertexShader.format;
    tonemapFragmentShaderFormat_ = config.tonemapFragmentShader.format;
    tonemapVertexShaderBytecode_.assign(config.tonemapVertexShader.bytecode.begin(),
                                        config.tonemapVertexShader.bytecode.end());
    tonemapFragmentShaderBytecode_.assign(config.tonemapFragmentShader.bytecode.begin(),
                                          config.tonemapFragmentShader.bytecode.end());
    tonemapVertexEntryPoint_ = config.tonemapVertexShader.entryPoint;
    tonemapFragmentEntryPoint_ = config.tonemapFragmentShader.entryPoint;
    tonemapVertexDebugName_ = config.tonemapVertexShader.debugName == nullptr
                                  ? "tonemap_vert"
                                  : config.tonemapVertexShader.debugName;
    tonemapFragmentDebugName_ = config.tonemapFragmentShader.debugName == nullptr
                                    ? "tonemap_frag"
                                    : config.tonemapFragmentShader.debugName;
    return Result<void>::Ok();
}

auto PostChain::RecreateTonemapResources(rhi::Format outputFormat) -> Result<void> {
    if (outputFormat == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData, "PostChain output format is undefined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (tonemapResources_.outputFormat == outputFormat && tonemapResources_.pipeline.IsValid()) {
        return Result<void>::Ok();
    }
    if (gpuRuntime_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "PostChain::Prepare requires Configure first",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (tonemapResources_.pipeline.IsValid()) {
        gpuRuntime_->GetDevice().WaitIdle();
        for (const auto& [id, input] : viewInputs_) {
            DUCT_TRY(gpu_runtime::RetireAfterCompletedWork(*gpuRuntime_, input->bindGroup,
                                                           "tonemap_view_input_recreate"));
        }
        viewInputs_.clear();
    }
    auto destroyResult =
        RetireTonemapResources(gpuRuntime_, tonemapResources_, "post_chain_tonemap_recreate");
    if (destroyResult.IsErr()) {
        return duct::PropagateError(std::move(destroyResult).TakeError(),
                                    "PostChain tonemap resource destroy");
    }

    TonemapPassCreateDesc desc;
    desc.vertexShader.format = tonemapVertexShaderFormat_;
    desc.vertexShader.bytecode = tonemapVertexShaderBytecode_;
    desc.vertexShader.entryPoint = tonemapVertexEntryPoint_.c_str();
    desc.vertexShader.debugName = tonemapVertexDebugName_.c_str();
    desc.fragmentShader.format = tonemapFragmentShaderFormat_;
    desc.fragmentShader.bytecode = tonemapFragmentShaderBytecode_;
    desc.fragmentShader.entryPoint = tonemapFragmentEntryPoint_.c_str();
    desc.fragmentShader.debugName = tonemapFragmentDebugName_.c_str();
    desc.outputFormat = outputFormat;

    auto resources = CreateTonemapPassResources(*gpuRuntime_, desc);
    if (resources.IsErr()) {
        return duct::PropagateError(std::move(resources).TakeError(),
                                    "PostChain tonemap resources");
    }
    tonemapResources_ = resources.Unwrap();
    return Result<void>::Ok();
}

auto PostChain::Prepare(rhi::Format outputFormat) -> Result<void> {
    return RecreateTonemapResources(outputFormat);
}

auto PostChain::BindSceneColor(const render::OutputId& outputId,
                               rhi::TextureHandle physicalizedSceneColor) -> Result<void> {
    if (gpuRuntime_ == nullptr || !tonemapResources_.pipeline.IsValid()) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "PostChain::BindSceneColor requires a prepared tonemap pipeline",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!physicalizedSceneColor.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PostChain cannot bind an unphysicalized SceneColor handle",
                                 duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto input, GetOrCreateViewInput(outputId));
    auto bindResult = BindTonemapPassInput(*gpuRuntime_, *input, physicalizedSceneColor);
    if (bindResult.IsErr()) {
        return duct::PropagateError(std::move(bindResult).TakeError(), "PostChain SceneColor bind");
    }
    return Result<void>::Ok();
}

auto PostChain::Build(frame_graph::Graph& frameGraph, const render::ColorGraphBinding& sceneColor,
                      const render::ColorGraphBinding& displayColor, bool applyDisplayTransform)
    -> Result<Image> {
    auto scene =
        render::RequireColorBinding(sceneColor, sceneColor.texture.identity,
                                    render::ColorDomain::SceneLinearHdr, "PostChain SceneColor");
    if (scene.IsErr()) {
        return Result<Image>::Err(std::move(scene).TakeError());
    }
    auto displayIdentity =
        render::RequireColorBinding(displayColor, sceneColor.texture.identity,
                                    displayColor.colorDomain, "PostChain display color");
    if (displayIdentity.IsErr()) {
        return Result<Image>::Err(std::move(displayIdentity).TakeError());
    }
    DUCT_TRY(DisplayDomainForOutput(displayColor));
    auto sceneGraph = render::ValidateGraphTextureBinding(
        frameGraph.GetBuilder(), sceneColor.texture, "PostChain SceneColor");
    if (sceneGraph.IsErr()) {
        return Result<Image>::Err(std::move(sceneGraph).TakeError());
    }
    auto displayGraph = render::ValidateGraphTextureBinding(
        frameGraph.GetBuilder(), displayColor.texture, "PostChain display color");
    if (displayGraph.IsErr()) {
        return Result<Image>::Err(std::move(displayGraph).TakeError());
    }
    if (sceneColor.texture.extent.width != displayColor.texture.extent.width ||
        sceneColor.texture.extent.height != displayColor.texture.extent.height) {
        return Result<Image>::Err(ErrorCode::InvalidData,
                                  "PostChain SceneColor and display target extents must match",
                                  duct::ErrorSubsystem::Rendering);
    }
    if (!HasPreparedTonemap() || tonemapResources_.outputFormat != displayColor.texture.format) {
        return Result<Image>::Err(
            ErrorCode::InvalidState,
            "PostChain cannot build without prepared tonemap shaders for the display format",
            duct::ErrorSubsystem::Rendering);
    }

    TonemapPassDesc tonemapDesc;
    tonemapDesc.hdrInput = Image{
        .resource = sceneColor.texture.resource,
        .width = sceneColor.texture.extent.width,
        .height = sceneColor.texture.extent.height,
        .format = sceneColor.texture.format,
    };
    tonemapDesc.ldrOutput = Image{
        .resource = displayColor.texture.resource,
        .width = displayColor.texture.extent.width,
        .height = displayColor.texture.extent.height,
        .format = displayColor.texture.format,
    };
    if (displayColor.colorDomain == render::ColorDomain::DisplayAcesUnorm) {
        const auto* declared =
            frameGraph.GetBuilder().FindResourceDeclarationFor(displayColor.texture.resource);
        if (declared != nullptr) {
            tonemapDesc.ldrOutput.texture = declared->texture;
            tonemapDesc.ldrOutput.initialState = declared->desc.initialState;
        }
    }
    tonemapDesc.exposure = 1.0F;
    tonemapDesc.applyDisplayTransform = applyDisplayTransform;

    const auto& outputId = sceneColor.texture.identity.outputId;
    DUCT_TRY_ASSIGN(auto input, GetOrCreateViewInput(outputId));
    DUCT_TRY(frameGraph.RetainExecutionOwner(viewInputs_.at(outputId.value)));
    tonemapDesc.passName = "tonemap/" + outputId.value;
    return AddTonemapPass(frameGraph, *input, tonemapDesc);
}

auto PostChain::GetOrCreateViewInput(const render::OutputId& outputId)
    -> Result<TonemapPassResources*> {
    auto found = viewInputs_.find(outputId.value);
    if (found == viewInputs_.end()) {
        // View records borrow the shared shader/pipeline handles and own only the input group.
        auto input = std::make_shared<TonemapPassResources>(tonemapResources_);
        if (tonemapResources_.bindGroup.IsValid()) {
            tonemapResources_.bindGroup.Reset();
        } else {
            auto group = gpuRuntime_->AllocateBindGroup(gpu_runtime::BindGroupDesc{
                .layout = tonemapResources_.bindGroupLayout,
                .scope = gpu_runtime::DescriptorScope::Global,
                .kind = gpu_runtime::DescriptorKind::SampledTexture,
                .debugName = "tonemap_view_input",
            });
            if (group.IsErr()) {
                return duct::PropagateError(std::move(group).TakeError());
            }
            input->bindGroup = group.Unwrap();
        }
        input->boundSceneColor = {};
        found = viewInputs_.emplace(outputId.value, std::move(input)).first;
    }
    return Result<TonemapPassResources*>::Ok(found->second.get());
}

auto PostChain::RetireView(const render::OutputId& outputId, rhi::GpuRetirementToken token)
    -> Result<void> {
    const auto it = viewInputs_.find(outputId.value);
    if (it == viewInputs_.end()) {
        return Result<void>::Ok();
    }
    if (!gpuRuntime_->GetDevice().IsDeviceLost()) {
        DUCT_TRY(gpuRuntime_->RetireBindGroup(it->second->bindGroup, token));
    }
    viewInputs_.erase(it);
    return Result<void>::Ok();
}

void PostChain::DestroyResourcesOrFatal() noexcept {
    for (auto& [id, input] : viewInputs_) {
        if (!gpuRuntime_->GetDevice().IsDeviceLost()) {
            auto retired = gpu_runtime::RetireAfterCompletedWork(*gpuRuntime_, input->bindGroup,
                                                                 "tonemap_view_input_destroy");
            if (retired.IsErr()) {
                Fatal("PostChain", retired.GetError());
            }
        }
    }
    viewInputs_.clear();
    auto retired =
        RetireTonemapResources(gpuRuntime_, tonemapResources_, "post_chain_tonemap_destroy");
    if (retired.IsErr()) {
        Fatal("PostChain", retired.GetError().Message());
    }
}

auto PostChain::HasPreparedTonemap() const noexcept -> bool {
    return tonemapResources_.pipeline.IsValid();
}

auto PostChain::OutputFormat() const noexcept -> rhi::Format {
    return tonemapResources_.outputFormat;
}

} // namespace duct::postprocess
