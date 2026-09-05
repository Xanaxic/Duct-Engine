#include "editor_workbench.h"
#include "editor-app/app/product/editor_project_assets.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"
#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/dispatch/editor_input_ownership.h"
#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_viewport_input_router.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/editor_product_style_sheet.h"
#include "editor-app/app/product/editor_product_surface.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_pending_close_surface.h"
#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor-app/app/workspace/editor_pane_registry.h"
#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_scene_pane_providers.h"
#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"
#include "editor-app/app/workspace/editor_workspace_codec.h"
#include "editor-app/app/workspace/editor_workspace_session.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_framework/editor_document_registry.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_input_system.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include <deque>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"EditorWorkbench"};

[[nodiscard]] auto ValidateRequiredServices(const editor_framework::EditorServices& services)
    -> Result<void> {
    if (services.theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.theme is null",
                                 duct::ErrorSubsystem::Editor);
    }
    if (services.reflection == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.reflection is null",
                                 duct::ErrorSubsystem::Editor);
    }
    if (services.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.editContext is null",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CombineEditorFrameResults(Result<void> accumulated, Result<void> next)
    -> Result<void> {
    if (next.IsOk()) {
        return accumulated;
    }
    if (accumulated.IsOk()) {
        return next;
    }
    return Result<void>::Err(
        std::move(accumulated).TakeError().WithRelated(std::move(next).TakeError()));
}

class ScopedSceneWorldBorrow {
  public:
    ScopedSceneWorldBorrow(editor_framework::EditContext& editContext,
                           scene::SceneWorld* sceneWorld) noexcept
        : editContext_(editContext), previous_(editContext.sceneWorld) {
        editContext_.sceneWorld = sceneWorld;
    }

    ~ScopedSceneWorldBorrow() { editContext_.sceneWorld = previous_; }

    ScopedSceneWorldBorrow(const ScopedSceneWorldBorrow&) = delete;
    auto operator=(const ScopedSceneWorldBorrow&) -> ScopedSceneWorldBorrow& = delete;

  private:
    editor_framework::EditContext& editContext_;
    scene::SceneWorld* previous_ = nullptr;
};

} // namespace

struct EditorWorkbench::Impl {
    EditorWorkbenchDesc desc{};
    bool initialized = false;
    EditorDomainSession domainSession{};
    EditorScenePaneFrameContext paneFrameContext{};
    std::optional<FrozenEditorPaneRegistry> paneRegistry{};
    SceneWorkspacePaneKeys paneKeys{};
    std::optional<EditorWorkspaceSession> workspaceSession{};
    std::optional<EditorProductSurface> productSurface{};

    EditorInputCaptureState inputCapture{};
    EditorViewportInputRouter viewportInputRouter{};
    bool relativePointerDegraded = false;
    float frameDeltaSeconds = 1.0F / 60.0F;
    EditorSettingsSession* settings = nullptr;
    EditorChromeController chromeController{};
    bool workspaceLoaded = false;

    dgui::DguiFrame* dguiFrame = nullptr;
    ui_theme::UiThemeRuntimeStore* theme = nullptr;
    const platform::Input* frameInput = nullptr;
    IEditorManagedWindowPlatform* managedWindows = nullptr;
    std::optional<editor_framework::EditorServices> frameServices;
    std::optional<EditorProductFrameSnapshot> frameSnapshot;
    EditorProductStyleSheet styleSheet{};
    const EditorProductResolvedStyle* frameStyle = nullptr;
    std::optional<EditorDirtyDecisionAction> pendingDirtyDecisionAction{};
    std::deque<editor_framework::EditorCommandId> pendingCommands{};

