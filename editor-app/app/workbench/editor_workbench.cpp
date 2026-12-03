#include "editor_workbench.h"
#include "engine/core/profiler/profiler.h"

#include "editor-app/app/product/editor_project_assets.h"
#include "engine/camera/camera_system.h"
#include "engine/ui/dgui/dgui_layout.h"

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
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_framework/editor_document_registry.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/math/color.h"
#include "engine/core/math/epsilon.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_input_system.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include "engine/ui/imgui_backend/imgui_input_event.h"
#include <algorithm>
#include <array>
#include <cmath>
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

[[nodiscard]] auto ValidateRequiredServices(const editor_framework::Services& services)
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

[[nodiscard]] auto CombineFrameResults(Result<void> accumulated, Result<void> next)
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
                           scene::World* sceneWorld) noexcept
        : editContext_(editContext), previous_(editContext.sceneWorld) {
        editContext_.sceneWorld = sceneWorld;
    }

    ~ScopedSceneWorldBorrow() { editContext_.sceneWorld = previous_; }

    ScopedSceneWorldBorrow(const ScopedSceneWorldBorrow&) = delete;
    auto operator=(const ScopedSceneWorldBorrow&) -> ScopedSceneWorldBorrow& = delete;

  private:
    editor_framework::EditContext& editContext_;
    scene::World* previous_ = nullptr;
};

} // namespace

struct Workbench::Impl {
    WorkbenchDesc desc{};
    bool initialized = false;
    DomainSession domainSession{};
    ScenePaneFrameContext paneFrameContext{};
    std::optional<FrozenPaneRegistry> paneRegistry{};
    SceneWorkspacePaneKeys paneKeys{};
    std::optional<workspace::Session> workspaceSession{};
    std::optional<ProductSurface> productSurface{};
    ProductSettings productSettings{};

    InputCaptureState inputCapture{};
    InputSession inputSession{};
    ViewportInputRouter viewportInputRouter{};
    std::optional<ViewportContextMenuRequest> viewportContextMenu{};
    std::array<platform::Input, kViewportSlotCount> navigationInputs;
    // Kept until Absolute is confirmed, even after logical capture ends or native entry fails.
    platform::WindowId nativePointerWindow{};
    bool relativePointerDegraded = false;
    float frameDeltaSeconds = 1.0F / 60.0F;
    SettingsSession* settings = nullptr;
    ChromeController chromeController{};
    bool workspaceLoaded = false;

    dgui::Frame* dguiFrame = nullptr;
    ui_theme::RuntimeStore* theme = nullptr;
    IManagedWindowPlatform* managedWindows = nullptr;
    std::optional<editor_framework::Services> frameServices;
    std::optional<ProductFrameSnapshot> frameSnapshot;
    ProductStyleSheet styleSheet{};
    const ProductResolvedStyle* frameStyle = nullptr;
    std::optional<DirtyDecisionAction> pendingDirtyDecisionAction{};

    [[nodiscard]] auto CaptureWorkbenchSettings(platform::Window* window) -> Result<void> {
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
        -> Result<ViewportInputFacts> {
        ViewportInputFacts facts{
            .target = SceneViewportEventTarget::None,
        };
        auto& viewport = domainSession.Viewport();
        if (viewport.SplitterGesture())
            return Result<ViewportInputFacts>::Ok(facts);
        for (std::size_t slot = 0; slot < viewport.ViewCount(); ++slot) {
            if (viewportInputRouter.IsCaptured() && slot != viewportInputRouter.CaptureSlot())
                continue;
            const auto& pane = viewport.Pane(slot);
            if (!pane)
                continue;
            DUCT_TRY_ASSIGN(const auto target,
                            ResolveSceneViewportEventTarget(
                                {.window = pane->window, .geometry = pane->geometry}, event));
            if (target == SceneViewportEventTarget::None)
                continue;
            if (target == SceneViewportEventTarget::Keyboard &&
                slot != viewport.DisplayActiveSlot())
                continue;
            facts.target = target;
            facts.slot = slot;
            if (!viewportInputRouter.IsCaptured() &&
                !domainSession.SceneEdit().HasActiveInteraction() &&
                (event.type == platform::EventType::MouseButtonDown ||
                 event.type == platform::EventType::MouseWheel)) {
                DUCT_TRY(viewport.Activate(slot));
            }
            break;
        }
        return Result<ViewportInputFacts>::Ok(facts);
    }

    [[nodiscard]] auto SplitterOwnsEvent(const platform::Event& event) const noexcept -> bool {
        const auto& viewport = domainSession.Viewport();
        if (viewport.SplitterGesture())
            return true;
        const platform::PointerEventPositionData* position = nullptr;
        switch (event.type) {
        case platform::EventType::MouseMove:
            position = &event.data.mouseMove.position;
            break;
        case platform::EventType::MouseButtonDown:
        case platform::EventType::MouseButtonUp:
            position = &event.data.mouseButton.position;
            break;
        case platform::EventType::MouseWheel:
            position = &event.data.mouseWheel.position;
            break;
        default:
            return false;
        }
        if (!position->hasDesktop)
            return false;
        for (std::size_t slot = 0; slot < viewport.ViewCount(); ++slot) {
            const auto& pane = viewport.Pane(slot);
            if (pane && pane->window == event.windowId &&
                pane->geometry.ContainsSplitter({position->desktop.x, position->desktop.y}))
                return true;
        }
        return false;
    }

    void ReleaseFrameLocals() noexcept {
        frameSnapshot.reset();
        frameServices.reset();
        frameStyle = nullptr;
        pendingDirtyDecisionAction.reset();
        dguiFrame = nullptr;
        theme = nullptr;
        for (auto& input : navigationInputs)
            input.BeginFrame();
    }

    void CancelInput(app::EngineContext& engine) {
        if (viewportInputRouter.IsGameCaptured()) {
            EndGameInput(engine);
        }
        inputSession.Suspend();
        viewportInputRouter.Reset();
        viewportContextMenu.reset();
        for (auto& input : navigationInputs)
            input.ReleaseAllForFocusLoss();
        domainSession.Viewport().ClearPaneHover();
        domainSession.Viewport().CancelSplitter();
        if (workspaceSession)
            workspaceSession->CancelWorkspaceGesture();
        SyncPointerMode();
    }

    [[nodiscard]] auto AbortDomainAndReleaseFrame(app::EngineContext& engine) -> Result<void> {
        if (productSurface.has_value()) {
            productSurface->AbortFrame();
        }
        CancelInput(engine);
        auto domainAbort = domainSession.AbortFrame();
        ReleaseFrameLocals();
        return domainAbort;
    }

    [[nodiscard]] auto ApplyPointerMode(platform::WindowId window,
                                        platform::WindowRelativePointerMode mode) -> Result<void> {
        if (managedWindows == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Pointer capture requires the managed window owner",
                                     ErrorSubsystem::Editor);
        }
        if (mode == platform::WindowRelativePointerMode::Relative) {
            if (nativePointerWindow.IsValid() && nativePointerWindow != window) {
                DUCT_TRY(ApplyPointerMode(nativePointerWindow,
                                          platform::WindowRelativePointerMode::Absolute));
            }
            // A failed native entry may still have changed state; retain the release obligation.
            nativePointerWindow = window;
        }
        DUCT_TRY(managedWindows->SetRelativePointerMode(window, mode));
        if (mode == platform::WindowRelativePointerMode::Absolute && nativePointerWindow == window)
            nativePointerWindow = {};
        return Result<void>::Ok();
    }

    /// Navigation and Play use the same native handoff. Frame/event boundaries also reconcile an
    /// unconfirmed release; logical capture never claims that the native release succeeded.
    void SyncPointerMode() noexcept {
        if (viewportInputRouter.IsGameCaptured())
            return;
        const bool wantRelative =
            viewportInputRouter.DesiredPointerMode() == ViewportPointerMode::Relative;
        if (!wantRelative) {
            relativePointerDegraded = false;
        } else if (relativePointerDegraded) {
            // The backend already refused this gesture; navigation still works, just with a
            // visible cursor that stops at the screen edge.
            return;
        }

        const auto target =
            wantRelative ? viewportInputRouter.CaptureWindow() : nativePointerWindow;
        if (!target.IsValid() || (wantRelative && nativePointerWindow == target)) {
            return;
        }
        auto applied =
            ApplyPointerMode(target, wantRelative ? platform::WindowRelativePointerMode::Relative
                                                  : platform::WindowRelativePointerMode::Absolute);
        if (applied.IsErr()) {
            DUCT_LOG_WARN(kLogCategory,
                          "viewport navigation could not %s relative pointer mode: %s",
                          wantRelative ? "enter" : "leave",
                          std::string(applied.GetError().Message()).c_str());
            relativePointerDegraded = wantRelative;
        }
    }

