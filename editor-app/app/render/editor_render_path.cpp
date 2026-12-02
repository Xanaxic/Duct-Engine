#include "editor_render_path_internal.h"

#include "editor-app/app/bootstrap/editor_startup_gates.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor_product_ui_host.h"
#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/platform/event.h"
#include "engine/platform/window.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/overlays/world_line_overlay.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor {

using render_path_detail::BuildEditorCompositeOutputSet;
using render_path_detail::EditorCompositeCapabilities;
using render_path_detail::kEditorRenderOwner;
using render_path_detail::kLogCategory;
using render_path_detail::ResolvePresentationTargetInfo;

auto ResolveWorkbenchShutdownPolicy(app::RenderPathShutdownDisposition disposition)
    -> Result<WorkbenchShutdownPolicy> {
    switch (disposition) {
    case app::RenderPathShutdownDisposition::NormalExit:
    case app::RenderPathShutdownDisposition::RuntimeFailure:
        return Result<WorkbenchShutdownPolicy>::Ok(WorkbenchShutdownPolicy::PersistUserState);
    case app::RenderPathShutdownDisposition::StartupFailed:
        return Result<WorkbenchShutdownPolicy>::Ok(WorkbenchShutdownPolicy::DiscardTransientState);
    }
    return Result<WorkbenchShutdownPolicy>::Err(
        ErrorCode::InvalidData, "Editor render path shutdown disposition is invalid",
        ErrorSubsystem::Editor);
}

