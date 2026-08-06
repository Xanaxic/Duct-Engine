#include "project_manager_render_path.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"
#include "editor-app/app/preview/editor_ui_preview_capture.h"
#include "editor-app/app/preview/editor_ui_preview_scale.h"
#include "editor-app/app/preview/editor_ui_preview_session.h"
#include "editor-app/app/preview/editor_ui_preview_surface.h"
#include "editor-app/app/preview/editor_ui_preview_theme.h"
#include "editor-app/app/render/editor_product_ui_host.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "project_manager_surface_route.h"

#include "engine/application/engine_context.h"
#include "engine/application/render_frame_resource_binding.h"
#include "engine/application/rhi_frame_retirement_waiter.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"ProjectManager"};
constexpr render::OwnerThreadToken kProjectManagerRenderOwner{1};
constexpr std::uint32_t kProjectManagerFramesInFlight = 2;

[[nodiscard]] auto ResolvePreviewScale(app::EngineContext& engine, EditorUiPreviewScaleMode mode)
    -> Result<EditorUiPreviewScale> {
    if (engine.window == nullptr || engine.platform == nullptr) {
        return Result<EditorUiPreviewScale>::Err(
            ErrorCode::NotInitialized, "Editor UI preview scale requires platform and window",
            ErrorSubsystem::Editor);
    }
    auto systemScale = engine.window->GetDisplayScale();
    if (systemScale.IsErr()) {
        return duct::PropagateError(std::move(systemScale).TakeError(),
                                    "Editor UI preview system scale");
    }
    auto windowPosition = engine.window->GetPosition();
    if (windowPosition.IsErr()) {
        return duct::PropagateError(std::move(windowPosition).TakeError(),
                                    "Editor UI preview window position");
    }
    auto windowSize = engine.window->GetLogicalSize();
    if (windowSize.IsErr()) {
        return duct::PropagateError(std::move(windowSize).TakeError(),
                                    "Editor UI preview window size");
    }
    auto displays = engine.platform->GetDisplays();
    if (displays.IsErr()) {
        return duct::PropagateError(std::move(displays).TakeError(),
                                    "Editor UI preview display topology");
    }
    const std::int64_t centerX = static_cast<std::int64_t>(windowPosition.Unwrap().x) +
                                 static_cast<std::int64_t>(windowSize.Unwrap().first) / 2;
    const std::int64_t centerY = static_cast<std::int64_t>(windowPosition.Unwrap().y) +
                                 static_cast<std::int64_t>(windowSize.Unwrap().second) / 2;
    for (const auto& display : displays.Unwrap()) {
        const std::int64_t left = display.bounds.x;
        const std::int64_t top = display.bounds.y;
        const std::int64_t right = left + display.bounds.width;
        const std::int64_t bottom = top + display.bounds.height;
        if (centerX < left || centerX >= right || centerY < top || centerY >= bottom) {
            continue;
        }
        const double physicalHeight =
            static_cast<double>(display.bounds.height) * static_cast<double>(display.dpiScale);
        if (!std::isfinite(physicalHeight) || physicalHeight < 1.0 ||
            physicalHeight > static_cast<double>(std::numeric_limits<std::uint32_t>::max())) {
            return Result<EditorUiPreviewScale>::Err(
                ErrorCode::InvalidData, "Editor UI preview display has invalid physical height",
                ErrorSubsystem::Editor);
        }
        return ResolveEditorUiPreviewScale(
            mode, systemScale.Unwrap(), static_cast<std::uint32_t>(std::llround(physicalHeight)));
    }
    return Result<EditorUiPreviewScale>::Err(
        ErrorCode::InvalidData, "Editor UI preview window center is outside display topology",
        ErrorSubsystem::Editor);
}

[[nodiscard]] auto VisualTargetGeometryKindId(ProjectManagerVisualTargetGeometryKind kind) noexcept
    -> std::string_view {
    switch (kind) {
    case ProjectManagerVisualTargetGeometryKind::WindowHitTest:
        return "window-hit-test";
    case ProjectManagerVisualTargetGeometryKind::DguiHitTarget:
        return "dgui-hit-target";
    case ProjectManagerVisualTargetGeometryKind::DguiVerticalScrollbarThumb:
        return "dgui-vertical-scrollbar-thumb";
    }
    return "unknown";
}

[[nodiscard]] auto ValidateManagerContext(const app::EngineContext& context) -> Result<void> {
    if (context.window == nullptr || context.vfs == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager requires window and VFS services",
                                 duct::ErrorSubsystem::Editor);
    }
    return app::ValidateRenderDeviceContext(context);
}

[[nodiscard]] auto ProjectManagerCapabilities() -> std::vector<render::RenderCapability> {
    return {
        render::RenderCapability::SwapchainOutput,
        render::RenderCapability::FrameGraphBuild,
    };
}

