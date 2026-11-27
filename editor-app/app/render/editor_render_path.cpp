#include "editor_render_path.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor_asset_thumbnails.h"
#include "editor_lighting_bake_trace.h"
#include "editor_thumbnail_preview.h"
#include "engine/core/error/assert.h"
#include "engine/core/profiler/profiler.h"

#include "editor-app/app/bootstrap/editor_startup_gates.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor_memory_sampling.h"
#include "editor_product_ui_host.h"
#include "editor_ui_scale_policy.h"

#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/memory_sampling.h"
#include "engine/application/prepared_render_frame_cleanup.h"
#include "engine/application/render_frame_resource_binding.h"
#include "engine/application/rhi_frame_retirement_waiter.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/overlays/world_line_overlay.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_widgets/duct_feedback.h"
#include "engine/ui/editor_widgets/duct_pane_tab_style.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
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

namespace {
constexpr log::Category kLogCategory{"EditorRenderPath"};
constexpr render::OwnerThreadToken kEditorRenderOwner{1};
constexpr std::uint32_t kEditorFramesInFlight = 2;
constexpr auto kMemorySampleInterval = std::chrono::seconds(1);

// The thumbnail output traverses Forward's unit-exposure ACES fit before entering the UI atlas.
[[nodiscard]] auto ThumbnailSceneClear(math::float4 displayColor) noexcept -> rhi::ClearColor {
    const auto canvasColor = dgui::PackColor(displayColor);
    const auto channel = [canvasColor](std::uint32_t shift) {
        // Invert the quadratic rational fit in shaders/src/postprocess/tonemap.frag.hlsl. DGUI
        // consumes packed linear values; match its 8-bit quantization before the display transform.
        const float target = static_cast<float>((canvasColor >> shift) & 0xFFU) / 255.0F;
        const float a = 2.51F - 2.43F * target;
        const float b = 0.03F - 0.59F * target;
        return (-b + std::sqrt(b * b + 4.F * a * 0.14F * target)) / (2.F * a);
    };
    return {channel(0), channel(8), channel(16), 1.0F};
}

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

[[nodiscard]] auto EditorCompositeCapabilities() -> std::vector<render::Capability> {
    return {
        render::Capability::SwapchainOutput,  render::Capability::ViewportTextureOutput,
        render::Capability::OffscreenOutput,  render::Capability::CaptureOutput,
        render::Capability::UiCompositeFrame, render::Capability::FrameGraphBuild,
    };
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

[[nodiscard]] auto ApplyEditorWindowSizePolicy(platform::Window& window,
                                               ui_runtime::UserScale scaleChoice) -> Result<void> {
    DUCT_TRY_ASSIGN(const auto constraints, ResolveEditorWindowSizeConstraints(scaleChoice));
    DUCT_TRY(window.SetSizeConstraints(constraints));
    DUCT_TRY_ASSIGN(auto placement, window.GetPlacement());
    if (placement.maximized || (placement.width >= constraints.minimumWidth &&
                                placement.height >= constraints.minimumHeight)) {
        return Result<void>::Ok();
    }

    placement.width = std::max(placement.width, constraints.minimumWidth);
    placement.height = std::max(placement.height, constraints.minimumHeight);
    return window.SetPlacement(placement);
}

} // namespace

// ── Impl ────────────────────────────────────────────────────────────────────

struct EditorRenderPath::Impl {
    std::string shaderDir;

    // Destruction runs in reverse declaration order: the frame lifecycle must outlive every
    // borrower (scene, uiHost, workbench), and the retirement waiter must outlive the lifecycle
    // it serves. Keep both ahead of all borrowers.
    app::RhiFrameRetirementWaiter retirementWaiter;
    std::optional<render::FrameLifecycle> lifecycle;

    std::unique_ptr<render_runtime::Instance> scene;
    std::filesystem::path engineConfigPath;
    std::unique_ptr<ProductUiHost> uiHost;
    AssetThumbnails thumbnails;
    std::optional<shader::Library> thumbnailShaders;
    std::optional<render_runtime::ViewRequest> thumbnailView;
    std::optional<ui_runtime::UserScale> windowSizeScaleChoice;
    bool uiHostRetirementSubscriberRegistered = false;
    render::SetupDesc setupDesc;
    std::optional<render::FrameToken> activeToken;
    std::optional<app::FrameResourceContext> activeFrameResource;
    std::optional<render::FrameSnapshot> activeSnapshot;
    std::vector<render_runtime::CubeCaptureView> lightingCaptureViews;
    LightingBakeTrace lightingTrace;
    LightingPreview lightingPreview;
    IrradiancePreview irradiancePreview;
    render::FrameContext frameContext;
    render::FrameSerial activeSerial{};
    bool renderFramePreparationActive = false;
    std::optional<ViewportSize> fallbackViewportSize;
    std::shared_ptr<render_overlays::AnalyticGridPass> gridOverlay;
    std::shared_ptr<render_overlays::WorldLinePass> worldLines;
    std::shared_ptr<render_overlays::EditorSelectionOutlinePass> selectionOutline;

    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;
    std::chrono::steady_clock::time_point nextMemorySampleTime{};

    // Submits one editor-owned memory sample at most once per second on the render owner thread.
    // Groups with no reachable owner stay empty so the sampler records unavailable instead of a
    // fabricated zero; a failed services lookup only degrades the command-stack group and never
    // fails the frame.
    void SubmitMemorySampleIfDue(app::EngineContext& engine) {
        auto* sampler = engine.memorySampler;
        if (sampler == nullptr || !sampler->Enabled()) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now < nextMemorySampleTime) {
            return;
        }
        nextMemorySampleTime = now + kMemorySampleInterval;

        EditorMemorySampleSources sources;
        if (engine.rhiDevice != nullptr) {
            sources.deviceLost = engine.rhiDevice->IsDeviceLost();
        }
        if (workbench != nullptr) {
            auto services = workbench->Services();
            if (services.IsOk()) {
                const auto* editContext = services.Unwrap().editContext;
                if (editContext != nullptr) {
                    sources.commandStack = &editContext->commandStack;
                }
            }
        }
        sources.resourceRegistry = engine.resourceRegistry;
        sources.jobSystem = engine.jobSystem;
        if (lifecycle.has_value()) {
            sources.lifecycleDiagnostics = &lifecycle->Diagnostics();
        }
        std::optional<render_runtime::FrameDiagnostics> frameDiagnostics;
        if (scene != nullptr) {
            frameDiagnostics = scene->GetFrameDiagnostics();
        }
        if (frameDiagnostics.has_value()) {
            sources.frameDiagnostics = &*frameDiagnostics;
        }

        app::memory_sampling::Sample sample;
        FillEditorMemorySample(sources, sample);
        sampler->Submit(sample);
    }

    // E3 — Viewport panel: the offscreen ViewportColor (tonemapped LDR) is
    // registered with the UI backend as a stable texture handle and drawn via
    // the DGUI viewport surface. The panel's observed content size is applied before the
    // scene preview pipeline begins the next frame.
    rhi::SamplerHandle viewportSampler{};
    std::array<ui_runtime::UiTextureHandle, kViewportSlotCount> viewportTextures{};
    std::vector<render_runtime::ViewRequest> renderViews;
    std::unique_ptr<Workbench> workbench;
    rhi::ClearColor previewClearColor = ViewportController::BuildPreviewClearColor();
    render_runtime::EnvironmentOverride previewEnvironment =
        ViewportController::BuildPreviewEnvironmentOverride();
    std::optional<Error> recoverableFrameFailure;
    std::optional<std::string> pendingUiFrameErrorBanner;
    bool uiFrameErrorBannerDrawnThisFrame = false;
    std::optional<float> pendingPrimaryDisplayScale;