namespace render_path_detail {

[[nodiscard]] auto EditorCompositeCapabilities() -> std::vector<render::Capability> {
    return {
        render::Capability::SwapchainOutput,  render::Capability::ViewportTextureOutput,
        render::Capability::OffscreenOutput,  render::Capability::CaptureOutput,
        render::Capability::UiCompositeFrame, render::Capability::FrameGraphBuild,
    };
}

[[nodiscard]] auto ResolvePresentationTargetInfo(app::EngineContext& engine)
    -> Result<rhi::PresentationTargetInfo> {
    if (engine.rhiDevice == nullptr) {
        return Result<rhi::PresentationTargetInfo>::Err(
            ErrorCode::InvalidData, "Editor composite setup requires an RHI device",
            duct::ErrorSubsystem::Editor);
    }
    auto targetInfoResult =
        engine.rhiDevice->GetPresentationTargetInfo(engine.primaryPresentationTarget);
    if (targetInfoResult.IsErr()) {
        return duct::PropagateError(std::move(targetInfoResult).TakeError(),
                                    "Editor composite presentation target query failed");
    }
    return Result<rhi::PresentationTargetInfo>::Ok(targetInfoResult.Unwrap());
}

[[nodiscard]] auto BuildEditorCompositeOutputSet(const render_runtime::Instance* scene,
                                                 std::span<const render_runtime::ViewRequest> views,
                                                 const rhi::PresentationTargetInfo& targetInfo)
    -> Result<render::OutputSetDesc> {
    if (views.empty()) {
        return Result<render::OutputSetDesc>::Err(
            ErrorCode::InvalidData, "Editor composite viewport output extent must be non-zero",
            duct::ErrorSubsystem::Editor);
    }

    render::OutputSetDesc outputSet;
    const auto viewportColorFormat =
        ViewportController::BuildScenePreviewCreateOptions().viewportColorFormat;
    for (const auto& view : views) {
        const auto persistentOutput =
            scene != nullptr ? scene->GetPersistentOutput(view.outputId) : std::nullopt;
        outputSet.outputs.push_back(render::OutputDesc{
            .outputId = view.outputId,
            .surfaceId = render::SurfaceId{"editor.scene.viewport"},
            .kind = view.captureReflectionRadiance ? render::OutputKind::Capture
                                                   : render::OutputKind::ViewportTexture,
            .format = persistentOutput.has_value()     ? persistentOutput->format
                      : view.captureReflectionRadiance ? rhi::Format::R8G8B8A8_UNorm
                                                       : viewportColorFormat,
            .extent = view.extent,
            .extentPolicy = view.captureReflectionRadiance
                                ? render::ViewportExtentPolicy::Fixed
                                : render::ViewportExtentPolicy::SameFrameLayoutResolved,
        });
    }
    outputSet.outputs.push_back(render::OutputDesc{
        .outputId = render::OutputId{"editor.swapchain"},
        .surfaceId = render::SurfaceId{"application.window.swapchain"},
        .kind = render::OutputKind::Swapchain,
        .format = targetInfo.colorFormat,
        .extent =
            render::Extent2D{
                .width = targetInfo.width,
                .height = targetInfo.height,
            },
        .extentPolicy = render::ViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return Result<render::OutputSetDesc>::Ok(std::move(outputSet));
}

} // namespace render_path_detail

namespace {

constexpr std::uint32_t kEditorFramesInFlight = 2;

[[nodiscard]] auto BeginStartupGate(app::StartupGateWriter* writer,
                                    const app::StartupGateSpec& gate) -> Result<void> {
    if (writer == nullptr) {
        return Result<void>::Ok();
    }
    return writer->BeginGate(gate.id);
}

[[nodiscard]] auto CompleteStartupGate(app::StartupGateWriter* writer) -> Result<void> {
    if (writer == nullptr) {
        return Result<void>::Ok();
    }
    return writer->CompleteGate();
}

[[nodiscard]] auto SupplementalFaultStageName(imgui_backend::SupplementalFaultStage stage) noexcept
    -> const char* {
    using Stage = imgui_backend::SupplementalFaultStage;
    switch (stage) {
    case Stage::PlatformWindowCreate:
        return "platform-window-create";
    case Stage::PlatformWindowOperation:
        return "platform-window-operation";
    case Stage::PresentationTargetCreate:
        return "presentation-target-create";
    case Stage::Resize:
        return "resize";
    case Stage::Acquire:
        return "acquire";
    case Stage::Present:
        return "present";
    case Stage::Retirement:
        return "retirement";
    }
    return "unknown";
}

[[nodiscard]] auto ValidateEditorRenderContext(const app::EngineContext& context) -> Result<void> {
    if (!context.window) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing Window",
                                 duct::ErrorSubsystem::Editor);
    }
    auto renderDeviceResult = app::ValidateRenderDeviceContext(context);
    if (renderDeviceResult.IsErr()) {
        return renderDeviceResult;
    }
    if (!context.vfs || !context.assetRegistry || !context.resourceRegistry) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EngineContext is missing resource services",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!context.world || !context.sceneWorld || !context.computeWorldTransforms) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing scene services",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!context.jobSystem) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing JobSystem",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ToRenderRuntimeContext(app::EngineContext& context) -> render_runtime::Context {
    return render_runtime::Context{
        .rhiDevice = context.rhiDevice,
        .primaryPresentationTarget = context.primaryPresentationTarget,
        .gpuRuntime = context.gpuRuntime,
        .vfs = context.vfs,
        .assetRegistry = context.assetRegistry,
        .resourceRegistry = context.resourceRegistry,
        .world = context.world,
        .sceneWorld = context.sceneWorld,
        .computeWorldTransforms = context.computeWorldTransforms,
        .cameraSystem = context.cameraSystem,
        .jobSystem = context.jobSystem,
        .materialTextureReader = context.materialTextureReader,
    };
}

[[nodiscard]] auto BuildEditorCompositeSetupDesc(app::EngineContext& engine,
                                                 const render_runtime::Instance* scene)
    -> Result<render::SetupDesc> {
    auto targetInfo = ResolvePresentationTargetInfo(engine);
    if (targetInfo.IsErr()) {
        return Result<render::SetupDesc>::Err(std::move(targetInfo).TakeError());
    }
    const auto resolvedTarget = targetInfo.Unwrap();
    const std::array initialViews{render_runtime::ViewRequest{
        .outputId = ViewportController::OutputId(0),
        .extent = {.width = resolvedTarget.width, .height = resolvedTarget.height}}};
    auto outputSetResult = BuildEditorCompositeOutputSet(scene, initialViews, resolvedTarget);
    if (outputSetResult.IsErr()) {
        return Result<render::SetupDesc>::Err(std::move(outputSetResult).TakeError());
    }
    render::SetupDesc desc;
    desc.pipelineId = render_pipeline_forward::kRenderPipelineId;
    desc.outputSet = std::move(outputSetResult).Unwrap();
    desc.capabilityRequest.required = EditorCompositeCapabilities();
    desc.framesInFlight = render::FramesInFlightConfig{.maxFramesInFlight = kEditorFramesInFlight,
                                                       .cpuSubmitLead = 1};
    desc.backPressurePolicy = render::FrameBackPressurePolicy::WaitForRetirement;
    desc.ownerThreadPolicy = render::OwnerThreadAccessPolicy::SingleOwnerThread;
    desc.pacing =
        render::FramePacingPolicy{.maxQueuedPresents = 1, .ownsInterpolationAlpha = false};
    desc.setupName = "editor_scene_ui_composite_forward";
    return Result<render::SetupDesc>::Ok(std::move(desc));
}

