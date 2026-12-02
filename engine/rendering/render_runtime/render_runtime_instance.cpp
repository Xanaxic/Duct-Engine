#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/core/profiler/profiler.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"

#include <cmath>
#include <string>
#include <unordered_set>
#include <utility>
#include <variant>

namespace duct::render_runtime {

namespace {

[[nodiscard]] auto FindOutput(const render::OutputSetDesc& outputSet,
                              const render::OutputId& outputId)
    -> Result<const render::OutputDesc*> {
    const render::OutputDesc* found = nullptr;
    for (const auto& output : outputSet.outputs) {
        if (output.outputId == outputId) {
            if (found != nullptr) {
                return Result<const render::OutputDesc*>::Err(
                    ErrorCode::InvalidData,
                    "RenderRuntimeInstance snapshot has duplicate output id",
                    duct::ErrorSubsystem::Rendering);
            }
            found = &output;
        }
    }
    if (found == nullptr) {
        return Result<const render::OutputDesc*>::Err(
            ErrorCode::InvalidData, "RenderViewRequest output is not in the active snapshot",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<const render::OutputDesc*>::Ok(found);
}

[[nodiscard]] auto ToCaptureRequest(const ViewRequest& request, render::WorldId mainWorld)
    -> scene_renderer::RenderSceneCaptureRequest {
    scene_renderer::RenderSceneCaptureRequest capture;
    capture.serial = {};
    const auto* attached = std::get_if<ViewAttachedWorld>(&request.world);
    capture.worldId = attached ? attached->id : mainWorld;
    capture.outputId = request.outputId;
    capture.frameKind = request.frameKind;
    capture.exposureContext = request.exposureContext;
    capture.captureReflectionRadiance = request.captureReflectionRadiance;
    capture.reflectionProbePreviews = request.reflectionProbePreviews;
    capture.reflectionPreview = request.reflectionPreview;
    capture.irradiancePreview = request.irradianceVolume;
    capture.extent = request.extent;
    capture.hiddenSceneEntityIds = request.hiddenSceneEntityIds;
    if (std::holds_alternative<ViewEcsCamera>(request.camera)) {
        capture.camera = scene_renderer::EcsCameraRequest{};
    } else {
        capture.camera = scene_renderer::ExternalCameraRequest{
            .view = std::get<ViewExternalCamera>(request.camera).view,
        };
    }
    if (request.environmentFallback.has_value()) {
        capture.environmentFallback = scene_renderer::RenderSceneEnvironmentFallback{
            .environmentAssetId = request.environmentFallback->environmentAssetId,
            .drawSkybox = request.environmentFallback->drawSkybox,
        };
    }
    return capture;
}

} // namespace

Instance::Instance(std::unique_ptr<scene_renderer::RenderSceneSource> sceneSource,
                   std::unique_ptr<render::PipelineInstance> instance,
                   std::unique_ptr<PipelineControls> controls, render::PipelineId pipelineId,
                   config::TemporalAntiAliasingConfig temporalAntiAliasing) noexcept
    : sceneSource_(std::move(sceneSource)), instance_(std::move(instance)),
      controls_(std::move(controls)), pipelineId_(std::move(pipelineId)),
      temporalAntiAliasing_(temporalAntiAliasing) {}

void Instance::SetTemporalAntiAliasing(config::TemporalAntiAliasingConfig settings) noexcept {
    temporalAntiAliasing_ = settings;
}

auto Instance::Create(CreateDesc desc) -> Result<std::unique_ptr<Instance>> {
    if (desc.pipelineRegistry == nullptr) {
        return Result<std::unique_ptr<Instance>>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance requires a pipeline registry",
            duct::ErrorSubsystem::Rendering);
    }
    if (!render::IsValid(desc.pipelineId)) {
        return Result<std::unique_ptr<Instance>>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance requires a valid pipeline id",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.context.world == nullptr || desc.context.sceneWorld == nullptr ||
        desc.context.computeWorldTransforms == nullptr || desc.context.jobSystem == nullptr ||
        desc.context.assetRegistry == nullptr || desc.context.resourceRegistry == nullptr) {
        return Result<std::unique_ptr<Instance>>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance requires CPU scene services",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.context.rhiDevice == nullptr || desc.context.gpuRuntime == nullptr) {
        return Result<std::unique_ptr<Instance>>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance requires GPU device services",
            duct::ErrorSubsystem::Rendering);
    }

