#include "editor_render_path.h"

#include "editor-app/app/workbench/editor_workbench.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor_ui_frame_session.h"
#include "editor_interactive_resize_controller.h"
#include "editor_product_ui_backend.h"
#include "editor_ui_runtime_assets.h"

#include "engine/application/engine_context.h"
#include "engine/application/render_frame_resource_binding.h"
#include "engine/application/rhi_frame_retirement_waiter.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"EditorRenderPath"};
constexpr render::OwnerThreadToken kEditorRenderOwner{1};
constexpr std::uint32_t kEditorFramesInFlight = 2;

[[nodiscard]] auto ValidateEditorRenderContext(const app::EngineContext& context) -> Result<void> {
    if (!context.window) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing Window");
    }
    auto renderDeviceResult = app::ValidateRenderDeviceContext(context);
    if (renderDeviceResult.IsErr()) {
        return renderDeviceResult;
    }
    if (!context.vfs || !context.assetRegistry || !context.resourceRegistry) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EngineContext is missing resource services");
    }
    if (!context.world || !context.sceneWorld || !context.computeWorldTransforms) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing scene services");
    }
    if (!context.jobSystem) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing JobSystem");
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
        .window = context.window,
        .rhiDevice = context.rhiDevice,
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
                                                   "Editor composite setup requires an RHI device");
    }
    auto swapchainResult = engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<render::RenderExtent2D>::Err(swapchainResult.GetError(),
                                                   "Editor composite swapchain query failed: " +
                                                       std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    return Result<render::RenderExtent2D>::Ok(
        render::RenderExtent2D{.width = swapchain.GetWidth(), .height = swapchain.GetHeight()});
}