[[nodiscard]] auto ValidateEditorCompositePhaseOrder() -> Result<void> {
    auto orderResult = render::BuildFrameParticipantOrder(render::FrameKind::SceneWithUiComposite);
    if (orderResult.IsErr()) {
        return Result<void>::Err(std::move(orderResult).TakeError());
    }
    const auto order = orderResult.Unwrap();
    if (order.size() != 3 || order[0] != render::FrameParticipant::UiLayoutPhase ||
        order[1] != render::FrameParticipant::SceneViewportPhase ||
        order[2] != render::FrameParticipant::UiDrawPhase) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor composite frame must use UiLayoutPhase -> SceneViewportPhase -> UiDrawPhase",
            duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

EditorRenderPath::EditorRenderPath() noexcept = default;
EditorRenderPath::~EditorRenderPath() = default;

auto EditorRenderPath::UpdateProjectRendering(const config::RenderingConfig& rendering)
    -> Result<void> {
    if (!impl_ || !impl_->scene)
        return Result<void>::Err(ErrorCode::NotInitialized, "Editor render path is not active",
                                 ErrorSubsystem::Editor);
    if (impl_->engineConfigPath.empty())
        return Result<void>::Err(ErrorCode::InvalidState, "No project engine configuration",
                                 ErrorSubsystem::Editor);
    DUCT_TRY(config::UpdateEngineConfigRenderingAtomic(impl_->engineConfigPath, rendering));
    impl_->scene->SetTemporalAntiAliasing(rendering.TemporalAntiAliasing());
    return Result<void>::Ok();
}

// ── Factory ──────────────────────────────────────────────────────────────────

auto EditorRenderPath::Create(app::RenderPathCreateContext createContext,
                              const EditorRenderPathDesc& desc)
    -> Result<std::unique_ptr<EditorRenderPath>> {
    auto& context = createContext.engine;
    if (desc.settings == nullptr) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            ErrorCode::InvalidData, "EditorRenderPath requires the bootstrap settings session",
            ErrorSubsystem::Editor);
    }
    const std::string shaderDir(createContext.shaderDirectory);
    auto* startupGates =
        createContext.startupGates.has_value() ? &*createContext.startupGates : nullptr;

    auto validateResult = ValidateEditorRenderContext(context);
    if (validateResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            std::move(validateResult).TakeError());
    }

    auto shaderGate = BeginStartupGate(startupGates, LoadShaderPackagesGate());
    if (shaderGate.IsErr()) {
        return duct::PropagateError(std::move(shaderGate).TakeError(),
                                    "EditorRenderPath shader-package startup gate");
    }
    auto shaderLibrary = shader::Library::LoadFromPackageRoot(shaderDir);
    if (shaderLibrary.IsErr()) {
        return duct::PropagateError(std::move(shaderLibrary).TakeError(),
                                    "EditorRenderPath shader library load failed");
    }
    auto shaderService = std::move(shaderLibrary).Unwrap();

    auto shaderComplete = CompleteStartupGate(startupGates);
    if (shaderComplete.IsErr()) {
        return duct::PropagateError(std::move(shaderComplete).TakeError(),
                                    "EditorRenderPath shader-package startup completion");
    }

    auto renderRuntimeGate = BeginStartupGate(startupGates, CreateRenderRuntimeGate());
    if (renderRuntimeGate.IsErr()) {
        return duct::PropagateError(std::move(renderRuntimeGate).TakeError(),
                                    "EditorRenderPath render-runtime startup gate");
    }

    auto sceneOptions = ViewportController::BuildScenePreviewCreateOptions();
    auto pipelineProvider = render_pipeline_forward_runtime::CreateForwardRuntimeProvider();
    render_runtime::PipelineRegistry pipelineRegistry;
    auto providerRegistration = pipelineRegistry.Register(std::move(pipelineProvider));
    if (providerRegistration.IsErr()) {
        return duct::PropagateError(std::move(providerRegistration).TakeError(),
                                    "EditorRenderPath forward provider registration");
    }

    auto setupDescResult = BuildEditorCompositeSetupDesc(context, nullptr);
    if (setupDescResult.IsErr()) {
        return duct::PropagateError(std::move(setupDescResult).TakeError(),
                                    "EditorRenderPath RenderSetup");
    }
    auto setupDesc = std::move(setupDescResult).Unwrap();
    auto setupValidation = render::ValidateSetupDesc(setupDesc, EditorCompositeCapabilities());
    if (setupValidation.IsErr()) {
        return duct::PropagateError(std::move(setupValidation).TakeError(),
                                    "EditorRenderPath RenderSetup validation");
    }
    auto setupReport = std::move(setupValidation).Unwrap();

    auto runtimeContext = ToRenderRuntimeContext(context);
    auto sceneResult = render_runtime::Instance::Create(render_runtime::CreateDesc{
        .context = runtimeContext,
        .shaderLibrary = shaderService,
        .options = sceneOptions,
        .pipelineId = render_pipeline_forward::kRenderPipelineId,
        .pipelineRegistry = &pipelineRegistry,
        .capabilities = setupReport.capabilities,
        .temporalAntiAliasing = createContext.rendering.TemporalAntiAliasing(),
    });
    if (sceneResult.IsErr()) {
        return duct::PropagateError(std::move(sceneResult).TakeError(), "EditorRenderPath scene");
    }

    auto phaseOrder = ValidateEditorCompositePhaseOrder();
    if (phaseOrder.IsErr()) {
        return duct::PropagateError(std::move(phaseOrder).TakeError(),
                                    "EditorRenderPath lifecycle phase guard");
    }

    auto scene = std::move(sceneResult).Unwrap();
    auto gridOverlay =
        render_overlays::AnalyticGridPass::Create(render_overlays::AnalyticGridPassCreateDesc{
            .device = context.rhiDevice,
            .shaderLibrary = &shaderService,
        });
    if (gridOverlay.IsErr()) {
        scene->Shutdown();
        return duct::PropagateError(std::move(gridOverlay).TakeError(),
                                    "EditorRenderPath analytic grid overlay");
    }
    auto gridOverlayPass = gridOverlay.Unwrap();
    auto selectionOutline = render_overlays::EditorSelectionOutlinePass::Create(
        render_overlays::EditorSelectionOutlinePassCreateDesc{
            .device = context.rhiDevice,
            .shaderLibrary = &shaderService,
        });
    if (selectionOutline.IsErr()) {
        gridOverlayPass->Shutdown();
        scene->Shutdown();
        return duct::PropagateError(std::move(selectionOutline).TakeError(),
                                    "EditorRenderPath selection outline");
    }
    auto selectionOutlinePass = selectionOutline.Unwrap();
    auto worldLines = render_overlays::WorldLinePass::Create(*context.rhiDevice, shaderService);
    if (worldLines.IsErr()) {
        selectionOutlinePass->Shutdown();
        gridOverlayPass->Shutdown();
        scene->Shutdown();
        return duct::PropagateError(std::move(worldLines).TakeError(),
                                    "EditorRenderPath volume bounds");
    }
    auto worldLinesPass = worldLines.Unwrap();
    auto overlayInstall = scene->ConfigureOverlayPasses(render::OverlaySetDesc{
        .passes =
            {
                render::OverlayPassDesc{
                    .id = "duct.editor.overlay.analytic_grid",
                    .readsSceneDepth = true,
                    .pass = gridOverlayPass,
                },
                render::OverlayPassDesc{
                    .id = "duct.editor.overlay.selection_outline",
                    .readsSceneDepth = true,
                    .pass = selectionOutlinePass,
                },
                render::OverlayPassDesc{
                    .id = "duct.editor.overlay.world_lines",
                    .readsSceneDepth = true,
                    .pass = worldLinesPass,
                },
            },
    });
    if (overlayInstall.IsErr()) {
        worldLinesPass->Shutdown();
        selectionOutlinePass->Shutdown();
        gridOverlayPass->Shutdown();
        scene->Shutdown();
        return duct::PropagateError(std::move(overlayInstall).TakeError(),
                                    "EditorRenderPath scene overlay install");
    }

    const auto createdViewport = scene->GetPersistentOutput(ViewportController::OutputId(0));
    const auto createdViewportFormat =
        createdViewport.has_value() ? createdViewport->format : rhi::Format::Undefined;
    if (createdViewportFormat != rhi::Format::Undefined &&
        createdViewportFormat != setupDesc.outputSet.outputs.front().format) {
        worldLinesPass->Shutdown();
        selectionOutlinePass->Shutdown();
        gridOverlayPass->Shutdown();
        scene->Shutdown();
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            ErrorCode::InvalidData,
            "EditorRenderPath created viewport format does not match the validated setup",
            duct::ErrorSubsystem::Editor);
    }

    auto path = std::make_unique<EditorRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->deviceGeneration = context.rhiDevice->QueueDeviceGeneration();
    DUCT_TRY_ASSIGN(path->impl_->lightingTrace, LightingBakeTrace::FromEnvironment());

    auto lifecycleResult = render::FrameLifecycle::Create(render::FrameLifecycleDesc{
        .framesInFlight = setupDesc.framesInFlight,
        .backPressurePolicy = setupDesc.backPressurePolicy,
        .ownerThreadPolicy = setupDesc.ownerThreadPolicy,
        .ownerToken = kEditorRenderOwner,
        .retirementWaiter = &path->impl_->retirementWaiter,
    });
    if (lifecycleResult.IsErr()) {
        return duct::PropagateError(std::move(lifecycleResult).TakeError(),
                                    "EditorRenderPath lifecycle");
    }

    path->impl_->shaderDir = shaderDir;
    path->impl_->thumbnailShaders = std::move(shaderService);
    path->impl_->scene = std::move(scene);
    if (context.project)
        path->impl_->engineConfigPath = context.project->engineConfigPath;
    path->impl_->gridOverlay = std::move(gridOverlayPass);
    path->impl_->worldLines = std::move(worldLinesPass);
    path->impl_->selectionOutline = std::move(selectionOutlinePass);
    path->impl_->uiHost = std::make_unique<ProductUiHost>();
    path->impl_->workbench = std::make_unique<Workbench>();
    path->impl_->setupDesc = std::move(setupDesc);
    path->impl_->lifecycle = std::move(lifecycleResult).Unwrap();

    auto bindLifecycle = path->impl_->scene->BindFrameLifecycle(*path->impl_->lifecycle);
    if (bindLifecycle.IsErr()) {
        return duct::PropagateError(std::move(bindLifecycle).TakeError(),
                                    "EditorRenderPath render runtime lifecycle binding");
    }

    auto renderRuntimeComplete = CompleteStartupGate(startupGates);
    if (renderRuntimeComplete.IsErr()) {
        return duct::PropagateError(std::move(renderRuntimeComplete).TakeError(),
                                    "EditorRenderPath render-runtime startup completion");
    }

    DUCT_TRY_ASSIGN(const auto presentation, context.rhiDevice->GetPresentationTargetInfo(
                                                 context.primaryPresentationTarget));
    const auto runningVSync = [](rhi::PresentMode mode) -> const char* {
        switch (mode) {
        case rhi::PresentMode::Immediate:
            return "off";
        case rhi::PresentMode::Fifo:
            return "on";
        case rhi::PresentMode::Mailbox:
            return "mailbox";
        case rhi::PresentMode::Adaptive:
            return "adaptive";
        }
        return "on";
    }(presentation.actualPresentMode);
    const auto startupVSyncRequest = createContext.rendering.vsync;
    auto workbenchResult = path->impl_->workbench->Initialize(
        context,
        {.consoleVisualReview = desc.consoleVisualReview,
         .sceneVisualReview = desc.sceneVisualReview,
         .assetBrowserVisualReview = desc.assetBrowserVisualReview,
         .settings = desc.settings,
         .projectRendering = {.current = std::move(createContext.rendering),
                              .runningBackend =
                                  context.rhiDevice->GetBackend() == rhi::Backend::D3D12
                                      ? config::RenderingBackend::D3D12
                                      : config::RenderingBackend::Vulkan,
                              .startupVSyncRequest = startupVSyncRequest,
                              .runningVSync = runningVSync,
                              .update =
                                  [owner = path.get()](const config::RenderingConfig& rendering) {
                                      return owner->UpdateProjectRendering(rendering);
                                  }},
         .startupTransaction = desc.startupTransaction},
        startupGates);
    if (workbenchResult.IsErr()) {
        return duct::PropagateError(std::move(workbenchResult).TakeError(),
                                    "EditorRenderPath workbench");
    }

    DUCT_LOG_INFO(kLogCategory, "Editor render path created");
    return Result<std::unique_ptr<EditorRenderPath>>::Ok(std::move(path));
}

