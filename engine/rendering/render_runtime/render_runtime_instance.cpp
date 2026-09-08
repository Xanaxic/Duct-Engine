#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"

#include <string>
#include <utility>
#include <variant>

namespace duct::render_runtime {

namespace {

[[nodiscard]] auto ToPipelineCreateOptions(const RenderRuntimeCreateOptions& options) noexcept
    -> RenderRuntimePipelineCreateOptions {
    return RenderRuntimePipelineCreateOptions{
        .output = options.output,
        .preserveSceneDepth = options.preserveSceneDepth,
        .environmentPolicy = options.environmentPolicy,
    };
}

[[nodiscard]] auto ToSceneCameraMode(RuntimeCameraSource source) noexcept
    -> scene_renderer::RenderSceneCameraMode {
    return source == RuntimeCameraSource::ExternalSceneCameraView
               ? scene_renderer::RenderSceneCameraMode::ExternalSceneCameraView
               : scene_renderer::RenderSceneCameraMode::EcsWorldCamera;
}

[[nodiscard]] auto FindOutput(const render::RenderOutputSetDesc& outputSet,
                              const render::RenderOutputId& outputId)
    -> Result<const render::RenderOutputDesc*> {
    const render::RenderOutputDesc* found = nullptr;
    for (const auto& output : outputSet.outputs) {
        if (output.outputId == outputId) {
            if (found != nullptr) {
                return Result<const render::RenderOutputDesc*>::Err(
                    ErrorCode::InvalidData,
                    "RenderRuntimeInstance snapshot has duplicate output id",
                    duct::ErrorSubsystem::Rendering);
            }
            found = &output;
        }
    }
    if (found == nullptr) {
        return Result<const render::RenderOutputDesc*>::Err(
            ErrorCode::InvalidData, "RenderViewRequest output is not in the active snapshot",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<const render::RenderOutputDesc*>::Ok(found);
}

[[nodiscard]] auto ToCaptureRequest(const RenderViewRequest& request,
                                    RuntimeCameraSource cameraSource)
    -> Result<scene_renderer::RenderSceneCaptureRequest> {
    scene_renderer::RenderSceneCaptureRequest capture;
    capture.serial = {};
    capture.outputId = request.outputId;
    capture.frameKind = request.frameKind;
    capture.extent = request.extent;
    if (cameraSource == RuntimeCameraSource::EcsWorldCamera) {
        if (!std::holds_alternative<RenderViewEcsCamera>(request.camera)) {
            return Result<scene_renderer::RenderSceneCaptureRequest>::Err(
                ErrorCode::InvalidData,
                "RenderViewRequest camera does not match ECS camera create mode",
                duct::ErrorSubsystem::Rendering);
        }
        capture.camera = scene_renderer::EcsCameraRequest{};
    } else {
        if (!std::holds_alternative<RenderViewExternalCamera>(request.camera)) {
            return Result<scene_renderer::RenderSceneCaptureRequest>::Err(
                ErrorCode::InvalidData, "RenderViewRequest omitted the required external camera",
                duct::ErrorSubsystem::Rendering);
        }
        capture.camera = scene_renderer::ExternalCameraRequest{
            .view = std::get<RenderViewExternalCamera>(request.camera).view,
        };
    }
    if (request.environmentFallback.has_value()) {
        capture.environmentFallback = scene_renderer::RenderSceneEnvironmentFallback{
            .environmentAssetId = request.environmentFallback->environmentAssetId,
            .drawSkybox = request.environmentFallback->drawSkybox,
        };
    }
    return Result<scene_renderer::RenderSceneCaptureRequest>::Ok(std::move(capture));
}

} // namespace

RenderRuntimeInstance::RenderRuntimeInstance(
    std::unique_ptr<scene_renderer::RenderSceneSource> sceneSource,
    std::unique_ptr<render::RenderPipelineInstance> instance,
    std::unique_ptr<RenderRuntimePipelineControls> controls, render::RenderPipelineId pipelineId,
    RuntimeCameraSource cameraSource) noexcept
    : sceneSource_(std::move(sceneSource)), instance_(std::move(instance)),
      controls_(std::move(controls)), pipelineId_(std::move(pipelineId)),
      cameraSource_(cameraSource) {}

auto RenderRuntimeInstance::Create(RenderRuntimeCreateDesc desc)
    -> Result<std::unique_ptr<RenderRuntimeInstance>> {
    if (desc.pipelineRegistry == nullptr) {
        return Result<std::unique_ptr<RenderRuntimeInstance>>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance requires a pipeline registry",
            duct::ErrorSubsystem::Rendering);
    }
    if (!render::IsValid(desc.pipelineId)) {
        return Result<std::unique_ptr<RenderRuntimeInstance>>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance requires a valid pipeline id",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.context.world == nullptr || desc.context.sceneWorld == nullptr ||
        desc.context.computeWorldTransforms == nullptr || desc.context.jobSystem == nullptr ||
        desc.context.assetRegistry == nullptr || desc.context.resourceRegistry == nullptr) {
        return Result<std::unique_ptr<RenderRuntimeInstance>>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance requires CPU scene services",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.context.rhiDevice == nullptr || desc.context.gpuRuntime == nullptr) {
        return Result<std::unique_ptr<RenderRuntimeInstance>>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance requires GPU device services",
            duct::ErrorSubsystem::Rendering);
    }