    void RecordRecoverableUiFrameFailure(Error failure) {
        pendingUiFrameErrorBanner = FormatError(failure);
        recoverableFrameFailure = std::move(failure);
        uiFrameErrorBannerDrawnThisFrame = false;
    }

    [[nodiscard]] auto DrawUiFrameErrorPresentation(platform::Window& window,
                                                    UiFrameSession& session) -> Result<void> {
        if (!pendingUiFrameErrorBanner.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Editor UI error presentation requires a diagnostic",
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(auto frameRef, session.ActiveDguiFrame());
        auto& frame = frameRef.get();
        DUCT_TRY_ASSIGN(auto logicalSize, window.GetLogicalSize());
        const float width = static_cast<float>(logicalSize.first);
        const float height = static_cast<float>(logicalSize.second);
        if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.0F || height <= 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor UI error presentation requires a visible window",
                                     ErrorSubsystem::Editor);
        }

        const auto& theme = uiHost->UiRuntime().ThemeStore();
        DUCT_TRY_ASSIGN(auto canvasColor,
                        ui_theme::TryColor(theme, ui_theme::ColorRole::SurfaceCanvas));
        DUCT_TRY_ASSIGN(auto root,
                        dgui::WindowScope::Begin(
                            frame, {.stableId = "duct.editor.ui_frame_error",
                                    .title = "Editor UI Frame Error",
                                    .placement = dgui::WindowPlacement::MainViewportOverlay,
                                    .overlayHeight = height,
                                    .noSavedState = true,
                                    .noBackground = true,
                                    .noTitleBar = true,
                                    .noCollapse = true,
                                    .noResize = true,
                                    .noMove = true,
                                    .noBringToFront = true,
                                    .noNavigation = true,
                                    .noScrollbar = true,
                                    .noScrollWithMouse = true,
                                    .noWindowPadding = true,
                                    .noWindowBorder = true}));
        DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
        DUCT_TRY(canvas.AddRectFilled({0.0F, 0.0F}, {width, height}, dgui::PackColor(canvasColor)));