[[nodiscard]] auto BuildProjectManagerOutputSet(app::EngineContext& engine)
    -> Result<render::RenderOutputSetDesc> {
    if (engine.rhiDevice == nullptr) {
        return Result<render::RenderOutputSetDesc>::Err(
            ErrorCode::InvalidData, "ProjectManager setup requires an RHI device",
            duct::ErrorSubsystem::Editor);
    }
    auto targetInfoResult =
        engine.rhiDevice->GetPresentationTargetInfo(engine.primaryPresentationTarget);
    if (targetInfoResult.IsErr()) {
        return duct::PropagateError(std::move(targetInfoResult).TakeError(),
                                    "ProjectManager presentation target query failed");
    }
    const auto targetInfo = targetInfoResult.Unwrap();
    render::RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(render::RenderOutputDesc{
        .outputId = render::RenderOutputId{"project_manager.swapchain"},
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

[[nodiscard]] auto BuildProjectManagerSetupDesc(app::EngineContext& engine)
    -> Result<render::RenderSetupDesc> {
    auto outputSetResult = BuildProjectManagerOutputSet(engine);
    if (outputSetResult.IsErr()) {
        return Result<render::RenderSetupDesc>::Err(std::move(outputSetResult).TakeError());
    }
    render::RenderSetupDesc desc;
    desc.pipelineId = render::RenderPipelineId{"duct.editor.project_manager"};
    desc.outputSet = std::move(outputSetResult).Unwrap();
    desc.capabilityRequest.required = {
        render::RenderCapability::SwapchainOutput,
        render::RenderCapability::FrameGraphBuild,
    };
    desc.framesInFlight = render::FramesInFlightConfig{
        .maxFramesInFlight = kProjectManagerFramesInFlight, .cpuSubmitLead = 1};
    desc.backPressurePolicy = render::FrameBackPressurePolicy::WaitForRetirement;
    desc.ownerThreadPolicy = render::OwnerThreadAccessPolicy::SingleOwnerThread;
    desc.pacing =
        render::FramePacingPolicy{.maxQueuedPresents = 1, .ownsInterpolationAlpha = false};
    desc.setupName = "project_manager_ui_only";
    return Result<render::RenderSetupDesc>::Ok(std::move(desc));
}

} // namespace

auto detail::ProjectManagerNativeDialogCloseGuard::OnCloseRequested(
    bool hasPendingNativeDialog) noexcept -> app::CloseDecision {
    if (!hasPendingNativeDialog) {
        closeDeferred_ = false;
        return app::CloseDecision::Proceed;
    }
    closeDeferred_ = true;
    return app::CloseDecision::Defer;
}

auto detail::ProjectManagerNativeDialogCloseGuard::TakeDeferredQuitRequest(
    bool hasPendingNativeDialog) noexcept -> bool {
    if (hasPendingNativeDialog || !closeDeferred_) {
        return false;
    }
    closeDeferred_ = false;
    return true;
}

auto detail::ShouldConsumeUiInteractionEvent(platform::EventType eventType) noexcept -> bool {
    using ET = platform::EventType;
    switch (eventType) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowResize:
    case ET::WindowFramebufferResize:
    case ET::WindowInteractiveResizeBegin:
    case ET::WindowInteractiveResizeEnd:
    case ET::WindowFocus:
    case ET::WindowDisplayScaleChanged:
    case ET::WindowMoved:
    case ET::WindowMinimized:
    case ET::WindowRestored:
        return false;
    case ET::KeyDown:
    case ET::KeyUp:
    case ET::MouseMove:
    case ET::MouseButtonDown:
    case ET::MouseButtonUp:
    case ET::MouseWheel:
    case ET::TextInput:
    case ET::WindowPointerEnter:
    case ET::WindowPointerLeave:
        return true;
    }
    return true;
}

struct ProjectManagerRenderPath::Impl {
    std::string shaderDir;
    std::unique_ptr<EditorProductUiHost> uiHost;
    bool uiHostRetirementSubscriberRegistered = false;
    render::RenderSetupDesc setupDesc;
    app::RhiFrameRetirementWaiter retirementWaiter;
    std::optional<render::RenderFrameLifecycle> lifecycle;
    std::optional<render::FrameToken> activeToken;
    std::optional<app::RenderFrameResourceContext> activeFrameResource;
    render::RenderFrameSerial activeSerial{};
    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;

    std::unique_ptr<ProjectManagerSurfaceRoute> surfaceRoute;
    bool editorUiPreview = false;
    std::unique_ptr<EditorUiPreviewSession> editorUiPreviewSession;
    std::unique_ptr<EditorUiPreviewCapture> editorUiPreviewCapture;
    EditorUiPreviewScaleMode editorUiPreviewScaleMode = EditorUiPreviewScaleMode::Auto;
    bool visualPreviewCaptureSync = false;
    ProjectManagerPreviewScenario surfaceScenario = ProjectManagerPreviewScenario::Projects;
    std::optional<ProjectManagerVisualTargetSnapshot> pendingVisualTargetSnapshot;
    std::uint64_t visualPreviewPresentedFrame = 0;
    std::optional<float> pendingDpiScale;
    EditorChromeController chromeController;
    detail::ProjectManagerNativeDialogCloseGuard nativeDialogCloseGuard;

    void ResetProductUiState() noexcept { haveLastTime = false; }

    [[nodiscard]] auto ApplyEditorUiPreviewTheme() -> Result<void> {
        if (!editorUiPreview) {
            return Result<void>::Ok();
        }
        if (uiHost == nullptr || !uiHost->IsInitialized()) {
            return Result<void>::Err(
                ErrorCode::NotInitialized,
                "Editor UI preview theme requires an initialized Product UI Host",
                duct::ErrorSubsystem::Editor);
        }
        auto theme = MakeEditorUiPreviewThemeSource();
        auto applied = uiHost->UiRuntime().ReapplyTheme(theme);
        if (applied.IsErr()) {
            return duct::PropagateError(std::move(applied).TakeError(),
                                        "Editor UI preview theme apply");
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto EnsureProductUiHostInitialized(app::EngineContext& engine) -> Result<void> {
        if (uiHost != nullptr && uiHost->IsInitialized()) {
            return EnsureUiHostRetirementSubscription();
        }
        if (uiHost == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager has no Product UI Host",
                                     duct::ErrorSubsystem::Editor);
        }

        float initialDpiScale = 0.0F;
        if (editorUiPreview) {
            auto previewScale = ResolvePreviewScale(engine, editorUiPreviewScaleMode);
            if (previewScale.IsErr()) {
                return Result<void>::Err(std::move(previewScale).TakeError());
            }
            initialDpiScale = previewScale.Unwrap().effectiveScale;
        }
        auto initialized = uiHost->Initialize(
            engine, EditorProductUiHostDesc{
                        .shaderDir = shaderDir,
                        .framesInFlight = setupDesc.framesInFlight.maxFramesInFlight,
                        .ownerName = "ProjectManager",
                        .backendOptions =
                            {
                                .multiViewportPolicy = imgui_backend::MultiViewportPolicy::Disabled,
                            },
                        .initialDpiScale = initialDpiScale,
                    });
        if (initialized.IsErr()) {
            ResetProductUiState();
            return initialized;
        }
        auto previewTheme = ApplyEditorUiPreviewTheme();
        if (previewTheme.IsErr()) {
            return previewTheme;
        }

        auto subscriber = EnsureUiHostRetirementSubscription();
        if (subscriber.IsErr()) {
            return subscriber;
        }

        DUCT_LOG_INFO(kLogCategory,
                      "Project Manager Product UI Host initialized (%u frames in flight)",
                      setupDesc.framesInFlight.maxFramesInFlight);
        return Result<void>::Ok();
    }

    [[nodiscard]] auto EnsureUiHostRetirementSubscription() -> Result<void> {
        if (uiHost == nullptr || !uiHost->IsInitialized() || !lifecycle.has_value()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ProjectManager requires an initialized Product UI Host and render lifecycle",
                duct::ErrorSubsystem::Editor);
        }
        if (uiHostRetirementSubscriberRegistered) {
            return Result<void>::Ok();
        }
        auto registered = lifecycle->RegisterRetirementSubscriber(uiHost.get());
        if (registered.IsErr()) {
            return duct::PropagateError(std::move(registered).TakeError(),
                                        "ProjectManager UI retirement subscription");
        }
        uiHostRetirementSubscriberRegistered = true;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto DrainUiFramesForTransition(app::EngineContext& engine) -> Result<void> {
        if (!lifecycle.has_value() ||
            lifecycle->State() != render::RenderFrameLifecycleState::Idle) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ProjectManager UI transition requires an idle render lifecycle",
                duct::ErrorSubsystem::Editor);
        }
        if (uiHost == nullptr || uiHost->HasFinalizedFrame()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager UI transition requires no finalized UI frame",
                                     duct::ErrorSubsystem::Editor);
        }
        if (engine.rhiDevice == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager UI transition requires an RHI device",
                                     duct::ErrorSubsystem::Editor);
        }
        retirementWaiter.SetDevice(engine.rhiDevice);
        return lifecycle->DrainInFlightFrames();
    }

    [[nodiscard]] auto PrepareUiTransitionsBeforeRenderFrame(app::EngineContext& engine)
        -> Result<void> {
        if (uiHost == nullptr || !uiHost->IsInitialized()) {
            return Result<void>::Ok();
        }
        float desiredDpiScale = 0.0F;
        if (editorUiPreview) {
            auto previewScale = ResolvePreviewScale(engine, editorUiPreviewScaleMode);
            if (previewScale.IsErr()) {
                return Result<void>::Err(std::move(previewScale).TakeError());
            }
            desiredDpiScale = previewScale.Unwrap().effectiveScale;
        } else {
            auto dpiScale = engine.window->GetDisplayScale();
            if (dpiScale.IsErr()) {
                return duct::PropagateError(std::move(dpiScale).TakeError(),
                                            "ProjectManager dpi scale");
            }
            desiredDpiScale = dpiScale.Unwrap();
        }
        const bool rebuildPending = uiHost->State() == EditorUiHostState::RebuildPending;
        const bool dpiChanged = std::abs(desiredDpiScale - uiHost->DpiScale()) > 0.01F;
        if (rebuildPending || dpiChanged) {
            if (!rebuildPending) {
                auto requested = uiHost->RequestDpiRebuild(desiredDpiScale);
                if (requested.IsErr()) {
                    return duct::PropagateError(std::move(requested).TakeError(),
                                                "ProjectManager DPI rebuild request");
                }
                pendingDpiScale = desiredDpiScale;
            }
            if (!pendingDpiScale.has_value()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "ProjectManager lost the requested scale for a pending DPI rebuild",
                    duct::ErrorSubsystem::Editor);
            }
            auto drained = DrainUiFramesForTransition(engine);
            if (drained.IsErr()) {
                return duct::PropagateError(std::move(drained).TakeError(),
                                            "ProjectManager DPI drain");
            }
            auto rebuilt = uiHost->RebuildAfterDrain(engine, *pendingDpiScale);
            if (rebuilt.IsErr()) {
                return duct::PropagateError(std::move(rebuilt).TakeError(),
                                            "ProjectManager DPI rebuild");
            }
            auto previewTheme = ApplyEditorUiPreviewTheme();
            if (previewTheme.IsErr()) {
                return previewTheme;
            }
            pendingDpiScale.reset();
            return Result<void>::Ok();
        }

        return Result<void>::Ok();
    }

    [[nodiscard]] auto DrawManager(app::EngineContext& engine, EditorUiFrameSession& uiSession)
        -> Result<void> {
        auto dguiFrameResult = uiSession.ActiveDguiFrame();
        if (dguiFrameResult.IsErr()) {
            return Result<void>::Err(std::move(dguiFrameResult).TakeError());
        }
        auto& dguiFrame = dguiFrameResult.Unwrap().get();
        if (editorUiPreview) {
            if (editorUiPreviewSession == nullptr) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Editor UI preview render path has no session owner",
                                         ErrorSubsystem::Editor);
            }
            return DrawEditorUiPreviewSurface(
                engine, chromeController, dguiFrame, editorUiPreviewScaleMode, uiHost->DpiScale(),
                editorUiPreviewCapture == nullptr, *editorUiPreviewSession);
        }
        const bool customChrome =
            chromeController.ChromeMode() == platform::WindowChromeMode::CustomEditorChrome;
        const float chromeInset =
            customChrome ? static_cast<float>(chromeController.LayoutTokens().titleBarHeight)
                         : 0.0F;
        auto windowResult = dgui::DguiWindowScope::Begin(
            dguiFrame, dgui::DguiWindowDesc{
                           .stableId = "duct.project_manager",
                           .title = "Duct Project Manager",
                           .placement = dgui::DguiWindowPlacement::MainWorkArea,
                           .topInset = 0.0F,
                           .noSavedState = true,
                           .noTitleBar = true,
                           .noCollapse = true,
                           .noResize = true,
                           .noMove = true,
                           .noBringToFront = true,
                           .noScrollbar = true,
                           .noScrollWithMouse = true,
                           .noWindowBorder = true,
                       });
        if (windowResult.IsErr()) {
            return Result<void>::Err(std::move(windowResult).TakeError());
        }
        auto window = std::move(windowResult).Unwrap();

        if (surfaceRoute == nullptr) {
            auto windowEnd = window.End();
            if (windowEnd.IsErr()) {
                return Result<void>::Err(std::move(windowEnd).TakeError());
            }
            return Result<void>::Err(ErrorCode::NotInitialized,
                                     "ProjectManager visual route is not initialized",
                                     duct::ErrorSubsystem::Editor);
        }
        Result<void> contentResult = surfaceRoute->Draw(engine, dguiFrame, chromeController,
                                                        chromeInset, !visualPreviewCaptureSync);
        if (contentResult.IsErr()) {
            auto windowEnd = window.End();
            if (windowEnd.IsErr()) {
                return Result<void>::Err(std::move(windowEnd).TakeError());
            }
            return Result<void>::Err(std::move(contentResult).TakeError());
        }
        auto windowEnd = window.End();
        if (windowEnd.IsErr()) {
            return Result<void>::Err(std::move(windowEnd).TakeError());
        }
        return Result<void>::Ok();
    }
};

