#include "editor_render_path.h"

#include "editor-app/app/bootstrap/editor_startup_gates.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor_product_ui_host.h"
#include "editor_ui_scale_policy.h"

#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/prepared_render_frame_cleanup.h"
#include "engine/application/render_frame_resource_binding.h"
#include "engine/application/rhi_frame_retirement_waiter.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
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

auto ResolveEditorWorkbenchShutdownPolicy(app::RenderPathShutdownDisposition disposition)
    -> Result<EditorWorkbenchShutdownPolicy> {
    switch (disposition) {
    case app::RenderPathShutdownDisposition::NormalExit:
    case app::RenderPathShutdownDisposition::RuntimeFailure:
        return Result<EditorWorkbenchShutdownPolicy>::Ok(
            EditorWorkbenchShutdownPolicy::PersistUserState);
    case app::RenderPathShutdownDisposition::StartupFailed:
        return Result<EditorWorkbenchShutdownPolicy>::Ok(
            EditorWorkbenchShutdownPolicy::DiscardTransientState);
    }
    return Result<EditorWorkbenchShutdownPolicy>::Err(
        ErrorCode::InvalidData, "Editor render path shutdown disposition is invalid",
        ErrorSubsystem::Editor);
}

namespace {
constexpr log::Category kLogCategory{"EditorRenderPath"};
constexpr render::OwnerThreadToken kEditorRenderOwner{1};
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

[[nodiscard]] auto
SupplementalFaultStageName(imgui_backend::SupplementalPresentationFaultStage stage) noexcept
    -> const char* {
    using Stage = imgui_backend::SupplementalPresentationFaultStage;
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

[[nodiscard]] auto EditorCompositeCapabilities() -> std::vector<render::RenderCapability> {
    return {
        render::RenderCapability::SwapchainOutput, render::RenderCapability::ViewportTextureOutput,
        render::RenderCapability::OffscreenOutput, render::RenderCapability::UiCompositeFrame,
        render::RenderCapability::FrameGraphBuild,
    };
}

[[nodiscard]] auto ToRenderRuntimeContext(app::EngineContext& context)
    -> render_runtime::RenderRuntimeContext {
    return render_runtime::RenderRuntimeContext{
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

[[nodiscard]] auto ResolveEditorViewportFallbackExtent(app::EngineContext& engine)
    -> Result<render::RenderExtent2D> {
    if (engine.rhiDevice == nullptr) {
        return Result<render::RenderExtent2D>::Err(ErrorCode::InvalidData,
                                                   "Editor composite setup requires an RHI device",
                                                   duct::ErrorSubsystem::Editor);
    }
    auto targetInfoResult =
        engine.rhiDevice->GetPresentationTargetInfo(engine.primaryPresentationTarget);
    if (targetInfoResult.IsErr()) {
        return duct::PropagateError(std::move(targetInfoResult).TakeError(),
                                    "Editor composite presentation target query failed");
    }
    const auto targetInfo = targetInfoResult.Unwrap();
    return Result<render::RenderExtent2D>::Ok(
        render::RenderExtent2D{.width = targetInfo.width, .height = targetInfo.height});
}

[[nodiscard]] auto BuildEditorCompositeOutputSet(app::EngineContext& engine,
                                                 const render_runtime::RenderRuntimeInstance* scene,
                                                 render::RenderExtent2D viewportExtent)
    -> Result<render::RenderOutputSetDesc> {
    if (engine.rhiDevice == nullptr) {
        return Result<render::RenderOutputSetDesc>::Err(
            ErrorCode::InvalidData, "Editor composite setup requires an RHI device",
            duct::ErrorSubsystem::Editor);
    }
    if (viewportExtent.width == 0 || viewportExtent.height == 0) {
        return Result<render::RenderOutputSetDesc>::Err(
            ErrorCode::InvalidData, "Editor composite viewport output extent must be non-zero",
            duct::ErrorSubsystem::Editor);
    }
    auto targetInfoResult =
        engine.rhiDevice->GetPresentationTargetInfo(engine.primaryPresentationTarget);
    if (targetInfoResult.IsErr()) {
        return duct::PropagateError(std::move(targetInfoResult).TakeError(),
                                    "Editor composite presentation target query failed");
    }
    const auto targetInfo = targetInfoResult.Unwrap();

    render::RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(render::RenderOutputDesc{
        .outputId = render::RenderOutputId{"editor.viewport"},
        .surfaceId = render::RenderSurfaceId{"editor.scene.viewport"},
        .kind = render::RenderOutputKind::ViewportTexture,
        .format = scene != nullptr && scene->GetPersistentOutput().has_value()
                      ? scene->GetPersistentOutput()->format
                      : rhi::Format::R8G8B8A8_UNorm,
        .extent = viewportExtent,
        .extentPolicy = render::RenderViewportExtentPolicy::SameFrameLayoutResolved,
    });
    outputSet.outputs.push_back(render::RenderOutputDesc{
        .outputId = render::RenderOutputId{"editor.swapchain"},
        .surfaceId = render::RenderSurfaceId{"application.window.swapchain"},
        .kind = render::RenderOutputKind::Swapchain,
        .format = targetInfo.colorFormat,
        .extent =
            render::RenderExtent2D{
                .width = targetInfo.width,
                .height = targetInfo.height,
            },
        .extentPolicy = render::RenderViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return Result<render::RenderOutputSetDesc>::Ok(std::move(outputSet));
}

[[nodiscard]] auto BuildEditorCompositeSetupDesc(app::EngineContext& engine,
                                                 const render_runtime::RenderRuntimeInstance* scene)
    -> Result<render::RenderSetupDesc> {
    auto fallbackViewportExtent = ResolveEditorViewportFallbackExtent(engine);
    if (fallbackViewportExtent.IsErr()) {
        return Result<render::RenderSetupDesc>::Err(std::move(fallbackViewportExtent).TakeError());
    }
    auto outputSetResult =
        BuildEditorCompositeOutputSet(engine, scene, fallbackViewportExtent.Unwrap());
    if (outputSetResult.IsErr()) {
        return Result<render::RenderSetupDesc>::Err(std::move(outputSetResult).TakeError());
    }
    render::RenderSetupDesc desc;
    desc.pipelineId = render_pipeline_forward::kForwardRenderPipelineId;
    desc.outputSet = std::move(outputSetResult).Unwrap();
    desc.capabilityRequest.required = {
        render::RenderCapability::SwapchainOutput, render::RenderCapability::ViewportTextureOutput,
        render::RenderCapability::OffscreenOutput, render::RenderCapability::UiCompositeFrame,
        render::RenderCapability::FrameGraphBuild,
    };
    desc.framesInFlight = render::FramesInFlightConfig{.maxFramesInFlight = kEditorFramesInFlight,
                                                       .cpuSubmitLead = 1};
    desc.backPressurePolicy = render::FrameBackPressurePolicy::WaitForRetirement;
    desc.ownerThreadPolicy = render::OwnerThreadAccessPolicy::SingleOwnerThread;
    desc.pacing =
        render::FramePacingPolicy{.maxQueuedPresents = 1, .ownsInterpolationAlpha = false};
    desc.setupName = "editor_scene_ui_composite_forward";
    return Result<render::RenderSetupDesc>::Ok(std::move(desc));
}

[[nodiscard]] auto ValidateEditorCompositePhaseOrder() -> Result<void> {
    auto orderResult =
        render::BuildFrameParticipantOrder(render::RenderFrameKind::SceneWithUiComposite);
    if (orderResult.IsErr()) {
        return Result<void>::Err(std::move(orderResult).TakeError());
    }
    const auto order = orderResult.Unwrap();
    if (order.size() != 3 || order[0] != render::RenderFrameParticipant::UiLayoutPhase ||
        order[1] != render::RenderFrameParticipant::SceneViewportPhase ||
        order[2] != render::RenderFrameParticipant::UiDrawPhase) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor composite frame must use UiLayoutPhase -> SceneViewportPhase -> UiDrawPhase",
            duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ApplyEditorWindowSizePolicy(platform::Window& window,
                                               ui_runtime::UiUserScale scaleChoice)
    -> Result<void> {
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

    std::unique_ptr<render_runtime::RenderRuntimeInstance> scene;
    std::unique_ptr<EditorProductUiHost> uiHost;
    std::optional<ui_runtime::UiUserScale> windowSizeScaleChoice;
    bool uiHostRetirementSubscriberRegistered = false;
    render::RenderSetupDesc setupDesc;
    app::RhiFrameRetirementWaiter retirementWaiter;
    std::optional<render::RenderFrameLifecycle> lifecycle;
    std::optional<render::FrameToken> activeToken;
    std::optional<app::RenderFrameResourceContext> activeFrameResource;
    std::optional<render::RenderFrameSnapshot> activeSnapshot;
    render::FrameContext frameContext;
    render::RenderFrameSerial activeSerial{};
    bool renderFramePreparationActive = false;
    std::optional<EditorViewportSize> fallbackViewportSize;
    std::shared_ptr<render_overlays::AnalyticGridOverlayPass> gridOverlay;
    std::shared_ptr<render_overlays::EditorSelectionOutlinePass> selectionOutline;

    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;

    // E3 — Viewport panel: the offscreen ViewportColor (tonemapped LDR) is
    // registered with the UI backend as a stable texture handle and drawn via
    // the DGUI viewport surface. The panel's observed content size is applied before the
    // scene preview pipeline begins the next frame.
    rhi::SamplerHandle viewportSampler{};
    ui_runtime::UiTextureHandle viewportTextureId{};
    bool viewportTextureRegistered = false;
    std::unique_ptr<EditorWorkbench> workbench;
    rhi::ClearColor previewClearColor = EditorViewportController::BuildPreviewClearColor();
    render_runtime::RenderRuntimeEnvironmentOverride previewEnvironment =
        EditorViewportController::BuildPreviewEnvironmentOverride();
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
                                                    EditorUiFrameSession& session) -> Result<void> {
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
                        ui_theme::TryColor(theme, ui_theme::UiColorRole::SurfaceCanvas));
        DUCT_TRY_ASSIGN(auto root,
                        dgui::DguiWindowScope::Begin(
                            frame, {.stableId = "duct.editor.ui_frame_error",
                                    .title = "Editor UI Frame Error",
                                    .placement = dgui::DguiWindowPlacement::MainViewportOverlay,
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
        DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(frame));
        DUCT_TRY(canvas.AddRectFilled({0.0F, 0.0F}, {width, height}, dgui::PackColor(canvasColor)));

        const float margin = std::clamp(width * 0.04F, 8.0F, 24.0F);
        const float top = std::clamp(height * 0.12F, 8.0F, 96.0F);
        const dgui::DguiRect banner{
            .min = {margin, top},
            .max = {std::max(margin, width - margin),
                    std::max(top, std::min(height - margin, top + 190.0F))},
        };
        DUCT_TRY(
            editor_widgets::DuctFeedbackBanner(frame.Context(), canvas,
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
                        ui_runtime::ResolveUiUserScaleMultiplier(scaleChoice));
        if (engine.window == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorRenderPath has no window for initial UI scale",
                                     duct::ErrorSubsystem::Editor);
        }
        DUCT_TRY(ApplyEditorWindowSizePolicy(*engine.window, scaleChoice));
        windowSizeScaleChoice = scaleChoice;
        auto hostDesc = BuildFormalEditorProductUiHostDesc(
            shaderDir, setupDesc.framesInFlight.maxFramesInFlight);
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
        if (!lifecycle.has_value() ||
            lifecycle->State() != render::RenderFrameLifecycleState::Idle) {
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
        if (uiHost == nullptr || uiHost->State() == EditorUiHostState::Cold ||
            uiHost->State() == EditorUiHostState::Destroyed) {
            return Result<void>::Ok();
        }
        if (workbench == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorRenderPath has no workbench for UI scale",
                                     duct::ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(const auto scaleChoice, workbench->UiScale());
        DUCT_TRY_ASSIGN(const float userScale,
                        ui_runtime::ResolveUiUserScaleMultiplier(scaleChoice));

        const bool rebuildPending = uiHost->State() == EditorUiHostState::RebuildPending;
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
            viewportTextureRegistered = false;
            viewportTextureId = {};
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
    [[nodiscard]] auto EnsureViewportTextureRegistered() -> Result<void> {
        if (viewportTextureRegistered) {
            return Result<void>::Ok();
        }
        const auto persistentOutput = scene->GetPersistentOutput();
        if (!persistentOutput.has_value() || !persistentOutput->texture.IsValid()) {
            // Not yet created (no frame rendered). Not an error — try next frame.
            return Result<void>::Ok();
        }
        auto idResult = uiHost->RegisterTexture(persistentOutput->texture, viewportSampler);
        if (idResult.IsErr()) {
            return duct::PropagateError(std::move(idResult).TakeError(),
                                        "EditorRenderPath viewport texture register");
        }
        viewportTextureId = idResult.Unwrap();
        viewportTextureRegistered = true;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto BeginSceneFrameAfterLayout(app::EngineContext& engine,
                                                  EditorViewportSize viewportSize) -> Result<void> {
        if (!renderFramePreparationActive || activeToken.has_value() ||
            !fallbackViewportSize.has_value()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "EditorRenderPath scene frame requires active same-frame UI layout preparation",
                duct::ErrorSubsystem::Editor);
        }
        auto outputSet = BuildEditorCompositeOutputSet(
            engine, scene.get(),
            render::RenderExtent2D{.width = viewportSize.width, .height = viewportSize.height});
        if (outputSet.IsErr()) {
            return Result<void>::Err(std::move(outputSet).TakeError());
        }
        setupDesc.outputSet = std::move(outputSet).Unwrap();
        auto validation = render::ValidateRenderSetupDesc(setupDesc, EditorCompositeCapabilities());
        if (validation.IsErr()) {
            return duct::PropagateError(std::move(validation).TakeError(),
                                        "EditorRenderPath per-frame RenderSetup validation");
        }

        auto token = lifecycle->BeginFrame(render::RenderFrameBeginDesc{
            .kind = render::RenderFrameKind::SceneWithUiComposite,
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
        auto snapshot =
            render::CreateRenderFrameSnapshot(render::RenderFrameKind::SceneWithUiComposite,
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

    auto shaderGate = BeginStartupGate(startupGates, EditorLoadShaderPackagesGate());
    if (shaderGate.IsErr()) {
        return duct::PropagateError(std::move(shaderGate).TakeError(),
                                    "EditorRenderPath shader-package startup gate");
    }
    auto shaderLibrary = shader::ShaderLibrary::LoadFromPackageRoot(shaderDir);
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

    auto renderRuntimeGate = BeginStartupGate(startupGates, EditorCreateRenderRuntimeGate());
    if (renderRuntimeGate.IsErr()) {
        return duct::PropagateError(std::move(renderRuntimeGate).TakeError(),
                                    "EditorRenderPath render-runtime startup gate");
    }

    auto sceneOptions = EditorViewportController::BuildScenePreviewCreateOptions();
    auto pipelineProvider = render_pipeline_forward_runtime::CreateForwardRenderRuntimeProvider();
    render_runtime::RenderRuntimePipelineRegistry pipelineRegistry;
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
    auto setupValidation =
        render::ValidateRenderSetupDesc(setupDesc, EditorCompositeCapabilities());
    if (setupValidation.IsErr()) {
        return duct::PropagateError(std::move(setupValidation).TakeError(),
                                    "EditorRenderPath RenderSetup validation");
    }
    auto setupReport = std::move(setupValidation).Unwrap();

    auto runtimeContext = ToRenderRuntimeContext(context);
    auto sceneResult =
        render_runtime::RenderRuntimeInstance::Create(render_runtime::RenderRuntimeCreateDesc{
            .context = runtimeContext,
            .shaderLibrary = shaderService,
            .options = sceneOptions,
            .pipelineId = render_pipeline_forward::kForwardRenderPipelineId,
            .pipelineRegistry = &pipelineRegistry,
            .capabilities = setupReport.capabilities,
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
    auto gridOverlay = render_overlays::AnalyticGridOverlayPass::Create(
        render_overlays::AnalyticGridOverlayPassCreateDesc{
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
    auto overlayInstall = scene->ConfigureOverlayPasses(render::RenderOverlaySetDesc{
        .passes =
            {
                render::RenderOverlayPassDesc{
                    .id = "duct.editor.overlay.analytic_grid",
                    .phases = {render::RenderOverlayPhase::SceneColorBeforeTonemap},
                    .readsSceneDepth = true,
                    .writesSceneColor = true,
                    .pass = gridOverlayPass,
                },
                render::RenderOverlayPassDesc{
                    .id = "duct.editor.overlay.selection_outline",
                    .phases = {render::RenderOverlayPhase::SceneColorBeforeTonemap,
                               render::RenderOverlayPhase::ViewportColorAfterTonemap},
                    .readsSceneDepth = true,
                    .writesSceneColor = false,
                    .readsViewportColor = true,
                    .writesViewportColor = true,
                    .pass = selectionOutlinePass,
                },
            },
    });
    if (overlayInstall.IsErr()) {
        selectionOutlinePass->Shutdown();
        gridOverlayPass->Shutdown();
        scene->Shutdown();
        return duct::PropagateError(std::move(overlayInstall).TakeError(),
                                    "EditorRenderPath scene overlay install");
    }

    const auto createdViewport = scene->GetPersistentOutput();
    const auto createdViewportFormat =
        createdViewport.has_value() ? createdViewport->format : rhi::Format::Undefined;
    if (createdViewportFormat != rhi::Format::Undefined &&
        createdViewportFormat != setupDesc.outputSet.outputs.front().format) {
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

    auto lifecycleResult = render::RenderFrameLifecycle::Create(render::RenderFrameLifecycleDesc{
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
    path->impl_->scene = std::move(scene);
    path->impl_->gridOverlay = std::move(gridOverlayPass);
    path->impl_->selectionOutline = std::move(selectionOutlinePass);
    path->impl_->uiHost = std::make_unique<EditorProductUiHost>();
    path->impl_->workbench = std::make_unique<EditorWorkbench>();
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

    auto workbenchResult = path->impl_->workbench->Initialize(
        context,
        {.consoleVisualReview = desc.consoleVisualReview,
         .sceneVisualReview = desc.sceneVisualReview,
         .assetBrowserVisualReview = desc.assetBrowserVisualReview,
         .settings = desc.settings},
        startupGates);
    if (workbenchResult.IsErr()) {
        return duct::PropagateError(std::move(workbenchResult).TakeError(),
                                    "EditorRenderPath workbench");
    }

    DUCT_LOG_INFO(kLogCategory, "Editor render path created");
    return Result<std::unique_ptr<EditorRenderPath>>::Ok(std::move(path));
}

// ── IRenderPath interface ────────────────────────────────────────────────────

auto EditorRenderPath::Name() const noexcept -> std::string_view {
    return "editor";
}

auto EditorRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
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

    // Compute deltaSeconds once with a steady clock. Used for both the fly-camera
    // movement integration (EditorWorkbench) and the ImGui frame (requires > 0).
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

    auto sessionResult = impl_->uiHost->BeginFrame(*engine.window, dt);
    if (sessionResult.IsErr()) {
        return Result<void>::Err(std::move(sessionResult).TakeError());
    }
    auto uiSession = std::move(sessionResult).Unwrap();
    bool workbenchFrameActive = false;
    const bool drawingErrorPresentation = impl_->pendingUiFrameErrorBanner.has_value();

    auto semanticResult = drawingErrorPresentation
                              ? impl_->DrawUiFrameErrorPresentation(*engine.window, uiSession)
                              : [&]() -> Result<void> {
        auto captureState = impl_->uiHost->InputCaptureState();
        if (captureState.IsErr()) {
            return Result<void>::Err(std::move(captureState).TakeError());
        }
        impl_->workbench->SetInputCaptureState(EditorInputCaptureState{
            .imguiInitialized = impl_->uiHost->IsInitialized(),
            .wantCaptureKeyboard = captureState.Unwrap().wantCaptureKeyboard,
            .wantTextInput = captureState.Unwrap().wantTextInput,
        });

        EditorFrameDesc frameDesc;
        auto dguiFrame = uiSession.ActiveDguiFrame();
        if (dguiFrame.IsErr()) {
            return Result<void>::Err(std::move(dguiFrame).TakeError());
        }
        DUCT_TRY_ASSIGN(const auto paneTabStyle, editor_widgets::ResolveDuctPaneTabStyle(
                                                     dguiFrame.Unwrap().get().Context()));
        DUCT_TRY(impl_->workbench->LoadWorkspaceIfNeeded(*engine.window, paneTabStyle.tabHeight));
        frameDesc.dguiFrame = &dguiFrame.Unwrap().get();
        frameDesc.theme = &impl_->uiHost->UiRuntime().ThemeStore();
        frameDesc.scenePreview = impl_->scene.get();
        frameDesc.input = engine.input;
        frameDesc.deltaSeconds = dt;
        auto workbenchBegin = impl_->workbench->BeginEditorFrame(engine, frameDesc);
        if (workbenchBegin.IsErr()) {
            return Result<void>::Err(std::move(workbenchBegin).TakeError());
        }
        workbenchFrameActive = true;

        if (impl_->gridOverlay) {
            auto gridConfig = impl_->workbench->BuildAnalyticGridOverlayConfig();
            if (gridConfig.IsErr()) {
                return duct::PropagateError(std::move(gridConfig).TakeError(),
                                            "EditorRenderPath analytic grid config");
            }
            auto gridApply = impl_->gridOverlay->SetConfig(gridConfig.Unwrap());
            if (gridApply.IsErr()) {
                return duct::PropagateError(std::move(gridApply).TakeError(),
                                            "EditorRenderPath analytic grid apply");
            }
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

        auto regResult = impl_->EnsureViewportTextureRegistered();
        if (regResult.IsErr()) {
            return Result<void>::Err(std::move(regResult).TakeError());
        }

        EditorDrawContext drawContext;
        drawContext.scenePreview = impl_->scene.get();
        drawContext.managedWindows = impl_->uiHost.get();
        if (impl_->viewportTextureRegistered) {
            drawContext.viewportTexture = impl_->viewportTextureId;
            drawContext.viewportTextureAvailable = true;
        }
        auto drawResult = impl_->workbench->Draw(engine, drawContext);
        if (drawResult.IsErr()) {
            return Result<void>::Err(std::move(drawResult).TakeError());
        }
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
            auto aborted = impl_->workbench->AbortEditorFrame(engine);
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

    auto endResult = impl_->uiHost->FinalizeFrame(std::move(uiSession));
    if (endResult.IsErr()) {
        Error failure =
            std::move(endResult).TakeError().WithContext("Editor UI frame finalization failed");
        bool cleanupFailed = impl_->uiHost->State() != EditorUiHostState::Ready;
        if (workbenchFrameActive) {
            auto aborted = impl_->workbench->AbortEditorFrame(engine);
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
        auto workbenchEnd = impl_->workbench->EndEditorFrame(engine);
        if (workbenchEnd.IsErr()) {
            Error failure =
                std::move(workbenchEnd).TakeError().WithContext("Editor product UI commit failed");
            bool cleanupFailed = false;
            auto aborted = impl_->workbench->AbortEditorFrame(engine);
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
    render::ObjectMaskRequest objectMask{
        .selectedSceneEntityIds = selectedEntities.Unwrap(),
    };

    auto previewPrepare = impl_->workbench->PrepareScenePreviewFrame(
        impl_->fallbackViewportSize->width, impl_->fallbackViewportSize->height);
    if (previewPrepare.IsErr()) {
        return discardFinalizedError(
            std::move(previewPrepare)
                .TakeError()
                .WithContext("EditorRenderPath scene preview same-frame extent"));
    }
    const auto viewportSize = previewPrepare.Unwrap();
    auto sceneBegin = impl_->BeginSceneFrameAfterLayout(engine, viewportSize);
    if (sceneBegin.IsErr()) {
        return discardFinalizedError(std::move(sceneBegin).TakeError());
    }
    auto camera = impl_->workbench->SubmitScenePreviewCamera();
    if (camera.IsErr()) {
        return discardFinalizedError(
            std::move(camera).TakeError().WithContext("EditorRenderPath scene preview camera"));
    }
    auto sceneResult = impl_->scene->Extract(
        *impl_->activeSnapshot, impl_->frameContext,
        render_runtime::RenderViewRequest{
            .outputId = render::RenderOutputId{"editor.viewport"},
            .frameKind = render::RenderFrameKind::SceneWithUiComposite,
            .camera = render_runtime::RenderViewExternalCamera{.view = camera.Unwrap()},
            .extent =
                render::RenderExtent2D{.width = viewportSize.width, .height = viewportSize.height},
            .clearColor = impl_->previewClearColor,
            .environmentFallback = impl_->previewEnvironment,
            .objectMask = std::move(objectMask),
        });
    if (sceneResult.IsErr()) {
        return discardFinalizedError(std::move(sceneResult).TakeError());
    }
    auto regResult = impl_->EnsureViewportTextureRegistered();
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
    render_runtime::RenderRuntimeFrameGraphContext sceneContext{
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
    const auto publishedDisplay = impl_->scene->GetPublishedDisplayColor();
    if (!publishedDisplay.has_value() ||
        publishedDisplay->texture.resource == frame_graph::kInvalidResourceHandle) {
        return discardFinalizedUiFrame(
            ErrorCode::InvalidData,
            "EditorRenderPath: scene viewport frame graph resource missing");
    }
    const auto viewportColorResource = publishedDisplay->texture.resource;
    auto& builder = context.frameGraph.GetBuilder();
    if (!context.renderFrameResource.has_value()) {
        return discardFinalizedUiFrame(
            ErrorCode::InvalidData,
            "EditorRenderPath requires frame resource context for UI descriptors");
    }
    const auto* primaryTarget =
        context.FindAcquiredPresentationTarget(context.engine.primaryPresentationTarget);
    const rhi::FrameResourceContext rhiFrameResource{
        .frameSlot = context.renderFrameResource->frameSlot,
        .framesInFlight = context.renderFrameResource->framesInFlight,
        .frameSerial = context.renderFrameResource->frameSerial,
    };
    const std::uint32_t renderFrameSlot = context.renderFrameResource->frameSlot;
    if (primaryTarget != nullptr) {
        const auto acquiredInfo = primaryTarget->info;
        auto& presentationOutput = impl_->setupDesc.outputSet.outputs[1];
        presentationOutput.format = acquiredInfo.colorFormat;
        presentationOutput.extent = {
            .width = acquiredInfo.width,
            .height = acquiredInfo.height,
        };
    }

    // The scene output can be recreated by same-frame dock geometry. Refresh the stable UI
    // texture descriptor before the backend snapshots draw data for every platform viewport.
    if (impl_->viewportTextureRegistered) {
        const auto persistentOutput = impl_->scene->GetPersistentOutput();
        if (!persistentOutput.has_value() || !persistentOutput->texture.IsValid()) {
            return discardFinalizedUiFrame(
                ErrorCode::InvalidData, "EditorRenderPath: persistent viewport texture missing");
        }
        auto updateResult = impl_->uiHost->UpdateTextureForCurrentFrame(
            impl_->viewportTextureId, persistentOutput->texture, impl_->viewportSampler,
            renderFrameSlot);
        if (updateResult.IsErr()) {
            return discardFinalizedUiFrameError(
                std::move(updateResult)
                    .TakeError()
                    .WithContext("Editor viewport texture update failed"));
        }
    }

    if (impl_->uiHost->IsMultiViewportRequired()) {
        const std::array sampledResources{viewportColorResource};
        auto built = impl_->uiHost->BuildMultiViewportFrameGraph(
            context.frameGraph, context.acquiredPresentationTargets, rhiFrameResource,
            impl_->activeSerial, rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F}, sampledResources);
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
        });
    if (passResult.IsErr()) {
        return discardFinalizedUiFrameError(std::move(passResult).TakeError());
    }

    auto viewportRead = builder.Read(viewportColorResource, rhi::ResourceState::ShaderRead,
                                     frame_graph::FrameAccessStage::FragmentShader,
                                     frame_graph::FrameQueueIntent::Graphics);
    if (viewportRead.IsErr()) {
        return discardFinalizedUiFrameError(std::move(viewportRead).TakeError());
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
    auto shutdownPolicy = ResolveEditorWorkbenchShutdownPolicy(context.disposition);
    if (shutdownPolicy.IsErr()) {
        DUCT_LOG_FATAL(kLogCategory, "Editor render path shutdown disposition failed: %s",
                       std::string(shutdownPolicy.GetError().Message()).c_str());
        std::terminate();
    }
    auto& engine = context.engine;
    if (impl_->uiHost) {
        if (impl_->uiHost->HasFinalizedFrame()) {
            auto discarded = impl_->uiHost->DiscardFinalizedFrame();
            if (discarded.IsErr()) {
                DUCT_LOG_FATAL(
                    kLogCategory,
                    "Editor Product UI Host finalized frame discard during shutdown failed: %s",
                    std::string(discarded.GetError().Message()).c_str());
                std::terminate();
            }
        }
        auto drained = impl_->DrainUiFramesForTransition(engine);
        if (drained.IsErr()) {
            DUCT_LOG_FATAL(kLogCategory, "Editor Product UI Host drain during shutdown failed: %s",
                           std::string(drained.GetError().Message()).c_str());
            std::terminate();
        }
    }
    // Workbench teardown resolves the explicit user-state commit/discard policy while the native
    // UI generation is still alive, but only after the GPU has drained.
    if (impl_->workbench) {
        impl_->workbench->Shutdown(engine, shutdownPolicy.Unwrap());
    }
    if (impl_->uiHost) {
        if (impl_->uiHostRetirementSubscriberRegistered) {
            auto unregistered =
                impl_->lifecycle->UnregisterRetirementSubscriber(impl_->uiHost.get());
            if (unregistered.IsErr()) {
                DUCT_LOG_FATAL(
                    kLogCategory,
                    "Editor Product UI Host retirement unsubscribe during shutdown failed: %s",
                    std::string(unregistered.GetError().Message()).c_str());
                std::terminate();
            }
            impl_->uiHostRetirementSubscriberRegistered = false;
        }
        auto shutdown = impl_->uiHost->ShutdownAfterDrain(engine);
        if (shutdown.IsErr()) {
            DUCT_LOG_FATAL(kLogCategory, "Editor Product UI Host shutdown failed: %s",
                           std::string(shutdown.GetError().Message()).c_str());
            std::terminate();
        }
    }
    if (engine.rhiDevice != nullptr && impl_->viewportSampler.IsValid()) {
        engine.rhiDevice->DestroySampler(impl_->viewportSampler);
        impl_->viewportSampler.Reset();
    }
    if (impl_->scene) {
        impl_->scene->ClearOverlayPasses();
    }
    if (impl_->gridOverlay) {
        impl_->gridOverlay->Shutdown();
        impl_->gridOverlay.reset();
    }
    if (impl_->selectionOutline) {
        impl_->selectionOutline->Shutdown();
        impl_->selectionOutline.reset();
    }
    if (impl_->scene) {
        impl_->scene->Shutdown();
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

auto EditorRenderPath::OnCloseRequested(app::EngineContext& engine) -> Result<app::CloseDecision> {
    if (!impl_ || !impl_->workbench) {
        return Result<app::CloseDecision>::Err(ErrorCode::InvalidData,
                                               "EditorRenderPath close requested before workbench",
                                               duct::ErrorSubsystem::Editor);
    }
    return impl_->workbench->OnCloseRequested(engine);
}

auto EditorRenderPath::BeginRenderFrame(app::EngineContext& engine) -> Result<void> {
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

    auto fallbackViewportExtent = ResolveEditorViewportFallbackExtent(engine);
    if (fallbackViewportExtent.IsErr()) {
        return Result<void>::Err(std::move(fallbackViewportExtent).TakeError());
    }
    const auto fallbackViewportExtentValue = fallbackViewportExtent.Unwrap();
    impl_->fallbackViewportSize = EditorViewportSize{
        .width = fallbackViewportExtentValue.width,
        .height = fallbackViewportExtentValue.height,
    };
    impl_->renderFramePreparationActive = true;
    return Result<void>::Ok();
}

auto EditorRenderPath::BindFrameResourceContext(app::RenderFrameResourceContext context)
    -> Result<void> {
    const auto validation =
        app::ValidateRenderFrameResourceBinding(app::RenderFrameResourceBindingDesc{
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

auto EditorRenderPath::AbortRenderFrame(render::RenderFrameAbortReason reason) -> Result<void> {
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    if (!impl_->activeToken.has_value()) {
        impl_->renderFramePreparationActive = false;
        impl_->fallbackViewportSize.reset();
        return Result<void>::Ok();
    }
    Result<void> discard = Result<void>::Ok();
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        discard = impl_->uiHost->DiscardFinalizedFrame();
    }
    auto abort = impl_->lifecycle->Abort(*impl_->activeToken, reason);
    auto pipelineEnd = impl_->scene->EndFrame(impl_->activeSerial, false);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    impl_->renderFramePreparationActive = false;
    impl_->fallbackViewportSize.reset();
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    auto cancellation = impl_->lifecycle->CancelUnsubmittedFrame(impl_->activeSerial);
    if (discard.IsErr()) {
        return discard;
    }
    if (abort.IsErr()) {
        return abort;
    }
    if (pipelineEnd.IsErr()) {
        return pipelineEnd;
    }
    if (retire.IsErr()) {
        return retire;
    }
    return cancellation;
}

auto EditorRenderPath::AbortPreparedRenderFrameWithoutGpuWork(render::RenderFrameAbortReason reason)
    -> Result<void> {
    (void)reason;
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    if (!impl_->activeToken.has_value()) {
        impl_->renderFramePreparationActive = false;
        impl_->fallbackViewportSize.reset();
        return Result<void>::Ok();
    }
    std::vector<Error> cleanupFailures;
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
    auto cleanup = app::detail::CompletePreparedRenderFrameAbort(
        *impl_->lifecycle, impl_->activeSerial, std::move(cleanupFailures), "EditorRenderPath");
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    impl_->renderFramePreparationActive = false;
    impl_->fallbackViewportSize.reset();
    return cleanup;
}

auto EditorRenderPath::NotifySubmittedRenderFrameDeviceLost(std::string_view message)
    -> Result<void> {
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

auto EditorRenderPath::PrepareRenderFrameSubmission() -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorRenderPath PrepareSubmission without active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->lifecycle->PrepareSubmission(*impl_->activeToken);
}

auto EditorRenderPath::ConfirmRenderFrameGpuSubmission() -> Result<void> {
    auto confirm = impl_->lifecycle->ConfirmGpuSubmission(impl_->activeSerial);
    if (confirm.IsErr()) {
        return confirm;
    }
    return impl_->scene->EndFrame(impl_->activeSerial, true);
}

auto EditorRenderPath::PresentRenderFrame() -> Result<void> {
    auto present = impl_->lifecycle->Present();
    if (present.IsOk() && impl_->uiHost != nullptr) {
        const auto& extent = impl_->setupDesc.outputSet.outputs[1].extent;
        impl_->uiHost->NotifyPresentSucceeded(extent.width, extent.height);
        if (impl_->uiFrameErrorBannerDrawnThisFrame) {
            impl_->pendingUiFrameErrorBanner.reset();
        }
        impl_->uiFrameErrorBannerDrawnThisFrame = false;
    }
    return present;
}

auto EditorRenderPath::RetireRenderFrame() -> Result<void> {
    if (!impl_->activeFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorRenderPath RetireRenderFrame requires a bound RHI frame resource context",
            duct::ErrorSubsystem::Editor);
    }
    const auto frameResource = *impl_->activeFrameResource;
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    impl_->renderFramePreparationActive = false;
    impl_->fallbackViewportSize.reset();
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    auto track = impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, frameResource);
    if (retire.IsErr()) {
        return retire;
    }
    return track;
}

auto EditorRenderPath::CurrentRenderFrameSlot() const -> Result<std::uint32_t> {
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
    return impl_->uiHost->CollectSupplementalPresentationTargets();
}

auto EditorRenderPath::OnSupplementalPresentationFrameResult(
    app::EngineContext& engine, const app::SupplementalPresentationFrameResult& result)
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

    imgui_backend::SupplementalPresentationFrameReportView report;
    if (const auto* inactive = std::get_if<app::SupplementalPresentationInactiveResult>(&result)) {
        report.unavailable = inactive->unavailable;
        report.failedAcquires = inactive->failedAcquires;
        report.submitted = false;
    } else if (const auto* submitted =
                   std::get_if<app::SupplementalPresentationSubmittedResult>(&result)) {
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

    auto processed = impl_->uiHost->ProcessSupplementalPresentationFrameReport(report);
    if (processed.IsErr()) {
        return processed;
    }
    auto faults = impl_->uiHost->TakeSupplementalPresentationFaults();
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

auto EditorRenderPath::ServiceSupplementalPresentationRetirementsAtSafePoint(
    app::EngineContext& engine) -> Result<void> {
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
    auto serviced = impl_->uiHost->ServiceSupplementalPresentationRetirements(
        rhi::PresentationRetirementServiceMode::AllowPresentQueueDrain);
    if (serviced.IsErr()) {
        return serviced;
    }
    auto faults = impl_->uiHost->TakeSupplementalPresentationFaults();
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
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (impl_->uiHost == nullptr) {
        return Result<ER>::Ok(ER::PassThrough);
    }
    if (event.type == ET::WindowDisplayScaleChanged && engine.window != nullptr &&
        event.windowId == engine.window->Id()) {
        impl_->pendingPrimaryDisplayScale = event.data.windowDisplayScale.scale;
    }
    auto eventResult = impl_->uiHost->ProcessEvent(event);
    if (eventResult.IsErr()) {
        return Result<ER>::Err(std::move(eventResult).TakeError());
    }

    // System events must never be consumed — the application loop must see them.
    switch (event.type) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowFramebufferResize:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    impl_->workbench->SetInputCaptureState(EditorInputCaptureState{
        .imguiInitialized = eventResult.Unwrap().initialized,
        .wantCaptureKeyboard = eventResult.Unwrap().capture.wantCaptureKeyboard,
        .wantTextInput = eventResult.Unwrap().capture.wantTextInput,
    });
    if (eventResult.Unwrap().interactionFrozen) {
        return Result<ER>::Ok(ER::Consumed);
    }
    return impl_->workbench->HandleEvent(engine, event);
}

auto EditorRenderPath::PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                             app::RenderFrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::FrameGraphPhysicalization> {
    return impl_->scene->PhysicalizeFrameGraph(graph,
                                               rhi::FrameResourceContext{
                                                   .frameSlot = frameResource.frameSlot,
                                                   .framesInFlight = frameResource.framesInFlight,
                                                   .frameSerial = frameResource.frameSerial,
                                               },
                                               rollbackToken);
}

auto EditorRenderPath::SubmitPhysicalizedFrame(app::RenderFrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token) -> Result<void> {
    return impl_->scene->SubmitPhysicalizedFrame(
        rhi::FrameResourceContext{
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .frameSerial = frameResource.frameSerial,
        },
        token);
}

auto EditorRenderPath::AbortPhysicalizedFrame(app::RenderFrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token,
                                              app::PhysicalizedFrameAbortReason reason)
    -> Result<void> {
    (void)reason;
    return impl_->scene->AbortPhysicalizedFrame(
        rhi::FrameResourceContext{
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .frameSerial = frameResource.frameSerial,
        },
        token);
}

} // namespace duct::editor