        const float margin = std::clamp(width * 0.04F, 8.0F, 24.0F);
        const float top = std::clamp(height * 0.12F, 8.0F, 96.0F);
        const dgui::Rect banner{
            .min = {margin, top},
            .max = {std::max(margin, width - margin),
                    std::max(top, std::min(height - margin, top + 190.0F))},
        };
        DUCT_TRY(editor_widgets::FeedbackBanner(frame.Context(), canvas,
                                                {.id = {.value = "editor.ui_frame_error.banner"},
                                                 .rect = banner,
                                                 .diagnostic = *pendingUiFrameErrorBanner}));
        return root.End();
    }

    // Lazily initialise the ImGui backend on the first Tick().
    // The frame slot is only needed later when updating per-frame descriptors.
    //
    // Takes the per-frame EngineContext by reference rather than caching one: the
    // EngineContext handed to Create() is a local in Application::Create() and is
    // gone by the time the first frame runs.  The game loop passes a fresh, valid
    // EngineContext into Tick() each frame, so we use that.
    [[nodiscard]] auto EnsureViewportSampler(app::EngineContext& engine) -> Result<void> {
        if (viewportSampler.IsValid()) {
            return Result<void>::Ok();
        }
        rhi::SamplerDesc samplerDesc;
        samplerDesc.minFilter = rhi::FilterMode::Linear;
        samplerDesc.magFilter = rhi::FilterMode::Linear;
        samplerDesc.mipFilter = rhi::FilterMode::Nearest;
        samplerDesc.addressU = rhi::AddressMode::ClampToEdge;
        samplerDesc.addressV = rhi::AddressMode::ClampToEdge;
        samplerDesc.addressW = rhi::AddressMode::ClampToEdge;
        samplerDesc.debugName = "editor_viewport_sampler";
        auto samplerResult = engine.rhiDevice->CreateSampler(samplerDesc);
        if (samplerResult.IsErr()) {
            return duct::PropagateError(std::move(samplerResult).TakeError(),
                                        "EditorRenderPath viewport sampler");
        }
        viewportSampler = samplerResult.Unwrap();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto EnsureProductUiHostInitialized(app::EngineContext& engine) -> Result<void> {
        if (uiHost == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorRenderPath has no Product UI Host",
                                     duct::ErrorSubsystem::Editor);
        }
        if (uiHost->IsInitialized()) {
            auto sampler = EnsureViewportSampler(engine);
            if (sampler.IsErr()) {
                return sampler;
            }
            return EnsureUiHostRetirementSubscription();
        }
        if (workbench == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorRenderPath has no workbench for initial UI scale",
                                     duct::ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(const auto scaleChoice, workbench->UiScale());
        DUCT_TRY_ASSIGN(const float initialUserScale,
                        ui_runtime::ResolveUserScaleMultiplier(scaleChoice));
        if (engine.window == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorRenderPath has no window for initial UI scale",
                                     duct::ErrorSubsystem::Editor);
        }
        DUCT_TRY(ApplyEditorWindowSizePolicy(*engine.window, scaleChoice));
        windowSizeScaleChoice = scaleChoice;
        auto hostDesc =
            BuildProductUiHostDesc(shaderDir, setupDesc.framesInFlight.maxFramesInFlight);
        hostDesc.initialUserScale = initialUserScale;
        auto initialized = uiHost->Initialize(engine, hostDesc);
        if (initialized.IsErr()) {
            return initialized;
        }

        auto sampler = EnsureViewportSampler(engine);
        if (sampler.IsErr()) {
            auto shutdown = uiHost->ShutdownAfterDrain(engine);
            if (shutdown.IsErr()) {
                auto error = std::move(sampler).TakeError();
                error = std::move(error).WithRelated(
                    std::move(shutdown).TakeError().WithContext("Product UI Host shutdown failed"));
                return Result<void>::Err(std::move(error));
            }
            return sampler;
        }

        auto subscriber = EnsureUiHostRetirementSubscription();
        if (subscriber.IsErr()) {
            return subscriber;
        }

        DUCT_LOG_INFO(kLogCategory, "Editor Product UI Host initialized (%u frames in flight)",
                      setupDesc.framesInFlight.maxFramesInFlight);

        return Result<void>::Ok();
    }

    [[nodiscard]] auto EnsureUiHostRetirementSubscription() -> Result<void> {
        if (uiHost == nullptr || !uiHost->IsInitialized() || !lifecycle.has_value()) {
            return Result<void>::Err(
                ErrorCode::NotInitialized,
                "EditorRenderPath requires an initialized Product UI Host and render lifecycle",
                duct::ErrorSubsystem::Editor);
        }
        if (uiHostRetirementSubscriberRegistered) {
            return Result<void>::Ok();
        }
        auto registered = lifecycle->RegisterRetirementSubscriber(uiHost.get());
        if (registered.IsErr()) {
            return duct::PropagateError(std::move(registered).TakeError(),
                                        "EditorRenderPath UI retirement subscription");
        }
        uiHostRetirementSubscriberRegistered = true;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto DrainUiFramesForTransition(app::EngineContext& engine) -> Result<void> {
        if (!lifecycle.has_value() || lifecycle->State() != render::FrameLifecycleState::Idle) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "EditorRenderPath UI transition requires an idle render lifecycle",
                duct::ErrorSubsystem::Editor);
        }
        if (uiHost == nullptr || uiHost->HasFinalizedFrame()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "EditorRenderPath UI transition requires no finalized UI frame",
                duct::ErrorSubsystem::Editor);
        }
        if (engine.rhiDevice == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorRenderPath UI transition requires an RHI device",
                                     duct::ErrorSubsystem::Editor);
        }
        retirementWaiter.SetDevice(engine.rhiDevice);
        return lifecycle->DrainInFlightFrames();
    }

    [[nodiscard]] auto PrepareUiTransitionsBeforeRenderFrame(app::EngineContext& engine)
        -> Result<void> {
        if (uiHost == nullptr || uiHost->State() == UiHostState::Cold ||
            uiHost->State() == UiHostState::Destroyed) {
            return Result<void>::Ok();
        }
        if (workbench == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorRenderPath has no workbench for UI scale",
                                     duct::ErrorSubsystem::Editor);
        }
        for (std::size_t slot = workbench->ViewportViewCount(); slot < viewportTextures.size();
             ++slot) {
            if (viewportTextures[slot].IsValid()) {
                DUCT_TRY(uiHost->RequestUnregisterTexture(viewportTextures[slot]));
                viewportTextures[slot] = {};
            }
        }
        DUCT_TRY_ASSIGN(const auto scaleChoice, workbench->UiScale());
        DUCT_TRY_ASSIGN(const float userScale, ui_runtime::ResolveUserScaleMultiplier(scaleChoice));

        const bool rebuildPending = uiHost->State() == UiHostState::RebuildPending;
        bool scaleChanged = rebuildPending;
        std::optional<float> notifiedDisplayScale;
        if (!rebuildPending) {
            notifiedDisplayScale = pendingPrimaryDisplayScale;
            pendingPrimaryDisplayScale.reset();
            DUCT_TRY_ASSIGN(scaleChanged,
                            uiHost->WouldScaleChange(userScale, notifiedDisplayScale));
        }
        if (scaleChanged) {
            if (!rebuildPending) {
                auto requested =
                    uiHost->RequestScaleRebuild(*engine.window, userScale, notifiedDisplayScale);
                if (requested.IsErr()) {
                    return duct::PropagateError(std::move(requested).TakeError(),
                                                "EditorRenderPath UI scale rebuild request");
                }
            }
            if (!windowSizeScaleChoice.has_value() || *windowSizeScaleChoice != scaleChoice) {
                DUCT_TRY(ApplyEditorWindowSizePolicy(*engine.window, scaleChoice));
                windowSizeScaleChoice = scaleChoice;
            }
            auto drained = DrainUiFramesForTransition(engine);
            if (drained.IsErr()) {
                return duct::PropagateError(std::move(drained).TakeError(),
                                            "EditorRenderPath DPI drain");
            }
            auto rebuilt = uiHost->RebuildAfterDrain(engine);
            if (rebuilt.IsErr()) {
                return duct::PropagateError(std::move(rebuilt).TakeError(),
                                            "EditorRenderPath DPI rebuild");
            }
            if (viewportSampler.IsValid()) {
                engine.rhiDevice->DestroySampler(viewportSampler);
                viewportSampler.Reset();
            }
            viewportTextures = {};
            DUCT_TRY(thumbnails.RegisterUiTexture(*uiHost));
            auto sampler = EnsureViewportSampler(engine);
            if (sampler.IsErr()) {
                return duct::PropagateError(std::move(sampler).TakeError(),
                                            "EditorRenderPath DPI sampler");
            }
            return Result<void>::Ok();
        }

        return Result<void>::Ok();
    }

    // Register the ViewportColor texture as a stable UiTextureId the first time it
    // becomes valid (after the scene path's first Tick has created it). The id is
    // stable across resizes; the descriptor is refreshed per frame slot in
    // BuildFrameGraph via UpdateTexture, which is in-flight safe.
    [[nodiscard]] auto EnsureViewportTexturesRegistered(std::size_t viewCount) -> Result<void> {
        for (std::size_t slot = 0; slot < viewCount; ++slot) {
            if (viewportTextures[slot].IsValid())
                continue;
            const auto persistentOutput =
                scene->GetPersistentOutput(ViewportController::OutputId(slot));
            if (!persistentOutput.has_value() || !persistentOutput->texture.IsValid()) {
                // Not yet created (no frame rendered). Not an error — try next frame.
                continue;
            }
            auto idResult = uiHost->RegisterTexture(persistentOutput->texture, viewportSampler);
            if (idResult.IsErr()) {
                return duct::PropagateError(std::move(idResult).TakeError(),
                                            "EditorRenderPath viewport texture register");
            }
            viewportTextures[slot] = idResult.Unwrap();
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto BeginSceneFrameAfterLayout(app::EngineContext& engine) -> Result<void> {
        if (!renderFramePreparationActive || activeToken.has_value() ||
            !fallbackViewportSize.has_value()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "EditorRenderPath scene frame requires active same-frame UI layout preparation",
                duct::ErrorSubsystem::Editor);
        }
        auto targetInfo = ResolvePresentationTargetInfo(engine);
        if (targetInfo.IsErr()) {
            return Result<void>::Err(std::move(targetInfo).TakeError());
        }
        auto requestedViews = renderViews;
        if (thumbnailView)
            requestedViews.push_back(*thumbnailView);
        for (const auto& view : lightingCaptureViews)
            requestedViews.push_back(view.request);
        auto outputSet =
            BuildEditorCompositeOutputSet(scene.get(), requestedViews, targetInfo.Unwrap());
        if (outputSet.IsErr()) {
            return Result<void>::Err(std::move(outputSet).TakeError());
        }
        for (auto& output : outputSet.Unwrap().outputs)
            if (output.outputId == ThumbnailPreview::OutputId()) {
                output.kind = render::OutputKind::Offscreen;
                output.surfaceId = {};
                output.extentPolicy = render::ViewportExtentPolicy::Fixed;
            }
        setupDesc.outputSet = std::move(outputSet).Unwrap();
        auto validation = render::ValidateSetupDesc(setupDesc, EditorCompositeCapabilities());
        if (validation.IsErr()) {
            return duct::PropagateError(std::move(validation).TakeError(),
                                        "EditorRenderPath per-frame RenderSetup validation");
        }

        auto token = lifecycle->BeginFrame(render::FrameBeginDesc{
            .kind = render::FrameKind::SceneWithUiComposite,
            .ownerToken = kEditorRenderOwner,
            .outputSet = setupDesc.outputSet,
        });
        if (token.IsErr()) {
            return Result<void>::Err(std::move(token).TakeError());
        }
        activeToken = std::move(token).Unwrap();
        auto serial = activeToken->GetFrameSerial();
        if (serial.IsErr()) {
            return Result<void>::Err(std::move(serial).TakeError());
        }
        activeSerial = serial.Unwrap();
        auto snapshot = render::CreateFrameSnapshot(render::FrameKind::SceneWithUiComposite,
                                                    activeSerial, setupDesc.outputSet, 0.0, 0.0);
        if (snapshot.IsErr()) {
            return duct::PropagateError(std::move(snapshot).TakeError(),
                                        "EditorRenderPath frame snapshot creation failed");
        }
        activeSnapshot = std::move(snapshot).Unwrap();
        auto pipelineBegin = scene->BeginFrame(*activeSnapshot, *activeToken);
        if (pipelineBegin.IsErr()) {
            return duct::PropagateError(std::move(pipelineBegin).TakeError(),
                                        "EditorRenderPath forward BeginFrame failed");
        }
        fallbackViewportSize.reset();
        return Result<void>::Ok();
    }
};

// ── Lifecycle ────────────────────────────────────────────────────────────────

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