ProjectManagerRenderPath::ProjectManagerRenderPath() noexcept = default;
ProjectManagerRenderPath::~ProjectManagerRenderPath() = default;

auto ProjectManagerRenderPath::Create(app::EngineContext& context, const std::string& shaderDir,
                                      ProjectManagerRenderPathDesc desc)
    -> Result<std::unique_ptr<ProjectManagerRenderPath>> {
    auto validate = ValidateManagerContext(context);
    if (validate.IsErr()) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            std::move(validate).TakeError());
    }
    if (desc.visualPreviewCaptureSync && !desc.visualPreview) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            ErrorCode::InvalidData,
            "ProjectManager capture sync requires protected visual preview mode",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.visualPreviewTarget.has_value() && !desc.visualPreviewCaptureSync) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            ErrorCode::InvalidData,
            "ProjectManager visual target requires protected capture synchronization",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.editorUiPreview &&
        (desc.visualPreview || desc.visualPreviewCaptureSync ||
         desc.visualPreviewTarget.has_value() || desc.launchRequestSink != nullptr ||
         desc.startupError.has_value() || desc.workspaceRecovery.has_value())) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            ErrorCode::InvalidData,
            "Editor UI preview cannot be combined with Project Manager launch state",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.editorUiPreviewCaptureOutput.has_value() && !desc.editorUiPreview) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            ErrorCode::InvalidData, "Editor UI capture output requires Editor UI preview mode",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.editorUiPreviewCaptureArmFile.has_value() &&
        !desc.editorUiPreviewCaptureOutput.has_value()) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            ErrorCode::InvalidData,
            "Editor UI capture arm file requires an Editor UI capture output",
            duct::ErrorSubsystem::Editor);
    }
    auto setupDescResult = BuildProjectManagerSetupDesc(context);
    if (setupDescResult.IsErr()) {
        return duct::PropagateError(std::move(setupDescResult).TakeError(),
                                    "ProjectManager RenderSetup");
    }
    auto setupDesc = std::move(setupDescResult).Unwrap();
    auto setupValidation = render::ValidateRenderSetupDesc(setupDesc, ProjectManagerCapabilities());
    if (setupValidation.IsErr()) {
        return duct::PropagateError(std::move(setupValidation).TakeError(),
                                    "ProjectManager RenderSetup validation");
    }
    auto path = std::make_unique<ProjectManagerRenderPath>();
    path->impl_ = std::make_unique<Impl>();

    auto chromeTokens = path->impl_->chromeController.LayoutTokens();
    chromeTokens.titleBarHeight =
        desc.editorUiPreview
            ? 44
            : static_cast<std::int32_t>(ProjectManagerSurfaceRoute::ChromeHeight());
    chromeTokens.buttonWidth = 46;
    chromeTokens.dragWidth = std::numeric_limits<std::int32_t>::max();
    auto chromeTokensResult = path->impl_->chromeController.SetLayoutTokens(chromeTokens);
    if (chromeTokensResult.IsErr()) {
        return duct::PropagateError(std::move(chromeTokensResult).TakeError(),
                                    "ProjectManager chrome layout");
    }

    editor_framework::EditorWindowSettings windowSettings;
    windowSettings.chromeMode = desc.windowChromeMode;
    auto chrome = path->impl_->chromeController.Initialize(*context.window, windowSettings);
    if (chrome.IsErr()) {
        return duct::PropagateError(std::move(chrome).TakeError(), "ProjectManager chrome");
    }

    auto lifecycleResult = render::RenderFrameLifecycle::Create(render::RenderFrameLifecycleDesc{
        .framesInFlight = setupDesc.framesInFlight,
        .backPressurePolicy = setupDesc.backPressurePolicy,
        .ownerThreadPolicy = setupDesc.ownerThreadPolicy,
        .ownerToken = kProjectManagerRenderOwner,
        .retirementWaiter = &path->impl_->retirementWaiter,
    });
    if (lifecycleResult.IsErr()) {
        return duct::PropagateError(std::move(lifecycleResult).TakeError(),
                                    "ProjectManager lifecycle");
    }

    path->impl_->shaderDir = shaderDir;
    path->impl_->uiHost = std::make_unique<EditorProductUiHost>();
    path->impl_->editorUiPreview = desc.editorUiPreview;
    if (desc.editorUiPreview) {
        path->impl_->editorUiPreviewSession = std::make_unique<EditorUiPreviewSession>();
        auto initialized = InitializeEditorUiPreviewScenario(desc.editorUiPreviewScenario,
                                                             *path->impl_->editorUiPreviewSession);
        if (initialized.IsErr()) {
            return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
                std::move(initialized).TakeError());
        }
    }
    if (desc.editorUiPreviewCaptureOutput.has_value()) {
        auto capture = EditorUiPreviewCapture::Create(
            std::move(*desc.editorUiPreviewCaptureOutput), desc.editorUiPreviewScenario,
            std::move(desc.editorUiPreviewCaptureArmFile));
        if (capture.IsErr()) {
            return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
                std::move(capture).TakeError());
        }
        path->impl_->editorUiPreviewCapture = std::move(capture).Unwrap();
    }
    path->impl_->visualPreviewCaptureSync = desc.visualPreviewCaptureSync;
    const auto surfaceScenario =
        desc.visualPreview ? desc.visualPreviewScenario : ProjectManagerPreviewScenario::Projects;
    path->impl_->surfaceScenario = surfaceScenario;
    path->impl_->setupDesc = std::move(setupDesc);
    path->impl_->lifecycle = std::move(lifecycleResult).Unwrap();
    if (!desc.editorUiPreview) {
        Result<ProjectManagerSurfaceRoute> route = [&desc, surfaceScenario]() {
            if (desc.visualPreview) {
                return ProjectManagerSurfaceRoute::CreatePreview(
                    surfaceScenario, std::move(desc.startupError), desc.visualPreviewTarget);
            }
            auto indexPath = ResolveEditorRecentProjectsPath();
            if (indexPath.IsErr()) {
                return Result<ProjectManagerSurfaceRoute>::Err(std::move(indexPath).TakeError());
            }
            if (desc.launchRequestSink == nullptr) {
                return Result<ProjectManagerSurfaceRoute>::Err(
                    ErrorCode::InvalidData,
                    "Formal Project Manager render path requires a workspace launch sink",
                    ErrorSubsystem::Editor);
            }
            return ProjectManagerSurfaceRoute::CreateFormal(
                std::move(indexPath).Unwrap(), *desc.launchRequestSink,
                std::move(desc.startupError), std::move(desc.workspaceRecovery));
        }();
        if (route.IsErr()) {
            return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
                std::move(route).TakeError());
        }
        path->impl_->surfaceRoute =
            std::make_unique<ProjectManagerSurfaceRoute>(std::move(route).Unwrap());
    }

    DUCT_LOG_INFO(kLogCategory,
                  desc.editorUiPreview
                      ? "Editor UI app-local visual preview created"
                      : (desc.visualPreview
                             ? "Project Manager mock-backed dev scenario created"
                             : "Project Manager ProjectIndex-backed formal surface created"));
    return Result<std::unique_ptr<ProjectManagerRenderPath>>::Ok(std::move(path));
}