    auto source = scene_renderer::RenderSceneSource::Create(scene_renderer::RenderSceneSourceDesc{
        .mainWorld = {.world = desc.context.world,
                      .sceneWorld = desc.context.sceneWorld,
                      .computeWorldTransforms = desc.context.computeWorldTransforms,
                      .cameraSystem = desc.context.cameraSystem},
        .jobSystem = desc.context.jobSystem,
        .vfs = desc.context.vfs,
        .assetRegistry = desc.context.assetRegistry,
        .resourceRegistry = desc.context.resourceRegistry,
    });
    if (source.IsErr()) {
        return duct::PropagateError(std::move(source).TakeError(),
                                    "RenderRuntimeInstance scene source creation failed");
    }
    auto sceneSource = std::move(source).Unwrap();

    auto creation = desc.pipelineRegistry->Create(PipelineCreateRequest{
        .device =
            PipelineDeviceServices{
                .rhiDevice = desc.context.rhiDevice,
                .gpuRuntime = desc.context.gpuRuntime,
                .assetRegistry = desc.context.assetRegistry,
                .resourceRegistry = desc.context.resourceRegistry,
                .primaryPresentationTarget = desc.context.primaryPresentationTarget,
                .materialTextureReader = desc.context.materialTextureReader,
            },
        .shaderLibrary = desc.shaderLibrary,
        .options = desc.options,
        .pipelineId = desc.pipelineId,
        .capabilities = desc.capabilities,
        .sceneSource = *sceneSource,
        .initialAntiAliasing = desc.temporalAntiAliasing.antiAliasing,
    });
    if (creation.IsErr()) {
        return duct::PropagateError(std::move(creation).TakeError(),
                                    "RenderRuntimeInstance pipeline creation failed");
    }
    auto pipelineCreation = std::move(creation).Unwrap();
    return Result<std::unique_ptr<Instance>>::Ok(std::unique_ptr<Instance>(
        new Instance(std::move(sceneSource), std::move(pipelineCreation.instance),
                     std::move(pipelineCreation.controls), std::move(desc.pipelineId),
                     desc.temporalAntiAliasing)));
}

Instance::~Instance() {
    Shutdown();
}

auto Instance::PipelineId() const noexcept -> render::PipelineId {
    return pipelineId_;
}

auto Instance::AttachWorld(const scene_renderer::RenderSceneWorldDesc& desc)
    -> Result<render::WorldId> {
    if (!controls_) {
        return Result<render::WorldId>::Err(
            ErrorCode::NotInitialized, "Render runtime is shut down", ErrorSubsystem::Rendering);
    }
    if (transactionSerial_) {
        return Result<render::WorldId>::Err(ErrorCode::InvalidState,
                                            "World attachment requires a frame boundary",
                                            ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto id, sceneSource_->AttachWorld(desc));
    InvalidateFrameInputs();
    return Result<render::WorldId>::Ok(id);
}

auto Instance::DetachWorld(render::WorldId id) -> Result<void> {
    if (!controls_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Render runtime is shut down",
                                 ErrorSubsystem::Rendering);
    }
    if (transactionSerial_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "World detachment requires a frame boundary",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY(sceneSource_->DetachWorld(id));
    InvalidateFrameInputs();
    return Result<void>::Ok();
}

void Instance::ClearInputSlot() noexcept {
    inputState_ = FrameInputState::NoActiveInputs;
    activeToken_.reset();
    activeFrameKind_ = render::FrameKind::Scene;
    activeOutputSet_ = {};
}

void Instance::InvalidateFrameInputs() noexcept {
    if (sceneSource_) {
        sceneSource_->InvalidateFrame();
    }
    if (controls_) {
        controls_->InvalidateFrameInputs();
    }
    ClearInputSlot();
}

auto Instance::BeginFrame(const render::FrameSnapshot& snapshot,
                          const render::FrameToken& frameToken) -> Result<void> {
    if (transactionSerial_.has_value() || inputState_ != FrameInputState::NoActiveInputs) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "RenderRuntimeInstance BeginFrame rejected while a frame still has active inputs",
            duct::ErrorSubsystem::Rendering);
    }
    if (lifecycle_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "RenderRuntimeInstance BeginFrame requires a bound frame "
                                 "lifecycle",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto tokenValidation = lifecycle_->ValidateToken(frameToken);
    if (tokenValidation.IsErr()) {
        return tokenValidation;
    }
    auto serialResult = frameToken.GetFrameSerial();
    if (serialResult.IsErr()) {
        return Result<void>::Err(std::move(serialResult).TakeError());
    }
    if (serialResult.Unwrap() != snapshot.serial) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderRuntimeInstance BeginFrame snapshot serial does not match the frame token",
            duct::ErrorSubsystem::Rendering);
    }
    if (instance_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "RenderRuntimeInstance has no pipeline instance",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto begin = instance_->BeginFrame(render::FrameBeginContext{
        .snapshot = snapshot,
        .frameToken = frameToken,
    });
    if (begin.IsErr()) {
        return begin;
    }
    transactionSerial_ = snapshot.serial;
    frameTemporalAntiAliasing_ = temporalAntiAliasing_;
    requestedOutputs_.clear();
    frameFailure_.reset();
    graphBuildAttempted_ = false;
    activeToken_ = frameToken;
    activeFrameKind_ = snapshot.kind;
    activeOutputSet_ = snapshot.outputSet;
    inputState_ = FrameInputState::AwaitingInputs;
    return Result<void>::Ok();
}