    [[nodiscard]] auto PlayActiveViewUsesGameCamera(const app::EngineContext& engine) const
        -> bool {
        return engine.playWorld && domainSession.CurrentPlayMode() == PlayMode::Play &&
               camera::FindActiveCamera(engine.playWorld->sceneWorld.get().GetWorld()).has_value();
    }

    void StartGameInput(app::EngineContext& engine, platform::WindowId window) {
        auto started = ApplyPointerMode(window, platform::WindowRelativePointerMode::Relative);
        if (started.IsErr()) {
            domainSession.ReportPlaySessionError(std::move(started).TakeError(), PlayMode::Play);
            EndGameInput(engine);
            return;
        }
        viewportInputRouter.CaptureGameInput(window, domainSession.Viewport().DisplayActiveSlot());
    }

    void EndGameInput(app::EngineContext& engine) {
        if (nativePointerWindow.IsValid()) {
            auto restored = ApplyPointerMode(nativePointerWindow,
                                             platform::WindowRelativePointerMode::Absolute);
            if (restored.IsErr()) {
                auto error = std::move(restored).TakeError();
                if (domainSession.PlaySessionError())
                    error = Error{*domainSession.PlaySessionError()}.WithRelated(std::move(error));
                domainSession.ReportPlaySessionError(std::move(error),
                                                     domainSession.CurrentPlayMode());
            }
        }
        viewportInputRouter.EndCapture();
        engine.applicationControl->ReleaseGameInput();
        for (auto& input : navigationInputs)
            input.ReleaseAllForFocusLoss();
    }

    void ApplyNavigationInput(const platform::Event& event, std::size_t slot) {
        if (event.type == platform::EventType::KeyUp ||
            event.type == platform::EventType::MouseButtonUp) {
            for (auto& input : navigationInputs)
                input.ApplyEvent(event);
        } else {
            navigationInputs[slot].ApplyEvent(event);
        }
    }