[[nodiscard]] auto BuildEditorCompositeOutputSet(app::EngineContext& engine,
                                                 const render_runtime::RenderRuntimeInstance* scene,
                                                 render::RenderExtent2D viewportExtent)
    -> Result<render::RenderOutputSetDesc> {
    if (engine.rhiDevice == nullptr) {
        return Result<render::RenderOutputSetDesc>::Err(
            ErrorCode::InvalidData, "Editor composite setup requires an RHI device");
    }
    if (viewportExtent.width == 0 || viewportExtent.height == 0) {
        return Result<render::RenderOutputSetDesc>::Err(
            ErrorCode::InvalidData, "Editor composite viewport output extent must be non-zero");
    }
    auto swapchainResult = engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<render::RenderOutputSetDesc>::Err(
            swapchainResult.GetError(), "Editor composite swapchain query failed: " +
                                            std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();

    render::RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(render::RenderOutputDesc{
        .outputId = render::RenderOutputId{"editor.viewport"},
        .surfaceId = render::RenderSurfaceId{"editor.scene.viewport"},
        .kind = render::RenderOutputKind::ViewportTexture,
        .format = scene != nullptr ? scene->GetViewportColorFormat() : rhi::Format::R8G8B8A8_UNorm,
        .extent = viewportExtent,
        .extentPolicy = render::RenderViewportExtentPolicy::SameFrameLayoutResolved,
    });
    outputSet.outputs.push_back(render::RenderOutputDesc{
        .outputId = render::RenderOutputId{"editor.swapchain"},
        .surfaceId = render::RenderSurfaceId{"application.window.swapchain"},
        .kind = render::RenderOutputKind::Swapchain,
        .format = swapchain.GetFormat(),
        .extent =
            render::RenderExtent2D{
                .width = swapchain.GetWidth(),
                .height = swapchain.GetHeight(),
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
        return Result<render::RenderSetupDesc>::Err(
            fallbackViewportExtent.GetError(), std::string(fallbackViewportExtent.GetMessage()));
    }
    auto outputSetResult =
        BuildEditorCompositeOutputSet(engine, scene, fallbackViewportExtent.Unwrap());
    if (outputSetResult.IsErr()) {
        return Result<render::RenderSetupDesc>::Err(outputSetResult.GetError(),
                                                    std::string(outputSetResult.GetMessage()));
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
        return Result<void>::Err(orderResult.GetError(), std::string(orderResult.GetMessage()));
    }
    const auto order = orderResult.Unwrap();
    if (order.size() != 3 || order[0] != render::RenderFrameParticipant::UiLayoutPhase ||
        order[1] != render::RenderFrameParticipant::SceneViewportPhase ||
        order[2] != render::RenderFrameParticipant::UiDrawPhase) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor composite frame must use UiLayoutPhase -> SceneViewportPhase -> UiDrawPhase");
    }
    return Result<void>::Ok();
}

} // namespace

// ── Impl ────────────────────────────────────────────────────────────────────

struct EditorRenderPath::Impl {
    std::string shaderDir;

    std::unique_ptr<render_runtime::RenderRuntimeInstance> scene;
    std::unique_ptr<imgui_backend::ImGuiBackend> imgui;
    render::RenderSetupDesc setupDesc;
    app::RhiFrameRetirementWaiter retirementWaiter;
    std::optional<render::RenderFrameLifecycle> lifecycle;
    std::optional<render::FrameToken> activeToken;
    std::optional<app::RenderFrameResourceContext> activeFrameResource;
    std::optional<render::RenderFrameSnapshot> activeSnapshot;
    render::FrameContext frameContext;
    render::RenderFrameSerial activeSerial{};
    std::shared_ptr<render_overlays::AnalyticGridOverlayPass> gridOverlay;

    bool imguiInitialized = false;
    std::optional<imgui_backend::UiBackendFinalizedFrameToken> uiFinalizedFrame;
    float fontDpiScale = 1.0F;
    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;

    // E3 — Viewport panel: the offscreen ViewportColor (tonemapped LDR) is
    // registered with the UI backend as a stable texture handle and drawn via
    // the DGUI viewport surface. The panel's observed content size is applied before the
    // scene preview pipeline begins the next frame.
    rhi::SamplerHandle viewportSampler{};
    ui_runtime::UiTextureHandle viewportTextureId{};
    bool viewportTextureRegistered = false;
    EditorInteractiveResizeController resizeController;
    std::vector<ui_runtime::UiIconAtlasDesc> iconAtlases{};
    ui_runtime::UiTexturePolicyDesc texturePolicy{};

    std::unique_ptr<EditorWorkbench> workbench;

    // Lazily initialise the ImGui backend on the first Tick().
    // The frame slot is only needed later when updating per-frame descriptors.
    //
    // Takes the per-frame EngineContext by reference rather than caching one: the
    // EngineContext handed to Create() is a local in Application::Create() and is
    // gone by the time the first frame runs.  The game loop passes a fresh, valid
    // EngineContext into Tick() each frame, so we use that.
    [[nodiscard]] auto EnsureImGuiInitialized(app::EngineContext& engine) -> Result<void> {
        if (imguiInitialized) {
            return Result<void>::Ok();
        }

        auto uiBackend = InitializeEditorProductUiBackend(
            *imgui, engine, setupDesc.framesInFlight.maxFramesInFlight, shaderDir,
            "EditorRenderPath");
        if (uiBackend.IsErr()) {
            return Result<void>::Err(uiBackend.GetError(), std::string(uiBackend.GetMessage()));
        }
        auto uiBackendInfo = uiBackend.Unwrap();
        iconAtlases = std::move(uiBackendInfo.iconAtlases);
        texturePolicy = uiBackendInfo.texturePolicy;

        // Create the sampler used to display the ViewportColor texture. Linear
        // filtering with clamp-to-edge is the standard choice for a fullscreen
        // blit of an offscreen color target into the DGUI viewport surface.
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
            imgui->Shutdown();
            return Result<void>::Err(samplerResult.GetError(),
                                     "EditorRenderPath viewport sampler: " +
                                         std::string(samplerResult.GetMessage()));
        }
        viewportSampler = samplerResult.Unwrap();
        auto swapchain = engine.rhiDevice->GetSwapchain();
        if (swapchain.IsErr()) {
            engine.rhiDevice->DestroySampler(viewportSampler);
            viewportSampler.Reset();
            imgui->Shutdown();
            return Result<void>::Err(swapchain.GetError(), std::string(swapchain.GetMessage()));
        }
        auto resize = resizeController.Initialize(*engine.rhiDevice, *imgui, *engine.window,
                                                  swapchain.Unwrap().get().GetFormat());
        if (resize.IsErr()) {
            engine.rhiDevice->DestroySampler(viewportSampler);
            viewportSampler.Reset();
            imgui->Shutdown();
            return Result<void>::Err(resize.GetError(),
                                     "Editor resize snapshot: " + std::string(resize.GetMessage()));
        }
        imguiInitialized = true;
        fontDpiScale = uiBackendInfo.dpiScale;

        DUCT_LOG_INFO(kLogCategory, "Editor ImGui backend initialized (%u frames in flight)",
                      uiBackendInfo.framesInFlight);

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
        const rhi::TextureHandle viewportColor = scene->GetViewportColor();
        if (!viewportColor.IsValid()) {
            // Not yet created (no frame rendered). Not an error — try next frame.
            return Result<void>::Ok();
        }
        auto idResult = imgui->RegisterTexture(viewportColor, viewportSampler);
        if (idResult.IsErr()) {
            return Result<void>::Err(idResult.GetError(),
                                     "EditorRenderPath viewport texture register: " +
                                         std::string(idResult.GetMessage()));
        }
        viewportTextureId = idResult.Unwrap();
        viewportTextureRegistered = true;
        return Result<void>::Ok();
    }
};

// ── Lifecycle ────────────────────────────────────────────────────────────────