auto Instance::Extract(const render::FrameSnapshot& snapshot, render::FrameContext& frameContext,
                       std::vector<ViewRequest> requests, float deltaSeconds, bool queueBatches)
    -> Result<void> {
    DUCT_PROFILE_SCOPE("Render prepare", duct::profiler::Owner::Scene);
    if (inputState_ != FrameInputState::AwaitingInputs) {
        if (inputState_ == FrameInputState::NoActiveInputs) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "RenderRuntimeInstance Extract requires BeginFrame",
                                     duct::ErrorSubsystem::Rendering);
        }
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "RenderRuntimeInstance Extract already consumed this frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (lifecycle_ == nullptr || !activeToken_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "RenderRuntimeInstance Extract has no active frame token",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto tokenValidation = lifecycle_->ValidateToken(*activeToken_);
    if (tokenValidation.IsErr()) {
        return tokenValidation;
    }
    if (!transactionSerial_.has_value() || snapshot.serial != *transactionSerial_ ||
        snapshot.kind != activeFrameKind_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderViewRequest does not match the active snapshot identity",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (requests.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRuntimeInstance requires at least one view",
                                 duct::ErrorSubsystem::Rendering);
    }
    std::unordered_set<std::string> outputIds;
    std::vector<scene_renderer::RenderSceneCaptureRequest> captures;
    PipelineFrameSettings frameSettings{.serial = snapshot.serial,
                                        .deltaSeconds = deltaSeconds,
                                        .temporalAntiAliasing = frameTemporalAntiAliasing_,
                                        .queueBatches = queueBatches};
    for (auto& request : requests) {
        if (request.frameKind != activeFrameKind_ ||
            !outputIds.insert(request.outputId.value).second) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "RenderViewRequest has a duplicate output id or mismatched frame kind",
                duct::ErrorSubsystem::Rendering);
        }
        auto outputResult = FindOutput(activeOutputSet_, request.outputId);
        if (outputResult.IsErr()) {
            return Result<void>::Err(std::move(outputResult).TakeError());
        }
        const auto* output = outputResult.Unwrap();
        if (request.extent.width == 0 || request.extent.height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "RenderViewRequest requires a non-zero extent",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (request.extent.width != output->extent.width ||
            request.extent.height != output->extent.height) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "RenderViewRequest extent does not match the snapshot output extent",
                duct::ErrorSubsystem::Rendering);
        }
        if (const auto* wireframe = std::get_if<ViewWireframeShading>(&request.shading)) {
            const auto& color = wireframe->color;
            if (!std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z) ||
                !std::isfinite(color.w)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "RenderViewRequest wireframe color must be finite",
                                         duct::ErrorSubsystem::Rendering);
            }
        }
        auto capture = ToCaptureRequest(request, sceneSource_->MainWorldId());
        capture.serial = snapshot.serial;
        captures.push_back(std::move(capture));
        frameSettings.views.push_back(PipelineViewSettings{
            .outputId = request.outputId,
            .clearColor = request.clearColor,
            .shading = request.shading,
            .indirectLightingView = request.indirectLightingView,
            .objectMask = std::move(request.objectMask),
            .owner = request.owner,
            .displayNamePrefix = request.displayNamePrefix,
            .captureReflectionRadiance = request.captureReflectionRadiance,
            .materialTextureRole = request.materialTextureRole,
            .reflectionShadows = std::move(request.reflectionShadows),
            .enableDepthNormalPrepass = request.enableDepthNormalPrepass,
            .requestSceneDepthReadback = request.requestSceneDepthReadback,
            .requestSceneMotionReadback = request.requestSceneMotionReadback,
            .irradianceVolume = request.irradianceVolume,
            .reflectionProbePreviews = std::move(request.reflectionProbePreviews),
            .irradianceProbePreview = request.irradianceProbePreview,
        });
    }
    inputState_ = FrameInputState::Consuming;
    requestedOutputs_ = std::move(outputIds);
    auto captured = sceneSource_->Capture(captures);
    if (captured.IsErr()) {
        frameFailure_ = captured.GetError();
        sceneSource_->InvalidateFrame();
        inputState_ = FrameInputState::Failed;
        return captured;
    }
    auto settings = controls_->SetFrameSettings(std::move(frameSettings));
    if (settings.IsErr()) {
        frameFailure_ = settings.GetError();
        sceneSource_->InvalidateFrame();
        controls_->InvalidateFrameInputs();
        inputState_ = FrameInputState::Failed;
        return settings;
    }
    auto extract = instance_->Extract(render::ExtractContext{
        .snapshot = snapshot,
        .frameContext = frameContext,
    });
    if (extract.IsErr()) {
        frameFailure_ = extract.GetError();
        sceneSource_->InvalidateFrame();
        if (controls_) {
            controls_->InvalidateFrameInputs();
        }
        inputState_ = FrameInputState::Failed;
        return extract;
    }
    inputState_ = FrameInputState::Prepared;
    return Result<void>::Ok();
}

