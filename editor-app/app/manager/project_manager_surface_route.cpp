#include "project_manager_surface_route.h"
#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "engine/core/error/result_macros.h"

#include "editor-app/app/manager/project_manager/mock/project_manager_mock_catalog.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/path_codec.h"
#include "engine/platform/window.h"
#include "engine/platform/window_chrome.h"
#include "engine/tools/editor_project/project_template.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_surfaces/project_manager_surface.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include <algorithm>
#include <string>
#include <utility>

namespace duct::editor::project_manager {

auto CreateDraftProjection::View() const noexcept -> CreateDraftView {
    return CreateDraftView{
        .sourceProjectName = sourceProjectName,
        .sourceParentLocation = sourceParentLocation,
        .projectNameState = projectNameState,
        .parentLocationState = parentLocationState,
        .displayPath = displayPath,
        .canCreate = canCreate,
    };
}

auto BuildCreateDraftProjection(std::string_view projectName, std::string_view parentLocation,
                                bool createCapability) -> Result<CreateDraftProjection> {
    CreateDraftProjection projection{
        .sourceProjectName = std::string{projectName},
        .sourceParentLocation = std::string{parentLocation},
        .displayPath = {},
        .projectNameState = DraftFieldState::Missing,
        .parentLocationState = DraftFieldState::Missing,
        .canCreate = false,
    };

    auto validName = editor_project::ValidateProjectName(projectName);
    if (projectName.empty()) {
        projection.projectNameState = DraftFieldState::Missing;
    } else if (validName.IsErr()) {
        projection.projectNameState = DraftFieldState::Invalid;
    } else {
        projection.projectNameState = DraftFieldState::Valid;
    }

    auto parentPath = io::PathFromUtf8(parentLocation);
    if (parentLocation.empty()) {
        projection.parentLocationState = DraftFieldState::Missing;
    } else if (parentPath.IsErr() || parentPath.Unwrap().empty()) {
        projection.parentLocationState = DraftFieldState::Invalid;
    } else {
        projection.parentLocationState = DraftFieldState::Valid;
    }

    const bool fieldsValid = projection.projectNameState == DraftFieldState::Valid &&
                             projection.parentLocationState == DraftFieldState::Valid;
    if (fieldsValid) {
        auto namePath = io::PathFromUtf8(projectName);
        if (namePath.IsErr()) {
            return duct::PropagateError(std::move(namePath).TakeError(),
                                        "ProjectManager create draft project name");
        }
        auto displayPath = io::PathToUtf8(parentPath.Unwrap() / std::move(namePath).Unwrap());
        if (displayPath.IsErr()) {
            return duct::PropagateError(std::move(displayPath).TakeError(),
                                        "ProjectManager create draft display path");
        }
        projection.displayPath = std::move(displayPath).Unwrap();
    }
    projection.canCreate = createCapability && fieldsValid;
    return Result<CreateDraftProjection>::Ok(std::move(projection));
}

void ConfigureMaximizeButton(platform::WindowHitTestProvider& provider) noexcept {
    provider.maximizeButtonPaintPolicy = platform::WindowMaximizeButtonPaintPolicy::ClientDrawn;
}

auto ShouldExecuteMaximizeAction(const platform::WindowChromeCapabilities& capabilities) noexcept
    -> bool {
    return capabilities.maximizeButtonActionOwner ==
           platform::WindowMaximizeButtonActionOwner::Client;
}

auto CaptureChromeVisualTarget(VisualTarget target,
                               const editor_widgets::WindowChromeButtonStripResult& strip,
                               const platform::WindowHitTestProvider& provider)
    -> Result<VisualTargetSnapshot> {
    const editor_widgets::WindowChromeRect* visualRect = nullptr;
    platform::WindowHitTestRegion expectedRegion = platform::WindowHitTestRegion::Client;
    switch (target) {
    case VisualTarget::ChromeMinimize:
        visualRect = &strip.minimizeButtonRect;
        break;
    case VisualTarget::ChromeMaximize:
        visualRect = &strip.maximizeButtonRect;
        expectedRegion = platform::WindowHitTestRegion::MaximizeButton;
        break;
    case VisualTarget::ChromeClose:
        visualRect = &strip.closeButtonRect;
        break;
    case VisualTarget::SettingsLanguage:
    case VisualTarget::ProjectListScrollbarThumb:
        return Result<VisualTargetSnapshot>::Err(
            ErrorCode::InvalidData, "Project Manager visual target is not a chrome hit-test target",
            ErrorSubsystem::Editor);
    }

    const float centerX = visualRect->x + visualRect->width * 0.5F;
    const float centerY = visualRect->y + visualRect->height * 0.5F;
    const auto region =
        std::find_if(provider.regions.begin(), provider.regions.end(), [&](const auto& candidate) {
            const auto& rect = candidate.rect;
            return candidate.region == expectedRegion && centerX >= static_cast<float>(rect.x) &&
                   centerX < static_cast<float>(rect.x + rect.width) &&
                   centerY >= static_cast<float>(rect.y) &&
                   centerY < static_cast<float>(rect.y + rect.height);
        });
    if (region == provider.regions.end()) {
        return Result<VisualTargetSnapshot>::Err(
            ErrorCode::InvalidState,
            "Project Manager chrome visual target does not match submitted hit-test semantics",
            ErrorSubsystem::Editor);
    }
    return Result<VisualTargetSnapshot>::Ok(VisualTargetSnapshot{
        .target = target,
        .kind = VisualTargetGeometryKind::WindowHitTest,
        .clientRect =
            dgui::Rect{
                .min = dgui::Vec2{static_cast<float>(region->rect.x),
                                  static_cast<float>(region->rect.y)},
                .max = dgui::Vec2{static_cast<float>(region->rect.x + region->rect.width),
                                  static_cast<float>(region->rect.y + region->rect.height)},
            },
    });
}

void RemapSelection(SurfaceState& state, std::span<const ProjectView> projects,
                    std::string_view previousProjectId) noexcept {
    if (projects.empty()) {
        state.selectedIndex = -1;
        return;
    }
    const auto selected =
        std::find_if(projects.begin(), projects.end(), [previousProjectId](const auto& project) {
            return project.stableId == previousProjectId;
        });
    state.selectedIndex = selected == projects.end()
                              ? 0
                              : static_cast<int>(std::distance(projects.begin(), selected));
}

void SyncOperationFeedback(SurfaceState& state, bool hasFeedback) noexcept {
    const bool opening = hasFeedback && !state.operationFeedbackOpen;
    state.operationFeedbackOpen = hasFeedback;
    if (!hasFeedback) {
        state.operationFeedbackDetailScrollResetPending = false;
    } else if (opening) {
        state.operationFeedbackDetailScrollResetPending = true;
    }
}

auto project_manager::ApplyProjectManagerLocationSelection(SurfaceState& state,
                                                           const LocationSelected& selection)
    -> Result<void> {
    auto text = io::PathToUtf8(selection.path);
    if (text.IsErr()) {
        return Result<void>::Err(std::move(text).TakeError());
    }
    std::string& destination = selection.target == BrowseTarget::NewProjectLocation
                                   ? state.newProjectLocation
                                   : state.settingsProjectLocation;
    destination = std::move(text).Unwrap();
    return Result<void>::Ok();
}

namespace {

[[nodiscard]] auto ValidateStartupError(const std::optional<StartupError>& startupError)
    -> Result<void> {
    if (startupError.has_value() && startupError->summary.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface route startup error requires a summary",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

constexpr std::string_view kSettingsLanguageSemanticTarget = "pm_settings_language";
constexpr std::string_view kProjectListScrollbarSemanticTarget = "pm.project_list.scrollbar.thumb";

[[nodiscard]] auto IsCompatibleVisualTarget(PreviewScenario scenario, VisualTarget target) noexcept
    -> bool {
    switch (target) {
    case VisualTarget::ChromeMinimize:
    case VisualTarget::ChromeMaximize:
    case VisualTarget::ChromeClose:
        return true;
    case VisualTarget::SettingsLanguage:
        return scenario == PreviewScenario::Settings;
    case VisualTarget::ProjectListScrollbarThumb:
        return scenario == PreviewScenario::Projects;
    }
    return false;
}

[[nodiscard]] auto DguiSemanticTargetId(VisualTarget target) noexcept -> std::string_view {
    switch (target) {
    case VisualTarget::SettingsLanguage:
        return kSettingsLanguageSemanticTarget;
    case VisualTarget::ProjectListScrollbarThumb:
        return kProjectListScrollbarSemanticTarget;
    case VisualTarget::ChromeMinimize:
    case VisualTarget::ChromeMaximize:
    case VisualTarget::ChromeClose:
        return {};
    }
    return {};
}

[[nodiscard]] auto SelectedProjectId(SurfaceState& state, ProductSession& session) -> std::string {
    const auto content = session.ContentView();
    if (state.selectedIndex < 0 ||
        state.selectedIndex >= static_cast<int>(content.projects.size())) {
        return {};
    }
    return std::string(content.projects[static_cast<std::size_t>(state.selectedIndex)].stableId);
}

class WorkspaceTransition final : public IWorkspaceTransition {
  public:
    WorkspaceTransition(ProjectManagerLaunchRequestSink& launchRequestSink,
                        app::IApplicationControl& applicationControl)
        : launchRequestSink_(launchRequestSink), applicationControl_(applicationControl) {}

    [[nodiscard]] auto RequestWorkspace(ProjectManagerWorkspaceLaunchRequest request)
        -> Result<void> override {
        auto requested = launchRequestSink_.get().RequestWorkspace(std::move(request));
        if (requested.IsErr()) {
            return requested;
        }
        applicationControl_.get().RequestQuit();
        return Result<void>::Ok();
    }

  private:
    std::reference_wrapper<ProjectManagerLaunchRequestSink> launchRequestSink_;
    std::reference_wrapper<app::IApplicationControl> applicationControl_;
};

[[nodiscard]] auto WorkspaceTransitionAvailable(ProjectManagerLaunchRequestSink& launchRequestSink,
                                                const app::EngineContext& engine) -> bool {
    return engine.applicationControl != nullptr &&
           launchRequestSink.ValidateWorkspaceRequestAvailability().IsOk();
}

[[nodiscard]] auto RequiresWorkspaceTransition(const ExternalIntent& intent) noexcept -> bool {
    return std::holds_alternative<OpenProject>(intent) ||
           std::holds_alternative<CreateProject>(intent);
}

[[nodiscard]] auto ApplyProductEffect(SurfaceState& state, ProductSession& session,
                                      const ProductEffect& effect,
                                      std::string_view previousProjectId) -> Result<void> {
    if (std::holds_alternative<ContentChanged>(effect)) {
        RemapSelection(state, session.ContentView().projects, previousProjectId);
        return Result<void>::Ok();
    }
    const auto* location = std::get_if<LocationSelected>(&effect);
    if (location == nullptr) {
        return Result<void>::Ok();
    }
    auto applied = project_manager::ApplyProjectManagerLocationSelection(state, *location);
    if (applied.IsErr()) {
        session.RecordOperationFailure("Project Location Not Updated", applied.GetError());
    }
    return Result<void>::Ok();
}

} // namespace

auto CommitProductActions(SurfaceState& state, ProductSession& session,
                          ProjectManagerLaunchRequestSink& launchRequestSink,
                          std::vector<ExternalIntent> actions, app::EngineContext& engine)
    -> Result<void> {
    for (auto& intent : actions) {
        std::optional<WorkspaceTransition> workspaceTransition;
        if (RequiresWorkspaceTransition(intent)) {
            if (engine.applicationControl == nullptr) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Project Manager workspace launch requires application control",
                    ErrorSubsystem::Editor);
            }
            auto available = launchRequestSink.ValidateWorkspaceRequestAvailability();
            if (available.IsErr()) {
                return available;
            }
            workspaceTransition.emplace(launchRequestSink, *engine.applicationControl);
        }
        const auto previousProjectId = SelectedProjectId(state, session);
        auto effect = session.HandleFinalizedIntent(
            std::move(intent),
            ActionContext{
                .ownerWindow = engine.window,
                .workspaceTransition =
                    workspaceTransition.has_value() ? &*workspaceTransition : nullptr,
                .defaultLocation = state.settingsProjectLocation,
                .newProjectLocation = state.newProjectLocation,
            });
        if (effect.IsErr()) {
            return Result<void>::Err(std::move(effect).TakeError());
        }
        if (std::holds_alternative<WorkspaceLaunchRequested>(effect.Unwrap())) {
            SyncOperationFeedback(state, session.OperationFeedbackView().has_value());
            return Result<void>::Ok();
        }
        auto applied = ApplyProductEffect(state, session, effect.Unwrap(), previousProjectId);
        if (applied.IsErr()) {
            return applied;
        }
        SyncOperationFeedback(state, session.OperationFeedbackView().has_value());
    }
    return Result<void>::Ok();
}

auto SurfaceRoute::CreatePreview(PreviewScenario scenario, std::optional<StartupError> startupError,
                                 std::optional<VisualTarget> visualTarget) -> Result<SurfaceRoute> {
    if (auto valid = ValidateStartupError(startupError); valid.IsErr()) {
        return Result<SurfaceRoute>::Err(std::move(valid).TakeError());
    }
    if (visualTarget.has_value() && !IsCompatibleVisualTarget(scenario, *visualTarget)) {
        return Result<SurfaceRoute>::Err(
            ErrorCode::InvalidData,
            "Project Manager visual target is incompatible with the preview scenario",
            ErrorSubsystem::Editor);
    }

    SurfaceRoute route;
    DUCT_TRY(InitializePreviewScenario(scenario, route.state_));
    route.mode_ = PreviewMode{.scenario = scenario, .visualTarget = visualTarget};
    route.startupError_ = std::move(startupError);
    route.state_.startupErrorOpen = route.startupError_.has_value();
    return Result<SurfaceRoute>::Ok(std::move(route));
}

auto SurfaceRoute::CreateFormal(
    std::filesystem::path indexPath, ProjectManagerLaunchRequestSink& launchRequestSink,
    std::optional<StartupError> startupError,
    std::optional<ProjectManagerWorkspaceLaunchRecovery> workspaceRecovery)
    -> Result<SurfaceRoute> {
    if (auto valid = ValidateStartupError(startupError); valid.IsErr()) {
        return Result<SurfaceRoute>::Err(std::move(valid).TakeError());
    }
    if (workspaceRecovery.has_value() && !startupError.has_value()) {
        return Result<SurfaceRoute>::Err(
            ErrorCode::InvalidData,
            "Project Manager workspace recovery requires a startup error presentation",
            ErrorSubsystem::Editor);
    }
    if (workspaceRecovery.has_value()) {
        DUCT_TRY(ValidateProjectManagerWorkspaceLaunchRecovery(*workspaceRecovery));
    }
    DUCT_TRY(launchRequestSink.ValidateWorkspaceRequestAvailability());
    auto session = ProductSession::Create(std::move(indexPath), std::move(workspaceRecovery));
    if (session.IsErr()) {
        return Result<SurfaceRoute>::Err(std::move(session).TakeError());
    }

    SurfaceRoute route;
    route.state_.settingsProjectLocation.clear();
    route.state_.newProjectLocation.clear();
    auto productSession = std::move(session).Unwrap();
    SyncOperationFeedback(route.state_, productSession.OperationFeedbackView().has_value());
    route.mode_ = FormalMode{
        .session = std::move(productSession),
        .launchRequestSink = launchRequestSink,
    };
    route.startupError_ = std::move(startupError);
    route.state_.startupErrorOpen = route.startupError_.has_value();
    return Result<SurfaceRoute>::Ok(std::move(route));
}

auto SurfaceRoute::Draw(app::EngineContext& engine, dgui::Frame& frame,
                        ChromeController& chromeController, float chromeHeight,
                        bool executeWindowChromeCommands) -> Result<void> {
    const auto& dguiContext = frame.Context();
    if (!dguiContext.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface route requires an active DGUI context",
                                 duct::ErrorSubsystem::Editor);
    }
    auto fontsResult = ResolveSurfaceFonts(dguiContext);
    if (fontsResult.IsErr()) {
        return duct::PropagateError(std::move(fontsResult).TakeError(),
                                    "ProjectManager surface route fonts");
    }
    const auto fonts = fontsResult.Unwrap();
    currentVisualTargetSnapshot_.reset();
    auto* preview = std::get_if<PreviewMode>(&mode_);
    if (preview != nullptr && preview->visualTarget.has_value()) {
        const auto semanticTargetId = DguiSemanticTargetId(*preview->visualTarget);
        if (!semanticTargetId.empty()) {
            auto observed = frame.ObserveSemanticTarget(semanticTargetId);
            if (observed.IsErr()) {
                return observed;
            }
        }
    }