    auto source = scene_renderer::RenderSceneSource::Create(scene_renderer::RenderSceneSourceDesc{
        .world = desc.context.world,
        .sceneWorld = desc.context.sceneWorld,
        .computeWorldTransforms = desc.context.computeWorldTransforms,
        .cameraSystem = desc.context.cameraSystem,
        .jobSystem = desc.context.jobSystem,
        .vfs = desc.context.vfs,
        .assetRegistry = desc.context.assetRegistry,
        .resourceRegistry = desc.context.resourceRegistry,
        .cameraMode = ToSceneCameraMode(desc.options.cameraSource),
    });
    if (source.IsErr()) {
        return duct::PropagateError(std::move(source).TakeError(),
                                    "RenderRuntimeInstance scene source creation failed");
    }
    auto sceneSource = std::move(source).Unwrap();

    auto creation = desc.pipelineRegistry->Create(RenderRuntimePipelineCreateRequest{
        .device =
            RenderPipelineDeviceServices{
                .rhiDevice = desc.context.rhiDevice,
                .gpuRuntime = desc.context.gpuRuntime,
                .assetRegistry = desc.context.assetRegistry,
                .resourceRegistry = desc.context.resourceRegistry,
                .primaryPresentationTarget = desc.context.primaryPresentationTarget,
            },
        .shaderLibrary = desc.shaderLibrary,
        .options = ToPipelineCreateOptions(desc.options),
        .pipelineId = desc.pipelineId,
        .capabilities = desc.capabilities,
        .sceneSource = *sceneSource,
    });
    if (creation.IsErr()) {
        return duct::PropagateError(std::move(creation).TakeError(),
                                    "RenderRuntimeInstance pipeline creation failed");
    }
    auto pipelineCreation = std::move(creation).Unwrap();
    return Result<std::unique_ptr<RenderRuntimeInstance>>::Ok(
        std::unique_ptr<RenderRuntimeInstance>(
            new RenderRuntimeInstance(std::move(sceneSource), std::move(pipelineCreation.instance),
                                      std::move(pipelineCreation.controls),
                                      std::move(desc.pipelineId), desc.options.cameraSource)));
}

RenderRuntimeInstance::~RenderRuntimeInstance() {
    Shutdown();
}

auto RenderRuntimeInstance::PipelineId() const noexcept -> render::RenderPipelineId {
    return pipelineId_;
}

void RenderRuntimeInstance::ClearInputSlot() noexcept {
    inputState_ = RenderFrameInputState::NoActiveInputs;
    activeToken_.reset();
    activeSerial_ = {};
    activeFrameKind_ = render::RenderFrameKind::Scene;
    activeOutputSet_ = {};
    consumedOutput_ = false;
}

void RenderRuntimeInstance::InvalidateFrameInputs() noexcept {
    if (sceneSource_) {
        sceneSource_->InvalidateFrame();
    }
    if (controls_) {
        controls_->InvalidateFrameInputs();
    }
    ClearInputSlot();
}

auto RenderRuntimeInstance::BeginFrame(const render::RenderFrameSnapshot& snapshot,
                                       const render::FrameToken& frameToken) -> Result<void> {
    if (transactionSerial_.has_value() || inputState_ != RenderFrameInputState::NoActiveInputs) {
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
    auto begin = instance_->BeginFrame(render::RenderFrameBeginContext{
        .snapshot = snapshot,
        .frameToken = frameToken,
    });
    if (begin.IsErr()) {
        return begin;
    }
    transactionSerial_ = snapshot.serial;
    activeToken_ = frameToken;
    activeSerial_ = snapshot.serial;
    activeFrameKind_ = snapshot.kind;
    activeOutputSet_ = snapshot.outputSet;
    consumedOutput_ = false;
    inputState_ = RenderFrameInputState::AwaitingInputs;
    return Result<void>::Ok();
}

auto RenderRuntimeInstance::Extract(const render::RenderFrameSnapshot& snapshot,
                                    render::FrameContext& frameContext, RenderViewRequest request)
    -> Result<void> {
    if (inputState_ != RenderFrameInputState::AwaitingInputs) {
        if (inputState_ == RenderFrameInputState::NoActiveInputs) {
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
    if (snapshot.serial != activeSerial_ || request.frameKind != activeFrameKind_ ||
        snapshot.kind != activeFrameKind_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderViewRequest does not match the active snapshot identity",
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
    if (consumedOutput_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRuntimeInstance already consumed a view request for this "
                                 "output",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto captureRequest = ToCaptureRequest(request, cameraSource_);
    if (captureRequest.IsErr()) {
        return Result<void>::Err(std::move(captureRequest).TakeError());
    }

    inputState_ = RenderFrameInputState::Consuming;
    consumedOutput_ = true;
    auto capture = std::move(captureRequest).Unwrap();
    capture.serial = snapshot.serial;
    auto captured = sceneSource_->Capture(capture);
    if (captured.IsErr()) {
        sceneSource_->InvalidateFrame();
        inputState_ = RenderFrameInputState::Failed;
        return captured;
    }
    auto settings = controls_->SetFrameSettings(RenderPipelineFrameSettings{
        .serial = snapshot.serial,
        .clearColor = request.clearColor,
        .objectMask = request.objectMask,
    });
    if (settings.IsErr()) {
        sceneSource_->InvalidateFrame();
        controls_->InvalidateFrameInputs();
        inputState_ = RenderFrameInputState::Failed;
        return settings;
    }
    auto extract = instance_->Extract(render::RenderExtractContext{
        .snapshot = snapshot,
        .frameContext = frameContext,
    });
    if (extract.IsErr()) {
        sceneSource_->InvalidateFrame();
        if (controls_) {
            controls_->InvalidateFrameInputs();
        }
        inputState_ = RenderFrameInputState::Failed;
        return extract;
    }
    inputState_ = RenderFrameInputState::Prepared;
    return Result<void>::Ok();
}

auto RenderRuntimeInstance::BuildFrameGraph(const render::RenderFrameSnapshot& snapshot,
                                            render::FrameContext& frameContext,
                                            RenderRuntimeFrameGraphContext context)
    -> Result<void> {
    if (inputState_ != RenderFrameInputState::Prepared) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "RenderRuntimeInstance BuildFrameGraph requires a prepared frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (snapshot.serial != activeSerial_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderRuntimeInstance BuildFrameGraph snapshot serial does not match the prepared "
            "frame",
            duct::ErrorSubsystem::Rendering);
    }
    controls_->SetFrameResourceContext(context.frameResource);
    auto build = instance_->BuildGraph(render::RenderGraphBuildContext{
        .snapshot = snapshot,
        .frameGraph = context.frameGraph,
        .frameContext = frameContext,
        .acquiredPresentationTargets = context.acquiredPresentationTargets,
        .unavailablePresentationTargets = context.unavailablePresentationTargets,
        .failedPresentationTargets = context.failedPresentationTargets,
    });
    if (build.IsErr()) {
        InvalidateFrameInputs();
        return build;
    }
    inputState_ = RenderFrameInputState::GraphBuilt;
    return build;
}

auto RenderRuntimeInstance::EndFrame(render::RenderFrameSerial serial, bool submitted)
    -> Result<void> {
    if (!instance_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EndFrame: runtime is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!transactionSerial_.has_value() || *transactionSerial_ != serial) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EndFrame: serial " + std::to_string(serial.value) +
                " does not identify the active frame " +
                std::to_string(transactionSerial_.value_or(render::RenderFrameSerial{}).value),
            duct::ErrorSubsystem::Rendering);
    }
    if (submitted && inputState_ != RenderFrameInputState::GraphBuilt) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EndFrame: submitted frame requires a successful graph build",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto end = instance_->EndFrame(render::RenderFrameEndContext{
        .serial = serial,
        .submitted = submitted,
    });
    InvalidateFrameInputs();
    transactionSerial_.reset();
    return end;
}

