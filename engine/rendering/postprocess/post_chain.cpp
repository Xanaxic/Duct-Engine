#include "engine/rendering/postprocess/post_chain.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <cstdint>
#include <utility>

namespace duct::postprocess {

namespace {

constexpr log::Category kLogCategory{"PostChain"};

[[nodiscard]] auto HasTonemapResources(const TonemapPassResources& resources) noexcept -> bool {
    return resources.vertexShader.IsValid() || resources.fragmentShader.IsValid() ||
           resources.bindGroupLayout.IsValid() || resources.sceneColorSampler.IsValid() ||
           resources.pipelineLayout.IsValid() || resources.pipeline.IsValid();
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
    shaders_ = config.shaders;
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
        DUCT_TRY_ASSIGN(auto token,
                        IssueCompletedRetirementToken(gpuRuntime_, "tonemap_input_recreate"));
        for (auto& [id, inputs] : viewInputs_)
            DUCT_TRY(RetireTonemapInputs(inputs, token));
        viewInputs_.clear();
        for (auto& resources : bloomTonemapResources_)
            DUCT_TRY(RetireTonemapResources(gpuRuntime_, resources, "bloom_tonemap_recreate"));
        DUCT_TRY(RetireTonemapResources(gpuRuntime_, autoTonemapResources_,
                                        "post_chain_auto_tonemap_recreate"));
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

    auto resources = CreateTonemapProgram(*gpuRuntime_, desc);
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
    return BindInputs(outputId, physicalizedSceneColor, nullptr);
}

auto PostChain::BindPhysicalized(const render::OutputId& outputId, rhi::TextureHandle sceneColor,
                                 const frame_graph::Physicalization& physical) -> Result<void> {
    return BindInputs(outputId, sceneColor, &physical);
}

auto PostChain::BindInputs(const render::OutputId& outputId,
                           rhi::TextureHandle physicalizedSceneColor,
                           const frame_graph::Physicalization* physical) -> Result<void> {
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
    const auto inputs = viewInputs_.find(outputId.value);
    if (inputs == viewInputs_.end() || !inputs->second.active) {
        return Result<void>::Err(ErrorCode::InvalidState, "Tonemap view has no recorded input",
                                 ErrorSubsystem::Rendering);
    }
    auto& input = *inputs->second.active;
    rhi::BufferHandle exposure{};
    if (input.autoExposure) {
        auto& history = exposures_.at(outputId.value);
        exposure = history.buffer;
        if (auto* histogram = history.activeHistogram;
            histogram && histogram->sceneColor != physicalizedSceneColor) {
            DUCT_TRY(exposurePasses_.Bind(*gpuRuntime_, histogram->group, exposure,
                                          physicalizedSceneColor));
            histogram->sceneColor = physicalizedSceneColor;
        }
    }
    auto& view = inputs->second;
    rhi::TextureHandle bloom;
    if (view.activeBloom) {
        if (!physical)
            return Result<void>::Err(ErrorCode::InvalidState, "Bloom requires physicalization",
                                     ErrorSubsystem::Rendering);
        const auto result = physical->textureHandles.find(view.bloomOutput.texture);
        if (result == physical->textureHandles.end() || !result->second.IsValid())
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Physicalization omitted the Bloom output",
                                     ErrorSubsystem::Rendering);
        bloom = result->second;
        DUCT_TRY(bloomPass_.Bind(*gpuRuntime_, *physical, *view.activeBloom, exposure));
    }
    const auto& program = TonemapProgram(input.autoExposure, bloom.IsValid());
    auto bindResult =
        BindTonemapPassInput(*gpuRuntime_, program, input, physicalizedSceneColor, exposure, bloom);
    if (bindResult.IsErr()) {
        return duct::PropagateError(std::move(bindResult).TakeError(), "PostChain SceneColor bind");
    }
    return Result<void>::Ok();
}

auto PostChain::Build(frame_graph::Graph& frameGraph, const render::ColorGraphBinding& sceneColor,
                      const render::ColorGraphBinding& displayColor, bool applyDisplayTransform,
                      float exposure, std::uint32_t frameSlot,
                      frame_graph::ResourceHandle exposureBuffer, const BloomSettings& bloom)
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
    tonemapDesc.exposure = applyDisplayTransform ? exposure : 1.0F;
    tonemapDesc.applyDisplayTransform = applyDisplayTransform;