    if (engine.window != nullptr && chromeController.IsInitialized() &&
        chromeController.ChromeMode() == platform::WindowChromeMode::CustomEditorChrome) {
        auto logicalSize = engine.window->GetLogicalSize();
        if (logicalSize.IsErr()) {
            return duct::PropagateError(std::move(logicalSize).TakeError(),
                                        "ProjectManager surface chrome logical size");
        }
        const auto [width, height] = logicalSize.Unwrap();
        if (width == 0 || height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager surface chrome requires a non-zero window",
                                     duct::ErrorSubsystem::Editor);
        }
        auto maximized = engine.window->IsMaximized();
        if (maximized.IsErr()) {
            return duct::PropagateError(std::move(maximized).TakeError(),
                                        "ProjectManager surface chrome maximized state");
        }

        const auto& tokens = chromeController.LayoutTokens();
        auto strip = editor_widgets::WindowChromeButtonStrip(
            editor_widgets::WindowChromeButtonStripDesc{
                .logicalWidth = width,
                .titleBarHeight = tokens.titleBarHeight,
                .buttonWidth = tokens.buttonWidth,
                .isMaximized = maximized.Unwrap(),
            });
        if (strip.IsErr()) {
            return duct::PropagateError(std::move(strip).TakeError(),
                                        "ProjectManager surface chrome button strip");
        }
        auto provider = chromeController.BuildHitTestProvider(width, strip.Unwrap());
        if (provider.IsErr()) {
            return duct::PropagateError(std::move(provider).TakeError(),
                                        "ProjectManager surface chrome hit testing");
        }
        auto hitTestProvider = std::move(provider).Unwrap();
        ConfigureMaximizeButton(hitTestProvider);
        if (preview != nullptr && preview->visualTarget.has_value() &&
            DguiSemanticTargetId(*preview->visualTarget).empty()) {
            auto captured =
                CaptureChromeVisualTarget(*preview->visualTarget, strip.Unwrap(), hitTestProvider);
            if (captured.IsErr()) {
                return Result<void>::Err(std::move(captured).TakeError());
            }
            currentVisualTargetSnapshot_ = std::move(captured).Unwrap();
        }
        auto submitted =
            chromeController.SubmitHitTestProvider(*engine.window, std::move(hitTestProvider));
        if (submitted.IsErr()) {
            return submitted;
        }