auto ProjectManagerRenderPath::Name() const noexcept -> std::string_view {
    return impl_->editorUiPreview ? "editor_ui_preview" : "project_manager";
}

auto ProjectManagerRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    auto init = impl_->EnsureProductUiHostInitialized(engine);
    if (init.IsErr()) {
        return init;
    }
    if (impl_->surfaceRoute != nullptr) {
        auto advancedOperations = impl_->surfaceRoute->AdvancePendingOperations(engine);
        if (advancedOperations.IsErr()) {
            return advancedOperations;
        }
        if (impl_->nativeDialogCloseGuard.TakeDeferredQuitRequest(
                impl_->surfaceRoute->HasPendingNativeDialog())) {
            if (engine.applicationControl == nullptr) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "ProjectManager deferred close requires application control",
                    duct::ErrorSubsystem::Editor);
            }
            engine.applicationControl->RequestQuit();
        }
    }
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

    if (impl_->surfaceRoute != nullptr) {
        auto actionFrame = impl_->surfaceRoute->BeginActionFrame();
        if (actionFrame.IsErr()) {
            auto aborted = impl_->uiHost->AbortFrame(std::move(uiSession));
            if (aborted.IsErr()) {
                return aborted;
            }
            return actionFrame;
        }
    }

    auto draw = impl_->DrawManager(engine, uiSession);
    if (draw.IsErr()) {
        Result<void> actionsAborted = Result<void>::Ok();
        if (impl_->surfaceRoute != nullptr) {
            actionsAborted = impl_->surfaceRoute->AbortActionFrame();
        }
        auto aborted = impl_->uiHost->AbortFrame(std::move(uiSession));
        if (actionsAborted.IsErr()) {
            return actionsAborted;
        }
        if (aborted.IsErr()) {
            return aborted;
        }
        return Result<void>::Err(std::move(draw).TakeError());
    }

    auto end = impl_->uiHost->FinalizeFrame(std::move(uiSession));
    if (end.IsErr()) {
        Result<void> actionsAborted = Result<void>::Ok();
        if (impl_->surfaceRoute != nullptr) {
            actionsAborted = impl_->surfaceRoute->AbortActionFrame();
        }
        if (actionsAborted.IsErr()) {
            return actionsAborted;
        }
        return Result<void>::Err(std::move(end).TakeError());
    }
    if (impl_->surfaceRoute != nullptr) {
        auto actionsFinalized = impl_->surfaceRoute->FinalizeActionFrame();
        if (actionsFinalized.IsErr()) {
            return actionsFinalized;
        }
        auto committed = impl_->surfaceRoute->CommitFinalizedFrameActions(engine);
        if (committed.IsErr()) {
            return committed;
        }
        impl_->pendingVisualTargetSnapshot = impl_->surfaceRoute->CurrentVisualTargetSnapshot();
    }
    return Result<void>::Ok();
}