// ── IRenderPath interface ────────────────────────────────────────────────────

auto EditorRenderPath::AttachWorld(const scene_renderer::RenderSceneWorldDesc& desc)
    -> Result<render::WorldId> {
    if (!impl_ || !impl_->scene) {
        return Result<render::WorldId>::Err(ErrorCode::NotInitialized,
                                            "Editor render path is not initialized",
                                            ErrorSubsystem::Editor);
    }
    return impl_->scene->AttachWorld(desc);
}

auto EditorRenderPath::DetachWorld(render::WorldId id) -> Result<void> {
    if (!impl_ || !impl_->scene) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Editor render path is not initialized",
                                 ErrorSubsystem::Editor);
    }
    return impl_->scene->DetachWorld(id);
}

auto EditorRenderPath::Name() const noexcept -> std::string_view {
    return "editor";
}

void EditorRenderPath::OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                                            std::uint32_t height) {
    (void)engine;
    impl_->scene->OnFramebufferResized(width, height);
    if (impl_->uiHost != nullptr) {
        auto resize = impl_->uiHost->HandleFramebufferResized(width, height);
        if (resize.IsErr()) {
            DUCT_LOG_ERROR(kLogCategory, "Editor resize state update failed: %s",
                           std::string(resize.GetError().Message()).c_str());
        }
    }
    // ImGui display size is updated automatically inside BeginFrame() via window
    // metrics queried from the platform::Window, so nothing else is needed here.
}