void RenderRuntimeInstance::OnFramebufferResized(std::uint32_t width, std::uint32_t height) {
    if (controls_) {
        controls_->OnFramebufferResized(width, height);
    }
}

void RenderRuntimeInstance::Shutdown() {
    InvalidateFrameInputs();
    transactionSerial_.reset();
    if (controls_) {
        controls_->Shutdown();
    }
    controls_.reset();
    instance_.reset();
    sceneSource_.reset();
    lifecycle_ = nullptr;
}

auto RenderRuntimeInstance::GetPersistentOutput() const noexcept
    -> std::optional<render::RenderOutputTexture> {
    return controls_ ? controls_->GetPersistentOutput() : std::nullopt;
}

auto RenderRuntimeInstance::GetPublishedSceneColor() const noexcept
    -> std::optional<render::RenderColorGraphBinding> {
    return controls_ ? controls_->GetPublishedSceneColor() : std::nullopt;
}

auto RenderRuntimeInstance::GetPublishedSceneDepth() const noexcept
    -> std::optional<render::RenderDepthGraphBinding> {
    return controls_ ? controls_->GetPublishedSceneDepth() : std::nullopt;
}

auto RenderRuntimeInstance::GetPublishedDisplayColor() const noexcept
    -> std::optional<render::RenderColorGraphBinding> {
    return controls_ ? controls_->GetPublishedDisplayColor() : std::nullopt;
}