EditorRenderPath::EditorRenderPath() noexcept = default;
EditorRenderPath::~EditorRenderPath() = default;

// ── Factory ──────────────────────────────────────────────────────────────────

auto EditorRenderPath::Create(app::EngineContext& context, const std::string& shaderDir)
    -> Result<std::unique_ptr<EditorRenderPath>> {
    auto validateResult = ValidateEditorRenderContext(context);
    if (validateResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            validateResult.GetError(), std::string(validateResult.GetMessage()));
    }

    auto sceneOptions = EditorViewportController::BuildScenePreviewCreateOptions();
    auto shaderLibrary = shader::ShaderLibrary::LoadFromPackageRoot(shaderDir);
    if (shaderLibrary.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            shaderLibrary.GetError(), "EditorRenderPath shader library load failed: " +
                                          std::string(shaderLibrary.GetMessage()));
    }
    auto shaderService = std::move(shaderLibrary).Unwrap();

    auto pipelineProvider = render_pipeline_forward_runtime::CreateForwardRenderRuntimeProvider();
    render_runtime::RenderRuntimePipelineRegistry pipelineRegistry;
    auto providerRegistration = pipelineRegistry.Register(std::move(pipelineProvider));
    if (providerRegistration.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            providerRegistration.GetError(), "EditorRenderPath forward provider registration: " +
                                                 std::string(providerRegistration.GetMessage()));
    }

    auto runtimeContext = ToRenderRuntimeContext(context);
    auto sceneResult =
        render_runtime::RenderRuntimeInstance::Create(render_runtime::RenderRuntimeCreateDesc{
            .context = runtimeContext,
            .shaderLibrary = shaderService,
            .options = sceneOptions,
            .pipelineId = render_pipeline_forward::kForwardRenderPipelineId,
            .pipelineRegistry = &pipelineRegistry,
        });
    if (sceneResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            sceneResult.GetError(),
            "EditorRenderPath scene: " + std::string(sceneResult.GetMessage()));
    }

    auto phaseOrder = ValidateEditorCompositePhaseOrder();
    if (phaseOrder.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            phaseOrder.GetError(),
            "EditorRenderPath lifecycle phase guard: " + std::string(phaseOrder.GetMessage()));
    }

    auto scene = std::move(sceneResult).Unwrap();
    auto sceneClear = scene->SetClearColor(EditorViewportController::BuildPreviewClearColor());
    if (sceneClear.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            sceneClear.GetError(),
            "EditorRenderPath scene clear color: " + std::string(sceneClear.GetMessage()));
    }
    auto previewEnvironment =
        scene->SetEnvironmentOverride(EditorViewportController::BuildPreviewEnvironmentOverride());
    if (previewEnvironment.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            previewEnvironment.GetError(), "EditorRenderPath preview environment: " +
                                               std::string(previewEnvironment.GetMessage()));
    }
    auto gridOverlay = render_overlays::AnalyticGridOverlayPass::Create(
        render_overlays::AnalyticGridOverlayPassCreateDesc{
            .device = context.rhiDevice,
            .shaderLibrary = &shaderService,
        });
    if (gridOverlay.IsErr()) {
        scene->Shutdown();
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            gridOverlay.GetError(),
            "EditorRenderPath analytic grid overlay: " + std::string(gridOverlay.GetMessage()));
    }
    auto gridOverlayPass = gridOverlay.Unwrap();
    auto overlayInstall = scene->ConfigureOverlayPasses(render::RenderOverlaySetDesc{
        .passes =
            {
                render::RenderOverlayPassDesc{
                    .id = "duct.editor.overlay.analytic_grid",
                    .phase = render::RenderOverlayPhase::SceneColorBeforeTonemap,
                    .readsSceneDepth = true,
                    .writesSceneColor = true,
                    .pass = gridOverlayPass,
                },
            },
    });
    if (overlayInstall.IsErr()) {
        gridOverlayPass->Shutdown();
        scene->Shutdown();
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            overlayInstall.GetError(),
            "EditorRenderPath scene overlay install: " + std::string(overlayInstall.GetMessage()));
    }

    auto setupDescResult = BuildEditorCompositeSetupDesc(context, scene.get());
    if (setupDescResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            setupDescResult.GetError(),
            "EditorRenderPath RenderSetup: " + std::string(setupDescResult.GetMessage()));
    }
    auto setupDesc = std::move(setupDescResult).Unwrap();
    auto setupValidation =
        render::ValidateRenderSetupDesc(setupDesc, EditorCompositeCapabilities());
    if (setupValidation.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            setupValidation.GetError(), "EditorRenderPath RenderSetup validation: " +
                                            std::string(setupValidation.GetMessage()));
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
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            lifecycleResult.GetError(),
            "EditorRenderPath lifecycle: " + std::string(lifecycleResult.GetMessage()));
    }

    path->impl_->shaderDir = shaderDir;
    path->impl_->scene = std::move(scene);
    path->impl_->gridOverlay = std::move(gridOverlayPass);
    path->impl_->imgui = std::make_unique<imgui_backend::ImGuiBackend>();
    path->impl_->workbench = std::make_unique<EditorWorkbench>();
    path->impl_->setupDesc = std::move(setupDesc);
    path->impl_->lifecycle = std::move(lifecycleResult).Unwrap();

    auto workbenchResult = path->impl_->workbench->Initialize(context, EditorWorkbenchDesc{});
    if (workbenchResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            workbenchResult.GetError(),
            "EditorRenderPath workbench: " + std::string(workbenchResult.GetMessage()));
    }

    DUCT_LOG_INFO(kLogCategory, "Editor render path created");
    return Result<std::unique_ptr<EditorRenderPath>>::Ok(std::move(path));
}