void EditorRenderPath::Shutdown(app::RenderPathShutdownContext context) {
    auto shutdownPolicy = ResolveWorkbenchShutdownPolicy(context.disposition);
    if (shutdownPolicy.IsErr()) {
        Fatal(kLogCategory.name,
              std::move(shutdownPolicy)
                  .TakeError()
                  .WithContext("Editor render path shutdown disposition failed"));
    }
    auto& engine = context.engine;
    const bool deviceLost = engine.rhiDevice != nullptr && engine.rhiDevice->IsDeviceLost();
    const bool frameLifecycleLost =
        impl_->lifecycle.has_value() &&
        impl_->lifecycle->State() == render::FrameLifecycleState::DeviceLost;
    if (deviceLost || frameLifecycleLost) {
        // Device-lost close: GPU completion can no longer be proven, so abandon the frame
        // bookkeeping instead of waiting for an idle lifecycle or requesting completion from a
        // lost device. AbandonDeviceLostFrames is only legal from DeviceLost, so a lost device
        // enters that state explicitly first.
        const std::uint32_t abandonedFrames =
            impl_->lifecycle.has_value() ? impl_->lifecycle->InFlightCount() : 0U;
        bool lifecycleLost = frameLifecycleLost;
        if (deviceLost && !lifecycleLost && impl_->lifecycle.has_value()) {
            auto terminal = impl_->lifecycle->NotifyDeviceLost(
                "Editor render path closed on a device that reported lost");
            if (terminal.IsErr()) {
                DUCT_LOG_WARN(kLogCategory,
                              "Editor device-lost shutdown could not enter DeviceLost: %s",
                              std::string(terminal.GetError().Message()).c_str());
            } else {
                lifecycleLost = true;
            }
        }
        if (lifecycleLost) {
            auto abandoned = impl_->lifecycle->AbandonDeviceLostFrames();
            if (abandoned.IsErr()) {
                DUCT_LOG_WARN(kLogCategory,
                              "Editor device-lost shutdown could not abandon frames: %s",
                              std::string(abandoned.GetError().Message()).c_str());
            }
        }
        DUCT_LOG_ERROR(kLogCategory,
                       "Editor render path closed without GPU retirement (device lost=%s, "
                       "lifecycle DeviceLost=%s); abandoned in-flight frames=%u",
                       deviceLost ? "yes" : "no", lifecycleLost ? "yes" : "no", abandonedFrames);
    }
    if (impl_->uiHost) {
        if (deviceLost || frameLifecycleLost) {
            auto discarded = impl_->uiHost->DiscardFramesForLostClose();
            if (discarded.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory,
                               "Editor Product UI Host lost-close frame discard failed: %s",
                               std::string(discarded.GetError().Message()).c_str());
            }
        } else {
            if (impl_->uiHost->HasFinalizedFrame()) {
                auto discarded = impl_->uiHost->DiscardFinalizedFrame();
                if (discarded.IsErr()) {
                    Fatal(kLogCategory.name,
                          std::move(discarded).TakeError().WithContext(
                              "Finalized UI frame discard during shutdown failed"));
                }
            }
            auto drained = impl_->DrainUiFramesForTransition(engine);
            if (drained.IsErr()) {
                Fatal(kLogCategory.name, std::move(drained).TakeError().WithContext(
                                             "UI frame drain during shutdown failed"));
            }
        }
    }
    // Workbench teardown resolves the explicit user-state commit/discard policy while the native
    // UI generation is still alive, but only after the GPU has drained.
    if (impl_->workbench) {
        impl_->workbench->Shutdown(engine, shutdownPolicy.Unwrap());
    }
    if (impl_->uiHost) {
        auto closed =
            impl_->thumbnails.ShutdownAfterDrain(*impl_->uiHost, deviceLost || frameLifecycleLost);
        if (closed.IsErr()) {
            Fatal(kLogCategory.name,
                  std::move(closed).TakeError().WithContext("Thumbnail shutdown failed"));
        }
    }
    if (impl_->uiHost) {
        if (impl_->uiHostRetirementSubscriberRegistered) {
            auto unregistered =
                impl_->lifecycle->UnregisterRetirementSubscriber(impl_->uiHost.get());
            if (unregistered.IsErr()) {
                Fatal(kLogCategory.name,
                      std::move(unregistered)
                          .TakeError()
                          .WithContext("UI retirement unsubscribe during shutdown failed"));
            }
            impl_->uiHostRetirementSubscriberRegistered = false;
        }
        auto shutdown = impl_->uiHost->ShutdownAfterDrain(engine);
        if (shutdown.IsErr()) {
            Fatal(kLogCategory.name,
                  std::move(shutdown).TakeError().WithContext("UI Host shutdown failed"));
        }
    }
    if (!deviceLost && engine.rhiDevice != nullptr && impl_->viewportSampler.IsValid()) {
        engine.rhiDevice->DestroySampler(impl_->viewportSampler);
        impl_->viewportSampler.Reset();
    }
    if (impl_->scene) {
        impl_->scene->Shutdown();
    }
    if (impl_->gridOverlay) {
        impl_->gridOverlay->Shutdown();
        impl_->gridOverlay.reset();
    }
    if (impl_->worldLines) {
        impl_->worldLines->Shutdown();
        impl_->worldLines.reset();
    }
    if (impl_->selectionOutline) {
        impl_->selectionOutline->Shutdown();
        impl_->selectionOutline.reset();
    }
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    impl_->activeSnapshot.reset();
    impl_->retirementWaiter.Reset();
    impl_->uiHost.reset();
    impl_->workbench.reset();
    impl_->scene.reset();

    DUCT_LOG_INFO(kLogCategory, "Editor render path destroyed");
}