    [[nodiscard]] auto CaptureEditorSettings(platform::Window* window) -> Result<void> {
        if (settings == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Editor settings session is unavailable",
                                     ErrorSubsystem::Editor);
        }
        settings->SetViewportCamera(domainSession.CameraTuning());
        if (window != nullptr && chromeController.IsInitialized()) {
            DUCT_TRY_ASSIGN(auto captured, chromeController.CaptureSettings(*window));
            settings->SetWindowSettings(std::move(captured));
        }
        return Result<void>::Ok();
    }

    /// Collects the facts the router is allowed to see for one event. A missing viewport pane is
    /// not an error: it simply means nothing in this frame can target the viewport.
    [[nodiscard]] auto ResolveViewportInputFacts(const platform::Event& event)
        -> Result<EditorViewportInputFacts> {
        EditorViewportInputFacts facts{
            .target = EditorSceneViewportEventTarget::None,
        };
        const auto& pane = domainSession.Viewport().CurrentPane();
        if (!pane.has_value()) {
            return Result<EditorViewportInputFacts>::Ok(facts);
        }
        DUCT_TRY_ASSIGN(facts.target,
                        ResolveEditorSceneViewportEventTarget(
                            {.window = pane->window, .geometry = pane->geometry}, event));
        return Result<EditorViewportInputFacts>::Ok(facts);
    }

    void ReleaseEditorFrameLocals() noexcept {
        frameSnapshot.reset();
        frameServices.reset();
        frameStyle = nullptr;
        pendingDirtyDecisionAction.reset();
        dguiFrame = nullptr;
        theme = nullptr;
        frameInput = nullptr;
        managedWindows = nullptr;
    }

    [[nodiscard]] auto AbortDomainAndReleaseFrame(app::EngineContext& engine) -> Result<void> {
        if (productSurface.has_value()) {
            productSurface->AbortFrame();
        }
        viewportInputRouter.EndCapture();
        domainSession.Viewport().ClearViewportInputOwnership();
        SyncPointerMode(engine.window);
        auto domainAbort = domainSession.AbortFrame();
        ReleaseEditorFrameLocals();
        return domainAbort;
    }

    /// Aligns the platform pointer mode with what the router wants. This is the only place the
    /// editor changes pointer mode, and it is idempotent so it can be called from the event path,
    /// the end of the frame, and teardown alike.
    void SyncPointerMode(platform::Window* window) noexcept {
        if (window == nullptr) {
            return;
        }
        const bool wantRelative =
            viewportInputRouter.DesiredPointerMode() == EditorViewportPointerMode::Relative;
        if (!wantRelative) {
            relativePointerDegraded = false;
        } else if (relativePointerDegraded) {
            // The backend already refused this gesture; navigation still works, just with a
            // visible cursor that stops at the screen edge.
            return;
        }

        auto active = window->IsRelativePointerModeActive();
        if (active.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, active.GetError());
            return;
        }
        if (active.Unwrap() == wantRelative) {
            return;
        }

        auto applied = window->SetRelativePointerMode(
            wantRelative ? platform::WindowRelativePointerMode::Relative
                         : platform::WindowRelativePointerMode::Absolute);
        if (applied.IsErr()) {
            DUCT_LOG_WARN(kLogCategory,
                          "viewport navigation could not %s relative pointer mode: %s",
                          wantRelative ? "enter" : "leave",
                          std::string(applied.GetError().Message()).c_str());
            relativePointerDegraded = wantRelative;
        }
    }

    [[nodiscard]] auto BuildServices(platform::Window* ownerWindow = nullptr)
        -> Result<editor_framework::EditorServices> {
        if (theme == nullptr) {
            return Result<editor_framework::EditorServices>::Err(
                ErrorCode::InvalidData, "EditorWorkbench services require an active UI theme",
                duct::ErrorSubsystem::Editor);
        }
        return Result<editor_framework::EditorServices>::Ok(editor_framework::EditorServices{
            .dguiFrame = dguiFrame,
            .theme = theme,
            .reflection = domainSession.Reflection(),
            .editContext = &domainSession.EditContext(),
            .input = domainSession.InputSystem(),
            .tools = &domainSession.Tools(),
            .activeToolName = domainSession.Tools().ActiveToolName(),
            .documents = &domainSession.Documents(),
            .projectSession = &domainSession.ProjectSession(),
            .ownerWindow = ownerWindow,
            .chromeTopInset =
                chromeController.ChromeMode() == platform::WindowChromeMode::CustomEditorChrome
                    ? static_cast<float>(chromeController.LayoutTokens().titleBarHeight)
                    : 0.0F,
        });
    }

    bool closeAfterAssetOperation = false;

    [[nodiscard]] auto HasPendingNativeDialog() const noexcept -> bool {
        return domainSession.DocumentController().HasPendingNativeDialog() ||
               domainSession.ProjectAssets().HasPendingNativeDialog();
    }

    [[nodiscard]] auto HasPendingDirtyDecision() const noexcept -> bool {
        return domainSession.DocumentController().PendingClose().has_value() ||
               domainSession.DocumentController().PendingDocumentAction().has_value();
    }

    [[nodiscard]] auto HasPendingInteraction() const noexcept -> bool {
        return HasPendingDirtyDecision() || HasPendingNativeDialog() ||
               domainSession.ProjectAssets().IsSceneMutationBlocked();
    }

    [[nodiscard]] auto HandlePendingInteractionEvent(app::EngineContext& engine,
                                                     const platform::Event& event)
        -> Result<app::EventRouteResult> {
        using ER = app::EventRouteResult;
        using ET = platform::EventType;

        if (HasPendingNativeDialog() || domainSession.ProjectAssets().IsSceneMutationBlocked()) {
            return Result<ER>::Ok(ER::Consumed);
        }

        if (event.type == ET::KeyDown) {
            const auto key = static_cast<platform::KeyCode>(event.data.key.key);
            if (key == platform::KeyCode::Return) {
                auto completed = domainSession.DocumentController().CompletePendingDirtyDecision(
                    engine, EditorDirtyDecisionAction::SaveAndContinue);
                if (completed.IsErr()) {
                    return Result<ER>::Err(std::move(completed).TakeError());
                }
                return Result<ER>::Ok(ER::Consumed);
            }
        }

        switch (event.type) {
        case ET::MouseMove:
        case ET::MouseButtonDown:
        case ET::MouseButtonUp:
        case ET::MouseWheel:
        case ET::KeyDown:
        case ET::KeyUp:
        case ET::TextInput:
            return Result<ER>::Ok(ER::Consumed);
        default:
            return Result<ER>::Ok(ER::PassThrough);
        }
    }

    void QueueCommand(editor_framework::EditorCommandId command) {
        pendingCommands.emplace_back(command);
    }

    [[nodiscard]] auto ExecutePendingCommands() -> Result<void> {
        if (!frameServices.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Pending editor commands require active frame services",
                                     ErrorSubsystem::Editor);
        }
        while (!pendingCommands.empty()) {
            const auto command = pendingCommands.front();
            pendingCommands.pop_front();
            DUCT_TRY(domainSession.CommandRouter().Execute(command, *frameServices));
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto ExecuteCancelAction(app::EngineContext& engine) -> Result<void> {
        if (HasPendingDirtyDecision()) {
            return domainSession.DocumentController().CompletePendingDirtyDecision(
                engine, EditorDirtyDecisionAction::Cancel);
        }
        if (viewportInputRouter.IsCaptured()) {
            viewportInputRouter.EndCapture();
            SyncPointerMode(engine.window);
            return Result<void>::Ok();
        }
        if (workspaceSession.has_value() &&
            workspaceSession->Feedback().IsWorkspaceGestureActive()) {
            workspaceSession->CancelWorkspaceGesture();
            return Result<void>::Ok();
        }
        if (domainSession.SceneEdit().HasActiveInteraction()) {
            return domainSession.SceneEdit().CancelActive(EditorInteractionCancelReason::Escape);
        }
        if (domainSession.Tools().ActiveToolName() == "create") {
            return domainSession.SceneEdit().RequestTool(EditorToolId::Select);
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto
    ResolveTriggerEvent(app::EngineContext& engine, const platform::Event& event,
                        std::span<const editor_framework::EditorInputContext> activeContexts)
        -> Result<bool> {
        auto* inputSystem = domainSession.InputSystem();
        if (inputSystem == nullptr) {
            return Result<bool>::Err(ErrorCode::InvalidState,
                                     "Editor trigger resolution requires the input system",
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(
            const auto resolution,
            inputSystem->ResolveTriggerEvent({.event = event, .activeContexts = activeContexts}));
        if (!resolution.pressedAction.has_value()) {
            return Result<bool>::Ok(resolution.claimed);
        }

        DUCT_TRY_ASSIGN(const auto action, domainSession.Actions().Get(*resolution.pressedAction));
        if (action.stableName == "duct.action.interaction.cancel") {
            DUCT_TRY(ExecuteCancelAction(engine));
            return Result<bool>::Ok(true);
        }
        DUCT_TRY_ASSIGN(const auto command,
                        domainSession.CommandRouter().ResolveDefaultCommand(action.stableName));
        if (!command.has_value()) {
            return Result<bool>::Err(ErrorCode::InvalidState,
                                     "Resolved Trigger action has no command route: " +
                                         std::string(action.stableName),
                                     ErrorSubsystem::Editor);
        }
        QueueCommand(*command);
        return Result<bool>::Ok(true);
    }
};

EditorWorkbench::EditorWorkbench() noexcept = default;
EditorWorkbench::~EditorWorkbench() = default;
EditorWorkbench::EditorWorkbench(EditorWorkbench&&) noexcept = default;
auto EditorWorkbench::operator=(EditorWorkbench&&) noexcept -> EditorWorkbench& = default;

auto EditorWorkbench::Initialize(app::EngineContext& engine, const EditorWorkbenchDesc& desc,
                                 app::StartupGateWriter* startupGates) -> Result<void> {
    if (impl_ && impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidState, "EditorWorkbench already initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (engine.sceneWorld == nullptr || desc.settings == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench Initialize requires SceneWorld and settings",
                                 duct::ErrorSubsystem::Editor);
    }

    auto next = std::make_unique<Impl>();
    next->desc = desc;
    next->settings = desc.settings;

    auto domain = next->domainSession.Initialize(engine, startupGates);
    if (domain.IsErr()) {
        return duct::PropagateError(std::move(domain).TakeError(),
                                    "EditorWorkbench domain session");
    }

    EditorPaneRegistry paneRegistry;
    DUCT_TRY_ASSIGN(next->paneKeys, RegisterEditorScenePanes(paneRegistry, next->paneFrameContext));
    DUCT_TRY_ASSIGN(auto frozenRegistry, paneRegistry.Freeze());
    next->paneRegistry.emplace(std::move(frozenRegistry));

    next->domainSession.CameraTuning() = desc.settings->Settings().viewportCamera;
    editor::ClampCameraTuning(next->domainSession.CameraTuning());

    if (engine.window != nullptr) {
        auto chrome =
            next->chromeController.Initialize(*engine.window, desc.settings->Settings().window);
        if (chrome.IsErr()) {
            return duct::PropagateError(std::move(chrome).TakeError(), "EditorWorkbench chrome");
        }
    } else {
        DUCT_LOG_INFO(kLogCategory,
                      "EditorWorkbench initialized without platform window; chrome controller is "
                      "disabled for this harness");
    }

    next->initialized = true;
    impl_ = std::move(next);
    DUCT_LOG_INFO(kLogCategory, "editor workbench initialized");
    return Result<void>::Ok();
}

auto EditorWorkbench::LoadWorkspaceIfNeeded(platform::Window& window, float paneTabHeight)
    -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->workspaceLoaded) {
        return Result<void>::Ok();
    }
    if (!impl_->paneRegistry.has_value() || impl_->workspaceSession.has_value() ||
        impl_->productSurface.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor Workspace startup ownership is inconsistent",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(const auto layoutScale,
                    ui_runtime::ResolveUiLayoutScale(impl_->settings->Settings().uiScale));
    DUCT_TRY_ASSIGN(auto logicalSize, window.GetLogicalSize());
    DUCT_TRY_ASSIGN(auto productLayout, ResolveEditorProductLayout(
                                            static_cast<float>(logicalSize.first),
                                            static_cast<float>(logicalSize.second), layoutScale));
    const EditorWorkspaceCodecContext codecContext{
        .paneRegistry = *impl_->paneRegistry,
        .workspaceRect = productLayout.workspace,
        .viewportSizeContract = productLayout.viewportSizeContract,
        .splitterThickness = productLayout.workspaceMetrics.splitterThickness,
        .paneTabHeight = paneTabHeight,
        .uiScale = layoutScale,
        .sizeTier = EditorWorkspaceSizeTier::UsableMinimum,
    };
    std::optional<EditorWorkspaceAcceptedState> accepted;
    const auto& path = impl_->domainSession.ProjectSession().userWorkspacePath;
    if (!path.empty()) {
        std::error_code existsError;
        const bool exists = std::filesystem::exists(path, existsError);
        if (existsError) {
            DUCT_LOG_WARN(kLogCategory,
                          "Workspace state path query failed; using deterministic Scene layout: %s",
                          existsError.message().c_str());
        } else if (exists) {
            auto loaded = LoadEditorWorkspace(path, codecContext);
            if (loaded.IsOk()) {
                accepted.emplace(std::move(loaded).Unwrap());
                DUCT_LOG_INFO(kLogCategory, "Restored product Workspace from %s",
                              path.string().c_str());
            } else {
                DUCT_LOG_WARN(kLogCategory,
                              "Workspace state was rejected; preserving it and using the "
                              "deterministic Scene layout: %s",
                              std::string(loaded.GetError().Message()).c_str());
            }
        }
    }
    if (!accepted.has_value()) {
        DUCT_TRY_ASSIGN(auto defaults,
                        BuildDefaultSceneWorkspaceLayout(*impl_->paneRegistry, impl_->paneKeys,
                                                         productLayout.workspaceMetrics));
        accepted.emplace(EditorWorkspaceAcceptedState{
            .layout = std::move(defaults.layout),
            .anchors = defaults.anchors,
            .toolStation = EditorWorkspaceToolStationState{},
        });
    }

    DUCT_TRY_ASSIGN(auto workspaceSession,
                    EditorWorkspaceSession::Create(std::move(*accepted), *impl_->paneRegistry));
    impl_->workspaceSession.emplace(std::move(workspaceSession));
    DUCT_TRY_ASSIGN(auto productSurface,
                    EditorProductSurface::Create(
                        {.consoleVisualReview = impl_->desc.consoleVisualReview,
                         .sceneVisualReview = impl_->desc.sceneVisualReview,
                         .assetBrowserVisualReview = impl_->desc.assetBrowserVisualReview,
                         .initialUiScale = impl_->settings->Settings().uiScale,
                         .paneRegistry = &*impl_->paneRegistry,
                         .workspaceSession = &*impl_->workspaceSession,
                         .paneFrameContext = &impl_->paneFrameContext,
                         .paneKeys = impl_->paneKeys}));
    impl_->productSurface.emplace(std::move(productSurface));
    impl_->workspaceLoaded = true;
    return Result<void>::Ok();
}

auto EditorWorkbench::PrepareScenePreviewFrame(render_runtime::RenderRuntimeInstance& scenePreview,
                                               std::uint32_t fallbackViewportWidth,
                                               std::uint32_t fallbackViewportHeight)
    -> Result<EditorViewportSize> {
    if (!impl_ || !impl_->initialized) {
        return Result<EditorViewportSize>::Err(ErrorCode::NotInitialized,
                                               "EditorWorkbench is not initialized",
                                               duct::ErrorSubsystem::Editor);
    }
    return impl_->domainSession.Viewport().ApplyViewportRenderSize(
        scenePreview, fallbackViewportWidth, fallbackViewportHeight);
}

auto EditorWorkbench::SubmitScenePreviewCamera(render_runtime::RenderRuntimeInstance& scenePreview)
    -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->domainSession.Viewport().SubmitSceneCameraView(scenePreview);
}