auto Instance::BuildFrameGraph(const render::FrameSnapshot& snapshot,
                               render::FrameContext& frameContext, FrameGraphContext context)
    -> Result<void> {
    if (transactionSerial_ && snapshot.serial == *transactionSerial_) {
        graphBuildAttempted_ = true;
    }
    if (inputState_ != FrameInputState::Prepared) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "RenderRuntimeInstance BuildFrameGraph requires a prepared frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!transactionSerial_.has_value() || snapshot.serial != *transactionSerial_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderRuntimeInstance BuildFrameGraph snapshot serial does not match the prepared "
            "frame",
            duct::ErrorSubsystem::Rendering);
    }
    controls_->SetFrameResourceContext(context.frameResource);
    auto build = instance_->BuildGraph(render::GraphBuildContext{
        .snapshot = snapshot,
        .frameGraph = context.frameGraph,
        .frameContext = frameContext,
        .acquiredPresentationTargets = context.acquiredPresentationTargets,
        .unavailablePresentationTargets = context.unavailablePresentationTargets,
        .failedPresentationTargets = context.failedPresentationTargets,
    });
    if (build.IsErr()) {
        frameFailure_ = build.GetError();
        InvalidateFrameInputs();
        return build;
    }
    inputState_ = FrameInputState::GraphBuilt;
    return build;
}