auto EditorRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    DUCT_PROFILE_SCOPE("Editor tick", duct::profiler::Owner::Editor);
    if (impl_->lightingTrace.Enabled() && engine.applicationControl)
        DUCT_TRY(impl_->lightingTrace.Observe(engine.applicationControl->GetFrameTiming(),
                                              engine.applicationControl->GetGpuFrameTiming(),
                                              engine.applicationControl->GetCpuScopeTiming()));
    if (impl_->workbench)
        if (auto* lighting = impl_->workbench->Domain().Lighting())
            DUCT_TRY(lighting->RecordFrameTiming(engine.applicationControl
                                                     ? engine.applicationControl->GetFrameTiming()
                                                     : std::nullopt));
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorRenderPath Tick: scene missing",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!impl_->renderFramePreparationActive || !impl_->fallbackViewportSize.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorRenderPath Tick requires BeginRenderFrame layout preparation",
            duct::ErrorSubsystem::Editor);
    }

    // 1. Lazily initialize the Product UI Host.
    //    Uses the per-frame EngineContext — never a cached pointer (the Create()
    //    context is a local that no longer exists by the first frame).
    auto initResult = impl_->EnsureProductUiHostInitialized(engine);
    if (initResult.IsErr()) {
        return initResult;
    }
    DUCT_TRY(impl_->workbench->SynchronizePlaySession(engine));

    // Compute deltaSeconds once with a steady clock. Used for both the fly-camera
    // movement integration (Workbench) and the ImGui frame (requires > 0).
    const auto now = std::chrono::steady_clock::now();
    float dt = 1.0F / 60.0F;
    if (impl_->haveLastTime) {
        dt = std::chrono::duration<float>(now - impl_->lastTime).count();
        if (dt <= 0.0F) {
            dt = 1.0F / 60.0F;
        }
    }
    impl_->lastTime = now;
    impl_->haveLastTime = true;

    auto begun = [&] {
        DUCT_PROFILE_SCOPE("UI begin", duct::profiler::Owner::Editor);
        return impl_->uiHost->BeginFrame(
            *engine.window, dt, [&](const imgui_backend::InputEvent& source) {
                return impl_->workbench->PrepareInputEvent(engine, source);
            });
    }();
    if (begun.IsErr()) {
        auto error = std::move(begun).TakeError();
        auto aborted = impl_->workbench->AbortFrame(engine);
        if (aborted.IsErr())
            error = std::move(error).WithRelated(std::move(aborted).TakeError());
        return Result<void>::Err(std::move(error));
    }
    auto uiSession = std::move(begun).Unwrap();
    bool workbenchFrameActive = false;
    const bool drawingErrorPresentation = impl_->pendingUiFrameErrorBanner.has_value();

    // An error presentation frame skips the semantic frame and with it the gate resolution below:
    // the workbench keeps the capture gate resolved by the last semantic frame, not refreshed by
    // the error frame.
    auto semanticResult = drawingErrorPresentation
                              ? impl_->DrawUiFrameErrorPresentation(*engine.window, uiSession)
                              : [&]() -> Result<void> {
        // Frame capture facts guide continuous navigation; discrete shortcuts use receipts.
        auto captureState = impl_->uiHost->InputCaptureState();
        if (captureState.IsErr()) {
            return Result<void>::Err(std::move(captureState).TakeError());
        }
        impl_->workbench->SetInputCaptureState(InputCaptureState{
            .imguiInitialized = impl_->uiHost->IsInitialized(),
            .wantCaptureKeyboard = captureState.Unwrap().wantCaptureKeyboard,
            .wantTextInput = captureState.Unwrap().wantTextInput,
        });

        WorkbenchFrameDesc frameDesc;
        frameDesc.scale = impl_->uiHost->ScaleEnvironment();
        auto dguiFrame = uiSession.ActiveDguiFrame();
        if (dguiFrame.IsErr()) {
            return Result<void>::Err(std::move(dguiFrame).TakeError());
        }
        DUCT_TRY_ASSIGN(const auto paneTabStyle,
                        editor_widgets::ResolvePaneTabStyle(dguiFrame.Unwrap().get().Context()));
        DUCT_TRY(impl_->workbench->LoadWorkspaceIfNeeded(*engine.window, paneTabStyle.tabHeight));
        frameDesc.dguiFrame = &dguiFrame.Unwrap().get();
        frameDesc.theme = &impl_->uiHost->UiRuntime().ThemeStore();
        frameDesc.scenePreview = impl_->scene.get();
        frameDesc.deltaSeconds = dt;
        DUCT_TRY(impl_->workbench->BeginFrame(engine, frameDesc));
        workbenchFrameActive = true;
        DUCT_TRY(impl_->workbench->Domain().EnsureLighting(
            engine, *impl_->scene, *impl_->thumbnailShaders, impl_->previewEnvironment));
        impl_->SubmitMemorySampleIfDue(engine);

        if (impl_->gridOverlay) {
            auto gridConfig = impl_->workbench->BuildAnalyticGridOverlayConfigs();
            if (gridConfig.IsErr()) {
                return duct::PropagateError(std::move(gridConfig).TakeError(),
                                            "EditorRenderPath analytic grid config");
            }
            gridConfig.Unwrap().push_back(
                {.outputId = ThumbnailPreview::OutputId(), .config = {.visible = false}});
            auto gridApply = impl_->gridOverlay->SetConfigs(gridConfig.Unwrap());
            if (gridApply.IsErr()) {
                return duct::PropagateError(std::move(gridApply).TakeError(),
                                            "EditorRenderPath analytic grid apply");
            }
        }
        if (impl_->worldLines) {
            DUCT_TRY_ASSIGN(const auto configs, impl_->workbench->BuildWorldLineOverlayConfigs());
            DUCT_TRY(impl_->worldLines->SetConfigs(configs));
        }
        if (impl_->selectionOutline) {
            auto selectionConfig = impl_->workbench->BuildSelectionOutlineConfig();
            if (selectionConfig.IsErr()) {
                return duct::PropagateError(std::move(selectionConfig).TakeError(),
                                            "EditorRenderPath selection outline config");
            }
            auto selectionApply = impl_->selectionOutline->SetConfig(selectionConfig.Unwrap());
            if (selectionApply.IsErr()) {
                return duct::PropagateError(std::move(selectionApply).TakeError(),
                                            "EditorRenderPath selection outline apply");
            }
        }

        DUCT_TRY(impl_->EnsureViewportTexturesRegistered(impl_->workbench->ViewportViewCount()));
        DUCT_TRY(impl_->thumbnails.Initialize(*engine.rhiDevice, *impl_->uiHost, *engine.jobSystem,
                                              impl_->setupDesc.framesInFlight.maxFramesInFlight,
                                              *impl_->thumbnailShaders, *impl_->scene));

        WorkbenchDrawContext drawContext;
        drawContext.assetThumbnails = &impl_->thumbnails;
        drawContext.scenePreview = impl_->scene.get();
        drawContext.managedWindows = impl_->uiHost.get();
        drawContext.viewportTextures = impl_->viewportTextures;
        DUCT_TRY(impl_->workbench->Draw(engine, drawContext));
        DUCT_PROFILE_SCOPE("Prepare preview views", duct::profiler::Owner::Editor);
        DUCT_TRY_ASSIGN(impl_->renderViews,
                        impl_->workbench->PrepareScenePreviewViews(
                            engine, impl_->fallbackViewportSize->width,
                            impl_->fallbackViewportSize->height,
                            engine.rhiDevice->GetFeatureProfile().supportsWireframeFill));
        DUCT_TRY_ASSIGN(const auto thumbnailWell,
                        ui_theme::TryColor(impl_->uiHost->UiRuntime().ThemeStore(),
                                           ui_theme::ColorRole::SurfaceThumbnail));
        DUCT_TRY_ASSIGN(impl_->thumbnailView, impl_->thumbnails.PreparePreview(
                                                  *engine.resourceRegistry, *engine.assetRegistry,
                                                  render::FrameKind::SceneWithUiComposite,
                                                  ThumbnailSceneClear(thumbnailWell)));
        return Result<void>::Ok();
    }();
    if (semanticResult.IsOk() && drawingErrorPresentation) {
        impl_->uiFrameErrorBannerDrawnThisFrame = true;
    }

    if (semanticResult.IsErr()) {
        Error failure =
            std::move(semanticResult)
                .TakeError()
                .WithContext(drawingErrorPresentation ? "Editor UI error presentation frame failed"
                                                      : "Editor semantic UI frame failed");
        bool cleanupFailed = false;
        if (workbenchFrameActive) {
            auto aborted = impl_->workbench->AbortFrame(engine);
            workbenchFrameActive = false;
            if (aborted.IsErr()) {
                cleanupFailed = true;
                failure = std::move(failure).WithRelated(std::move(aborted).TakeError().WithContext(
                    "Editor workbench abort after semantic UI failure"));
            }
        }
        auto aborted = impl_->uiHost->AbortFrame(std::move(uiSession));
        if (aborted.IsErr()) {
            cleanupFailed = true;
            failure = std::move(failure).WithRelated(std::move(aborted).TakeError().WithContext(
                "Editor Product UI Host abort after semantic UI failure"));
        }
        if (cleanupFailed) {
            return Result<void>::Err(std::move(failure));
        }
        if (drawingErrorPresentation) {
            return Result<void>::Err(std::move(failure));
        }
        impl_->RecordRecoverableUiFrameFailure(std::move(failure));
        return Result<void>::Ok();
    }

    auto endResult = [&] {
        DUCT_PROFILE_SCOPE("UI finalize", duct::profiler::Owner::Editor);
        return impl_->uiHost->FinalizeFrame(std::move(uiSession));
    }();
    if (endResult.IsErr()) {
        Error failure =
            std::move(endResult).TakeError().WithContext("Editor UI frame finalization failed");
        bool cleanupFailed = impl_->uiHost->State() != UiHostState::Ready;
        if (workbenchFrameActive) {
            auto aborted = impl_->workbench->AbortFrame(engine);
            workbenchFrameActive = false;
            if (aborted.IsErr()) {
                cleanupFailed = true;
                failure = std::move(failure).WithRelated(std::move(aborted).TakeError().WithContext(
                    "Editor workbench abort after UI finalization failure"));
            }
        }
        if (cleanupFailed) {
            return Result<void>::Err(std::move(failure));
        }
        impl_->RecordRecoverableUiFrameFailure(std::move(failure));
        return Result<void>::Ok();
    }

    const auto discardFinalizedError = [&](Error error) -> Result<void> {
        auto discarded = impl_->uiHost->DiscardFinalizedFrame();
        if (discarded.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(discarded).TakeError().WithContext("Editor finalized UI frame discard"));
        }
        return Result<void>::Err(std::move(error));
    };

    if (workbenchFrameActive) {
        auto workbenchEnd =
            impl_->workbench->EndFrame(engine, impl_->uiHost->ProcessedInputEvents(),
                                       impl_->uiHost->Runtime().InputObservations());
        if (workbenchEnd.IsErr()) {
            Error failure =
                std::move(workbenchEnd).TakeError().WithContext("Editor product UI commit failed");
            bool cleanupFailed = false;
            auto aborted = impl_->workbench->AbortFrame(engine);
            workbenchFrameActive = false;
            if (aborted.IsErr()) {
                cleanupFailed = true;
                failure = std::move(failure).WithRelated(std::move(aborted).TakeError().WithContext(
                    "Editor workbench abort after product commit failure"));
            }
            auto discarded = impl_->uiHost->DiscardFinalizedFrame();
            if (discarded.IsErr()) {
                cleanupFailed = true;
                failure =
                    std::move(failure).WithRelated(std::move(discarded).TakeError().WithContext(
                        "Editor finalized UI frame discard after product commit failure"));
            }
            if (cleanupFailed) {
                return Result<void>::Err(std::move(failure));
            }
            impl_->RecordRecoverableUiFrameFailure(std::move(failure));
            return Result<void>::Ok();
        }
        workbenchFrameActive = false;
    }

    auto selectedEntities = impl_->workbench->SnapshotSelectedSceneEntities();
    if (selectedEntities.IsErr()) {
        return discardFinalizedError(std::move(selectedEntities)
                                         .TakeError()
                                         .WithContext("EditorRenderPath selection snapshot"));
    }
    auto hiddenEntities = impl_->workbench->SnapshotHiddenSceneEntities();
    if (hiddenEntities.IsErr()) {
        return discardFinalizedError(std::move(hiddenEntities).TakeError());
    }

    impl_->workbench->Domain().AdvanceLighting(/*useTrackedEdits=*/true);
    auto* lighting = impl_->workbench->Domain().Lighting();
    bool captureBatchWait = false;
    impl_->lightingCaptureViews.clear();
    impl_->lightingPreview.reset();
    impl_->irradiancePreview.reset();
    if (lighting) {
        DUCT_TRY_ASSIGN(impl_->lightingPreview, lighting->PreviewForFrame());
        impl_->irradiancePreview = lighting->IrradianceForFrame();
        if (auto* capture = lighting->Capture()) {
            DUCT_TRY_ASSIGN(impl_->lightingCaptureViews, capture->NextViews(&captureBatchWait));
            for (auto& view : impl_->lightingCaptureViews)
                view.request.frameKind = render::FrameKind::SceneWithUiComposite;
        }
    }
    if (impl_->lightingTrace.Enabled()) {
        std::optional<LightingBakeTraceFrame> sample;
        if (lighting && lighting->HasWork()) {
            const auto& status = lighting->Status();
            if (status.stage == LightingBakeStage::IrradiancePreview ||
                status.stage == LightingBakeStage::IrradianceFinal || lighting->Capture()) {
                const auto* capture = lighting->Capture();
                sample = LightingBakeTraceFrame{
                    .stage = static_cast<std::uint32_t>(status.stage),
                    .size = capture ? capture->FaceSize() : 0,
                    .faces = static_cast<std::uint32_t>(impl_->lightingCaptureViews.size()),
                    .completedProbes = status.completedProbes,
                    .totalProbes = status.totalProbes,
                    .waitingForBatch = captureBatchWait};
            }
        }
        if (impl_->lightingTrace.PrepareFrame(lighting ? lighting->BakeStartedNs() : std::nullopt,
                                              sample, platform::ReadMonotonicTimeNs()) &&
            engine.applicationControl)
            engine.applicationControl->SetCpuScopeRecordingEnabled(true);
    }
    auto sceneBegin = impl_->BeginSceneFrameAfterLayout(engine);
    if (sceneBegin.IsErr()) {
        return discardFinalizedError(std::move(sceneBegin).TakeError());
    }
    const auto playOutput = impl_->workbench->PlayActiveOutputId();
    for (auto& view : impl_->renderViews) {
        view.clearColor = impl_->previewClearColor;
        view.environmentFallback = impl_->previewEnvironment;
        if (playOutput != view.outputId)
            view.reflectionPreview = impl_->lightingPreview;
        // The same whole-snapshot offer keeps GI resources alive through submission.
        if (playOutput != view.outputId)
            view.irradianceVolume = impl_->irradiancePreview;
        view.objectMask = render::ObjectMaskRequest{.selectedSceneEntityIds =
                                                        playOutput == view.outputId
                                                            ? std::vector<core::SceneEntityId>{}
                                                            : selectedEntities.Unwrap()};
        view.hiddenSceneEntityIds = hiddenEntities.Unwrap();
    }
    auto requestedViews = impl_->renderViews;
    if (impl_->thumbnailView)
        requestedViews.push_back(*impl_->thumbnailView);
    for (const auto& view : impl_->lightingCaptureViews)
        requestedViews.push_back(view.request);
    auto sceneResult = impl_->scene->Extract(*impl_->activeSnapshot, impl_->frameContext,
                                             std::move(requestedViews), engine.renderDeltaSeconds);
    if (sceneResult.IsErr()) {
        auto error = std::move(sceneResult).TakeError();
        const auto diagnostics = impl_->scene->GetFrameDiagnostics();
        if ((diagnostics.lightingPreviewUploadFailed ||
             diagnostics.reflectionShadowBudgetExceeded) &&
            error.Code() != ErrorCode::DeviceLost && !engine.rhiDevice->IsDeviceLost()) {
            if (auto* bake = impl_->workbench->Domain().Lighting()) {
                bake->Fail(error);
                impl_->recoverableFrameFailure = std::move(error);
                return Result<void>::Ok();
            }
        }
        return discardFinalizedError(std::move(error));
    }
    auto regResult = impl_->EnsureViewportTexturesRegistered(impl_->renderViews.size());
    if (regResult.IsErr()) {
        return discardFinalizedError(std::move(regResult).TakeError());
    }

    return Result<void>::Ok();
}