auto ProjectManagerRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context)
    -> Result<void> {
    if (!impl_->uiHost || !impl_->uiHost->IsInitialized()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager frame graph requested before ImGui init",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!impl_->uiHost->HasFinalizedFrame()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager requires a finalized UI frame token",
                                 duct::ErrorSubsystem::Editor);
    }
    const auto discardFinalizedUiFrameError = [this](Error error) -> Result<void> {
        auto discarded = impl_->uiHost->DiscardFinalizedFrame();
        if (discarded.IsErr()) {
            error = std::move(error).WithRelated(std::move(discarded).TakeError().WithContext(
                "Project Manager UI finalized frame discard failed"));
        }
        return Result<void>::Err(std::move(error));
    };
    const auto discardFinalizedUiFrame = [&](ErrorCode code, std::string message) -> Result<void> {
        return discardFinalizedUiFrameError(
            Error(code, std::move(message), ErrorSubsystem::Editor));
    };

    auto& builder = context.frameGraph.GetBuilder();
    if (!context.renderFrameResource.has_value()) {
        return discardFinalizedUiFrame(
            ErrorCode::InvalidData,
            "ProjectManager: requires frame resource context for UI descriptors");
    }
    const auto* primaryTarget =
        context.FindAcquiredPresentationTarget(context.engine.primaryPresentationTarget);
    if (primaryTarget == nullptr) {
        return discardFinalizedUiFrame(
            ErrorCode::InvalidState,
            "ProjectManager requires the explicitly acquired primary presentation target");
    }
    const rhi::FrameResourceContext rhiFrameResource{
        .frameSlot = context.renderFrameResource->frameSlot,
        .framesInFlight = context.renderFrameResource->framesInFlight,
        .frameSerial = context.renderFrameResource->frameSerial,
    };
    const std::uint32_t renderFrameSlot = context.renderFrameResource->frameSlot;
    auto importedTarget = builder.ImportPresentationTarget(
        "project_manager.primary_presentation_target", primaryTarget->target, primaryTarget->info,
        rhiFrameResource);
    if (importedTarget.IsErr()) {
        return discardFinalizedUiFrameError(std::move(importedTarget).TakeError());
    }
    const auto backbuffer = importedTarget.Unwrap();
    const auto acquiredInfo = primaryTarget->info;
    auto& presentationOutput = impl_->setupDesc.outputSet.outputs[0];
    presentationOutput.format = acquiredInfo.colorFormat;
    presentationOutput.extent = {
        .width = acquiredInfo.width,
        .height = acquiredInfo.height,
    };

    auto pass = builder.BeginPass(
        "project_manager_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot, backbuffer,
         acquiredInfo](frame_graph::ExecuteContext& ctx) -> Result<void> {
            const auto discardFinalizedUiFrameError = [this](Error error) -> Result<void> {
                auto discarded = impl_->uiHost->DiscardFinalizedFrame();
                if (discarded.IsErr()) {
                    error =
                        std::move(error).WithRelated(std::move(discarded).TakeError().WithContext(
                            "Project Manager UI finalized frame discard failed"));
                }
                return Result<void>::Err(std::move(error));
            };
            auto presentationTarget =
                ctx.ResolvePresentationTarget(backbuffer, frame_graph::FrameAccessIntent::Write);
            if (presentationTarget.IsErr()) {
                return discardFinalizedUiFrameError(
                    std::move(presentationTarget)
                        .TakeError()
                        .WithContext("ProjectManager presentation target resolve failed"));
            }

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::PresentationTarget;
            renderingInfo.colorAttachment.target.presentationTarget = presentationTarget.Unwrap();
            renderingInfo.colorAttachment.format = acquiredInfo.colorFormat;
            renderingInfo.colorAttachment.clearColor = {0.03F, 0.035F, 0.04F, 1.0F};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::Present;
            renderingInfo.renderWidth = acquiredInfo.width;
            renderingInfo.renderHeight = acquiredInfo.height;
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto begin = ctx.commandList.BeginRendering(renderingInfo);
            if (begin.IsErr()) {
                return discardFinalizedUiFrameError(std::move(begin).TakeError().WithContext(
                    "ProjectManager swapchain BeginRendering failed"));
            }
            auto render = impl_->uiHost->RenderFinalizedFrame(ctx.commandList, renderFrameSlot,
                                                              impl_->activeSerial);
            if (render.IsErr()) {
                (void)ctx.commandList.EndRendering();
                return render;
            }
            return ctx.commandList.EndRendering();
        });
    if (pass.IsErr()) {
        return discardFinalizedUiFrameError(std::move(pass).TakeError());
    }
    auto attachment =
        builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (attachment.IsErr()) {
        return discardFinalizedUiFrameError(std::move(attachment).TakeError());
    }
    if (impl_->editorUiPreviewCapture != nullptr) {
        if (context.engine.rhiDevice == nullptr) {
            return discardFinalizedUiFrame(ErrorCode::NotInitialized,
                                           "Editor UI capture requires an initialized RHI device");
        }
        auto capturePass = impl_->editorUiPreviewCapture->AppendCapturePass(
            *context.engine.rhiDevice, builder, backbuffer, primaryTarget->target, acquiredInfo);
        if (capturePass.IsErr()) {
            return discardFinalizedUiFrameError(std::move(capturePass).TakeError());
        }
    }
    return Result<void>::Ok();
}