    [[nodiscard]] auto BuildServices(platform::Window* ownerWindow = nullptr)
        -> Result<editor_framework::Services> {
        if (theme == nullptr) {
            return Result<editor_framework::Services>::Err(
                ErrorCode::InvalidData, "EditorWorkbench services require an active UI theme",
                duct::ErrorSubsystem::Editor);
        }
        return Result<editor_framework::Services>::Ok(editor_framework::Services{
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
               domainSession.PlaySessionError().has_value() ||
               domainSession.ProjectAssets().IsSceneMutationBlocked();
    }

    [[nodiscard]] auto ExecuteCancelAction(app::EngineContext& engine) -> Result<void> {
        if (HasPendingDirtyDecision()) {
            return domainSession.DocumentController().CompletePendingDirtyDecision(
                engine, DirtyDecisionAction::Cancel);
        }
        if (viewportInputRouter.IsCaptured()) {
            viewportInputRouter.EndCapture();
            SyncPointerMode();
            return Result<void>::Ok();
        }
        if (workspaceSession.has_value() &&
            workspaceSession->Feedback().IsWorkspaceGestureActive()) {
            workspaceSession->CancelWorkspaceGesture();
            return Result<void>::Ok();
        }
        if (domainSession.SceneEdit().HasActiveInteraction()) {
            return domainSession.SceneEdit().CancelActive(InteractionCancelReason::Escape);
        }
        if (domainSession.Tools().ActiveToolName() == "create") {
            return domainSession.SceneEdit().RequestTool(ToolId::Select);
        }
        return Result<void>::Ok();
    }

    struct RoutedAction {
        editor_framework::ActionId action;
        std::uint64_t sourceSequence;
        platform::WindowId window;
        std::optional<FocusTarget> target;
        std::uint64_t documentGeneration;
        std::optional<core::SceneEntityId> primarySelection;
        std::vector<core::SceneEntityId> selectedEntities;
    };

    [[nodiscard]] auto RouteInput(app::EngineContext& engine,
                                  std::span<const imgui_backend::InputEvent> events)
        -> Result<void> {
        for (const auto& source : events) {
            if (!inputSession.ConsumeEvent(source.sequence))
                continue;
            inputSession.ObserveWindowEvent(source.event);
            if (domainSession.Viewport().SplitterGesture())
                continue;
            if (source.productConsumed || source.event.type != platform::EventType::KeyDown ||
                source.event.data.key.repeat || !inputSession.AcceptsInput(source.event.windowId))
                continue;
            const bool modal =
                source.popupOpen || HasPendingInteraction() || productSurface->HasModal();
            const auto contexts = ActiveInputContexts(
                {.profilerFocused = inputSession.Owns(ProfilerFocus{}, source.event.windowId),
                 .textInputActive = source.textEditing,
                 .modalOpen = modal,
                 .viewportFocused = inputSession.Owns(ViewportFocus{}, source.event.windowId)});
            DUCT_TRY_ASSIGN(const auto resolution,
                            domainSession.InputSystem()->ResolveTriggerEvent(
                                {.event = source.event, .activeContexts = contexts}));
            if (!resolution.pressedAction)
                continue;
            DUCT_TRY_ASSIGN(const auto action,
                            domainSession.Actions().Get(*resolution.pressedAction));
            // Save remains available during text editing; every other native claim is final.
            if (modal || (source.keyboardClaimed && action.stableName != "duct.action.save"))
                continue;
            const RoutedAction routed{
                .action = *resolution.pressedAction,
                .sourceSequence = source.sequence,
                .window = source.event.windowId,
                .target = inputSession.Target(source.event.windowId),
                .documentGeneration = domainSession.SceneEdit().DocumentGeneration(),
                .primarySelection = frameSnapshot->View().primarySelection,
                .selectedEntities = {frameSnapshot->View().selectedEntities.begin(),
                                     frameSnapshot->View().selectedEntities.end()},
            };
            DUCT_TRY(ExecuteAction(engine, routed));
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto ExecuteAction(app::EngineContext& engine, const RoutedAction& routed)
        -> Result<void> {
        DUCT_TRY_ASSIGN(const auto action, domainSession.Actions().Get(routed.action));
        const auto* pane = routed.target ? std::get_if<PaneStableKey>(&*routed.target) : nullptr;
        const auto handler = ResolveActionHandler(action.stableName);
        if (handler == ActionHandler::Preferences) {
            productSurface->QueuePreferences();
            return Result<void>::Ok();
        }
        if (handler == ActionHandler::PlayInput) {
            // Session controls are resolved in HandleEvent before the native/UI boundary.
            return Result<void>::Ok();
        }
        if (handler == ActionHandler::AssetBrowser) {
            return productSurface->QueuePaneAction(paneKeys.assetBrowser, action.stableName,
                                                   domainSession);
        }
        if (handler == ActionHandler::Panel ||
            (action.stableName == editor_framework::kDeleteAction && pane &&
             (*pane == paneKeys.assetBrowser ||
              (*pane == paneKeys.hierarchy && productSurface->IsGroupedHierarchy())))) {
            if (pane)
                DUCT_TRY(productSurface->QueuePaneAction(*pane, action.stableName, domainSession));
            return Result<void>::Ok();
        }
        if (IsSceneSelectionAction(action.stableName)) {
            if (!routed.target || std::holds_alternative<ProfilerFocus>(*routed.target) ||
                (pane && *pane != paneKeys.hierarchy) ||
                routed.documentGeneration != domainSession.SceneEdit().DocumentGeneration())
                return Result<void>::Ok();
            const auto& selection = domainSession.EditContext().selection;
            const auto current =
                selection.primary
                    ? domainSession.EditContext().sceneWorld->GetSceneId(*selection.primary)
                    : std::nullopt;
            const auto* world = domainSession.EditContext().sceneWorld;
            if (current != routed.primarySelection ||
                !std::ranges::equal(selection.selected, routed.selectedEntities,
                                    [world](ecs::EntityHandle entity, core::SceneEntityId id) {
                                        return world->GetSceneId(entity) == id;
                                    }))
                return Result<void>::Ok();
        }
        if (handler == ActionHandler::Cancel && routed.target &&
            std::holds_alternative<ProfilerFocus>(*routed.target))
            return Result<void>::Ok();
        if (handler == ActionHandler::Cancel)
            return ExecuteCancelAction(engine);
        DUCT_TRY_ASSIGN(const auto command,
                        domainSession.CommandRouter().ResolveDefaultCommand(action.stableName));
        if (!command) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Resolved Trigger action has no command route: " +
                                         std::string(action.stableName),
                                     ErrorSubsystem::Editor);
        }
        return domainSession.CommandRouter().Execute(*command, *frameServices);
    }
};

Workbench::Workbench() noexcept = default;
Workbench::~Workbench() = default;
Workbench::Workbench(Workbench&&) noexcept = default;
auto Workbench::operator=(Workbench&&) noexcept -> Workbench& = default;

auto Workbench::Initialize(app::EngineContext& engine, const WorkbenchDesc& desc,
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
    next->productSettings = ProductSettings(engine.project, std::move(next->desc.projectRendering));

    auto domain = next->domainSession.Initialize(engine, startupGates);
    if (domain.IsErr()) {
        return duct::PropagateError(std::move(domain).TakeError(),
                                    "EditorWorkbench domain session");
    }
    next->domainSession.SetStartupTransaction(desc.startupTransaction);

    PaneRegistry paneRegistry;
    DUCT_TRY_ASSIGN(next->paneKeys, RegisterScenePanes(paneRegistry, next->paneFrameContext));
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

auto Workbench::LoadWorkspaceIfNeeded(platform::Window& window, float paneTabHeight)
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
                    ui_runtime::ResolveLayoutScale(impl_->settings->Settings().uiScale));
    DUCT_TRY_ASSIGN(auto logicalSize, window.GetLogicalSize());
    DUCT_TRY_ASSIGN(auto productLayout,
                    ResolveProductLayout(static_cast<float>(logicalSize.first),
                                         static_cast<float>(logicalSize.second), layoutScale));
    const workspace::CodecContext codecContext{
        .paneRegistry = *impl_->paneRegistry,
        .workspaceRect = productLayout.workspace,
        .viewportSizeContract = productLayout.viewportSizeContract,
        .splitterThickness = productLayout.workspaceMetrics.splitterThickness,
        .paneTabHeight = paneTabHeight,
        .uiScale = layoutScale,
        .sizeTier = workspace::SizeTier::UsableMinimum,
    };
    std::optional<workspace::AcceptedState> accepted;
    const auto& path = impl_->domainSession.ProjectSession().userWorkspacePath;
    if (!path.empty()) {
        std::error_code existsError;
        const bool exists = std::filesystem::exists(path, existsError);
        if (existsError) {
            DUCT_LOG_WARN(kLogCategory,
                          "Workspace state path query failed; using deterministic Scene layout: %s",
                          existsError.message().c_str());
        } else if (exists) {
            auto loaded = workspace::Load(path, codecContext);
            if (loaded.IsOk()) {
                auto persisted = std::move(loaded).Unwrap();
                DUCT_TRY(impl_->domainSession.Viewport().RestoreState(persisted.viewport));
                accepted.emplace(std::move(persisted.acceptedState));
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
        accepted.emplace(workspace::AcceptedState{
            .layout = std::move(defaults.layout),
            .anchors = defaults.anchors,
            .toolStation = workspace::ToolStationState{},
        });
    }

    DUCT_TRY_ASSIGN(auto workspaceSession,
                    workspace::Session::Create(std::move(*accepted), *impl_->paneRegistry));
    impl_->workspaceSession.emplace(std::move(workspaceSession));
    DUCT_TRY_ASSIGN(
        auto productSurface,
        ProductSurface::Create({.consoleVisualReview = impl_->desc.consoleVisualReview,
                                .sceneVisualReview = impl_->desc.sceneVisualReview,
                                .assetBrowserVisualReview = impl_->desc.assetBrowserVisualReview,
                                .settings = std::move(impl_->productSettings),
                                .paneRegistry = &*impl_->paneRegistry,
                                .workspaceSession = &*impl_->workspaceSession,
                                .paneFrameContext = &impl_->paneFrameContext,
                                .paneKeys = impl_->paneKeys}));
    impl_->productSurface.emplace(std::move(productSurface));
    impl_->workspaceLoaded = true;
    return Result<void>::Ok();
}

auto Workbench::PrepareScenePreviewViews(const app::EngineContext& engine,
                                         std::uint32_t fallbackViewportWidth,
                                         std::uint32_t fallbackViewportHeight,
                                         bool wireframeSupported)
    -> Result<std::vector<render_runtime::ViewRequest>> {
    if (!impl_ || !impl_->initialized) {
        return Result<std::vector<render_runtime::ViewRequest>>::Err(
            ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
            duct::ErrorSubsystem::Editor);
    }
    if (impl_->theme == nullptr) {
        return Result<std::vector<render_runtime::ViewRequest>>::Err(
            ErrorCode::InvalidState, "Editor scene preview requires an active UI theme",
            ErrorSubsystem::Editor);
    }
    auto& viewport = impl_->domainSession.Viewport();
    if (engine.playWorld && !engine.playWorld->renderWorldId) {
        return Result<std::vector<render_runtime::ViewRequest>>::Err(
            ErrorCode::InvalidState, "Play world is not attached for rendering",
            ErrorSubsystem::Editor);
    }
    std::vector<render_runtime::ViewRequest> views;
    const bool playUsesGameCamera = impl_->PlayActiveViewUsesGameCamera(engine);
    for (std::size_t slot = 0; slot < viewport.ViewCount(); ++slot) {
        DUCT_TRY_ASSIGN(const auto size,
                        viewport.RenderSize(slot, fallbackViewportWidth, fallbackViewportHeight));
        const bool activePlayView = engine.playWorld &&
                                    impl_->domainSession.CurrentPlayMode() == PlayMode::Play &&
                                    slot == viewport.DisplayActiveSlot();
        const auto& spectator = impl_->domainSession.PlaySpectatorCamera();
        if (activePlayView && !playUsesGameCamera && !spectator)
            return Result<std::vector<render_runtime::ViewRequest>>::Err(
                ErrorCode::InvalidState, "Play view has no game or spectator camera",
                ErrorSubsystem::Editor);
        DUCT_TRY_ASSIGN(auto camera, activePlayView && !playUsesGameCamera
                                         ? BuildSceneCameraView(*spectator, size.width, size.height)
                                         : viewport.BuildCameraView(slot, size));
        DUCT_TRY_ASSIGN(auto shading,
                        viewport.BuildViewShading(slot, *impl_->theme, wireframeSupported,
                                                  static_cast<bool>(engine.playWorld)));
        const bool gameCamera = playUsesGameCamera && slot == viewport.DisplayActiveSlot();
        views.push_back(
            {.outputId = ViewportController::OutputId(slot),
             .world = engine.playWorld
                          ? render_runtime::ViewWorld{render_runtime::ViewAttachedWorld{
                                *engine.playWorld->renderWorldId}}
                          : render_runtime::ViewWorld{render_runtime::ViewMainWorld{}},
             .frameKind = render::FrameKind::SceneWithUiComposite,
             .camera = gameCamera ? render_runtime::ViewCamera{render_runtime::ViewEcsCamera{}}
                                  : render_runtime::ViewCamera{render_runtime::ViewExternalCamera{
                                        .view = camera}},
             .shading = shading,
             .indirectLightingView =
                 viewport.IndirectLightingView(slot, static_cast<bool>(engine.playWorld)),
             .extent = {.width = size.width, .height = size.height},
             .enableDepthNormalPrepass =
                 std::holds_alternative<render_runtime::ViewLitShading>(shading)});
        auto& exposureKey = views.back().exposureContext.key;
        exposureKey.documentGeneration = impl_->domainSession.SceneEdit().DocumentGeneration();
        exposureKey.camera = activePlayView && !gameCamera ? render::ExposureCameraKind::Spectator
                                                           : render::ExposureCameraKind::Editor;
        if (!engine.playWorld) {
            views.back().irradianceProbePreview =
                impl_->domainSession.IrradianceVolumePreview(slot);
            DUCT_TRY_ASSIGN(views.back().reflectionProbePreviews,
                            impl_->domainSession.ReflectionProbePreviews(slot));
        }
    }
    return Result<std::vector<render_runtime::ViewRequest>>::Ok(std::move(views));
}

auto Workbench::ViewportViewCount() const noexcept -> std::size_t {
    return impl_ && impl_->initialized ? impl_->domainSession.Viewport().ViewCount() : 0;
}

auto Workbench::ShowsProfiler() const noexcept -> bool {
    return impl_ && impl_->productSurface &&
           impl_->productSurface->ActivePage() == WorkspacePage::Profiler;
}

auto Workbench::SynchronizePlaySession(app::EngineContext& engine) -> Result<void> {
    auto& viewport = impl_->domainSession.Viewport();
    const bool primaryOnly = ShowsProfiler();
    if (viewport.PrimaryOnly() != primaryOnly) {
        if (impl_->viewportInputRouter.IsCaptured())
            impl_->EndGameInput(engine);
        viewport.SetPrimaryOnly(primaryOnly);
    }
    const auto previousMode = impl_->domainSession.CurrentPlayMode();
    DUCT_TRY(impl_->domainSession.SynchronizePlaySession(engine));
    const auto mode = impl_->domainSession.CurrentPlayMode();
    if ((mode != PlayMode::Play || impl_->domainSession.PlaySessionError()) &&
        impl_->viewportInputRouter.IsGameCaptured()) {
        impl_->EndGameInput(engine);
    }
    if (previousMode != PlayMode::Play && mode == PlayMode::Play)
        impl_->StartGameInput(engine, impl_->domainSession.Viewport().ActivePane()
                                          ? impl_->domainSession.Viewport().ActivePane()->window
                                          : engine.primaryWindowId);
    return Result<void>::Ok();
}

auto Workbench::PlayActiveOutputId() const -> std::optional<render::OutputId> {
    if (!impl_ || impl_->domainSession.CurrentPlayMode() != PlayMode::Play)
        return std::nullopt;
    return ViewportController::OutputId(impl_->domainSession.Viewport().DisplayActiveSlot());
}

auto Workbench::RequestPlayMode(app::EngineContext& engine, PlayMode mode) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Workbench is not initialized",
                                 ErrorSubsystem::Editor);
    }
    if (!impl_->domainSession.CanRequestPlayMode(mode)) {
        return Result<void>::Err(ErrorCode::InvalidState, "Editor session request is unavailable",
                                 ErrorSubsystem::Editor);
    }
    if (mode == PlayMode::Edit || impl_->viewportInputRouter.IsCaptured()) {
        impl_->EndGameInput(engine);
    }
    DUCT_TRY(impl_->domainSession.RequestPlayMode(mode));
    return Result<void>::Ok();
}