auto RenderRuntimeInstance::GetFrameDiagnostics() const noexcept -> RenderRuntimeFrameDiagnostics {
    return controls_ ? controls_->GetFrameDiagnostics() : RenderRuntimeFrameDiagnostics{};
}

auto RenderRuntimeInstance::ReadPublishedFrame(render::RenderFrameSerial serial) const
    -> Result<std::reference_wrapper<const scene_renderer::RenderSceneFrame>> {
    if (!sceneSource_) {
        return Result<std::reference_wrapper<const scene_renderer::RenderSceneFrame>>::Err(
            ErrorCode::NotInitialized, "RenderRuntimeInstance has no scene source",
            duct::ErrorSubsystem::Rendering);
    }
    return sceneSource_->ReadFrame(serial);
}

auto RenderRuntimeInstance::InputState() const noexcept -> RenderFrameInputState {
    return inputState_;
}

auto RenderRuntimeInstance::ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet)
    -> Result<void> {
    if (!controls_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "ConfigureOverlayPasses: runtime is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    return controls_->ConfigureOverlayPasses(std::move(overlaySet));
}

auto RenderRuntimeInstance::ClearOverlayPasses() -> Result<void> {
    return ConfigureOverlayPasses({});
}

auto RenderRuntimeInstance::BindFrameLifecycle(render::RenderFrameLifecycle& lifecycle)
    -> Result<void> {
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

auto RenderRuntimeInstance::PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                                  rhi::FrameResourceContext frameResource,
                                                  rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::FrameGraphPhysicalization> {
    if (!controls_) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            ErrorCode::NotInitialized, "RenderRuntimeInstance has no pipeline controls",
            duct::ErrorSubsystem::Rendering);
    }
    return controls_->PhysicalizeFrameGraph(graph, frameResource, rollbackToken);
}

auto RenderRuntimeInstance::SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                                    rhi::GpuRetirementToken token) -> Result<void> {
    if (!controls_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "RenderRuntimeInstance has no pipeline controls",
                                 duct::ErrorSubsystem::Rendering);
    }
    return controls_->SubmitPhysicalizedFrame(frameResource, token);
}

auto RenderRuntimeInstance::AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                                   rhi::GpuRetirementToken token) -> Result<void> {
    if (!controls_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "RenderRuntimeInstance has no pipeline controls",
                                 duct::ErrorSubsystem::Rendering);
    }
    return controls_->AbortPhysicalizedFrame(frameResource, token);
}

} // namespace duct::render_runtime