auto EditorWorkbench::BeginEditorFrame(app::EngineContext& engine, const EditorFrameDesc& frame)
    -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench BeginEditorFrame: SceneWorld is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (frame.scenePreview == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench BeginEditorFrame: scene preview is required",
                                 duct::ErrorSubsystem::Editor);
    }

    if (frame.dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench requires an active DGUI frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->dguiFrame != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench already has an active DGUI frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (frame.theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench requires an active UI theme",
                                 duct::ErrorSubsystem::Editor);
    }
    impl_->dguiFrame = frame.dguiFrame;
    impl_->theme = frame.theme;
    impl_->frameInput = frame.input;
    impl_->domainSession.Viewport().BeginViewportLayoutFrame();

    const auto abortFrame = [&]() -> Result<void> {
        return impl_->AbortDomainAndReleaseFrame(engine);
    };

    auto services = impl_->BuildServices(engine.window);
    if (services.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return Result<void>::Err(std::move(services).TakeError());
    }
    impl_->frameServices = std::move(services).Unwrap();
    auto servicesResult = ValidateRequiredServices(*impl_->frameServices);
    if (servicesResult.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return servicesResult;
    }

    const auto& dguiContext = frame.dguiFrame->Context();
    if (!dguiContext.IsActive() || frame.theme == nullptr) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorWorkbench requires one consistent DGUI theme context",
                                 duct::ErrorSubsystem::Editor);
    }
    auto framebufferScale = dgui::CurrentFramebufferScale(dguiContext);
    if (framebufferScale.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return duct::PropagateError(std::move(framebufferScale).TakeError(),
                                    "EditorWorkbench framebuffer scale");
    }
    auto layoutScale = dguiContext.LayoutScale();
    if (layoutScale.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return duct::PropagateError(std::move(layoutScale).TakeError(),
                                    "EditorWorkbench layout scale");
    }
    auto scaleEnvironment =
        ui_runtime::MakeUiScaleEnvironment(framebufferScale.Unwrap(), layoutScale.Unwrap().Value());
    if (scaleEnvironment.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return duct::PropagateError(std::move(scaleEnvironment).TakeError(),
                                    "EditorWorkbench scale environment");
    }
    auto style = impl_->styleSheet.Resolve(EditorProductStyleSheetDesc{
        .theme = frame.theme,
        .scale = scaleEnvironment.Unwrap(),
        .dpiGeneration = frame.dguiFrame->Context().RuntimeGeneration(),
    });
    if (style.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return duct::PropagateError(std::move(style).TakeError(), "EditorWorkbench product style");
    }
    impl_->frameStyle = &style.Unwrap().get();

    auto domainFrame = impl_->domainSession.BeginFrame(*engine.sceneWorld);
    if (domainFrame.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return duct::PropagateError(std::move(domainFrame).TakeError(),
                                    "EditorWorkbench domain frame");
    }
    auto pendingCommands = impl_->ExecutePendingCommands();
    if (pendingCommands.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return duct::PropagateError(std::move(pendingCommands).TakeError(),
                                    "EditorWorkbench pending command execution");
    }
    if (impl_->frameInput != nullptr) {
        const EditorInputOwnershipFacts ownership{
            .navigationCaptured = impl_->viewportInputRouter.IsCaptured(),
            .textInputActive = impl_->inputCapture.wantTextInput,
            .modalOpen = impl_->HasPendingInteraction(),
        };
        const bool viewportHovered =
            ownership.navigationCaptured || impl_->domainSession.Viewport().LastPaneHovered();
        auto resolved = impl_->domainSession.ResolveEditorInput(
            *impl_->frameInput, ownership, viewportHovered,
            impl_->viewportInputRouter.ShouldSuppressViewportActions(
                impl_->inputCapture.wantTextInput));
        if (resolved.IsErr()) {
            auto aborted = abortFrame();
            if (aborted.IsErr()) {
                return Result<void>::Err(std::move(aborted).TakeError());
            }
            return duct::PropagateError(std::move(resolved).TakeError(),
                                        "EditorWorkbench input resolve");
        }
    }
    impl_->frameDeltaSeconds = frame.deltaSeconds > 0.0F ? frame.deltaSeconds : 1.0F / 60.0F;
    if (impl_->frameInput != nullptr) {
        auto navigation = impl_->domainSession.TickViewportNavigation(*impl_->frameInput,
                                                                      impl_->frameDeltaSeconds);
        if (navigation.IsErr()) {
            auto aborted = abortFrame();
            if (aborted.IsErr()) {
                return Result<void>::Err(std::move(aborted).TakeError());
            }
            return duct::PropagateError(std::move(navigation).TakeError(),
                                        "EditorWorkbench viewport navigation");
        }
    }
    if (!impl_->productSurface.has_value()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorWorkbench product surface is unavailable",
                                 ErrorSubsystem::Editor);
    }
    auto snapshot = CaptureEditorProductFrameSnapshot(impl_->domainSession);
    if (snapshot.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return duct::PropagateError(std::move(snapshot).TakeError(),
                                    "EditorWorkbench product frame snapshot");
    }
    impl_->frameSnapshot.emplace(std::move(snapshot).Unwrap());
    return Result<void>::Ok();
}