auto Instance::EndFrame(render::FrameSerial serial, bool submitted) -> Result<void> {
    if (!instance_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EndFrame: runtime is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!transactionSerial_.has_value() || *transactionSerial_ != serial) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EndFrame: serial " + std::to_string(serial.value) +
                " does not identify the active frame " +
                std::to_string(transactionSerial_.value_or(render::FrameSerial{}).value),
            duct::ErrorSubsystem::Rendering);
    }
    if (submitted && inputState_ != FrameInputState::GraphBuilt) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EndFrame: submitted frame requires a successful graph build",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto end = instance_->EndFrame(render::FrameEndContext{
        .serial = serial,
        .submitted = submitted,
    });
    InvalidateFrameInputs();
    transactionSerial_.reset();
    requestedOutputs_.clear();
    frameFailure_.reset();
    graphBuildAttempted_ = false;
    return end;
}

void Instance::OnFramebufferResized(std::uint32_t width, std::uint32_t height) {
    if (controls_) {
        controls_->OnFramebufferResized(width, height);
    }
}

void Instance::Shutdown() {
    InvalidateFrameInputs();
    transactionSerial_.reset();
    requestedOutputs_.clear();
    frameFailure_.reset();
    graphBuildAttempted_ = false;
    if (controls_) {
        controls_->Shutdown();
    }
    controls_.reset();
    instance_.reset();
    sceneSource_.reset();
    lifecycle_ = nullptr;
}

auto Instance::GetPersistentOutput(const render::OutputId& outputId) const noexcept
    -> std::optional<render::OutputTexture> {
    return controls_ ? controls_->GetPersistentOutput(outputId) : std::nullopt;
}

auto Instance::GetPublishedSceneColor(const render::OutputId& outputId) const noexcept
    -> std::optional<render::ColorGraphBinding> {
    return controls_ ? controls_->GetPublishedSceneColor(outputId) : std::nullopt;
}

auto Instance::GetPublishedSceneDepth(const render::OutputId& outputId) const noexcept
    -> std::optional<render::DepthGraphBinding> {
    return controls_ ? controls_->GetPublishedSceneDepth(outputId) : std::nullopt;
}

auto Instance::GetPublishedSceneViewNormal(const render::OutputId& outputId) const noexcept
    -> std::optional<render::GraphTextureBinding> {
    return controls_ ? controls_->GetPublishedSceneViewNormal(outputId) : std::nullopt;
}

auto Instance::GetPublishedDisplayColor(const render::OutputId& outputId) const noexcept
    -> std::optional<render::ColorGraphBinding> {
    return controls_ ? controls_->GetPublishedDisplayColor(outputId) : std::nullopt;
}

auto Instance::AcquireRayBuildMesh(resource::Handle<resource::MeshResource> handle)
    -> Result<render::RayBuildMeshLease> {
    if (!controls_) {
        return Result<render::RayBuildMeshLease>::Err(
            ErrorCode::NotInitialized, "Render runtime has no active pipeline controls",
            ErrorSubsystem::Rendering);
    }
    return controls_->AcquireRayBuildMesh(handle);
}

auto Instance::PrepareLightmap(resource::Handle<resource::LightmapResource> handle)
    -> Result<bool> {
    if (!controls_)
        return Result<bool>::Err(ErrorCode::NotInitialized,
                                 "Render runtime has no active pipeline controls",
                                 ErrorSubsystem::Rendering);
    return controls_->PrepareLightmap(handle);
}

auto Instance::GetMaterialStreamingMetrics() const noexcept -> render::MaterialStreamingMetrics {
    return controls_ ? controls_->GetMaterialStreamingMetrics()
                     : render::MaterialStreamingMetrics{};
}