auto Workbench::BeginFrame(app::EngineContext& engine, const WorkbenchFrameDesc& frame)
    -> Result<void> {
    DUCT_PROFILE_SCOPE("Workbench begin", duct::profiler::Owner::Editor);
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

    const auto abortFrame = [&]() -> Result<void> {
        return impl_->AbortDomainAndReleaseFrame(engine);
    };

    auto services = impl_->BuildServices(engine.window);
    if (services.IsErr()) {
        DUCT_TRY(abortFrame());
        return Result<void>::Err(std::move(services).TakeError());
    }
    impl_->frameServices = std::move(services).Unwrap();
    auto servicesResult = ValidateRequiredServices(*impl_->frameServices);
    if (servicesResult.IsErr()) {
        DUCT_TRY(abortFrame());
        return servicesResult;
    }

    const auto& dguiContext = frame.dguiFrame->Context();
    if (!dguiContext.IsActive() || frame.theme == nullptr) {
        DUCT_TRY(abortFrame());
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorWorkbench requires one consistent DGUI theme context",
                                 duct::ErrorSubsystem::Editor);
    }
    auto style = impl_->styleSheet.Resolve(ProductStyleSheetDesc{
        .theme = frame.theme,
        .scale = frame.scale,
        .dpiGeneration = frame.dguiFrame->Context().RuntimeGeneration(),
    });
    if (style.IsErr()) {
        DUCT_TRY(abortFrame());
        return duct::PropagateError(std::move(style).TakeError(), "EditorWorkbench product style");
    }
    impl_->frameStyle = &style.Unwrap().get();

    if (impl_->domainSession.PlaySessionError() && impl_->viewportInputRouter.IsGameCaptured())
        impl_->EndGameInput(engine);

    // Commit completed dialogs before the domain observes its document and UI captures selection.
    // Open can replace both the world and the SceneDocument borrowed by lighting for this frame.
    auto pendingNativeDialog =
        impl_->domainSession.DocumentController().AdvancePendingNativeDialog(engine);
    if (pendingNativeDialog.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Pending native dialog failed: %s",
                      std::string(pendingNativeDialog.GetError().Message()).c_str());
    }
    auto domainFrame = impl_->domainSession.BeginFrame(engine);
    if (domainFrame.IsErr()) {
        DUCT_TRY(abortFrame());
        return duct::PropagateError(std::move(domainFrame).TakeError(),
                                    "EditorWorkbench domain frame");
    }
    const bool spectatorCaptured = impl_->viewportInputRouter.IsGameCaptured() &&
                                   impl_->domainSession.PlaySpectatorCamera() &&
                                   !impl_->PlayActiveViewUsesGameCamera(engine);
    {
        const bool gameCaptured = impl_->viewportInputRouter.IsGameCaptured() && !spectatorCaptured;
        const InputOwnershipFacts ownership{
            .navigationCaptured = impl_->viewportInputRouter.IsCaptured(),
            .textInputActive = impl_->inputCapture.wantTextInput,
            .modalOpen = impl_->HasPendingInteraction() ||
                         (impl_->productSurface && impl_->productSurface->HasModal()),
            .playPointerCaptured = spectatorCaptured,
        };
        const bool viewportHovered =
            ownership.navigationCaptured || impl_->domainSession.Viewport().ActivePaneHovered();
        const auto navigationSlot = impl_->viewportInputRouter.IsCaptured()
                                        ? impl_->viewportInputRouter.CaptureSlot()
                                        : impl_->domainSession.Viewport().DisplayActiveSlot();
        auto resolved = impl_->domainSession.ResolveInput(
            navigationSlot, impl_->navigationInputs[navigationSlot], ownership, viewportHovered,
            gameCaptured ||
                (!spectatorCaptured && impl_->viewportInputRouter.ShouldSuppressViewportActions(
                                           impl_->inputCapture.wantTextInput)));
        if (resolved.IsErr()) {
            DUCT_TRY(abortFrame());
            return duct::PropagateError(std::move(resolved).TakeError(),
                                        "EditorWorkbench input resolve");
        }
    }
    impl_->frameDeltaSeconds = frame.deltaSeconds > 0.0F ? frame.deltaSeconds : 1.0F / 60.0F;
    for (std::size_t slot = 0; slot < impl_->domainSession.Viewport().ViewCount(); ++slot) {
        auto navigation = impl_->domainSession.TickViewportNavigation(
            slot, impl_->navigationInputs[slot], impl_->frameDeltaSeconds,
            spectatorCaptured && slot == impl_->domainSession.Viewport().DisplayActiveSlot());
        if (navigation.IsErr()) {
            DUCT_TRY(abortFrame());
            return duct::PropagateError(std::move(navigation).TakeError(),
                                        "EditorWorkbench viewport navigation");
        }
    }
    impl_->domainSession.Viewport().BeginViewportLayoutFrame();
    if (!impl_->productSurface.has_value()) {
        DUCT_TRY(abortFrame());
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorWorkbench product surface is unavailable",
                                 ErrorSubsystem::Editor);
    }
    auto snapshot = CaptureProductFrameSnapshot(impl_->domainSession);
    if (snapshot.IsErr()) {
        DUCT_TRY(abortFrame());
        return duct::PropagateError(std::move(snapshot).TakeError(),
                                    "EditorWorkbench product frame snapshot");
    }
    impl_->frameSnapshot.emplace(std::move(snapshot).Unwrap());
    return Result<void>::Ok();
}