auto EditorRenderPath::OnCloseRequested(app::EngineContext& engine, app::CloseRequestOrigin origin)
    -> Result<app::CloseDecision> {
    if (!impl_ || !impl_->workbench) {
        return Result<app::CloseDecision>::Err(ErrorCode::InvalidData,
                                               "EditorRenderPath close requested before workbench",
                                               duct::ErrorSubsystem::Editor);
    }
    return impl_->workbench->OnCloseRequested(engine, origin);
}

bool EditorRenderPath::OwnsSupplementalWindow(platform::WindowId window) const noexcept {
    return impl_ != nullptr && impl_->uiHost != nullptr &&
           impl_->uiHost->OwnsSupplementalWindow(window);
}

auto EditorRenderPath::CollectPresentationTargets(app::EngineContext& engine)
    -> Result<std::vector<rhi::PresentationTargetHandle>> {
    (void)engine;
    if (impl_ == nullptr || impl_->uiHost == nullptr) {
        return Result<std::vector<rhi::PresentationTargetHandle>>::Err(
            ErrorCode::NotInitialized,
            "Editor supplemental presentation collection requires an initialized Product UI Host",
            ErrorSubsystem::Editor);
    }
    if (!impl_->uiHost->IsMultiViewportRequired()) {
        return Result<std::vector<rhi::PresentationTargetHandle>>::Ok({});
    }
    return impl_->uiHost->CollectSupplementalTargets();
}