        auto chrome = DrawChrome(
            frame, fonts, ChromeDesc{.height = chromeHeight, .maximized = maximized.Unwrap()});
        if (chrome.IsErr()) {
            return Result<void>::Err(std::move(chrome).TakeError());
        }
        const auto actions = chrome.Unwrap();
        if (executeWindowChromeCommands) {
            Result<void> chromeAction = Result<void>::Ok();
            if (actions.minimize) {
                chromeAction = chromeController.Minimize(*engine.window);
            } else if (actions.maximizeOrRestore) {
                auto capabilities = engine.window->GetChromeCapabilities();
                if (capabilities.IsErr()) {
                    return duct::PropagateError(std::move(capabilities).TakeError(),
                                                "ProjectManager chrome capabilities");
                }
                if (ShouldExecuteMaximizeAction(capabilities.Unwrap())) {
                    chromeAction = chromeController.ToggleMaximize(*engine.window);
                }
            } else if (actions.close) {
                chromeAction = chromeController.RequestClose(*engine.window);
            }
            if (chromeAction.IsErr()) {
                return chromeAction;
            }
        }
    }

    auto* formal = std::get_if<FormalMode>(&mode_);
    ContentView content;
    if (preview != nullptr) {
        auto previewContent = PreviewContentView(preview->scenario);
        if (previewContent.IsErr()) {
            return Result<void>::Err(std::move(previewContent).TakeError());
        }
        content = std::move(previewContent).Unwrap();
    } else {
        content = formal->session.ContentView();
        const bool workspaceTransitionAvailable =
            WorkspaceTransitionAvailable(formal->launchRequestSink.get(), engine);
        content.capabilities.openProject &= workspaceTransitionAvailable;
        content.capabilities.createProject &= workspaceTransitionAvailable;
    }
    auto projectedDraft = BuildCreateDraftProjection(
        state_.newProjectName, state_.newProjectLocation, content.capabilities.createProject);
    if (projectedDraft.IsErr()) {
        return duct::PropagateError(std::move(projectedDraft).TakeError(),
                                    "ProjectManager surface create draft projection");
    }
    auto createDraftProjection = std::move(projectedDraft).Unwrap();
    content.createDraft = createDraftProjection.View();
    std::optional<StartupErrorView> startupErrorView;
    if (startupError_.has_value()) {
        startupErrorView = StartupErrorView{
            .summary = startupError_->summary,
            .detail = startupError_->detail,
        };
    }
    std::optional<OperationFeedbackView> operationFeedbackView;
    if (preview != nullptr && preview->scenario == PreviewScenario::RecentIndexError) {
        operationFeedbackView = OperationFeedbackView{
            .title = "Recent Projects List Is Unavailable",
            .summary = "Duct couldn't read the recent projects list.",
            .detail = "recent_projects.toml\nThe file contains invalid data.",
            .recovery = RecoveryAction::ResetRecentProjects,
        };
    } else if (formal != nullptr) {
        operationFeedbackView = formal->session.OperationFeedbackView();
    }
    auto surface = DrawSurface(frame, fonts, content, state_, startupErrorView, chromeHeight,
                               operationFeedbackView);
    if (surface.IsErr()) {
        return Result<void>::Err(std::move(surface).TakeError());
    }
    if (preview != nullptr && preview->visualTarget.has_value() &&
        !DguiSemanticTargetId(*preview->visualTarget).empty()) {
        auto observed = frame.ObservedSemanticTarget();
        if (observed.IsOk()) {
            const auto& semanticTarget = observed.Unwrap();
            const auto expectedKind = *preview->visualTarget == VisualTarget::SettingsLanguage
                                          ? dgui::SemanticTargetKind::HitTarget
                                          : dgui::SemanticTargetKind::VerticalScrollbarThumb;
            if (semanticTarget.kind != expectedKind) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Project Manager visual target resolved to an unexpected DGUI target kind",
                    ErrorSubsystem::Editor);
            }
            currentVisualTargetSnapshot_ = VisualTargetSnapshot{
                .target = *preview->visualTarget,
                .kind = expectedKind == dgui::SemanticTargetKind::HitTarget
                            ? VisualTargetGeometryKind::DguiHitTarget
                            : VisualTargetGeometryKind::DguiVerticalScrollbarThumb,
                .clientRect = semanticTarget.logicalRect,
            };
        }
    }
    auto surfaceResult = std::move(surface).Unwrap();
    for (auto& intent : surfaceResult.intents) {
        auto staged = actionQueue_.Stage(std::move(intent));
        if (staged.IsErr()) {
            return staged;
        }
    }
    return Result<void>::Ok();
}