    const auto& outputId = sceneColor.texture.identity.outputId;
    const bool automatic = exposureBuffer != frame_graph::kInvalidResourceHandle;
    auto& view = viewInputs_[outputId.value];
    view.activeBloom = nullptr;
    view.bloomOutput = {};
    if (applyDisplayTransform && bloom.enabled) {
        const render::Extent2D extent{tonemapDesc.hdrInput.width, tonemapDesc.hdrInput.height};
        DUCT_TRY_ASSIGN(const auto pyramid, PlanBloomPyramid(extent, bloom));
        if (pyramid.count != 0) {
            if (!shaders_)
                return Result<Image>::Err(ErrorCode::NotInitialized,
                                          "Bloom requires the postprocess shader library",
                                          ErrorSubsystem::Rendering);
            DUCT_TRY(bloomPass_.Prepare(*gpuRuntime_, *shaders_));
            if (view.bloomSlots.size() <= frameSlot)
                view.bloomSlots.resize(frameSlot + 1);
            auto& slot = view.bloomSlots[frameSlot];
            if (!slot)
                slot = std::make_shared<BloomFrameSlot>();
            DUCT_TRY(frameGraph.RetainExecutionOwner(slot));
            DUCT_TRY_ASSIGN(view.bloomOutput,
                            bloomPass_.Append(frameGraph.GetBuilder(), outputId.value,
                                              sceneColor.texture.resource, extent, exposureBuffer,
                                              exposure, bloom, pyramid, *slot));
            view.activeBloom = slot.get();
            tonemapDesc.bloomTexture = view.bloomOutput.texture;
            tonemapDesc.bloomScale = view.bloomOutput.scale;
        }
    }
    const bool hasBloom = view.activeBloom != nullptr;
    if (automatic || hasBloom)
        DUCT_TRY(EnsureTonemapVariant(automatic, hasBloom));
    DUCT_TRY_ASSIGN(auto input, GetOrCreateViewInput(outputId, frameSlot, automatic, hasBloom));
    DUCT_TRY(frameGraph.RetainExecutionOwner(input));
    tonemapDesc.exposureBuffer = exposureBuffer;
    tonemapDesc.passName = "tonemap/" + outputId.value;
    const auto& program = TonemapProgram(automatic, hasBloom);
    return AddTonemapPass(frameGraph, program, *input, tonemapDesc);
}

auto PostChain::TonemapProgram(bool automatic, bool bloom) -> TonemapPassResources& {
    if (bloom)
        return bloomTonemapResources_[automatic ? 1 : 0];
    return automatic ? autoTonemapResources_ : tonemapResources_;
}

auto PostChain::EnsureTonemapVariant(bool automatic, bool bloom) -> Result<void> {
    auto& program = TonemapProgram(automatic, bloom);
    if (program.pipeline.IsValid())
        return Result<void>::Ok();
    const auto* variant = bloom ? (automatic ? "auto_exposure_bloom" : "bloom") : "auto_exposure";
    DUCT_TRY_ASSIGN(
        auto fragment,
        shaders_->FindVariantStage(
            {.shader = {"postprocess.tonemap"}, .variant = variant, .entryPoint = {"main"}},
            shader::Stage::Fragment, gpuRuntime_->GetDevice().GetBackend()));
    DUCT_TRY_ASSIGN(
        program, CreateTonemapProgram(
                     *gpuRuntime_, {.vertexShader = {.format = tonemapVertexShaderFormat_,
                                                     .bytecode = tonemapVertexShaderBytecode_,
                                                     .entryPoint = tonemapVertexEntryPoint_.c_str(),
                                                     .debugName = tonemapVertexDebugName_.c_str()},
                                    .fragmentShader = {.format = fragment.bytecode.format,
                                                       .bytecode = fragment.bytecode.bytes,
                                                       .debugName = variant},
                                    .outputFormat = tonemapResources_.outputFormat,
                                    .autoExposure = automatic,
                                    .hasBloom = bloom}));
    return Result<void>::Ok();
}