void ProjectManagerRenderPath::OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                                                    std::uint32_t height) {
    (void)engine;
    if (!impl_->uiHost) {
        return;
    }
    auto resize = impl_->uiHost->HandleFramebufferResized(width, height);
    if (resize.IsErr()) {
        DUCT_LOG_ERROR(kLogCategory, "ProjectManager resize state update failed: %s",
                       std::string(resize.GetError().Message()).c_str());
    }
}

void ProjectManagerRenderPath::Shutdown(app::RenderPathShutdownContext context) {
    auto& engine = context.engine;
    if (impl_->surfaceRoute) {
        impl_->surfaceRoute->CancelActiveProjectScan();
    }
    if (impl_->uiHost) {
        if (impl_->uiHost->HasFinalizedFrame()) {
            auto discarded = impl_->uiHost->DiscardFinalizedFrame();
            if (discarded.IsErr()) {
                DUCT_LOG_FATAL(kLogCategory,
                               "Project Manager Product UI Host finalized frame discard during "
                               "shutdown failed: %s",
                               std::string(discarded.GetError().Message()).c_str());
                std::terminate();
            }
        }
        auto drained = impl_->DrainUiFramesForTransition(engine);
        if (drained.IsErr()) {
            DUCT_LOG_FATAL(kLogCategory,
                           "Project Manager Product UI Host drain during shutdown failed: %s",
                           std::string(drained.GetError().Message()).c_str());
            std::terminate();
        }
        if (impl_->editorUiPreviewCapture != nullptr) {
            impl_->editorUiPreviewCapture->Shutdown(*engine.rhiDevice);
        }
        if (impl_->uiHostRetirementSubscriberRegistered) {
            auto unregistered =
                impl_->lifecycle->UnregisterRetirementSubscriber(impl_->uiHost.get());
            if (unregistered.IsErr()) {
                DUCT_LOG_FATAL(kLogCategory,
                               "Project Manager Product UI Host retirement unsubscribe during "
                               "shutdown failed: %s",
                               std::string(unregistered.GetError().Message()).c_str());
                std::terminate();
            }
            impl_->uiHostRetirementSubscriberRegistered = false;
        }
        auto shutdown = impl_->uiHost->ShutdownAfterDrain(engine);
        if (shutdown.IsErr()) {
            DUCT_LOG_FATAL(kLogCategory, "Project Manager Product UI Host shutdown failed: %s",
                           std::string(shutdown.GetError().Message()).c_str());
            std::terminate();
        }
    }
    impl_->uiHost.reset();
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    impl_->retirementWaiter.Reset();
    impl_->ResetProductUiState();
}