// ── IRenderPath interface ────────────────────────────────────────────────────

auto EditorRenderPath::Name() const noexcept -> std::string_view {
    return "editor";
}

auto EditorRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorRenderPath Tick: scene missing");
    }

    // 1. Lazily initialise ImGui.
    //    Uses the per-frame EngineContext — never a cached pointer (the Create()
    //    context is a local that no longer exists by the first frame).
    auto initResult = impl_->EnsureImGuiInitialized(engine);
    if (initResult.IsErr()) {
        return initResult;
    }

    auto dpiScale = engine.window->GetDisplayScale();
    if (dpiScale.IsErr()) {
        return Result<void>::Err(dpiScale.GetError(), "EditorRenderPath dpi scale: " +
                                                          std::string(dpiScale.GetMessage()));
    }
    if (std::abs(dpiScale.Unwrap() - impl_->fontDpiScale) > 0.01F) {
        impl_->resizeController.Shutdown(*engine.rhiDevice);
        impl_->imgui->Shutdown();
        if (impl_->viewportSampler.IsValid()) {
            engine.rhiDevice->DestroySampler(impl_->viewportSampler);
            impl_->viewportSampler.Reset();
        }
        impl_->viewportTextureRegistered = false;
        impl_->viewportTextureId = {};
        impl_->uiFinalizedFrame.reset();
        impl_->imguiInitialized = false;
        auto rebuild = impl_->EnsureImGuiInitialized(engine);
        if (rebuild.IsErr()) {
            return Result<void>::Err(rebuild.GetError(), "EditorRenderPath DPI rebuild: " +
                                                             std::string(rebuild.GetMessage()));
        }
    }

    // Load editor-owned dock layout after the ImGui backend has created the
    // context and before the first frame creates shell/panel windows.
    auto layoutResult = impl_->workbench->LoadLayoutIfNeeded();
    if (layoutResult.IsErr()) {
        return layoutResult;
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

    auto* dguiRuntime = impl_->workbench->DguiRuntime();
    auto* uiRuntime = impl_->workbench->UiRuntime();
    if (dguiRuntime == nullptr || uiRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath requires active workbench UI runtimes");
    }
    auto sessionResult =
        EditorUiFrameSession::Begin(*impl_->imgui, *engine.window, *dguiRuntime, *uiRuntime, dt);
    if (sessionResult.IsErr()) {
        return Result<void>::Err(sessionResult.GetError(),
                                 std::string(sessionResult.GetMessage()));
    }
    auto uiSession = std::move(sessionResult).Unwrap();
    bool workbenchFrameActive = false;

    auto semanticResult = [&]() -> Result<void> {
        auto captureState = impl_->imgui->InputCaptureState();
        if (captureState.IsErr()) {
            return Result<void>::Err(captureState.GetError(),
                                     std::string(captureState.GetMessage()));
        }
        impl_->workbench->SetInputCaptureState(EditorInputCaptureState{
            .imguiInitialized = impl_->imguiInitialized,
            .wantCaptureMouse = captureState.Unwrap().wantCaptureMouse,
            .wantCaptureKeyboard = captureState.Unwrap().wantCaptureKeyboard,
        });

        EditorFrameDesc frameDesc;
        auto dguiFrame = uiSession.ActiveDguiFrame();
        if (dguiFrame.IsErr()) {
            return Result<void>::Err(dguiFrame.GetError(), std::string(dguiFrame.GetMessage()));
        }
        frameDesc.dguiFrame = &dguiFrame.Unwrap().get();
        frameDesc.scenePreview = impl_->scene.get();
        frameDesc.fontResolver = &impl_->imgui->GetFontResolver();
        frameDesc.iconAtlases = impl_->iconAtlases;
        frameDesc.iconManifest = ui_runtime::GeneratedEditorIconManifest();
        frameDesc.texturePolicy = impl_->texturePolicy;
        frameDesc.input =
            impl_->resizeController.FreezesInteraction() ? nullptr : engine.input;
        frameDesc.deltaSeconds = impl_->resizeController.FreezesInteraction() ? 0.0F : dt;
        frameDesc.dpiScale = impl_->fontDpiScale;
        auto workbenchBegin = impl_->workbench->BeginEditorFrame(engine, frameDesc);
        if (workbenchBegin.IsErr()) {
            return Result<void>::Err(workbenchBegin.GetError(),
                                     std::string(workbenchBegin.GetMessage()));
        }
        workbenchFrameActive = true;

        if (impl_->gridOverlay) {
            auto gridConfig = impl_->workbench->BuildAnalyticGridOverlayConfig();
            if (gridConfig.IsErr()) {
                return Result<void>::Err(
                    gridConfig.GetError(), "EditorRenderPath analytic grid config: " +
                                               std::string(gridConfig.GetMessage()));
            }
            auto gridApply = impl_->gridOverlay->SetConfig(gridConfig.Unwrap());
            if (gridApply.IsErr()) {
                return Result<void>::Err(
                    gridApply.GetError(), "EditorRenderPath analytic grid apply: " +
                                              std::string(gridApply.GetMessage()));
            }
        }

        if (!impl_->activeSnapshot.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorRenderPath Tick requires an active render snapshot");
        }
        auto sceneResult = impl_->scene->Extract(*impl_->activeSnapshot, impl_->frameContext);
        if (sceneResult.IsErr()) {
            return Result<void>::Err(sceneResult.GetError(),
                                     std::string(sceneResult.GetMessage()));
        }
        auto regResult = impl_->EnsureViewportTextureRegistered();
        if (regResult.IsErr()) {
            return Result<void>::Err(regResult.GetError(), std::string(regResult.GetMessage()));
        }

        EditorDrawContext drawContext;
        drawContext.scenePreview = impl_->scene.get();
        if (impl_->viewportTextureRegistered) {
            drawContext.viewportTexture = impl_->viewportTextureId;
            drawContext.viewportTextureAvailable = true;
        }
        auto drawResult = impl_->workbench->Draw(engine, drawContext);
        if (drawResult.IsErr()) {
            return Result<void>::Err(drawResult.GetError(), std::string(drawResult.GetMessage()));
        }

        auto workbenchEnd = impl_->workbench->EndEditorFrame(engine);
        if (workbenchEnd.IsErr()) {
            return Result<void>::Err(workbenchEnd.GetError(),
                                     std::string(workbenchEnd.GetMessage()));
        }
        workbenchFrameActive = false;
        return Result<void>::Ok();
    }();

    if (semanticResult.IsErr()) {
        if (workbenchFrameActive) {
            auto aborted = impl_->workbench->AbortEditorFrame(engine);
            if (aborted.IsErr()) {
                auto hostAbort = uiSession.Abort();
                if (hostAbort.IsErr()) {
                    return Result<void>::Err(hostAbort.GetError(),
                                             std::string(hostAbort.GetMessage()));
                }
                return Result<void>::Err(aborted.GetError(), std::string(aborted.GetMessage()));
            }
        }
        auto aborted = uiSession.Abort();
        if (aborted.IsErr()) {
            return aborted;
        }
        return Result<void>::Err(semanticResult.GetError(),
                                 std::string(semanticResult.GetMessage()));
    }

    auto endResult = uiSession.End();
    if (endResult.IsErr()) {
        return Result<void>::Err(endResult.GetError(), std::string(endResult.GetMessage()));
    }
    impl_->uiFinalizedFrame = endResult.Unwrap();

    return Result<void>::Ok();
}