auto PostChain::TaaFrameIndex(const render::OutputId& output, render::Extent2D extent,
                              const render::ExposureHistoryContext& context) const noexcept
    -> std::uint32_t {
    return taaPass_.FrameIndex(output, extent, context);
}

auto PostChain::AppendTaa(frame_graph::Graph& graph, const render::ColorGraphBinding& color,
                          const render::DepthGraphBinding& depth,
                          frame_graph::ResourceHandle motion, rhi::FrameResourceContext frame,
                          const render::ExposureHistoryContext& context, float sharpness)
    -> Result<render::ColorGraphBinding> {
    if (!shaders_)
        return Result<render::ColorGraphBinding>::Err(ErrorCode::NotInitialized,
                                                      "TAA requires the postprocess shader library",
                                                      ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto resolved, taaPass_.Append(*gpuRuntime_, *shaders_, graph, color, depth,
                                                   motion, frame, context));
    if (sharpness > 0.F)
        return casPass_.Append(*gpuRuntime_, *shaders_, graph, resolved, frame, sharpness);
    casPass_.ObserveOff(color.texture.identity.outputId);
    return Result<render::ColorGraphBinding>::Ok(std::move(resolved));
}

void PostChain::ObserveTaaOff(const render::OutputId& output) noexcept {
    taaPass_.ObserveOff(output);
    casPass_.ObserveOff(output);
}

auto PostChain::AppendExposure(frame_graph::Graph& graph,
                               const render::ColorGraphBinding& sceneColor,
                               rhi::FrameResourceContext frame,
                               render::ExposureHistoryContext context, bool frozen,
                               ExposureReduction reduction) -> Result<frame_graph::ResourceHandle> {
    const auto& output = sceneColor.texture.identity.outputId.value;
    auto& history = exposures_[output];
    history.resetPending |= context.cameraCut || history.lastMeasured != context.key;
    if (frozen && history.resetPending)
        return Result<frame_graph::ResourceHandle>::Ok(frame_graph::kInvalidResourceHandle);

    const bool initialized = history.lastMeasured.has_value();
    if (!frozen) {
        if (!shaders_) {
            return Result<frame_graph::ResourceHandle>::Err(
                ErrorCode::NotInitialized, "Auto exposure requires the postprocess shader library",
                ErrorSubsystem::Rendering);
        }
        DUCT_TRY(exposurePasses_.Prepare(*gpuRuntime_, *shaders_));
        if (!history.buffer.IsValid()) {
            DUCT_TRY_ASSIGN(history.buffer,
                            gpuRuntime_->CreateBuffer({.size = kExposureBufferBytes,
                                                       .usage = kExposureBufferUsage,
                                                       .memoryUsage = rhi::MemoryUsage::GpuOnly,
                                                       .debugName = "exposure_history"}));
        }
        if (!history.storage.IsValid()) {
            DUCT_TRY_ASSIGN(history.storage, exposurePasses_.Allocate(*gpuRuntime_, false));
        }
        if (!initialized)
            DUCT_TRY(exposurePasses_.Bind(*gpuRuntime_, history.storage, history.buffer));

        if (history.slots.size() <= frame.frameSlot)
            history.slots.resize(frame.frameSlot + 1);
        auto& histogram = history.slots[frame.frameSlot];
        if (!histogram.group.IsValid()) {
            DUCT_TRY_ASSIGN(histogram.group, exposurePasses_.Allocate(*gpuRuntime_, true));
        }
        history.activeHistogram = &histogram;
    }

    auto& builder = graph.GetBuilder();
    const auto resource = builder.ImportBuffer(
        ("exposure/" + output).c_str(), history.buffer,
        {.sizeBytes = kExposureBufferBytes,
         .usage = kExposureBufferUsage,
         .initialState = initialized ? rhi::ResourceState::ShaderRead : rhi::ResourceState::Common,
         .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
         .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
         .finalState = rhi::ResourceState::ShaderRead});
    if (!frozen) {
        DUCT_TRY(exposurePasses_.Append(builder, output, sceneColor.texture.resource, resource,
                                        sceneColor.texture.extent, history.storage,
                                        history.activeHistogram->group, initialized,
                                        history.resetPending, reduction));
        history.pendingMeasurement = context.key;
    }
    history.pendingRead = true;
    return Result<frame_graph::ResourceHandle>::Ok(resource);
}