auto SurfaceRoute::RequestedVisualTarget() const noexcept -> std::optional<VisualTarget> {
    const auto* preview = std::get_if<PreviewMode>(&mode_);
    return preview != nullptr ? preview->visualTarget : std::nullopt;
}

auto SurfaceRoute::AdvancePendingOperations(app::EngineContext& engine) -> Result<void> {
    auto* formal = std::get_if<FormalMode>(&mode_);
    if (formal == nullptr) {
        return Result<void>::Ok();
    }

    if (formal->session.HasPendingNativeDialog()) {
        const auto previousProjectId = SelectedProjectId(state_, formal->session);
        auto effect = formal->session.AdvancePendingNativeDialog();
        if (effect.IsErr()) {
            return Result<void>::Err(std::move(effect).TakeError());
        }
        auto applied =
            ApplyProductEffect(state_, formal->session, effect.Unwrap(), previousProjectId);
        if (applied.IsErr()) {
            return applied;
        }
        if (!formal->session.HasPendingNativeDialog()) {
            SyncOperationFeedback(state_, formal->session.OperationFeedbackView().has_value());
        }
    }

    if (engine.jobSystem == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager background operations require JobSystem",
                                 ErrorSubsystem::Editor);
    }
    const auto previousProjectId = SelectedProjectId(state_, formal->session);
    auto effect = formal->session.AdvanceProjectScan(*engine.jobSystem);
    if (effect.IsErr()) {
        return Result<void>::Err(std::move(effect).TakeError());
    }
    auto applied = ApplyProductEffect(state_, formal->session, effect.Unwrap(), previousProjectId);
    if (applied.IsErr()) {
        return applied;
    }
    SyncOperationFeedback(state_, formal->session.OperationFeedbackView().has_value());
    return Result<void>::Ok();
}