auto EditorRenderPath::OnSupplementalFrameOutcome(app::EngineContext& engine,
                                                  const app::SupplementalFrameOutcome& result)
    -> Result<void> {
    (void)engine;
    if (impl_ == nullptr || impl_->uiHost == nullptr) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "Editor supplemental presentation report requires an initialized Product UI Host",
            ErrorSubsystem::Editor);
    }
    if (!impl_->uiHost->IsMultiViewportRequired()) {
        return Result<void>::Ok();
    }

    imgui_backend::SupplementalFrameReportView report;
    if (const auto* inactive = std::get_if<app::SupplementalFrameInactive>(&result)) {
        report.unavailable = inactive->unavailable;
        report.failedAcquires = inactive->failedAcquires;
        report.submitted = false;
    } else if (const auto* submitted = std::get_if<app::SupplementalFrameSubmitted>(&result)) {
        report.progress = submitted->progress;
        report.unavailable = submitted->unavailable;
        report.failedAcquires = submitted->failedAcquires;
        report.outcomes = submitted->outcomes;
        report.submitted = true;
    } else {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor supplemental presentation result is invalid",
                                 ErrorSubsystem::Editor);
    }

    auto processed = impl_->uiHost->ProcessSupplementalFrameReport(report);
    if (processed.IsErr()) {
        return processed;
    }
    auto faults = impl_->uiHost->TakeSupplementalFaults();
    if (faults.IsErr()) {
        return Result<void>::Err(std::move(faults).TakeError());
    }
    for (const auto& fault : faults.Unwrap()) {
        DUCT_LOG_ERROR(kLogCategory, "Recoverable auxiliary presentation fault (%s): %s",
                       SupplementalFaultStageName(fault.stage),
                       std::string(fault.failure.Message()).c_str());
    }
    return Result<void>::Ok();
}