auto EditorWorkbench::Draw(app::EngineContext& engine, EditorDrawContext& drawContext)
    -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench Draw: SceneWorld is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (drawContext.scenePreview == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench Draw: scene preview is required",
                                 duct::ErrorSubsystem::Editor);
    }
    impl_->managedWindows = drawContext.managedWindows;

    if (!impl_->frameServices.has_value() || !impl_->frameSnapshot.has_value() ||
        impl_->frameStyle == nullptr || !impl_->productSurface.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench Draw requires an active product frame",
                                 duct::ErrorSubsystem::Editor);
    }
    auto& servicesValue = *impl_->frameServices;

    auto pendingNativeDialog =
        impl_->domainSession.DocumentController().AdvancePendingNativeDialog(engine);
    if (pendingNativeDialog.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Pending native dialog failed: %s",
                      std::string(pendingNativeDialog.GetError().Message()).c_str());
    }

    if (impl_->closeAfterAssetOperation &&
        !impl_->domainSession.ProjectAssets().HasPendingNativeDialog() &&
        !impl_->domainSession.ProjectAssets().IsSceneMutationBlocked()) {
        impl_->closeAfterAssetOperation = false;
        DUCT_TRY_ASSIGN(auto close, impl_->domainSession.DocumentController().RequestClose(
                                        EditorCloseRequestSource::PlatformClose));
        if (close == app::CloseDecision::Proceed) {
            if (engine.applicationControl == nullptr)
                return Result<void>::Err(ErrorCode::NotInitialized,
                                         "Deferred close requires application control",
                                         ErrorSubsystem::Editor);
            engine.applicationControl->RequestQuit();
        }
    }

    auto drawResult = impl_->productSurface->Draw(
        {.engine = &engine,
         .domain = &impl_->domainSession,
         .chrome = &impl_->chromeController,
         .managedWindows = drawContext.managedWindows,
         .dguiFrame = servicesValue.dguiFrame,
         .style = impl_->frameStyle,
         .frame = impl_->frameSnapshot->View(),
         .frameDeltaSeconds = impl_->frameDeltaSeconds,
         .viewportTexture = drawContext.viewportTexture,
         .viewportTextureAvailable = drawContext.viewportTextureAvailable,
         .interactionEnabled = !impl_->HasPendingInteraction()});
    if (drawResult.IsErr()) {
        return drawResult;
    }

    const auto& pendingClose = impl_->domainSession.DocumentController().PendingClose();
    const auto& pendingDocumentAction =
        impl_->domainSession.DocumentController().PendingDocumentAction();
    if (!impl_->HasPendingNativeDialog() &&
        (pendingClose.has_value() || pendingDocumentAction.has_value())) {
        if (servicesValue.dguiFrame == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorWorkbench pending-close modal requires a DGUI frame",
                                     duct::ErrorSubsystem::Editor);
        }
        auto anchorResult = dgui::DguiWindowScope::Begin(
            *servicesValue.dguiFrame,
            dgui::DguiWindowDesc{.stableId = "duct.editor.pending_close.modal_anchor",
                                 .title = "Pending Close Modal Anchor",
                                 .placement = dgui::DguiWindowPlacement::MainWorkArea,
                                 .noSavedState = true,
                                 .noBackground = true,
                                 .noTitleBar = true,
                                 .noCollapse = true,
                                 .noResize = true,
                                 .noMove = true,
                                 .noBringToFront = true,
                                 .noScrollbar = true,
                                 .noScrollWithMouse = true,
                                 .noWindowPadding = true});
        if (anchorResult.IsErr()) {
            return duct::PropagateError(std::move(anchorResult).TakeError(),
                                        "EditorWorkbench pending-close modal anchor");
        }
        auto anchor = std::move(anchorResult).Unwrap();
        auto cancelled = impl_->domainSession.SceneEdit().NotifyModalOpening();
        if (cancelled.IsErr()) {
            return Result<void>::Err(std::move(cancelled).TakeError());
        }
        const auto* activeDocument = impl_->domainSession.Documents().GetActiveDocument();
        auto pendingSurface = DrawEditorPendingCloseSurface(EditorPendingCloseSurfaceDesc{
            .frame = servicesValue.dguiFrame,
            .pendingClose = pendingClose.has_value() ? &*pendingClose : nullptr,
            .pendingDocumentAction =
                pendingDocumentAction.has_value() ? &*pendingDocumentAction : nullptr,
            .documentName =
                activeDocument != nullptr ? activeDocument->DisplayName() : std::string_view{},
        });
        if (pendingSurface.IsErr()) {
            return Result<void>::Err(std::move(pendingSurface).TakeError());
        }
        const auto surfaceResult = pendingSurface.Unwrap();
        if (surfaceResult.action.has_value()) {
            impl_->pendingDirtyDecisionAction = *surfaceResult.action;
            auto closed = dgui::CloseCurrentPopup(servicesValue.dguiFrame->Context());
            if (closed.IsErr()) {
                return duct::PropagateError(std::move(closed).TakeError(),
                                            "EditorWorkbench pending-close modal close");
            }
        }
        auto anchorEnd = anchor.End();
        if (anchorEnd.IsErr()) {
            return duct::PropagateError(std::move(anchorEnd).TakeError(),
                                        "EditorWorkbench pending-close modal anchor");
        }
    }

    return Result<void>::Ok();
}