auto EditorRenderPath::TakeRecoverableFrameFailure() -> std::optional<Error> {
    if (!impl_) {
        return std::nullopt;
    }
    auto failure = std::move(impl_->recoverableFrameFailure);
    impl_->recoverableFrameFailure.reset();
    return failure;
}

auto EditorRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context) -> Result<void> {
    if (impl_->uiHost == nullptr || !impl_->uiHost->HasFinalizedFrame()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath requires a finalized UI frame token",
                                 duct::ErrorSubsystem::Editor);
    }
    const auto discardFinalizedUiFrameError = [this](Error error) -> Result<void> {
        auto discarded = impl_->uiHost->DiscardFinalizedFrame();
        if (discarded.IsErr()) {
            error = std::move(error).WithRelated(std::move(discarded).TakeError().WithContext(
                "Editor UI finalized frame discard failed"));
        }
        return Result<void>::Err(std::move(error));
    };
    const auto discardFinalizedUiFrame = [&](ErrorCode code, std::string message) -> Result<void> {
        return discardFinalizedUiFrameError(
            Error(code, std::move(message), ErrorSubsystem::Editor));
    };
    // Let the inner scene path add its two passes first:
    //   pass 1 — scene geometry  → SceneColor HDR
    //   pass 2 — tonemap         → ViewportColor LDR (finalState ShaderRead)
    std::optional<rhi::FrameResourceContext> sceneFrameResource;
    if (context.renderFrameResource.has_value()) {
        sceneFrameResource = rhi::FrameResourceContext{
            .frameSlot = context.renderFrameResource->frameSlot,
            .framesInFlight = context.renderFrameResource->framesInFlight,
            .frameSerial = context.renderFrameResource->frameSerial,
        };
    }
    render_runtime::FrameGraphContext sceneContext{
        .frameGraph = context.frameGraph,
        .frameResource = sceneFrameResource,
        .acquiredPresentationTargets = context.acquiredPresentationTargets,
        .unavailablePresentationTargets = context.unavailablePresentationTargets,
        .failedPresentationTargets = context.failedPresentationTargets,
    };
    if (!impl_->activeSnapshot.has_value()) {
        return discardFinalizedUiFrame(
            ErrorCode::InvalidData, "EditorRenderPath BuildFrameGraph requires an active snapshot");
    }
    auto sceneResult =
        impl_->scene->BuildFrameGraph(*impl_->activeSnapshot, impl_->frameContext, sceneContext);
    if (sceneResult.IsErr()) {
        return discardFinalizedUiFrameError(
            std::move(sceneResult)
                .TakeError()
                .WithContext("EditorRenderPath scene frame graph failed"));
    }
    if (auto* bake = impl_->workbench->Domain().Lighting())
        if (auto* capture = bake->Capture()) {
            if (!sceneFrameResource || !context.unsubmittedRetirementToken)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Lighting capture requires a bound frame resource and "
                                         "pre-batch rollback token",
                                         ErrorSubsystem::Editor);
            auto appended = capture->AppendCommands(context.frameGraph, *sceneFrameResource,
                                                    *context.unsubmittedRetirementToken);
            if (appended.IsErr()) {
                auto error = std::move(appended).TakeError();
                if (error.Code() == ErrorCode::DeviceLost ||
                    context.engine.rhiDevice->IsDeviceLost())
                    return Result<void>::Err(std::move(error));
                bake->Fail(error);
                impl_->recoverableFrameFailure = std::move(error);
                return Result<void>::Ok();
            }
        }
    if (auto* bake = impl_->workbench->Domain().Lighting();
        bake && sceneFrameResource && context.unsubmittedRetirementToken) {
        auto encoding = bake->AppendEncoding(context.frameGraph, *sceneFrameResource,
                                             *context.unsubmittedRetirementToken);
        if (encoding.IsErr()) {
            auto error = std::move(encoding).TakeError();
            if (error.Code() == ErrorCode::DeviceLost || context.engine.rhiDevice->IsDeviceLost())
                return Result<void>::Err(std::move(error));
            bake->Fail(error);
            impl_->recoverableFrameFailure = std::move(error);
            return Result<void>::Ok();
        }
    }
    std::vector<frame_graph::ResourceHandle> viewportColorResources;
    for (const auto& view : impl_->renderViews) {
        const auto publishedDisplay = impl_->scene->GetPublishedDisplayColor(view.outputId);
        if (!publishedDisplay.has_value() ||
            publishedDisplay->texture.resource == frame_graph::kInvalidResourceHandle) {
            return discardFinalizedUiFrame(
                ErrorCode::InvalidData,
                "EditorRenderPath: scene viewport frame graph resource missing");
        }
        viewportColorResources.push_back(publishedDisplay->texture.resource);
    }
    auto& builder = context.frameGraph.GetBuilder();
    if (!context.renderFrameResource.has_value()) {
        return discardFinalizedUiFrame(
            ErrorCode::InvalidData,
            "EditorRenderPath requires frame resource context for UI descriptors");
    }
    const auto* primaryTarget =
        context.FindAcquiredPresentationTarget(context.engine.primaryPresentationTarget);
    const rhi::FrameResourceContext& rhiFrameResource = *sceneFrameResource;
    const std::uint32_t renderFrameSlot = rhiFrameResource.frameSlot;
    if (primaryTarget != nullptr) {
        const auto acquiredInfo = primaryTarget->info;
        auto& presentationOutput = impl_->setupDesc.outputSet.outputs.back();
        presentationOutput.format = acquiredInfo.colorFormat;
        presentationOutput.extent = {
            .width = acquiredInfo.width,
            .height = acquiredInfo.height,
        };
    }

    // The scene output can be recreated by same-frame dock geometry. Refresh the stable UI
    // texture descriptor before the backend snapshots draw data for every platform viewport.
    for (std::size_t slot = 0; slot < impl_->renderViews.size(); ++slot) {
        if (impl_->viewportTextures[slot].IsValid()) {
            const auto persistentOutput =
                impl_->scene->GetPersistentOutput(impl_->renderViews[slot].outputId);
            if (!persistentOutput.has_value() || !persistentOutput->texture.IsValid()) {
                return discardFinalizedUiFrame(
                    ErrorCode::InvalidData,
                    "EditorRenderPath: persistent viewport texture missing");
            }
            auto updateResult = impl_->uiHost->UpdateTextureForCurrentFrame(
                impl_->viewportTextures[slot], persistentOutput->texture, impl_->viewportSampler,
                renderFrameSlot);
            if (updateResult.IsErr()) {
                return discardFinalizedUiFrameError(
                    std::move(updateResult)
                        .TakeError()
                        .WithContext("Editor viewport texture update failed"));
            }
        }
    }

    DUCT_TRY_ASSIGN(auto thumbnailAtlas,
                    impl_->thumbnails.BuildFrameGraph(builder, rhiFrameResource));
    viewportColorResources.push_back(thumbnailAtlas);
    if (impl_->uiHost->IsMultiViewportRequired()) {
        auto built = impl_->uiHost->BuildMultiViewportFrameGraph(
            context.frameGraph, context.acquiredPresentationTargets, rhiFrameResource,
            impl_->activeSerial, rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F}, viewportColorResources);
        if (built.IsErr()) {
            return duct::PropagateError(std::move(built).TakeError(),
                                        "Editor multi-viewport UI frame graph failed");
        }
        return Result<void>::Ok();
    }

    if (primaryTarget == nullptr) {
        return discardFinalizedUiFrame(
            ErrorCode::InvalidState,
            "EditorRenderPath requires the explicitly acquired primary presentation target");
    }
    const auto acquiredInfo = primaryTarget->info;

    auto importedTarget = builder.ImportPresentationTarget("editor.primary_presentation_target",
                                                           primaryTarget->target,
                                                           primaryTarget->info, rhiFrameResource);
    if (importedTarget.IsErr()) {
        return discardFinalizedUiFrameError(std::move(importedTarget).TakeError());
    }
    const auto backbuffer = importedTarget.Unwrap();
    // Add pass 3 — clear the swapchain and record ImGui draw data into it.
    // frameSlot is queried inside the execute callback because that is the
    // correct time (the callback runs in the same frame as the BeginFrame that
    // advanced the slot, but after the graph has been built).
    auto passResult = builder.BeginPass(
        "editor_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot, backbuffer,
         acquiredInfo](frame_graph::ExecuteContext& ctx) -> Result<void> {
            const auto discardFinalizedUiFrameError = [this](Error error) -> Result<void> {
                auto discarded = impl_->uiHost->DiscardFinalizedFrame();
                if (discarded.IsErr()) {
                    error =
                        std::move(error).WithRelated(std::move(discarded).TakeError().WithContext(
                            "Editor UI finalized frame discard failed"));
                }
                return Result<void>::Err(std::move(error));
            };
            auto presentationTarget =
                ctx.ResolvePresentationTarget(backbuffer, frame_graph::FrameAccessIntent::Write);
            if (presentationTarget.IsErr()) {
                return discardFinalizedUiFrameError(
                    std::move(presentationTarget)
                        .TakeError()
                        .WithContext("Editor presentation target resolve failed"));
            }

            // Build a swapchain RenderingInfo: clear to black, finalState Present.
            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::PresentationTarget;
            renderingInfo.colorAttachment.target.presentationTarget = presentationTarget.Unwrap();
            renderingInfo.colorAttachment.format = acquiredInfo.colorFormat;
            renderingInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::Present;
            renderingInfo.renderWidth = acquiredInfo.width;
            renderingInfo.renderHeight = acquiredInfo.height;
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto beginResult = ctx.commandList.BeginRendering(renderingInfo);
            if (beginResult.IsErr()) {
                return discardFinalizedUiFrameError(
                    std::move(beginResult)
                        .TakeError()
                        .WithContext("Editor swapchain BeginRendering failed"));
            }

            auto renderResult = impl_->uiHost->RenderFinalizedFrame(
                ctx.commandList, renderFrameSlot, impl_->activeSerial);
            if (renderResult.IsErr()) {
                // Close the rendering scope before propagating the error.
                (void)ctx.commandList.EndRendering();
                return renderResult;
            }

            return ctx.commandList.EndRendering();
        },
        {.owner = profiler::Owner::Editor});
    if (passResult.IsErr()) {
        return discardFinalizedUiFrameError(std::move(passResult).TakeError());
    }

    for (const auto resource : viewportColorResources) {
        auto viewportRead = builder.Read(resource, rhi::ResourceState::ShaderRead,
                                         frame_graph::FrameAccessStage::FragmentShader,
                                         frame_graph::FrameQueueIntent::Graphics);
        if (viewportRead.IsErr()) {
            return discardFinalizedUiFrameError(std::move(viewportRead).TakeError());
        }
    }
    auto attachment =
        builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (attachment.IsErr()) {
        return discardFinalizedUiFrameError(std::move(attachment).TakeError());
    }
    return Result<void>::Ok();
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