void PostChain::ObserveManual(const render::OutputId& outputId) {
    if (auto it = exposures_.find(outputId.value); it != exposures_.end())
        it->second.pendingManual = true;
}

void PostChain::EndFrame(bool submitted, rhi::GpuRetirementToken token) noexcept {
    if (casPass_.HasResources()) {
        auto result = casPass_.EndFrame(*gpuRuntime_, submitted, token);
        if (result.IsErr())
            Fatal("PostChain", result.GetError());
    }
    if (taaPass_.HasResources()) {
        auto result = taaPass_.EndFrame(*gpuRuntime_, submitted, token);
        if (result.IsErr())
            Fatal("PostChain", result.GetError());
    }
    for (auto& [id, input] : viewInputs_) {
        if (submitted && input.active)
            input.lastSubmission = token;
        input.active = nullptr;
        input.activeBloom = nullptr;
    }
    for (auto& [id, history] : exposures_) {
        if (submitted) {
            if (history.pendingManual)
                history.resetPending = true;
            if (history.pendingMeasurement) {
                history.lastMeasured = history.pendingMeasurement;
                history.resetPending = false;
            }
            if (history.pendingRead)
                history.lastSubmission = token;
        }
        history.pendingManual = false;
        history.pendingRead = false;
        history.pendingMeasurement.reset();
        history.activeHistogram = nullptr;
    }
}

auto PostChain::GetOrCreateViewInput(const render::OutputId& outputId, std::uint32_t slot,
                                     bool automatic, bool bloom)
    -> Result<std::shared_ptr<TonemapInputBinding>> {
    auto& view = viewInputs_[outputId.value];
    if (view.slots.size() <= slot)
        view.slots.resize(slot + 1);
    auto& input =
        view.slots[slot][2 * static_cast<unsigned>(bloom) + static_cast<unsigned>(automatic)];
    if (!input) {
        const auto& program = TonemapProgram(automatic, bloom);
        DUCT_TRY_ASSIGN(auto binding,
                        CreateTonemapInputBinding(*gpuRuntime_, program, "tonemap_view_input"));
        input = std::make_shared<TonemapInputBinding>(binding);
    }
    view.active = input.get();
    return Result<std::shared_ptr<TonemapInputBinding>>::Ok(input);
}

auto PostChain::RetireTonemapInputs(ViewInputs& inputs, rhi::GpuRetirementToken token)
    -> Result<void> {
    if (!gpuRuntime_->GetDevice().IsDeviceLost()) {
        for (auto& slot : inputs.slots) {
            for (auto& input : slot) {
                if (input) {
                    DUCT_TRY(gpuRuntime_->RetireBindGroup(input->bindGroup, token));
                    input.reset();
                }
            }
        }
    }
    for (auto& slot : inputs.bloomSlots) {
        if (slot)
            DUCT_TRY(bloomPass_.Retire(*gpuRuntime_, *slot, token));
    }
    inputs = {};
    return Result<void>::Ok();
}