auto EditorRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context) -> Result<void> {
    if (!impl_->uiFinalizedFrame.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath requires a finalized UI frame token");
    }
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
    };
    if (!impl_->activeSnapshot.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath BuildFrameGraph requires an active snapshot");
    }
    auto sceneResult =
        impl_->scene->BuildFrameGraph(*impl_->activeSnapshot, impl_->frameContext, sceneContext);
    if (sceneResult.IsErr()) {
        return sceneResult;
    }
    const auto viewportColorResource = impl_->scene->GetViewportColorFrameGraphResource();
    if (viewportColorResource == frame_graph::kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath: scene viewport frame graph resource missing");
    }
    auto& builder = context.frameGraph.GetBuilder();
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorRenderPath requires frame resource context for UI descriptors");
    }
    const std::uint32_t renderFrameSlot = context.renderFrameResource->frameSlot;
    const auto backbuffer = builder.ImportBackbuffer(
        "swapchain", frame_graph::FrameGraphTextureDesc{
                         .width = impl_->setupDesc.outputSet.outputs[1].extent.width,
                         .height = impl_->setupDesc.outputSet.outputs[1].extent.height,
                         .format = impl_->setupDesc.outputSet.outputs[1].format,
                         .initialState = rhi::ResourceState::Present,
                         .debugName = "editor.swapchain",
                         .importedOwnership = frame_graph::ImportedResourceOwnership::Swapchain,
                         .lifetime = frame_graph::FrameResourceLifetime::ImportedCurrentFrame,
                         .outputKind = frame_graph::FrameOutputKind::Swapchain,
                         .outputPolicy = frame_graph::FrameOutputPolicy::DirectPresent,
                         .frameSerial = context.renderFrameResource->frameSerial,
                         .frameSlot = context.renderFrameResource->frameSlot,
                     });
    auto resizeResources =
        impl_->resizeController.PrepareFrameGraph(builder, *impl_->imgui, renderFrameSlot);
    if (resizeResources.IsErr()) {
        return Result<void>::Err(resizeResources.GetError(),
                                 std::string(resizeResources.GetMessage()));
    }

    // Add pass 3 — clear the swapchain and record ImGui draw data into it.
    // frameSlot is queried inside the execute callback because that is the
    // correct time (the callback runs in the same frame as the BeginFrame that
    // advanced the slot, but after the graph has been built).
    auto passResult = builder.BeginPass(
        "editor_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot](frame_graph::ExecuteContext& ctx) -> Result<void> {
            // Query swapchain dimensions and format.
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "Editor swapchain pass: " +
                                             std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            // Refresh the Viewport texture's descriptor for this frame slot. The
            // ViewportColor handle may have been recreated this frame (panel
            // resize), so point the stable UiTextureId at the current handle.
            // UpdateTexture only writes the current (safe) slot and lazily
            // refreshes the others, so an in-flight command list is never
            // disturbed. Skipped until the texture has been registered.
            if (impl_->viewportTextureRegistered) {
                auto updateResult = impl_->imgui->UpdateTexture(
                    impl_->viewportTextureId, impl_->scene->GetViewportColor(),
                    impl_->viewportSampler, renderFrameSlot);
                if (updateResult.IsErr()) {
                    return Result<void>::Err(updateResult.GetError(),
                                             "Editor viewport texture update: " +
                                                 std::string(updateResult.GetMessage()));
                }
            }

            // Build a swapchain RenderingInfo: clear to black, finalState Present.
            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::Swapchain;
            renderingInfo.colorAttachment.format = swapchain.GetFormat();
            renderingInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::Present;
            renderingInfo.renderWidth = swapchain.GetWidth();
            renderingInfo.renderHeight = swapchain.GetHeight();
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto beginResult = ctx.commandList.BeginRendering(renderingInfo);
            if (beginResult.IsErr()) {
                return beginResult;
            }

            auto renderResult = impl_->imgui->Render(ctx.commandList, renderFrameSlot,
                                                     *impl_->uiFinalizedFrame);
            if (renderResult.IsErr()) {
                // Close the rendering scope before propagating the error.
                (void)ctx.commandList.EndRendering();
                return renderResult;
            }

            impl_->uiFinalizedFrame.reset();
            return ctx.commandList.EndRendering();
        });
    if (passResult.IsErr()) {
        return passResult;
    }

    auto viewportRead = builder.Read(viewportColorResource, rhi::ResourceState::ShaderRead,
                                     frame_graph::FrameAccessStage::FragmentShader,
                                     frame_graph::FrameQueueIntent::Graphics);
    if (viewportRead.IsErr()) {
        return viewportRead;
    }
    if (resizeResources.Unwrap().sampledSnapshot.has_value()) {
        auto snapshotRead = builder.Read(
            *resizeResources.Unwrap().sampledSnapshot, rhi::ResourceState::ShaderRead,
            frame_graph::FrameAccessStage::FragmentShader, frame_graph::FrameQueueIntent::Graphics);
        if (snapshotRead.IsErr()) {
            return snapshotRead;
        }
    }
    auto attachment =
        builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (attachment.IsErr()) {
        return attachment;
    }
    return impl_->resizeController.AppendCapturePass(
        builder, backbuffer, impl_->setupDesc.outputSet.outputs[1].extent.width,
        impl_->setupDesc.outputSet.outputs[1].extent.height);
}