auto EditorWorkbench::EndEditorFrame(app::EngineContext& engine) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorWorkbench has no active DGUI frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!impl_->productSurface.has_value() || !impl_->frameServices.has_value()) {
        auto aborted = impl_->AbortDomainAndReleaseFrame(engine);
        auto incomplete = Result<void>::Err(ErrorCode::InvalidState,
                                            "EditorWorkbench product frame state is incomplete",
                                            ErrorSubsystem::Editor);
        if (aborted.IsErr()) {
            return Result<void>::Err(
                std::move(incomplete).TakeError().WithRelated(std::move(aborted).TakeError()));
        }
        return incomplete;
    }

    Result<void> result = impl_->productSurface->Commit({.engine = &engine,
                                                         .domain = &impl_->domainSession,
                                                         .chrome = &impl_->chromeController,
                                                         .managedWindows = impl_->managedWindows,
                                                         .services = &*impl_->frameServices,
                                                         .settings = impl_->settings});
    if (impl_->pendingDirtyDecisionAction.has_value()) {
        result = CombineEditorFrameResults(
            std::move(result),
            impl_->domainSession.DocumentController().CompletePendingDirtyDecision(
                engine, *impl_->pendingDirtyDecisionAction));
    }
    if (!impl_->domainSession.Viewport().CurrentPane().has_value()) {
        // The pane can no longer own navigation, but matching releases still need to reach Input.
        impl_->viewportInputRouter.EndCapture();
        impl_->domainSession.Viewport().ClearViewportInputOwnership();
    }
    impl_->SyncPointerMode(engine.window);
    result = CombineEditorFrameResults(std::move(result), impl_->domainSession.EndFrame());
    impl_->ReleaseEditorFrameLocals();
    return result;
}