auto EditorRenderPath::BeginFrame(app::EngineContext& engine) -> Result<void> {
    if (!impl_->lifecycle.has_value()) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorRenderPath lifecycle is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->activeToken.has_value() || impl_->renderFramePreparationActive) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath already has an active lifecycle frame",
                                 duct::ErrorSubsystem::Editor);
    }
    auto transitions = impl_->PrepareUiTransitionsBeforeRenderFrame(engine);
    if (transitions.IsErr()) {
        return transitions;
    }
    impl_->retirementWaiter.SetDevice(engine.rhiDevice);
    impl_->activeFrameResource.reset();
    impl_->activeSnapshot.reset();
    impl_->frameContext = render::FrameContext{};

    auto targetInfo = ResolvePresentationTargetInfo(engine);
    if (targetInfo.IsErr()) {
        return Result<void>::Err(std::move(targetInfo).TakeError());
    }
    const auto resolvedTarget = targetInfo.Unwrap();
    impl_->fallbackViewportSize = ViewportSize{
        .width = resolvedTarget.width,
        .height = resolvedTarget.height,
    };
    impl_->renderFramePreparationActive = true;
    return Result<void>::Ok();
}

auto EditorRenderPath::BindFrameResourceContext(app::FrameResourceContext context) -> Result<void> {
    const auto validation = app::ValidateFrameResourceBinding(app::FrameResourceBindingDesc{
        .ownerName = "EditorRenderPath",
        .activeToken = impl_->activeToken.has_value() ? &*impl_->activeToken : nullptr,
        .expectedFramesInFlight = impl_->setupDesc.framesInFlight.maxFramesInFlight,
        .context = context,
    });
    if (validation.IsErr()) {
        return validation;
    }
    impl_->activeFrameResource = context;
    return Result<void>::Ok();
}