void EditorRenderPath::OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                                            std::uint32_t height) {
    impl_->scene->OnFramebufferResized(width, height);
    if (engine.rhiDevice != nullptr && engine.window != nullptr) {
        auto swapchain = engine.rhiDevice->GetSwapchain();
        if (swapchain.IsOk()) {
            auto resize = impl_->resizeController.OnFramebufferResized(
                *engine.rhiDevice, *engine.window, width, height,
                swapchain.Unwrap().get().GetFormat());
            if (resize.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory, "Editor resize snapshot failed: %s",
                               std::string(resize.GetMessage()).c_str());
            }
        }
    }
    // ImGui display size is updated automatically inside BeginFrame() via window
    // metrics queried from the platform::Window, so nothing else is needed here.
}

void EditorRenderPath::Shutdown(app::EngineContext& engine) {
    // Tear down in reverse construction order.
    if (impl_->workbench) {
        impl_->workbench->Shutdown(engine);
    }
    if (engine.rhiDevice != nullptr) {
        impl_->resizeController.Shutdown(*engine.rhiDevice);
    }
    if (impl_->imgui && impl_->imguiInitialized) {
        impl_->imgui->Shutdown();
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
    if (impl_->scene) {
        impl_->scene->Shutdown();
    }
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    impl_->activeSnapshot.reset();
    impl_->retirementWaiter.Reset();
    impl_->imgui.reset();
    impl_->workbench.reset();
    impl_->scene.reset();
    impl_->imguiInitialized = false;
    impl_->uiFinalizedFrame.reset();
    impl_->fontDpiScale = 1.0F;
    impl_->texturePolicy = ui_runtime::UiTexturePolicyDesc{};

    DUCT_LOG_INFO(kLogCategory, "Editor render path destroyed");
}

auto EditorRenderPath::OnCloseRequested(app::EngineContext& engine) -> Result<app::CloseDecision> {
    if (!impl_ || !impl_->workbench) {
        return Result<app::CloseDecision>::Err(ErrorCode::InvalidData,
                                               "EditorRenderPath close requested before workbench");
    }
    return impl_->workbench->OnCloseRequested(engine);
}

auto EditorRenderPath::BeginRenderFrame(app::EngineContext& engine) -> Result<void> {
    if (!impl_->lifecycle.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath lifecycle is not initialized");
    }
    if (impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath already has an active lifecycle frame");
    }
    impl_->retirementWaiter.SetDevice(engine.rhiDevice);
    impl_->activeFrameResource.reset();
    impl_->activeSnapshot.reset();
    impl_->frameContext = render::FrameContext{};

    const auto fallbackViewportExtent = ResolveEditorViewportFallbackExtent(engine);
    if (fallbackViewportExtent.IsErr()) {
        return Result<void>::Err(fallbackViewportExtent.GetError(),
                                 std::string(fallbackViewportExtent.GetMessage()));
    }
    const auto fallbackViewportSize = fallbackViewportExtent.Unwrap();

    auto previewPrepare = impl_->workbench->PrepareScenePreviewFrame(
        *impl_->scene, fallbackViewportSize.width, fallbackViewportSize.height);
    if (previewPrepare.IsErr()) {
        return Result<void>::Err(previewPrepare.GetError(),
                                 "EditorRenderPath scene preview prepare: " +
                                     std::string(previewPrepare.GetMessage()));
    }
    const auto appliedViewportSize = previewPrepare.Unwrap();

    auto outputSet =
        BuildEditorCompositeOutputSet(engine, impl_->scene.get(),
                                      render::RenderExtent2D{.width = appliedViewportSize.width,
                                                             .height = appliedViewportSize.height});
    if (outputSet.IsErr()) {
        return Result<void>::Err(outputSet.GetError(), std::string(outputSet.GetMessage()));
    }
    impl_->setupDesc.outputSet = std::move(outputSet).Unwrap();
    auto validation =
        render::ValidateRenderSetupDesc(impl_->setupDesc, EditorCompositeCapabilities());
    if (validation.IsErr()) {
        return Result<void>::Err(validation.GetError(),
                                 "EditorRenderPath per-frame RenderSetup validation: " +
                                     std::string(validation.GetMessage()));
    }

    auto token = impl_->lifecycle->BeginFrame(render::RenderFrameBeginDesc{
        .kind = render::RenderFrameKind::SceneWithUiComposite,
        .ownerToken = kEditorRenderOwner,
        .outputSet = impl_->setupDesc.outputSet,
    });
    if (token.IsErr()) {
        return Result<void>::Err(token.GetError(), std::string(token.GetMessage()));
    }
    impl_->activeToken = std::move(token).Unwrap();
    auto serial = impl_->activeToken->GetFrameSerial();
    if (serial.IsErr()) {
        return Result<void>::Err(serial.GetError(), std::string(serial.GetMessage()));
    }
    impl_->activeSerial = serial.Unwrap();
    auto snapshot = render::CreateRenderFrameSnapshot(render::RenderFrameKind::SceneWithUiComposite,
                                                      impl_->activeSerial,
                                                      impl_->setupDesc.outputSet, 0.0, 0.0);
    if (snapshot.IsErr()) {
        return Result<void>::Err(snapshot.GetError(),
                                 "EditorRenderPath frame snapshot creation failed: " +
                                     std::string(snapshot.GetMessage()));
    }
    impl_->activeSnapshot = std::move(snapshot).Unwrap();
    auto pipelineBegin = impl_->scene->BeginFrame(*impl_->activeSnapshot, *impl_->activeToken);
    if (pipelineBegin.IsErr()) {
        return Result<void>::Err(pipelineBegin.GetError(),
                                 "EditorRenderPath forward BeginFrame failed: " +
                                     std::string(pipelineBegin.GetMessage()));
    }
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
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath AcquireOutputs without active frame");
    }
    return impl_->lifecycle->AcquireOutputs(*impl_->activeToken);
}