auto EditorWorkbench::AbortEditorFrame(app::EngineContext& engine) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->AbortDomainAndReleaseFrame(engine);
}

auto EditorWorkbench::HandleEvent(app::EngineContext& engine, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_ || !impl_->initialized || !impl_->inputCapture.imguiInitialized) {
        return Result<ER>::Ok(ER::PassThrough);
    }
    ScopedSceneWorldBorrow sceneWorldBorrow{impl_->domainSession.EditContext(), engine.sceneWorld};

    impl_->viewportInputRouter.ObserveLifecycleEvent(event);

    switch (event.type) {
    case ET::Quit:
        impl_->SyncPointerMode(engine.window);
        DUCT_TRY(impl_->domainSession.SceneEdit().CancelActive(
            EditorInteractionCancelReason::FrameAborted));
        return Result<ER>::Ok(ER::PassThrough);
    case ET::WindowClose:
        impl_->SyncPointerMode(engine.window);
        DUCT_TRY(impl_->domainSession.SceneEdit().CancelActive(
            EditorInteractionCancelReason::FrameAborted));
        return Result<ER>::Ok(ER::PassThrough);
    case ET::WindowFocus:
        impl_->SyncPointerMode(engine.window);
        if (!event.data.windowFocus.gained) {
            impl_->domainSession.Viewport().ClearViewportInputOwnership();
            DUCT_TRY(impl_->domainSession.SceneEdit().CancelActive(
                EditorInteractionCancelReason::WindowFocusLost));
        }
        return Result<ER>::Ok(ER::PassThrough);
    case ET::WindowResize:
    case ET::WindowFramebufferResize:
    case ET::WindowDisplayScaleChanged:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    if (impl_->HasPendingNativeDialog()) {
        return impl_->HandlePendingInteractionEvent(engine, event);
    }

    if (impl_->HasPendingDirtyDecision()) {
        if (event.type == ET::KeyDown) {
            const auto contexts = ActiveEditorInputContexts({.modalOpen = true});
            DUCT_TRY_ASSIGN(const bool claimed,
                            impl_->ResolveTriggerEvent(engine, event, contexts));
            if (claimed) {
                return Result<ER>::Ok(ER::Consumed);
            }
        }
        return impl_->HandlePendingInteractionEvent(engine, event);
    }

    EditorViewportInputFacts viewportFacts{};
    EditorViewportInputDecision viewportRoute{};
    switch (event.type) {
    case ET::MouseMove:
    case ET::MouseButtonDown:
    case ET::MouseButtonUp:
    case ET::MouseWheel:
    case ET::KeyDown:
    case ET::KeyUp:
    case ET::TextInput: {
        DUCT_TRY_ASSIGN(viewportFacts, impl_->ResolveViewportInputFacts(event));
        DUCT_TRY_ASSIGN(viewportRoute, impl_->viewportInputRouter.Observe(event, viewportFacts));
        if (const auto owned =
                ResolveViewportKeyboardOwnership(event, viewportFacts, viewportRoute);
            owned.has_value()) {
            impl_->domainSession.Viewport().SetViewportKeyboardOwned(*owned);
        }
        // Apply the pointer mode on the owner thread while handling the event, so the cursor
        // hides on the very press that started the gesture rather than one frame later.
        impl_->SyncPointerMode(engine.window);
        break;
    }
    default:
        break;
    }

    switch (event.type) {
    case ET::MouseMove:
    case ET::MouseButtonDown:
    case ET::MouseButtonUp:
    case ET::MouseWheel:
        return Result<ER>::Ok(viewportRoute.route == EditorViewportInputRoute::Engine
                                  ? ER::PassThrough
                                  : ER::Consumed);

    case ET::KeyDown:
    case ET::KeyUp:
    case ET::TextInput: {
        const bool navigationCaptured =
            impl_->viewportInputRouter.IsCaptured() &&
            event.windowId == impl_->viewportInputRouter.CaptureWindow();
        if (event.type == ET::KeyDown) {
            const auto contexts = ActiveEditorInputContexts(EditorInputOwnershipFacts{
                .navigationCaptured = navigationCaptured,
                .textInputActive = impl_->inputCapture.wantTextInput,
            });
            DUCT_TRY_ASSIGN(const bool claimed,
                            impl_->ResolveTriggerEvent(engine, event, contexts));
            if (claimed) {
                return Result<ER>::Ok(ER::Consumed);
            }
        }
        if (!navigationCaptured &&
            (impl_->inputCapture.wantCaptureKeyboard || impl_->inputCapture.wantTextInput)) {
            return Result<ER>::Ok(ER::Consumed);
        }
        return Result<ER>::Ok(ER::PassThrough);
    }

    default:
        return Result<ER>::Ok(ER::PassThrough);
    }
}

