#include "editor_render_path_internal.h"

#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor_asset_thumbnails.h"
#include "editor_lighting_bake_trace.h"
#include "editor_memory_sampling.h"
#include "editor_product_ui_host.h"
#include "editor_thumbnail_preview.h"
#include "editor_ui_scale_policy.h"
#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/memory_sampling.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/platform/input.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/overlays/world_line_overlay.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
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
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor {

using render_path_detail::kLogCategory;

namespace {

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

// Submits one editor-owned memory sample at most once per second on the render owner thread.
// Groups with no reachable owner stay empty so the sampler records unavailable instead of a
// fabricated zero; a failed services lookup only degrades the command-stack group and never
// fails the frame.
void EditorRenderPath::Impl::SubmitMemorySampleIfDue(app::EngineContext& engine) {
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

void EditorRenderPath::Impl::RecordRecoverableUiFrameFailure(Error failure) {
    pendingUiFrameErrorBanner = FormatError(failure);
    recoverableFrameFailure = std::move(failure);
    uiFrameErrorBannerDrawnThisFrame = false;
}

auto EditorRenderPath::Impl::DrawUiFrameErrorPresentation(platform::Window& window,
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
    DUCT_TRY_ASSIGN(auto root, dgui::WindowScope::Begin(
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

auto EditorRenderPath::Impl::EnsureViewportSampler(app::EngineContext& engine) -> Result<void> {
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

auto EditorRenderPath::Impl::EnsureProductUiHostInitialized(app::EngineContext& engine)
    -> Result<void> {
    if (uiHost == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorRenderPath has no Product UI Host",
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
    auto hostDesc = BuildProductUiHostDesc(shaderDir, setupDesc.framesInFlight.maxFramesInFlight);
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

auto EditorRenderPath::Impl::EnsureUiHostRetirementSubscription() -> Result<void> {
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

auto EditorRenderPath::Impl::DrainUiFramesForTransition(app::EngineContext& engine)
    -> Result<void> {
    if (!lifecycle.has_value() || lifecycle->State() != render::FrameLifecycleState::Idle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath UI transition requires an idle render lifecycle",
                                 duct::ErrorSubsystem::Editor);
    }
    if (uiHost == nullptr || uiHost->HasFinalizedFrame()) {
        return Result<void>::Err(ErrorCode::InvalidData,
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

auto EditorRenderPath::Impl::PrepareUiTransitionsBeforeRenderFrame(app::EngineContext& engine)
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
        DUCT_TRY_ASSIGN(scaleChanged, uiHost->WouldScaleChange(userScale, notifiedDisplayScale));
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

auto EditorRenderPath::Impl::EnsureViewportTexturesRegistered(std::size_t viewCount)
    -> Result<void> {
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
        drawContext.sceneLoading = impl_->sceneLoading;
        std::optional<render::MaterialStreamingMetrics> profilerStreaming;
        if (impl_->workbench->ShowsProfiler()) {
            profilerStreaming = impl_->scene->GetMaterialStreamingMetrics();
            drawContext.profilerStreaming = &*profilerStreaming;
        }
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
        const bool suppressNativeTextInput =
            workbenchFrameActive && impl_->workbench->Domain().ViewportNavigationCaptured();
        return impl_->uiHost->FinalizeFrame(std::move(uiSession), suppressNativeTextInput);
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
        if (playOutput != view.outputId)
            view.hiddenSceneEntityIds = hiddenEntities.Unwrap();
    }
    auto requestedViews = impl_->renderViews;
    if (impl_->thumbnailView)
        requestedViews.push_back(*impl_->thumbnailView);
    for (const auto& view : impl_->lightingCaptureViews)
        requestedViews.push_back(view.request);
    auto sceneResult = impl_->scene->Extract(*impl_->activeSnapshot, impl_->frameContext,
                                             std::move(requestedViews), engine.renderDeltaSeconds,
                                             engine.recordsFrameQueueBatches);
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

} // namespace duct::editor
