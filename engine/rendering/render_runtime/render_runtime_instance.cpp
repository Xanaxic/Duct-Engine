#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"

#include <cmath>
#include <string>
#include <unordered_set>
#include <utility>
#include <variant>

namespace duct::render_runtime {

namespace {

[[nodiscard]] auto ToPipelineCreateOptions(const CreateOptions& options) noexcept
    -> PipelineCreateOptions {
    return PipelineCreateOptions{
        .output = options.output,
        .preserveSceneDepth = options.preserveSceneDepth,
        .environmentPolicy = options.environmentPolicy,
    };
}

[[nodiscard]] auto ToSceneCameraMode(CameraSource source) noexcept
    -> scene_renderer::RenderSceneCameraMode {
    return source == CameraSource::ExternalSceneCameraView
               ? scene_renderer::RenderSceneCameraMode::ExternalSceneCameraView
               : scene_renderer::RenderSceneCameraMode::EcsWorldCamera;
}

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

[[nodiscard]] auto ToCaptureRequest(const ViewRequest& request, CameraSource cameraSource)
    -> Result<scene_renderer::RenderSceneCaptureRequest> {
    scene_renderer::RenderSceneCaptureRequest capture;
    capture.serial = {};
    capture.outputId = request.outputId;
    capture.frameKind = request.frameKind;
    capture.extent = request.extent;
    capture.hiddenSceneEntityIds = request.hiddenSceneEntityIds;
    if (cameraSource == CameraSource::EcsWorldCamera) {
        if (!std::holds_alternative<ViewEcsCamera>(request.camera)) {
            return Result<scene_renderer::RenderSceneCaptureRequest>::Err(
                ErrorCode::InvalidData,
                "RenderViewRequest camera does not match ECS camera create mode",
                duct::ErrorSubsystem::Rendering);
        }
        capture.camera = scene_renderer::EcsCameraRequest{};
    } else {
        if (!std::holds_alternative<ViewExternalCamera>(request.camera)) {
            return Result<scene_renderer::RenderSceneCaptureRequest>::Err(
                ErrorCode::InvalidData, "RenderViewRequest omitted the required external camera",
                duct::ErrorSubsystem::Rendering);
        }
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
    return Result<scene_renderer::RenderSceneCaptureRequest>::Ok(std::move(capture));
}

} // namespace

Instance::Instance(std::unique_ptr<scene_renderer::RenderSceneSource> sceneSource,
                   std::unique_ptr<render::PipelineInstance> instance,
                   std::unique_ptr<PipelineControls> controls, render::PipelineId pipelineId,
                   CameraSource cameraSource) noexcept
    : sceneSource_(std::move(sceneSource)), instance_(std::move(instance)),
      controls_(std::move(controls)), pipelineId_(std::move(pipelineId)),
      cameraSource_(cameraSource) {}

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

    auto creation = desc.pipelineRegistry->Create(PipelineCreateRequest{
        .device =
            PipelineDeviceServices{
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
    return Result<std::unique_ptr<Instance>>::Ok(std::unique_ptr<Instance>(
        new Instance(std::move(sceneSource), std::move(pipelineCreation.instance),
                     std::move(pipelineCreation.controls), std::move(desc.pipelineId),
                     desc.options.cameraSource)));
}

Instance::~Instance() {
    Shutdown();
}

auto Instance::PipelineId() const noexcept -> render::PipelineId {
    return pipelineId_;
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
    activeToken_ = frameToken;
    activeFrameKind_ = snapshot.kind;
    activeOutputSet_ = snapshot.outputSet;
    inputState_ = FrameInputState::AwaitingInputs;
    return Result<void>::Ok();
}

auto Instance::Extract(const render::FrameSnapshot& snapshot, render::FrameContext& frameContext,
                       std::vector<ViewRequest> requests) -> Result<void> {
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
    PipelineFrameSettings frameSettings{.serial = snapshot.serial};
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
        auto captureRequest = ToCaptureRequest(request, cameraSource_);
        if (captureRequest.IsErr()) {
            return Result<void>::Err(std::move(captureRequest).TakeError());
        }

        auto capture = std::move(captureRequest).Unwrap();
        capture.serial = snapshot.serial;
        captures.push_back(std::move(capture));
        frameSettings.views.push_back(PipelineViewSettings{
            .outputId = request.outputId,
            .clearColor = request.clearColor,
            .shading = request.shading,
            .objectMask = std::move(request.objectMask),
        });
    }
    inputState_ = FrameInputState::Consuming;
    auto captured = sceneSource_->Capture(captures);
    if (captured.IsErr()) {
        sceneSource_->InvalidateFrame();
        inputState_ = FrameInputState::Failed;
        return captured;
    }
    auto settings = controls_->SetFrameSettings(std::move(frameSettings));
    if (settings.IsErr()) {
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

auto Instance::GetPublishedDisplayColor(const render::OutputId& outputId) const noexcept
    -> std::optional<render::ColorGraphBinding> {
    return controls_ ? controls_->GetPublishedDisplayColor(outputId) : std::nullopt;
}

auto Instance::GetFrameDiagnostics() const noexcept -> FrameDiagnostics {
    return controls_ ? controls_->GetFrameDiagnostics() : FrameDiagnostics{};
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