auto EditorWorkbench::OnCloseRequested(app::EngineContext& /*engine*/)
    -> Result<app::CloseDecision> {
    if (!impl_ || !impl_->initialized) {
        return Result<app::CloseDecision>::Err(ErrorCode::NotInitialized,
                                               "EditorWorkbench is not initialized",
                                               duct::ErrorSubsystem::Editor);
    }
    if (impl_->domainSession.ProjectAssets().HasPendingNativeDialog() ||
        impl_->domainSession.ProjectAssets().IsSceneMutationBlocked()) {
        impl_->closeAfterAssetOperation = true;
        return Result<app::CloseDecision>::Ok(app::CloseDecision::Defer);
    }
    auto cancelled = impl_->domainSession.SceneEdit().NotifyModalOpening();
    if (cancelled.IsErr()) {
        return Result<app::CloseDecision>::Err(std::move(cancelled).TakeError());
    }
    return impl_->domainSession.DocumentController().RequestClose(
        EditorCloseRequestSource::PlatformClose);
}

auto EditorWorkbench::CompletePendingClose(app::EngineContext& engine,
                                           EditorPendingCloseAction action) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->domainSession.DocumentController().CompletePendingClose(engine, action);
}

auto EditorWorkbench::PendingClose() const noexcept
    -> const std::optional<EditorPendingCloseState>& {
    static const std::optional<EditorPendingCloseState> kNoPendingClose;
    if (!impl_) {
        return kNoPendingClose;
    }
    return impl_->domainSession.DocumentController().PendingClose();
}

auto EditorWorkbench::PendingDocumentAction() const noexcept
    -> const std::optional<EditorPendingDocumentActionState>& {
    static const std::optional<EditorPendingDocumentActionState> kNoPendingDocumentAction;
    if (!impl_) {
        return kNoPendingDocumentAction;
    }
    return impl_->domainSession.DocumentController().PendingDocumentAction();
}