auto SurfaceRoute::HasPendingNativeDialog() const noexcept -> bool {
    const auto* formal = std::get_if<FormalMode>(&mode_);
    return formal != nullptr && formal->session.HasPendingNativeDialog();
}

void SurfaceRoute::CancelActiveProjectScan() noexcept {
    auto* formal = std::get_if<FormalMode>(&mode_);
    if (formal != nullptr) {
        formal->session.RequestProjectScanCancellation();
    }
}

auto SurfaceRoute::BeginActionFrame() -> Result<void> {
    return actionQueue_.BeginFrame();
}

auto SurfaceRoute::AbortActionFrame() -> Result<void> {
    return actionQueue_.AbortFrame();
}

auto SurfaceRoute::FinalizeActionFrame() -> Result<void> {
    return actionQueue_.FinalizeFrame();
}

auto SurfaceRoute::CommitFinalizedFrameActions(app::EngineContext& engine,
                                               SettingsSession& settings) -> Result<void> {
    auto actions = actionQueue_.ConsumeFinalized();
    if (actions.IsErr()) {
        return Result<void>::Err(std::move(actions).TakeError());
    }
    auto* preview = std::get_if<PreviewMode>(&mode_);
    auto finalizedActions = std::move(actions).Unwrap();
    std::vector<ExternalIntent> productActions;
    productActions.reserve(finalizedActions.size());
    for (auto& intent : finalizedActions) {
        if (const auto* scale = std::get_if<SelectUiScale>(&intent)) {
            auto validScale = ui_runtime::ResolveUserScaleMultiplier(scale->scale);
            if (validScale.IsErr()) {
                return Result<void>::Err(std::move(validScale).TakeError());
            }
            settings.SetUserScale(scale->scale);
            state_.settingsDisplayScale = scale->scale;
        } else {
            productActions.push_back(std::move(intent));
        }
    }
    if (preview != nullptr) {
        for (auto& intent : productActions) {
            static_cast<void>(preview->intentHandler.Handle(std::move(intent)));
        }
        return Result<void>::Ok();
    }

    auto& formal = std::get<FormalMode>(mode_);
    return CommitProductActions(state_, formal.session, formal.launchRequestSink.get(),
                                std::move(productActions), engine);
}

} // namespace duct::editor::project_manager