auto Instance::GetFrameDiagnostics() const noexcept -> FrameDiagnostics {
    return controls_ ? controls_->GetFrameDiagnostics() : FrameDiagnostics{};
}

auto Instance::GetOutputContent(const render::OutputId& outputId) const
    -> Result<std::optional<render::OutputContent>> {
    if (!transactionSerial_ || !graphBuildAttempted_) {
        return Result<std::optional<render::OutputContent>>::Err(
            ErrorCode::InvalidState, "Output content requires this frame's graph build attempt",
            ErrorSubsystem::Rendering);
    }
    if (!requestedOutputs_.contains(outputId.value)) {
        return Result<std::optional<render::OutputContent>>::Ok(std::nullopt);
    }
    if (frameFailure_) {
        // Capture/prepare/build failures abort the whole frame. Preserve the original resource
        // error for every requested output; no partially built output may be published as complete.
        return Result<std::optional<render::OutputContent>>::Ok(render::OutputContent{
            .completeness = render::OutputCompleteness::Failed, .failure = frameFailure_});
    }
    if (inputState_ != FrameInputState::GraphBuilt) {
        return Result<std::optional<render::OutputContent>>::Err(
            ErrorCode::InvalidState, "Output content is no longer published",
            ErrorSubsystem::Rendering);
    }
    return Result<std::optional<render::OutputContent>>::Ok(controls_->GetOutputContent(outputId));
}

auto Instance::ReadPublishedFrame(render::FrameSerial serial,
                                  const render::OutputId& outputId) const
    -> Result<std::reference_wrapper<const scene_renderer::RenderSceneFrame>> {
    if (!sceneSource_) {
        return Result<std::reference_wrapper<const scene_renderer::RenderSceneFrame>>::Err(
            ErrorCode::NotInitialized, "RenderRuntimeInstance has no scene source",
            duct::ErrorSubsystem::Rendering);
    }
    return sceneSource_->ReadFrame(serial, outputId);
}

auto Instance::InputState() const noexcept -> FrameInputState {
    return inputState_;
}

auto Instance::ConfigureOverlayPasses(render::OverlaySetDesc overlaySet) -> Result<void> {
    if (!controls_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "ConfigureOverlayPasses: runtime is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    return controls_->ConfigureOverlayPasses(std::move(overlaySet));
}

auto Instance::ClearOverlayPasses() -> Result<void> {
    return ConfigureOverlayPasses({});
}

auto Instance::BindFrameLifecycle(render::FrameLifecycle& lifecycle) -> Result<void> {
    if (!controls_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "RenderRuntimeInstance has no pipeline controls",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto bind = controls_->BindFrameLifecycle(lifecycle);
    if (bind.IsErr()) {
        return bind;
    }
    lifecycle_ = &lifecycle;
    return Result<void>::Ok();
}

auto Instance::PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                     rhi::FrameResourceContext frameResource,
                                     rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::Physicalization> {
    if (!controls_) {
        return Result<frame_graph::Physicalization>::Err(
            ErrorCode::NotInitialized, "RenderRuntimeInstance has no pipeline controls",
            duct::ErrorSubsystem::Rendering);
    }
    return controls_->PhysicalizeFrameGraph(graph, frameResource, rollbackToken);
}

auto Instance::SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                       rhi::GpuRetirementToken token) -> Result<void> {
    if (!controls_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "RenderRuntimeInstance has no pipeline controls",
                                 duct::ErrorSubsystem::Rendering);
    }
    return controls_->SubmitPhysicalizedFrame(frameResource, token);
}

auto Instance::AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                      rhi::GpuRetirementToken token) -> Result<void> {
    if (!controls_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "RenderRuntimeInstance has no pipeline controls",
                                 duct::ErrorSubsystem::Rendering);
    }
    return controls_->AbortPhysicalizedFrame(frameResource, token);
}

} // namespace duct::render_runtime