void EditorWorkbench::Shutdown(app::EngineContext& engine,
                               EditorWorkbenchShutdownPolicy policy) noexcept {
    if (!impl_) {
        return;
    }
    impl_->viewportInputRouter.Reset();
    impl_->SyncPointerMode(engine.window);
    switch (policy) {
    case EditorWorkbenchShutdownPolicy::PersistUserState:
        if (auto captured = impl_->CaptureEditorSettings(engine.window); captured.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "Failed to capture editor settings: %s",
                          std::string(captured.GetError().Message()).c_str());
        }
        if (impl_->workspaceSession.has_value() && impl_->paneRegistry.has_value() &&
            impl_->workspaceSession->PersistenceDirty()) {
            const auto& workspacePath = impl_->domainSession.ProjectSession().userWorkspacePath;
            if (!workspacePath.empty()) {
                const auto snapshot = impl_->workspaceSession->CreatePersistenceSnapshot();
                auto saved = SaveEditorWorkspaceAtomic(snapshot.acceptedState, workspacePath,
                                                       *impl_->paneRegistry);
                if (saved.IsOk()) {
                    auto acknowledged =
                        impl_->workspaceSession->AcknowledgePersistenceWrite(snapshot.revision);
                    if (acknowledged.IsErr()) {
                        DUCT_LOG_WARN(kLogCategory,
                                      "Workspace state advanced during persistence: %s",
                                      std::string(acknowledged.GetError().Message()).c_str());
                    }
                } else {
                    DUCT_LOG_WARN(kLogCategory, "Failed to persist Workspace state: %s",
                                  std::string(saved.GetError().Message()).c_str());
                }
            }
        }
        break;
    case EditorWorkbenchShutdownPolicy::DiscardTransientState:
        break;
    default:
        DUCT_LOG_FATAL(kLogCategory, "EditorWorkbench shutdown policy is invalid");
        std::terminate();
    }
    if (impl_->dguiFrame != nullptr) {
        DUCT_LOG_FATAL(kLogCategory, "EditorWorkbench shutdown with an active DGUI frame");
        impl_->frameServices.reset();
        impl_->dguiFrame = nullptr;
        std::terminate();
    }
    impl_->frameSnapshot.reset();
    impl_->productSurface.reset();
    impl_->workspaceSession.reset();
    impl_->paneRegistry.reset();
    impl_->styleSheet.Reset();
    impl_->frameStyle = nullptr;
    impl_->theme = nullptr;
    impl_->domainSession.Shutdown();
    impl_->initialized = false;
    impl_.reset();
    DUCT_LOG_INFO(kLogCategory, "editor workbench shut down");
}

void EditorWorkbench::SetInputCaptureState(EditorInputCaptureState state) noexcept {
    if (!impl_) {
        return;
    }
    impl_->inputCapture = state;
}

auto EditorWorkbench::Services() -> Result<editor_framework::EditorServices> {
    if (!impl_) {
        return Result<editor_framework::EditorServices>::Err(ErrorCode::NotInitialized,
                                                             "EditorWorkbench is not initialized",
                                                             duct::ErrorSubsystem::Editor);
    }
    if (impl_->frameServices.has_value()) {
        return Result<editor_framework::EditorServices>::Ok(*impl_->frameServices);
    }
    return impl_->BuildServices();
}

auto EditorWorkbench::UiScale() const -> Result<ui_runtime::UiUserScale> {
    if (!impl_ || !impl_->initialized || impl_->settings == nullptr) {
        return Result<ui_runtime::UiUserScale>::Err(
            ErrorCode::NotInitialized, "EditorWorkbench has no initialized settings session",
            ErrorSubsystem::Editor);
    }
    return Result<ui_runtime::UiUserScale>::Ok(impl_->settings->Settings().uiScale);
}

auto EditorWorkbench::BuildAnalyticGridOverlayConfig() const
    -> Result<render_overlays::AnalyticGridOverlayConfig> {
    if (!impl_ || !impl_->initialized) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
            duct::ErrorSubsystem::Editor);
    }

    if (impl_->theme == nullptr) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            ErrorCode::InvalidData, "EditorWorkbench grid config requires an active UI theme",
            duct::ErrorSubsystem::Editor);
    }
    return impl_->domainSession.Viewport().BuildAnalyticGridOverlayConfig(*impl_->theme);
}

auto EditorWorkbench::BuildSelectionOutlineConfig() const
    -> Result<render_overlays::EditorSelectionOutlineConfig> {
    if (!impl_ || !impl_->initialized || impl_->theme == nullptr) {
        return Result<render_overlays::EditorSelectionOutlineConfig>::Err(
            ErrorCode::NotInitialized,
            "EditorWorkbench selection outline requires an active UI theme",
            duct::ErrorSubsystem::Editor);
    }
    return impl_->domainSession.Viewport().BuildSelectionOutlineConfig(*impl_->theme);
}

auto EditorWorkbench::SnapshotSelectedSceneEntities() const
    -> Result<std::vector<core::SceneEntityId>> {
    if (!impl_ || !impl_->initialized) {
        return Result<std::vector<core::SceneEntityId>>::Err(ErrorCode::NotInitialized,
                                                             "EditorWorkbench is not initialized",
                                                             duct::ErrorSubsystem::Editor);
    }
    const auto* sceneWorld = impl_->domainSession.SceneWorld();
    if (sceneWorld == nullptr) {
        return Result<std::vector<core::SceneEntityId>>::Err(
            ErrorCode::InvalidState, "EditorWorkbench has no active scene world",
            duct::ErrorSubsystem::Editor);
    }
    std::vector<core::SceneEntityId> selectedEntities;
    const auto& selection = impl_->domainSession.EditContext().selection;
    selectedEntities.reserve(selection.selected.size());
    for (const auto entity : selection.selected) {
        const auto sceneEntity = sceneWorld->GetSceneId(entity);
        if (!sceneEntity.has_value()) {
            return Result<std::vector<core::SceneEntityId>>::Err(
                ErrorCode::InvalidState,
                "EditorWorkbench selection contains an entity outside the active scene",
                duct::ErrorSubsystem::Editor);
        }
        selectedEntities.push_back(*sceneEntity);
    }
    return Result<std::vector<core::SceneEntityId>>::Ok(std::move(selectedEntities));
}

void EditorWorkbench::RecordPreviewDeviceLost(std::string_view message) noexcept {
    if (!impl_) {
        return;
    }
    impl_->domainSession.Viewport().RecordPreviewDeviceLost(message);
}

} // namespace duct::editor