auto ProjectManagerRenderPath::BeginRenderFrame(app::EngineContext& engine) -> Result<void> {
    if (!impl_->lifecycle.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager lifecycle is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager already has an active lifecycle frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->editorUiPreviewCapture != nullptr &&
        impl_->editorUiPreviewCapture->NeedsReadback()) {
        auto drained = impl_->DrainUiFramesForTransition(engine);
        if (drained.IsErr()) {
            return duct::PropagateError(std::move(drained).TakeError(),
                                        "Editor UI capture GPU drain");
        }
        auto captured = impl_->editorUiPreviewCapture->CompleteReadback(*engine.rhiDevice);
        if (captured.IsErr()) {
            return captured;
        }
    }
    auto transitions = impl_->PrepareUiTransitionsBeforeRenderFrame(engine);
    if (transitions.IsErr()) {
        return transitions;
    }
    impl_->retirementWaiter.SetDevice(engine.rhiDevice);
    impl_->activeFrameResource.reset();
    auto outputSet = BuildProjectManagerOutputSet(engine);
    if (outputSet.IsErr()) {
        return Result<void>::Err(std::move(outputSet).TakeError());
    }
    impl_->setupDesc.outputSet = std::move(outputSet).Unwrap();
    auto validation =
        render::ValidateRenderSetupDesc(impl_->setupDesc, ProjectManagerCapabilities());
    if (validation.IsErr()) {
        return duct::PropagateError(std::move(validation).TakeError(),
                                    "ProjectManager per-frame RenderSetup validation");
    }
    auto token = impl_->lifecycle->BeginFrame(render::RenderFrameBeginDesc{
        .kind = render::RenderFrameKind::UiOnly,
        .ownerToken = kProjectManagerRenderOwner,
        .outputSet = impl_->setupDesc.outputSet,
    });
    if (token.IsErr()) {
        return Result<void>::Err(std::move(token).TakeError());
    }
    impl_->activeToken = std::move(token).Unwrap();
    auto serial = impl_->activeToken->GetFrameSerial();
    if (serial.IsErr()) {
        return Result<void>::Err(std::move(serial).TakeError());
    }
    impl_->activeSerial = serial.Unwrap();
    return Result<void>::Ok();
}

auto ProjectManagerRenderPath::BindFrameResourceContext(app::RenderFrameResourceContext context)
    -> Result<void> {
    const auto validation =
        app::ValidateRenderFrameResourceBinding(app::RenderFrameResourceBindingDesc{
            .ownerName = "ProjectManager",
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

auto ProjectManagerRenderPath::AcquireFrameOutputs(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager AcquireOutputs without active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->lifecycle->AcquireOutputs(*impl_->activeToken);
}

auto ProjectManagerRenderPath::BeginFrameGraphBuild(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager BeginGraphBuild without active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->lifecycle->BeginGraphBuild(*impl_->activeToken);
}

auto ProjectManagerRenderPath::AbortRenderFrame(render::RenderFrameAbortReason reason)
    -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    Result<void> discard = Result<void>::Ok();
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        discard = impl_->uiHost->DiscardFinalizedFrame();
    }
    auto abort = impl_->lifecycle->Abort(*impl_->activeToken, reason);
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    auto cancellation = impl_->lifecycle->CancelUnsubmittedFrame(impl_->activeSerial);
    if (discard.IsErr()) {
        return discard;
    }
    if (abort.IsErr()) {
        return abort;
    }
    if (retire.IsErr()) {
        return retire;
    }
    return cancellation;
}

auto ProjectManagerRenderPath::AbortPreparedRenderFrameWithoutGpuWork(
    render::RenderFrameAbortReason reason) -> Result<void> {
    (void)reason;
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    Result<void> discard = Result<void>::Ok();
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        discard = impl_->uiHost->DiscardFinalizedFrame();
    }
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    if (retire.IsErr()) {
        return retire;
    }
    if (discard.IsErr()) {
        return discard;
    }
    return impl_->lifecycle->CancelUnsubmittedFrame(impl_->activeSerial);
}