auto Workbench::Draw(app::EngineContext& engine, WorkbenchDrawContext& drawContext)
    -> Result<void> {
    DUCT_PROFILE_SCOPE("Editor UI", duct::profiler::Owner::Editor);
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

    if (impl_->closeAfterAssetOperation &&
        !impl_->domainSession.ProjectAssets().HasPendingNativeDialog() &&
        !impl_->domainSession.ProjectAssets().IsSceneMutationBlocked()) {
        impl_->closeAfterAssetOperation = false;
        const auto close = impl_->domainSession.DocumentController().RequestClose(
            CloseRequestSource::PlatformClose);
        if (close == app::CloseDecision::Proceed) {
            if (engine.applicationControl == nullptr)
                return Result<void>::Err(ErrorCode::NotInitialized,
                                         "Deferred close requires application control",
                                         ErrorSubsystem::Editor);
            engine.applicationControl->RequestQuit();
        }
    }

    auto drawResult = impl_->productSurface->Draw(
        {.assetThumbnails = drawContext.assetThumbnails,
         .engine = &engine,
         .domain = &impl_->domainSession,
         .settings = impl_->settings,
         .services = &servicesValue,
         .chrome = &impl_->chromeController,
         .managedWindows = drawContext.managedWindows,
         .dguiFrame = servicesValue.dguiFrame,
         .style = impl_->frameStyle,
         .frame = impl_->frameSnapshot->View(),
         .frameDeltaSeconds = impl_->frameDeltaSeconds,
         .viewportTextures = drawContext.viewportTextures,
         .sceneLoading = drawContext.sceneLoading,
         .interactionEnabled = !impl_->HasPendingInteraction(),
         .viewportContextMenu = std::exchange(impl_->viewportContextMenu, std::nullopt),
         .inputSession = &impl_->inputSession,
         .profilerStreaming = drawContext.profilerStreaming});
    if (drawResult.IsErr()) {
        return drawResult;
    }

    const auto& pendingClose = impl_->domainSession.DocumentController().PendingClose();
    const auto& pendingDocumentAction =
        impl_->domainSession.DocumentController().PendingDocumentAction();
    if (!impl_->HasPendingNativeDialog() &&
        (pendingClose.has_value() || pendingDocumentAction.has_value())) {
        if (impl_->viewportInputRouter.IsGameCaptured())
            impl_->EndGameInput(engine);
        if (servicesValue.dguiFrame == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorWorkbench pending-close modal requires a DGUI frame",
                                     duct::ErrorSubsystem::Editor);
        }
        auto anchorResult = dgui::WindowScope::Begin(
            *servicesValue.dguiFrame,
            dgui::WindowDesc{.stableId = "duct.editor.pending_close.modal_anchor",
                             .title = "Pending Close Modal Anchor",
                             .placement = dgui::WindowPlacement::MainWorkArea,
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
        auto pendingSurface = DrawPendingCloseSurface(PendingCloseSurfaceDesc{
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

auto Workbench::EndFrame(app::EngineContext& engine,
                         std::span<const imgui_backend::InputEvent> events,
                         std::span<const dgui::InputObservation> observations) -> Result<void> {
    DUCT_PROFILE_SCOPE("Workbench end", duct::profiler::Owner::Editor);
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

    auto routed = impl_->RouteInput(engine, events);
    if (routed.IsErr()) {
        return CombineFrameResults(std::move(routed), impl_->AbortDomainAndReleaseFrame(engine));
    }
    Result<void> result = impl_->productSurface->Commit(
        {.engine = &engine,
         .domain = &impl_->domainSession,
         .chrome = &impl_->chromeController,
         .managedWindows = impl_->managedWindows,
         .services = &*impl_->frameServices,
         .settings = impl_->settings,
         .requestPlayMode = [&](PlayMode mode) { return RequestPlayMode(engine, mode); }});
    if (impl_->pendingDirtyDecisionAction.has_value()) {
        result = CombineFrameResults(
            std::move(result),
            impl_->domainSession.DocumentController().CompletePendingDirtyDecision(
                engine, *impl_->pendingDirtyDecisionAction));
    }
    const auto& viewport = impl_->domainSession.Viewport();
    const bool capturePaneGone =
        impl_->viewportInputRouter.IsCaptured() &&
        (impl_->viewportInputRouter.CaptureSlot() >= viewport.ViewCount() ||
         !viewport.Pane(impl_->viewportInputRouter.CaptureSlot()) ||
         viewport.Pane(impl_->viewportInputRouter.CaptureSlot())->window !=
             impl_->viewportInputRouter.CaptureWindow());
    if (!viewport.ActivePane().has_value() || capturePaneGone ||
        impl_->productSurface->HasModal()) {
        if (impl_->viewportInputRouter.IsGameCaptured()) {
            impl_->EndGameInput(engine);
        }
        // The pane can no longer own navigation, but matching releases still need to reach Input.
        impl_->viewportInputRouter.EndCapture();
        impl_->domainSession.Viewport().ClearPaneHover();
    }
    impl_->SyncPointerMode();
    result = CombineFrameResults(std::move(result), impl_->domainSession.EndFrame());
    if (result.IsOk() && impl_->managedWindows != nullptr) {
        result = impl_->productSurface->PublishInputFocus(
            impl_->inputSession, observations, *impl_->managedWindows, engine.window->Id());
    }
    if (result.IsErr()) {
        impl_->CancelInput(engine);
    }
    impl_->ReleaseFrameLocals();
    return result;
}

auto Workbench::AbortFrame(app::EngineContext& engine) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->AbortDomainAndReleaseFrame(engine);
}

auto Workbench::HandleEvent(app::EngineContext& engine, const platform::Event& event)
    -> Result<WorkbenchInputResult> {
    using ET = platform::EventType;
    using ER = app::EventDisposition;
    using R = Result<WorkbenchInputResult>;
    if (!impl_ || !impl_->initialized || !impl_->inputCapture.imguiInitialized)
        return R::Ok({});
    ScopedSceneWorldBorrow sceneWorldBorrow{impl_->domainSession.EditContext(), engine.sceneWorld};
    const bool captureLost = event.type == ET::Quit ||
                             (event.windowId == impl_->viewportInputRouter.CaptureWindow() &&
                              (event.type == ET::WindowClose || event.type == ET::WindowMinimized ||
                               (event.type == ET::WindowFocus && !event.data.windowFocus.gained)));
    if (captureLost && impl_->viewportInputRouter.IsGameCaptured()) {
        impl_->EndGameInput(engine);
    }
    impl_->viewportInputRouter.ObserveLifecycleEvent(event);
    if (event.type == ET::Quit ||
        (event.windowId == engine.primaryWindowId &&
         (event.type == ET::WindowClose || event.type == ET::WindowMinimized ||
          (event.type == ET::WindowFocus && !event.data.windowFocus.gained))))
        for (auto& input : impl_->navigationInputs)
            input.ReleaseAllForFocusLoss();
    // Pointer focus is published only after its native batch and Workspace changes are accepted.
    if (event.type != ET::MouseButtonDown && event.type != ET::WindowFocus)
        impl_->inputSession.ObserveWindowEvent(event);
    switch (event.type) {
    case ET::WindowInteractiveResizeBegin:
        if (event.windowId == engine.primaryWindowId) {
            impl_->CancelInput(engine);
            DUCT_TRY(impl_->domainSession.SceneEdit().CancelActive(
                InteractionCancelReason::FrameAborted));
        }
        return R::Ok({});
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowMinimized:
        impl_->SyncPointerMode();
        DUCT_TRY(
            impl_->domainSession.SceneEdit().CancelActive(InteractionCancelReason::FrameAborted));
        return R::Ok({});
    case ET::WindowFocus:
        impl_->SyncPointerMode();
        if (!event.data.windowFocus.gained) {
            impl_->domainSession.Viewport().ClearPaneHover();
            DUCT_TRY(impl_->domainSession.SceneEdit().CancelActive(
                InteractionCancelReason::WindowFocusLost));
        }
        return R::Ok({});
    case ET::MouseMove:
    case ET::MouseButtonDown:
    case ET::MouseButtonUp:
    case ET::MouseWheel:
    case ET::KeyDown:
    case ET::KeyUp:
    case ET::TextInput:
        break;
    default:
        return R::Ok({});
    }
    const bool modal = impl_->HasPendingInteraction() ||
                       (impl_->productSurface && impl_->productSurface->HasModal());
    if (impl_->domainSession.CurrentPlayMode() != PlayMode::Edit && !modal &&
        event.type == ET::KeyDown && !event.data.key.repeat) {
        constexpr std::array contexts{editor_framework::InputContext::Global};
        DUCT_TRY_ASSIGN(const auto resolution,
                        impl_->domainSession.InputSystem()->ResolveTriggerEvent(
                            {.event = event, .activeContexts = contexts}));
        if (resolution.pressedAction) {
            DUCT_TRY_ASSIGN(const auto action,
                            impl_->domainSession.Actions().Get(*resolution.pressedAction));
            // The same Cancel chord stops a running session here, without shadowing Edit.
            if (action.stableName == editor_framework::kCancelInteractionAction) {
                if (!impl_->domainSession.HasPendingPlayRequest())
                    DUCT_TRY(RequestPlayMode(engine, PlayMode::Edit));
                return R::Ok({ER::Consumed, false});
            }
        }
    }
    if (event.type == ET::KeyDown && !event.data.key.repeat) {
        constexpr std::array contexts{editor_framework::InputContext::Global,
                                      editor_framework::InputContext::Viewport};
        DUCT_TRY_ASSIGN(const auto resolution,
                        impl_->domainSession.InputSystem()->ResolveTriggerEvent(
                            {.event = event, .activeContexts = contexts}));
        if (resolution.pressedAction) {
            DUCT_TRY_ASSIGN(const auto action,
                            impl_->domainSession.Actions().Get(*resolution.pressedAction));
            if (!modal && (action.stableName == kStartPlaySessionAction ||
                           action.stableName == kStartSimulateSessionAction)) {
                const auto mode = action.stableName == kStartPlaySessionAction ? PlayMode::Play
                                                                               : PlayMode::Simulate;
                const auto requestMode =
                    impl_->domainSession.CurrentPlayMode() == mode ? PlayMode::Edit : mode;
                if (impl_->domainSession.CanRequestPlayMode(requestMode))
                    DUCT_TRY(RequestPlayMode(engine, requestMode));
                return R::Ok({ER::Consumed, false});
            }
            if (action.stableName == kReleaseGameInputAction &&
                impl_->viewportInputRouter.IsGameCaptured()) {
                impl_->EndGameInput(engine);
                return R::Ok({ER::Consumed, false});
            }
        }
    }
    if (impl_->domainSession.CurrentPlayMode() == PlayMode::Play &&
        !impl_->domainSession.HasPendingPlayRequest() && !modal &&
        event.type == ET::MouseButtonDown &&
        event.data.mouseButton.button == static_cast<std::uint8_t>(platform::MouseButton::Left) &&
        !impl_->viewportInputRouter.IsCaptured()) {
        DUCT_TRY_ASSIGN(const auto facts, impl_->ResolveViewportInputFacts(event));
        if (facts.target == SceneViewportEventTarget::Pointer &&
            facts.slot == impl_->domainSession.Viewport().DisplayActiveSlot()) {
            impl_->StartGameInput(engine, event.windowId);
        }
    }
    // An admitted relative navigation gesture owns motion before native/UI batching, just as
    // Play capture does. Starting the RMB gesture still waits for the native boundary.
    const bool navigationMotion =
        event.type == ET::MouseMove && !modal && !impl_->viewportInputRouter.IsGameCaptured() &&
        impl_->viewportInputRouter.DesiredPointerMode() == ViewportPointerMode::Relative &&
        event.windowId == impl_->viewportInputRouter.CaptureWindow();
    if (navigationMotion || impl_->viewportInputRouter.GameOwnsEvent(event)) {
        const bool captured = impl_->viewportInputRouter.IsGameCaptured();
        DUCT_TRY_ASSIGN(const auto decision, impl_->viewportInputRouter.Observe(event, {}));
        if (decision.route == ViewportInputRoute::Engine) {
            impl_->ApplyNavigationInput(event, decision.slot);
            return R::Ok({ER::Consumed, false});
        }
        if (decision.route == ViewportInputRoute::Game) {
            const bool spectator = impl_->domainSession.PlaySpectatorCamera() &&
                                   !impl_->PlayActiveViewUsesGameCamera(engine);
            if (spectator &&
                (captured || event.type == ET::KeyUp || event.type == ET::MouseButtonUp))
                impl_->ApplyNavigationInput(event, decision.slot);
            return R::Ok({captured && !spectator ? ER::InputOnly : ER::Consumed, false});
        }
    }
    // All editor input waits for the prior native/UI boundary. Application must neither
    // update its input snapshot nor execute a default action for these events.
    return R::Ok({ER::Consumed, true});
}

auto Workbench::PrepareInputEvent(app::EngineContext& engine,
                                  const imgui_backend::InputEvent& source)
    -> Result<imgui_backend::InputDelivery> {
    using ET = platform::EventType;
    if (!impl_ || !impl_->initialized)
        return Result<imgui_backend::InputDelivery>::Ok(imgui_backend::InputDelivery::Native);
    if (source.productConsumed) {
        return Result<imgui_backend::InputDelivery>::Ok(imgui_backend::InputDelivery::Handled);
    }
    const auto type = source.event.type;
    if (type == ET::WindowFocus) {
        impl_->viewportInputRouter.ObserveLifecycleEvent(source.event);
        if (!source.event.data.windowFocus.gained &&
            source.event.windowId == engine.primaryWindowId) {
            impl_->domainSession.Viewport().CancelSplitter();
            for (auto& input : impl_->navigationInputs)
                input.ReleaseAllForFocusLoss();
        }
        impl_->SyncPointerMode();
        return Result<imgui_backend::InputDelivery>::Ok(imgui_backend::InputDelivery::Native);
    }
    if (type != ET::KeyDown && type != ET::KeyUp && type != ET::TextInput &&
        type != ET::MouseMove && type != ET::MouseButtonDown && type != ET::MouseButtonUp &&
        type != ET::MouseWheel)
        return Result<imgui_backend::InputDelivery>::Ok(imgui_backend::InputDelivery::Native);
    if (impl_->productSurface && impl_->productSurface->HasPendingInputActivation())
        return Result<imgui_backend::InputDelivery>::Ok(imgui_backend::InputDelivery::Deferred);
    ScopedSceneWorldBorrow sceneWorldBorrow{impl_->domainSession.EditContext(), engine.sceneWorld};
    const auto& event = source.event;
    if (impl_->SplitterOwnsEvent(event)) {
        impl_->viewportInputRouter.EndCapture();
        for (auto& input : impl_->navigationInputs)
            input.ReleaseAllForFocusLoss();
        impl_->SyncPointerMode();
        if (event.type == ET::KeyDown &&
            event.data.key.key == static_cast<int>(platform::KeyCode::Escape)) {
            impl_->domainSession.Viewport().CancelSplitter();
            return Result<imgui_backend::InputDelivery>::Ok(imgui_backend::InputDelivery::Handled);
        }
        return Result<imgui_backend::InputDelivery>::Ok(imgui_backend::InputDelivery::Native);
    }
    const bool blocked = source.popupOpen || !source.primaryWindowFocused ||
                         impl_->HasPendingInteraction() ||
                         (impl_->productSurface && impl_->productSurface->HasModal());
    if (blocked) {
        if (impl_->viewportInputRouter.IsGameCaptured()) {
            impl_->EndGameInput(engine);
        }
        impl_->viewportInputRouter.EndCapture();
        impl_->domainSession.Viewport().CancelSplitter();
    }
    ViewportInputFacts facts;
    if (!blocked) {
        DUCT_TRY_ASSIGN(facts, impl_->ResolveViewportInputFacts(event));
        if (facts.slot == impl_->domainSession.Viewport().DisplayActiveSlot() &&
            impl_->domainSession.CurrentPlayMode() == PlayMode::Play)
            facts.target = SceneViewportEventTarget::None;
    }
    DUCT_TRY_ASSIGN(const auto route, impl_->viewportInputRouter.Observe(event, facts));
    if (route.contextMenuAt)
        impl_->viewportContextMenu =
            ViewportContextMenuRequest{.window = event.windowId, .position = *route.contextMenuAt};
    impl_->SyncPointerMode();
    if (route.route == ViewportInputRoute::Game)
        return Result<imgui_backend::InputDelivery>::Ok(imgui_backend::InputDelivery::Handled);
    if (route.route == ViewportInputRoute::Engine) {
        impl_->ApplyNavigationInput(event, route.slot);
        // Navigation owns this press and its paired release before native delivery.
        if ((event.type == ET::KeyDown || event.type == ET::KeyUp) &&
            event.data.key.key == static_cast<int>(platform::KeyCode::Escape)) {
            if (event.type == ET::KeyDown && !event.data.key.repeat)
                DUCT_TRY(impl_->ExecuteCancelAction(engine));
            return Result<imgui_backend::InputDelivery>::Ok(imgui_backend::InputDelivery::Handled);
        }
        if (event.type == ET::KeyDown || event.type == ET::KeyUp || event.type == ET::TextInput)
            return Result<imgui_backend::InputDelivery>::Ok(imgui_backend::InputDelivery::Handled);
    }
    return Result<imgui_backend::InputDelivery>::Ok(imgui_backend::InputDelivery::Native);
}

auto Workbench::OnCloseRequested(app::EngineContext& engine, app::CloseRequestOrigin origin)
    -> Result<app::CloseDecision> {
    if (!impl_ || !impl_->initialized) {
        return Result<app::CloseDecision>::Err(ErrorCode::NotInitialized,
                                               "EditorWorkbench is not initialized",
                                               duct::ErrorSubsystem::Editor);
    }
    if (impl_->viewportInputRouter.IsGameCaptured())
        impl_->EndGameInput(engine);
    if (origin == app::CloseRequestOrigin::OperatingSystemShutdown) {
        // The OS will not wait for an interactive dirty prompt. Save best-effort without a dialog
        // and let the process exit; never enter the interactive close workflow.
        return Result<app::CloseDecision>::Ok(
            impl_->domainSession.DocumentController().RequestOperatingSystemShutdown(engine));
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
    return Result<app::CloseDecision>::Ok(
        impl_->domainSession.DocumentController().RequestClose(CloseRequestSource::PlatformClose));
}

auto Workbench::PendingClose() const noexcept -> const std::optional<PendingCloseState>& {
    static const std::optional<PendingCloseState> kNoPendingClose;
    if (!impl_) {
        return kNoPendingClose;
    }
    return impl_->domainSession.DocumentController().PendingClose();
}

auto Workbench::PendingDocumentAction() const noexcept
    -> const std::optional<PendingDocumentActionState>& {
    static const std::optional<PendingDocumentActionState> kNoPendingDocumentAction;
    if (!impl_) {
        return kNoPendingDocumentAction;
    }
    return impl_->domainSession.DocumentController().PendingDocumentAction();
}

void Workbench::Shutdown(app::EngineContext& engine, WorkbenchShutdownPolicy policy) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->viewportInputRouter.IsGameCaptured()) {
        impl_->EndGameInput(engine);
    }
    impl_->viewportInputRouter.Reset();
    impl_->domainSession.Viewport().CancelSplitter();
    impl_->SyncPointerMode();
    switch (policy) {
    case WorkbenchShutdownPolicy::PersistUserState:
        if (auto captured = impl_->CaptureWorkbenchSettings(engine.window); captured.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "Failed to capture editor settings: %s",
                          std::string(captured.GetError().Message()).c_str());
        }
        if (impl_->workspaceSession.has_value() && impl_->paneRegistry.has_value() &&
            (impl_->workspaceSession->PersistenceDirty() ||
             impl_->domainSession.Viewport().PersistenceDirty())) {
            const auto& workspacePath = impl_->domainSession.ProjectSession().userWorkspacePath;
            if (!workspacePath.empty()) {
                auto snapshot = impl_->workspaceSession->CreatePersistenceSnapshot();
                const workspace::PersistenceState persisted{
                    std::move(snapshot.acceptedState), impl_->domainSession.Viewport().State()};
                auto saved = workspace::SaveAtomic(persisted, workspacePath, *impl_->paneRegistry);
                if (saved.IsOk()) {
                    impl_->domainSession.Viewport().AcknowledgePersistenceWrite();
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
    case WorkbenchShutdownPolicy::DiscardTransientState:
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

void Workbench::SetInputCaptureState(InputCaptureState state) noexcept {
    if (!impl_) {
        return;
    }
    impl_->inputCapture = state;
}

auto Workbench::Domain() noexcept -> DomainSession& {
    return impl_->domainSession;
}

auto Workbench::Services() -> Result<editor_framework::Services> {
    if (!impl_) {
        return Result<editor_framework::Services>::Err(ErrorCode::NotInitialized,
                                                       "EditorWorkbench is not initialized",
                                                       duct::ErrorSubsystem::Editor);
    }
    if (impl_->frameServices.has_value()) {
        return Result<editor_framework::Services>::Ok(*impl_->frameServices);
    }
    return impl_->BuildServices();
}

auto Workbench::UiScale() const -> Result<ui_runtime::UserScale> {
    if (!impl_ || !impl_->initialized || impl_->settings == nullptr) {
        return Result<ui_runtime::UserScale>::Err(
            ErrorCode::NotInitialized, "EditorWorkbench has no initialized settings session",
            ErrorSubsystem::Editor);
    }
    return Result<ui_runtime::UserScale>::Ok(impl_->settings->Settings().uiScale);
}

auto Workbench::BuildAnalyticGridOverlayConfigs() const
    -> Result<std::vector<render_overlays::AnalyticGridViewConfig>> {
    if (!impl_ || !impl_->initialized) {
        return Result<std::vector<render_overlays::AnalyticGridViewConfig>>::Err(
            ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
            duct::ErrorSubsystem::Editor);
    }

    if (impl_->theme == nullptr) {
        return Result<std::vector<render_overlays::AnalyticGridViewConfig>>::Err(
            ErrorCode::InvalidData, "EditorWorkbench grid config requires an active UI theme",
            duct::ErrorSubsystem::Editor);
    }
    std::vector<render_overlays::AnalyticGridViewConfig> configs;
    const auto& viewport = impl_->domainSession.Viewport();
    const auto playOutput = PlayActiveOutputId();
    for (std::size_t slot = 0; slot < viewport.ViewCount(); ++slot) {
        DUCT_TRY_ASSIGN(auto config, viewport.BuildAnalyticGridOverlayConfig(slot, *impl_->theme));
        const auto output = ViewportController::OutputId(slot);
        if (playOutput == output)
            config.visible = false;
        configs.push_back({output, config});
    }
    return Result<std::vector<render_overlays::AnalyticGridViewConfig>>::Ok(std::move(configs));
}

namespace {

struct WorldLineColors {
    math::float4 visible;
    math::float4 occluded;
};

auto OutlineColors(math::float4 color) -> WorldLineColors {
    const float gray = math::Luminance709({color.x, color.y, color.z});
    const math::float4 occluded{(color.x + gray) * .5F, (color.y + gray) * .5F,
                                (color.z + gray) * .5F, color.w * .1F};
    color.w *= .4F;
    return {color, occluded};
}

void AppendLocalLightGuides(render_overlays::WorldLineViewConfig& config, const ecs::World& world,
                            ecs::EntityHandle entity, float width, const WorldLineColors& outline,
                            const WorldLineColors& innerOutline) {
    const auto* transform = world.TryGetComponent<scene::LocalToWorld>(entity);
    if (!transform)
        return;
    const math::float3 center{transform->matrix.m[3][0], transform->matrix.m[3][1],
                              transform->matrix.m[3][2]};
    const auto line = [&](math::float3 a, math::float3 b, const WorldLineColors& colors) {
        config.segments.push_back({colors.visible, colors.occluded, a, b, width});
    };
    const auto ring = [&](math::float3 origin, math::float3 u, math::float3 v, float r,
                          const WorldLineColors& colors) {
        constexpr int kSegments = 64;
        const auto first = origin + u * r;
        auto previous = first;
        for (int i = 1; i < kSegments; ++i) {
            const float angle = (2.0F * math::kPi / kSegments) * static_cast<float>(i);
            const auto next = origin + (u * std::cos(angle) + v * std::sin(angle)) * r;
            line(previous, next, colors);
            previous = next;
        }
        line(previous, first, colors);
    };
    constexpr math::float3 kX{1, 0, 0}, kY{0, 1, 0}, kZ{0, 0, 1};
    if (const auto* rectangle = world.TryGetComponent<scene::RectangleLight>(entity);
        rectangle && std::isfinite(rectangle->width) && std::isfinite(rectangle->height) &&
        rectangle->width >= scene::kRectangleLightMinimumDimension &&
        rectangle->height >= scene::kRectangleLightMinimumDimension) {
        const float rotationLengthSquared = math::Dot(transform->rotation, transform->rotation);
        if (std::isfinite(rotationLengthSquared) &&
            rotationLengthSquared > math::kEpsilon * math::kEpsilon) {
            // Light dimensions are physical metres, independent of Transform scale.
            const auto rotation = transform->rotation.Normalized();
            const auto u = rotation.RotateVector(kX) * (rectangle->width * .5F);
            const auto v = rotation.RotateVector(kY) * (rectangle->height * .5F);
            const std::array corners{center - u - v, center + u - v, center + u + v,
                                     center - u + v};
            if (std::ranges::all_of(corners,
                                    [](math::float3 point) { return math::IsFinite(point); })) {
                for (std::size_t i = 0; i < corners.size(); ++i)
                    line(corners[i], corners[(i + 1) % corners.size()], outline);
            }
        }
    }
    const auto validRange = [](float range) {
        return std::isfinite(range) && range >= scene::kLocalLightMinimumRange;
    };
    if (const auto* point = world.TryGetComponent<scene::PointLight>(entity);
        point && validRange(point->range)) {
        ring(center, kX, kY, point->range, outline);
        ring(center, kY, kZ, point->range, outline);
        ring(center, kZ, kX, point->range, outline);
    }
    const auto* spot = world.TryGetComponent<scene::SpotLight>(entity);
    if (!spot || !validRange(spot->range) || !std::isfinite(spot->innerHalfAngle) ||
        !std::isfinite(spot->outerHalfAngle) || spot->innerHalfAngle < 0 ||
        spot->innerHalfAngle > spot->outerHalfAngle ||
        spot->outerHalfAngle < scene::kSpotMinimumOuterHalfAngle ||
        spot->outerHalfAngle > scene::kSpotMaximumHalfAngle)
        return;
    const auto u = transform->rotation.RotateVector(kX);
    const auto v = transform->rotation.RotateVector(kY);
    const auto axis = transform->rotation.RotateVector(kZ);
    const float r = spot->range * std::sin(spot->outerHalfAngle);
    const auto plane = [&](float angle) {
        return center + axis * (spot->range * std::max(0.0F, std::cos(angle)));
    };
    const auto outer = plane(spot->outerHalfAngle);
    line(center, center + axis * spot->range, outline);
    for (const auto direction : {u, -u, v, -v})
        line(center, outer + direction * r, outline);
    ring(outer, u, v, r, outline);
    if (spot->innerHalfAngle > 0 && spot->innerHalfAngle < spot->outerHalfAngle)
        ring(plane(spot->innerHalfAngle), u, v, spot->range * std::sin(spot->innerHalfAngle),
             innerOutline);
}

} // namespace

auto Workbench::BuildWorldLineOverlayConfigs() const
    -> Result<std::vector<render_overlays::WorldLineViewConfig>> {
    if (!impl_ || !impl_->initialized || impl_->theme == nullptr)
        return Result<std::vector<render_overlays::WorldLineViewConfig>>::Err(
            ErrorCode::NotInitialized, "Editor world lines require an active UI theme",
            ErrorSubsystem::Editor);
    DUCT_TRY_ASSIGN(const auto outlineColor,
                    ui_theme::TryColor(*impl_->theme, ui_theme::ColorRole::SelectionOutline));
    DUCT_TRY_ASSIGN(const auto blendColor,
                    ui_theme::TryColor(*impl_->theme, ui_theme::ColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(const auto layoutScale,
                    ui_runtime::ResolveLayoutScale(impl_->settings->Settings().uiScale));
    const auto& viewport = impl_->domainSession.Viewport();
    const auto playOutput = PlayActiveOutputId();
    const auto& sceneEdit = impl_->domainSession.SceneEdit();
    const auto* world = impl_->domainSession.SceneWorld();
    const auto primary = sceneEdit.PrimarySceneEntity();
    const auto light =
        world && primary && !sceneEdit.EffectiveHiddenSceneIds(*world).contains(*primary) &&
                impl_->domainSession.CurrentPlayMode() == PlayMode::Edit && !viewport.PrimaryOnly()
            ? world->FindBySceneId(*primary)
            : std::nullopt;
    const auto outside = OutlineColors(outlineColor);
    const auto inside = OutlineColors(blendColor);
    std::vector<render_overlays::WorldLineViewConfig> configs;
    for (std::size_t slot = 0; slot < viewport.ViewCount(); ++slot) {
        auto& config = configs.emplace_back();
        config.outputId = ViewportController::OutputId(slot);
        if (playOutput == config.outputId)
            continue;
        const auto& pane = viewport.Pane(slot);
        const float dpi = pane ? pane->geometry.dpiScale : 1.0F;
        const float width = layoutScale.Value() * dpi;
        for (const auto& box : impl_->domainSession.VolumeBounds(slot)) {
            const auto& colors = box.isBlend ? inside : outside;
            config.boxes.push_back({.visibleColor = colors.visible,
                                    .occludedColor = colors.occluded,
                                    .bounds = box.bounds,
                                    .lineWidthPixels = width});
        }
        if (light && viewport.IconsVisible(slot))
            AppendLocalLightGuides(config, world->GetWorld(), *light, width, outside, inside);
    }
    return Result<std::vector<render_overlays::WorldLineViewConfig>>::Ok(std::move(configs));
}

auto Workbench::BuildSelectionOutlineConfig() const
    -> Result<render_overlays::EditorSelectionOutlineConfig> {
    if (!impl_ || !impl_->initialized || impl_->theme == nullptr) {
        return Result<render_overlays::EditorSelectionOutlineConfig>::Err(
            ErrorCode::NotInitialized,
            "EditorWorkbench selection outline requires an active UI theme",
            duct::ErrorSubsystem::Editor);
    }
    return impl_->domainSession.Viewport().BuildSelectionOutlineConfig(*impl_->theme);
}

auto Workbench::SnapshotSelectedSceneEntities() const -> Result<std::vector<core::SceneEntityId>> {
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

auto Workbench::SnapshotHiddenSceneEntities() const -> Result<std::vector<core::SceneEntityId>> {
    if (!impl_ || !impl_->initialized) {
        return Result<std::vector<core::SceneEntityId>>::Err(ErrorCode::NotInitialized,
                                                             "EditorWorkbench is not initialized",
                                                             ErrorSubsystem::Editor);
    }
    const auto* world = impl_->domainSession.SceneWorld();
    if (world == nullptr) {
        return Result<std::vector<core::SceneEntityId>>::Err(
            ErrorCode::InvalidState, "EditorWorkbench has no active scene world",
            duct::ErrorSubsystem::Editor);
    }
    const auto& hidden = impl_->domainSession.SceneEdit().EffectiveHiddenSceneIds(*world);
    return Result<std::vector<core::SceneEntityId>>::Ok({hidden.begin(), hidden.end()});
}

void Workbench::RecordPreviewDeviceLost(std::string_view message) noexcept {
    if (!impl_) {
        return;
    }
    impl_->domainSession.Viewport().RecordPreviewDeviceLost(message);
}

} // namespace duct::editor