auto EditorRenderPath::BeginFrameGraphBuild(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath BeginGraphBuild without active frame");
    }
    return impl_->lifecycle->BeginGraphBuild(*impl_->activeToken);
}

auto EditorRenderPath::AbortRenderFrame(render::RenderFrameAbortReason reason) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    auto abort = impl_->lifecycle->Abort(*impl_->activeToken, reason);
    auto pipelineEnd = impl_->scene->EndFrame(impl_->activeSerial, false);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    const auto frameResource = impl_->activeFrameResource;
    impl_->activeFrameResource.reset();
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    auto fence =
        frameResource.has_value()
            ? impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, *frameResource)
            : impl_->lifecycle->MarkGpuFenceRetired(impl_->activeSerial);
    if (abort.IsErr()) {
        return abort;
    }
    if (pipelineEnd.IsErr()) {
        return pipelineEnd;
    }
    if (retire.IsErr()) {
        return retire;
    }
    return fence;
}

auto EditorRenderPath::AbortSubmittedRenderFrameWithoutGpuWork(
    render::RenderFrameAbortReason reason) -> Result<void> {
    (void)reason;
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    if (retire.IsErr()) {
        return retire;
    }
    return impl_->lifecycle->MarkGpuFenceRetired(impl_->activeSerial);
}