auto ProjectManagerRenderPath::NotifySubmittedRenderFrameDeviceLost(std::string_view message)
    -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    Result<void> discard = Result<void>::Ok();
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        discard = impl_->uiHost->DiscardFinalizedFrame();
    }
    auto notify = impl_->lifecycle->NotifyDeviceLost(std::string(message));
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    if (discard.IsErr()) {
        return discard;
    }
    return notify;
}

auto ProjectManagerRenderPath::PrepareRenderFrameSubmission() -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager PrepareSubmission without active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->lifecycle->PrepareSubmission(*impl_->activeToken);
}

auto ProjectManagerRenderPath::ConfirmRenderFrameGpuSubmission() -> Result<void> {
    return impl_->lifecycle->ConfirmGpuSubmission(impl_->activeSerial);
}

auto ProjectManagerRenderPath::PresentRenderFrame() -> Result<void> {
    auto present = impl_->lifecycle->Present();
    if (present.IsOk() && impl_->uiHost) {
        const auto& extent = impl_->setupDesc.outputSet.outputs[0].extent;
        impl_->uiHost->NotifyPresentSucceeded(extent.width, extent.height);
        if (impl_->visualPreviewCaptureSync) {
            ++impl_->visualPreviewPresentedFrame;
            if (impl_->pendingVisualTargetSnapshot.has_value()) {
                const auto& target = *impl_->pendingVisualTargetSnapshot;
                std::ostringstream targetRecord;
                targetRecord.imbue(std::locale::classic());
                targetRecord << std::fixed << std::setprecision(3)
                             << "DUCT_PM_VISUAL_TARGET version=1 frame="
                             << impl_->visualPreviewPresentedFrame << " scenario="
                             << ProjectManagerPreviewScenarioId(impl_->surfaceScenario)
                             << " target=" << ProjectManagerVisualTargetId(target.target)
                             << " kind=" << VisualTargetGeometryKindId(target.kind)
                             << " minX=" << target.clientRect.min.x
                             << " minY=" << target.clientRect.min.y
                             << " maxX=" << target.clientRect.max.x
                             << " maxY=" << target.clientRect.max.y << '\n';
                std::cout << targetRecord.str();
            }
            std::cout << "DUCT_PM_VISUAL_FRAME_READY version=1 frame="
                      << impl_->visualPreviewPresentedFrame
                      << " scenario=" << ProjectManagerPreviewScenarioId(impl_->surfaceScenario)
                      << '\n'
                      << std::flush;
        }
        if (impl_->editorUiPreviewCapture != nullptr) {
            impl_->editorUiPreviewCapture->NotifyPresentSucceeded();
        }
    }
    return present;
}

auto ProjectManagerRenderPath::RetireRenderFrame() -> Result<void> {
    if (!impl_->activeFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ProjectManager RetireRenderFrame requires a bound RHI frame resource context",
            duct::ErrorSubsystem::Editor);
    }
    const auto frameResource = *impl_->activeFrameResource;
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    auto track = impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, frameResource);
    if (retire.IsErr()) {
        return retire;
    }
    return track;
}

auto ProjectManagerRenderPath::CurrentRenderFrameSlot() const -> Result<std::uint32_t> {
    if (!impl_->activeToken.has_value()) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "ProjectManager frame slot without active frame",
                                          duct::ErrorSubsystem::Editor);
    }
    if (!impl_->activeFrameResource.has_value()) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "ProjectManager frame slot requested before RHI frame resource binding",
            duct::ErrorSubsystem::Editor);
    }
    return Result<std::uint32_t>::Ok(impl_->activeFrameResource->frameSlot);
}

auto ProjectManagerRenderPath::HandleEvent(app::EngineContext& /*engine*/,
                                           const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    const bool hasPendingNativeDialog =
        impl_->surfaceRoute != nullptr && impl_->surfaceRoute->HasPendingNativeDialog();
    if ((hasPendingNativeDialog || impl_->editorUiPreviewCapture != nullptr) &&
        detail::ShouldConsumeUiInteractionEvent(event.type)) {
        return Result<ER>::Ok(ER::Consumed);
    }

    if (!impl_->uiHost) {
        return Result<ER>::Ok(ER::PassThrough);
    }
    auto eventResult = impl_->uiHost->ProcessEvent(event);
    if (eventResult.IsErr()) {
        return Result<ER>::Err(std::move(eventResult).TakeError());
    }
    if (hasPendingNativeDialog) {
        return Result<ER>::Ok(ER::PassThrough);
    }

    switch (event.type) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowFramebufferResize:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    if (eventResult.Unwrap().interactionFrozen || eventResult.Unwrap().capture.wantCaptureMouse ||
        eventResult.Unwrap().capture.wantCaptureKeyboard) {
        return Result<ER>::Ok(ER::Consumed);
    }
    return Result<ER>::Ok(ER::PassThrough);
}

auto ProjectManagerRenderPath::OnCloseRequested(app::EngineContext& /*engine*/)
    -> Result<app::CloseDecision> {
    if (impl_ != nullptr && impl_->editorUiPreview) {
        return Result<app::CloseDecision>::Ok(app::CloseDecision::Proceed);
    }
    if (impl_ == nullptr || impl_->surfaceRoute == nullptr) {
        return Result<app::CloseDecision>::Err(ErrorCode::NotInitialized,
                                               "ProjectManager surface route is not initialized",
                                               duct::ErrorSubsystem::Editor);
    }
    impl_->surfaceRoute->CancelActiveProjectScan();
    return Result<app::CloseDecision>::Ok(impl_->nativeDialogCloseGuard.OnCloseRequested(
        impl_->surfaceRoute->HasPendingNativeDialog()));
}

} // namespace duct::editor