auto EditorRenderPath::AcquireFrameOutputs(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorRenderPath AcquireOutputs without active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->lifecycle->AcquireOutputs(*impl_->activeToken);
}

auto EditorRenderPath::BeginFrameGraphBuild(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorRenderPath BeginGraphBuild without active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->lifecycle->BeginGraphBuild(*impl_->activeToken);
}

auto EditorRenderPath::AbortFrame(render::FrameAbortReason reason) -> Result<void> {
    Result<void> bakeCleanup = Result<void>::Ok();
    if (impl_->workbench)
        if (auto* bake = impl_->workbench->Domain().Lighting()) {
            bakeCleanup = bake->FinishFrame({}, std::nullopt);
            impl_->lightingPreview.reset();
            impl_->irradiancePreview.reset();
        }
    impl_->thumbnails.AbortFrame();
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    if (!impl_->activeToken.has_value()) {
        impl_->renderFramePreparationActive = false;
        impl_->fallbackViewportSize.reset();
        return bakeCleanup;
    }
    Result<void> discard = Result<void>::Ok();
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        discard = impl_->uiHost->DiscardFinalizedFrame();
    }
    const auto serial = impl_->activeSerial;
    auto abort = impl_->lifecycle->Abort(*impl_->activeToken, reason);
    auto pipelineEnd = impl_->scene->EndFrame(serial, false);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    impl_->renderFramePreparationActive = false;
    impl_->fallbackViewportSize.reset();
    if (abort.IsErr()) {
        auto error = std::move(abort).TakeError();
        if (bakeCleanup.IsErr())
            error = std::move(error).WithRelated(std::move(bakeCleanup).TakeError());
        if (discard.IsErr()) {
            error = std::move(error).WithRelated(std::move(discard).TakeError());
        }
        if (pipelineEnd.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(pipelineEnd)
                    .TakeError()
                    .WithContext("Editor scene runtime EndFrame failed "
                                 "after lifecycle abort failure"));
        }
        auto terminal = impl_->lifecycle->NotifyDeviceLost(
            "Editor render frame abort failed; the aborted frame cannot be safely reused");
        if (terminal.IsErr()) {
            error = std::move(error).WithRelated(std::move(terminal).TakeError().WithContext(
                "Editor terminal lifecycle transition after frame abort failure"));
        }
        return Result<void>::Err(std::move(error));
    }
    std::vector<Error> cleanupFailures;
    for (auto* result : {&bakeCleanup, &discard, &pipelineEnd}) {
        if (result->IsErr())
            cleanupFailures.push_back(std::move(*result).TakeError());
    }
    return app::detail::CompletePreparedFrameAbort(*impl_->lifecycle, serial,
                                                   std::move(cleanupFailures), "EditorRenderPath");
}