auto EditorRenderPath::ServiceSupplementalRetirements(app::EngineContext& engine) -> Result<void> {
    (void)engine;
    if (impl_ == nullptr || impl_->uiHost == nullptr) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "Editor supplemental retirement service requires an initialized Product UI Host",
            ErrorSubsystem::Editor);
    }
    if (!impl_->uiHost->IsMultiViewportRequired()) {
        return Result<void>::Ok();
    }
    auto serviced = impl_->uiHost->ServiceSupplementalRetirements(
        rhi::PresentationRetirementServiceMode::AllowPresentQueueDrain);
    if (serviced.IsErr()) {
        return serviced;
    }
    auto faults = impl_->uiHost->TakeSupplementalFaults();
    if (faults.IsErr()) {
        return Result<void>::Err(std::move(faults).TakeError());
    }
    for (const auto& fault : faults.Unwrap()) {
        DUCT_LOG_ERROR(kLogCategory, "Auxiliary presentation retirement fault (%s): %s",
                       SupplementalFaultStageName(fault.stage),
                       std::string(fault.failure.Message()).c_str());
    }
    return Result<void>::Ok();
}

auto EditorRenderPath::HandleEvent(app::EngineContext& engine, const platform::Event& event)
    -> Result<app::EventDisposition> {
    using ET = platform::EventType;
    using ER = app::EventDisposition;

    if (impl_->uiHost == nullptr) {
        return Result<ER>::Ok(ER::PassThrough);
    }
    if (event.type == ET::WindowDisplayScaleChanged && engine.window != nullptr &&
        event.windowId == engine.window->Id()) {
        impl_->pendingPrimaryDisplayScale = event.data.windowDisplayScale.scale;
    }
    const bool input = event.type == ET::KeyDown || event.type == ET::KeyUp ||
                       event.type == ET::TextInput || event.type == ET::MouseMove ||
                       event.type == ET::MouseButtonDown || event.type == ET::MouseButtonUp ||
                       event.type == ET::MouseWheel;
    WorkbenchInputResult routed{ER::Consumed, false};
    if (!input || !impl_->uiHost->InteractionFrozen()) {
        DUCT_TRY_ASSIGN(routed, impl_->workbench->HandleEvent(engine, event));
    }
    DUCT_TRY_ASSIGN(const auto uiEvent, impl_->uiHost->ProcessEvent(event, routed.deliverToUi));
    if (input && uiEvent.interactionFrozen)
        return Result<ER>::Ok(ER::Consumed);
    return Result<ER>::Ok(routed.disposition);
}

} // namespace duct::editor