auto PostChain::RetireExposure(ExposureHistory& history, rhi::GpuRetirementToken token)
    -> Result<void> {
    if (!gpuRuntime_->GetDevice().IsDeviceLost()) {
        for (auto& slot : history.slots) {
            if (slot.group.IsValid()) {
                DUCT_TRY(gpuRuntime_->RetireBindGroup(slot.group, token));
                slot.group.Reset();
            }
        }
        if (history.storage.IsValid()) {
            DUCT_TRY(gpuRuntime_->RetireBindGroup(history.storage, token));
            history.storage.Reset();
        }
        if (history.buffer.IsValid())
            DUCT_TRY(gpuRuntime_->RetireBuffer(history.buffer, token));
    }
    history = {};
    return Result<void>::Ok();
}

auto PostChain::RetireView(const render::OutputId& outputId, rhi::GpuRetirementToken token)
    -> Result<void> {
    if (casPass_.HasResources())
        DUCT_TRY(casPass_.RetireView(*gpuRuntime_, outputId, token));
    if (taaPass_.HasResources())
        DUCT_TRY(taaPass_.RetireView(*gpuRuntime_, outputId, token));
    if (auto it = viewInputs_.find(outputId.value); it != viewInputs_.end()) {
        DUCT_TRY(
            RetireTonemapInputs(it->second, token.IsValid() ? token : it->second.lastSubmission));
        viewInputs_.erase(it);
    }
    if (auto it = exposures_.find(outputId.value); it != exposures_.end()) {
        DUCT_TRY(RetireExposure(it->second, token.IsValid() ? token : it->second.lastSubmission));
        exposures_.erase(it);
    }
    return Result<void>::Ok();
}

void PostChain::DestroyResourcesOrFatal() noexcept {
    const auto destroy = [&]() -> Result<void> {
        if (!gpuRuntime_)
            return Result<void>::Ok();
        const bool lost = gpuRuntime_->GetDevice().IsDeviceLost();
        rhi::GpuRetirementToken token{};
        if (!lost && (!viewInputs_.empty() || !exposures_.empty() || taaPass_.HasResources() ||
                      casPass_.HasResources())) {
            DUCT_TRY_ASSIGN(token,
                            IssueCompletedRetirementToken(gpuRuntime_, "post_chain_destroy"));
        }
        for (auto& [id, input] : viewInputs_)
            DUCT_TRY(RetireTonemapInputs(input, token));
        viewInputs_.clear();
        for (auto& [id, history] : exposures_)
            DUCT_TRY(RetireExposure(history, token));
        exposures_.clear();
        DUCT_TRY(taaPass_.Destroy(*gpuRuntime_, token));
        DUCT_TRY(casPass_.Destroy(*gpuRuntime_, token));
        DUCT_TRY(
            RetireTonemapResources(gpuRuntime_, autoTonemapResources_, "auto_tonemap_destroy"));
        DUCT_TRY(RetireTonemapResources(gpuRuntime_, tonemapResources_, "tonemap_destroy"));
        for (auto& resources : bloomTonemapResources_)
            DUCT_TRY(RetireTonemapResources(gpuRuntime_, resources, "bloom_tonemap_destroy"));
        DUCT_TRY(bloomPass_.Destroy(*gpuRuntime_, token));
        return exposurePasses_.Destroy(*gpuRuntime_, token);
    };
    auto result = destroy();
    if (result.IsErr())
        Fatal("PostChain", result.GetError());
}

auto PostChain::HasPreparedTonemap() const noexcept -> bool {
    return tonemapResources_.pipeline.IsValid();
}

auto PostChain::OutputFormat() const noexcept -> rhi::Format {
    return tonemapResources_.outputFormat;
}

} // namespace duct::postprocess