auto EditorRenderPath::AbortPreparedFrame(render::FrameAbortReason reason) -> Result<void> {
    Result<void> bakeCleanup = Result<void>::Ok();
    if (impl_->workbench)
        if (auto* bake = impl_->workbench->Domain().Lighting()) {
            bakeCleanup = bake->FinishFrame({}, std::nullopt);
            impl_->lightingPreview.reset();
            impl_->irradiancePreview.reset();
        }
    (void)reason;
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    if (!impl_->activeToken.has_value()) {
        impl_->renderFramePreparationActive = false;
        impl_->fallbackViewportSize.reset();
        return bakeCleanup;
    }
    std::vector<Error> cleanupFailures;
    if (bakeCleanup.IsErr())
        cleanupFailures.push_back(std::move(bakeCleanup).TakeError());
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        auto discard = impl_->uiHost->DiscardFinalizedFrame();
        if (discard.IsErr()) {
            cleanupFailures.push_back(std::move(discard).TakeError().WithContext(
                "Editor UI finalized frame discard failed"));
        }
    }
    auto pipelineEnd = impl_->scene->EndFrame(impl_->activeSerial, false);
    if (pipelineEnd.IsErr()) {
        cleanupFailures.push_back(std::move(pipelineEnd)
                                      .TakeError()
                                      .WithContext("Editor scene runtime EndFrame(false) failed"));
    }
    auto cleanup = app::detail::CompletePreparedFrameAbort(
        *impl_->lifecycle, impl_->activeSerial, std::move(cleanupFailures), "EditorRenderPath");
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    impl_->renderFramePreparationActive = false;
    impl_->fallbackViewportSize.reset();
    return cleanup;
}

auto EditorRenderPath::NotifySubmittedFrameDeviceLost(std::string_view message) -> Result<void> {
    if (impl_->workbench)
        if (auto* bake = impl_->workbench->Domain().Lighting())
            bake->NotifyUntrackableSubmission();
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    if (impl_->workbench) {
        impl_->workbench->RecordPreviewDeviceLost(message);
    }
    if (impl_->scene) {
        impl_->scene->InvalidateFrameInputs();
    }
    if (!impl_->activeToken.has_value()) {
        impl_->renderFramePreparationActive = false;
        impl_->fallbackViewportSize.reset();
        return Result<void>::Ok();
    }
    Result<void> discard = Result<void>::Ok();
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        discard = impl_->uiHost->DiscardFinalizedFrame();
    }
    auto notify = impl_->lifecycle->NotifyDeviceLost(std::string(message));
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    impl_->renderFramePreparationActive = false;
    impl_->fallbackViewportSize.reset();
    if (discard.IsErr()) {
        return discard;
    }
    return notify;
}

auto EditorRenderPath::PrepareFrameSubmission() -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorRenderPath PrepareSubmission without active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (auto* bake = impl_->workbench->Domain().Lighting();
        bake && !bake->CanSubmitPreview(impl_->lightingPreview))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Lighting preview changed before submission",
                                 ErrorSubsystem::Editor);
    return impl_->lifecycle->PrepareSubmission(*impl_->activeToken);
}

auto EditorRenderPath::ConfirmFrameGpuSubmission() -> Result<void> {
    DUCT_TRY(impl_->lifecycle->ConfirmGpuSubmission(impl_->activeSerial));
    impl_->thumbnails.ConfirmSubmission();
    return Result<void>::Ok();
}

auto EditorRenderPath::PresentFrame() -> Result<void> {
    auto present = impl_->lifecycle->Present();
    if (present.IsOk() && impl_->uiHost != nullptr) {
        const auto& extent = impl_->setupDesc.outputSet.outputs.back().extent;
        impl_->uiHost->NotifyPresentSucceeded(extent.width, extent.height);
        if (impl_->uiFrameErrorBannerDrawnThisFrame) {
            impl_->pendingUiFrameErrorBanner.reset();
        }
        impl_->uiFrameErrorBannerDrawnThisFrame = false;
    }
    return present;
}

auto EditorRenderPath::RetireFrame() -> Result<void> {
    if (!impl_->activeFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorRenderPath RetireRenderFrame requires a bound RHI frame resource context",
            duct::ErrorSubsystem::Editor);
    }
    const auto frameResource = *impl_->activeFrameResource;
    // Submission tracking has delivered the GPU token before EndFrame retires view resources.
    auto pipelineEnd = impl_->scene->EndFrame(impl_->activeSerial, true);
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    impl_->renderFramePreparationActive = false;
    impl_->fallbackViewportSize.reset();
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    auto track = impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, frameResource);
    if (pipelineEnd.IsErr()) {
        auto error = std::move(pipelineEnd).TakeError();
        if (retire.IsErr())
            error = std::move(error).WithRelated(std::move(retire).TakeError());
        if (track.IsErr())
            error = std::move(error).WithRelated(std::move(track).TakeError());
        return Result<void>::Err(std::move(error));
    }
    if (retire.IsErr()) {
        if (track.IsErr()) {
            return Result<void>::Err(
                std::move(retire).TakeError().WithRelated(std::move(track).TakeError()));
        }
        return retire;
    }
    return track;
}

auto EditorRenderPath::CurrentFrameSlot() const -> Result<std::uint32_t> {
    if (!impl_->activeToken.has_value()) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidState,
                                          "EditorRenderPath frame slot without active frame",
                                          duct::ErrorSubsystem::Editor);
    }
    if (!impl_->activeFrameResource.has_value()) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "EditorRenderPath frame slot requested before RHI frame resource binding",
            duct::ErrorSubsystem::Editor);
    }
    return Result<std::uint32_t>::Ok(impl_->activeFrameResource->frameSlot);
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

auto EditorRenderPath::PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                             app::FrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::Physicalization> {
    return impl_->scene->PhysicalizeFrameGraph(graph,
                                               rhi::FrameResourceContext{
                                                   .frameSlot = frameResource.frameSlot,
                                                   .framesInFlight = frameResource.framesInFlight,
                                                   .frameSerial = frameResource.frameSerial,
                                               },
                                               rollbackToken);
}

auto EditorRenderPath::SubmitPhysicalizedFrame(app::FrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token) -> Result<void> {
    auto submitted = impl_->scene->SubmitPhysicalizedFrame(
        rhi::FrameResourceContext{
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .frameSerial = frameResource.frameSerial,
        },
        token);
    if (submitted.IsErr()) {
        if (auto* bake = impl_->workbench->Domain().Lighting())
            bake->NotifyUntrackableSubmission();
        return submitted;
    }
    impl_->lightingTrace.SubmitFrame(frameResource.frameSerial);
    if (auto* bake = impl_->workbench->Domain().Lighting())
        DUCT_TRY(bake->FinishFrame({.frameSlot = frameResource.frameSlot,
                                    .framesInFlight = frameResource.framesInFlight,
                                    .frameSerial = frameResource.frameSerial},
                                   token, std::exchange(impl_->lightingPreview, {})));
    impl_->irradiancePreview.reset();
    return Result<void>::Ok();
}

auto EditorRenderPath::AbortPhysicalizedFrame(app::FrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token) -> Result<void> {
    return impl_->scene->AbortPhysicalizedFrame(
        rhi::FrameResourceContext{
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .frameSerial = frameResource.frameSerial,
        },
        token);
}

} // namespace duct::editor