auto EditorRenderPath::NotifySubmittedRenderFrameDeviceLost(std::string_view message)
    -> Result<void> {
    if (impl_->workbench) {
        impl_->workbench->RecordPreviewDeviceLost(message);
    }
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    auto notify = impl_->lifecycle->NotifyDeviceLost(std::string(message));
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    return notify;
}

auto EditorRenderPath::SubmitRenderFrame() -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath Submit without active frame");
    }
    auto submit = impl_->lifecycle->Submit(*impl_->activeToken);
    if (submit.IsErr()) {
        return submit;
    }
    return impl_->scene->EndFrame(impl_->activeSerial, true);
}

auto EditorRenderPath::PresentRenderFrame() -> Result<void> {
    auto present = impl_->lifecycle->Present();
    if (present.IsOk()) {
        impl_->resizeController.NotifyPresentSucceeded();
    }
    return present;
}

auto EditorRenderPath::RetireRenderFrame() -> Result<void> {
    if (!impl_->activeFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorRenderPath RetireRenderFrame requires a bound RHI frame resource context");
    }
    const auto frameResource = *impl_->activeFrameResource;
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    auto track = impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, frameResource);
    if (retire.IsErr()) {
        return retire;
    }
    return track;
}

auto EditorRenderPath::CurrentRenderFrameSlot() const -> Result<std::uint32_t> {
    if (!impl_->activeToken.has_value()) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "EditorRenderPath frame slot without active frame");
    }
    if (!impl_->activeFrameResource.has_value()) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "EditorRenderPath frame slot requested before RHI frame resource binding");
    }
    return Result<std::uint32_t>::Ok(impl_->activeFrameResource->frameSlot);
}

auto EditorRenderPath::HandleEvent(app::EngineContext& engine, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    impl_->resizeController.HandleEvent(event);
    // Cannot process events before ImGui is initialised.
    if (!impl_->imguiInitialized) {
        return Result<ER>::Ok(ER::PassThrough);
    }
    if (impl_->resizeController.FreezesInteraction() &&
        event.type != ET::WindowInteractiveResizeBegin &&
        event.type != ET::WindowInteractiveResizeEnd) {
        return Result<ER>::Ok(ER::Consumed);
    }

    auto peResult = impl_->imgui->ProcessEvent(event);
    if (peResult.IsErr()) {
        return Result<ER>::Err(peResult.GetError(), std::string(peResult.GetMessage()));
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

    auto captureState = impl_->imgui->InputCaptureState();
    if (captureState.IsErr()) {
        return Result<ER>::Err(captureState.GetError(), std::string(captureState.GetMessage()));
    }
    impl_->workbench->SetInputCaptureState(EditorInputCaptureState{
        .imguiInitialized = impl_->imguiInitialized,
        .wantCaptureMouse = captureState.Unwrap().wantCaptureMouse,
        .wantCaptureKeyboard = captureState.Unwrap().wantCaptureKeyboard,
    });
    return impl_->workbench->HandleEvent(engine, event);
}

} // namespace duct::editor
