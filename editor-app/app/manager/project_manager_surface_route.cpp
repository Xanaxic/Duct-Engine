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

namespace duct::editor {

auto detail::ProjectManagerCreateDraftProjection::View() const noexcept
    -> ProjectManagerCreateDraftView {
    return ProjectManagerCreateDraftView{
        .sourceProjectName = sourceProjectName,
        .sourceParentLocation = sourceParentLocation,
        .projectNameState = projectNameState,
        .parentLocationState = parentLocationState,
        .displayPath = displayPath,
        .canCreate = canCreate,
    };
}

auto detail::BuildProjectManagerCreateDraftProjection(std::string_view projectName,
                                                      std::string_view parentLocation,
                                                      bool createCapability)
    -> Result<ProjectManagerCreateDraftProjection> {
    ProjectManagerCreateDraftProjection projection{
        .sourceProjectName = std::string{projectName},
        .sourceParentLocation = std::string{parentLocation},
        .displayPath = {},
        .projectNameState = ProjectManagerDraftFieldState::Missing,
        .parentLocationState = ProjectManagerDraftFieldState::Missing,
        .canCreate = false,
    };

    auto validName = editor_project::ValidateProjectName(projectName);
    if (projectName.empty()) {
        projection.projectNameState = ProjectManagerDraftFieldState::Missing;
    } else if (validName.IsErr()) {
        projection.projectNameState = ProjectManagerDraftFieldState::Invalid;
    } else {
        projection.projectNameState = ProjectManagerDraftFieldState::Valid;
    }

    auto parentPath = io::PathFromUtf8(parentLocation);
    if (parentLocation.empty()) {
        projection.parentLocationState = ProjectManagerDraftFieldState::Missing;
    } else if (parentPath.IsErr() || parentPath.Unwrap().empty()) {
        projection.parentLocationState = ProjectManagerDraftFieldState::Invalid;
    } else {
        projection.parentLocationState = ProjectManagerDraftFieldState::Valid;
    }

    const bool fieldsValid = projection.projectNameState == ProjectManagerDraftFieldState::Valid &&
                             projection.parentLocationState == ProjectManagerDraftFieldState::Valid;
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
    return Result<ProjectManagerCreateDraftProjection>::Ok(std::move(projection));
}

void detail::ConfigureProjectManagerMaximizeButtonPresentation(
    platform::WindowHitTestProvider& provider) noexcept {
    provider.maximizeButtonPaintPolicy = platform::WindowMaximizeButtonPaintPolicy::ClientDrawn;
}

auto detail::ShouldExecuteProjectManagerMaximizeAction(
    const platform::WindowChromeCapabilities& capabilities) noexcept -> bool {
    return capabilities.maximizeButtonActionOwner ==
           platform::WindowMaximizeButtonActionOwner::Client;
}

auto detail::CaptureProjectManagerChromeVisualTarget(
    ProjectManagerVisualTarget target,
    const editor_widgets::DuctWindowChromeButtonStripResult& strip,
    const platform::WindowHitTestProvider& provider) -> Result<ProjectManagerVisualTargetSnapshot> {
    const editor_widgets::DuctWindowChromeRect* visualRect = nullptr;
    platform::WindowHitTestRegion expectedRegion = platform::WindowHitTestRegion::Client;
    switch (target) {
    case ProjectManagerVisualTarget::ChromeMinimize:
        visualRect = &strip.minimizeButtonRect;
        break;
    case ProjectManagerVisualTarget::ChromeMaximize:
        visualRect = &strip.maximizeButtonRect;
        expectedRegion = platform::WindowHitTestRegion::MaximizeButton;
        break;
    case ProjectManagerVisualTarget::ChromeClose:
        visualRect = &strip.closeButtonRect;
        break;
    case ProjectManagerVisualTarget::SettingsLanguage:
    case ProjectManagerVisualTarget::ProjectListScrollbarThumb:
        return Result<ProjectManagerVisualTargetSnapshot>::Err(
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
        return Result<ProjectManagerVisualTargetSnapshot>::Err(
            ErrorCode::InvalidState,
            "Project Manager chrome visual target does not match submitted hit-test semantics",
            ErrorSubsystem::Editor);
    }
    return Result<ProjectManagerVisualTargetSnapshot>::Ok(ProjectManagerVisualTargetSnapshot{
        .target = target,
        .kind = ProjectManagerVisualTargetGeometryKind::WindowHitTest,
        .clientRect =
            dgui::DguiRect{
                .min = dgui::DguiVec2{static_cast<float>(region->rect.x),
                                      static_cast<float>(region->rect.y)},
                .max = dgui::DguiVec2{static_cast<float>(region->rect.x + region->rect.width),
                                      static_cast<float>(region->rect.y + region->rect.height)},
            },
    });
}

void detail::RemapProjectManagerSelection(ProjectManagerSurfaceState& state,
                                          std::span<const ProjectManagerProjectView> projects,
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

void detail::SyncProjectManagerOperationFeedbackPresentation(ProjectManagerSurfaceState& state,
                                                             bool hasFeedback) noexcept {
    const bool opening = hasFeedback && !state.operationFeedbackOpen;
    state.operationFeedbackOpen = hasFeedback;
    if (!hasFeedback) {
        state.operationFeedbackDetailScrollResetPending = false;
    } else if (opening) {
        state.operationFeedbackDetailScrollResetPending = true;
    }
}

auto detail::ApplyProjectManagerLocationSelection(ProjectManagerSurfaceState& state,
                                                  const ProjectManagerLocationSelected& selection)
    -> Result<void> {
    auto text = io::PathToUtf8(selection.path);
    if (text.IsErr()) {
        return Result<void>::Err(std::move(text).TakeError());
    }
    std::string& destination = selection.target == ProjectManagerBrowseTarget::NewProjectLocation
                                   ? state.newProjectLocation
                                   : state.settingsProjectLocation;
    destination = std::move(text).Unwrap();
    return Result<void>::Ok();
}

namespace {

[[nodiscard]] auto
ValidateStartupError(const std::optional<ProjectManagerStartupError>& startupError)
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

[[nodiscard]] auto IsCompatibleVisualTarget(ProjectManagerPreviewScenario scenario,
                                            ProjectManagerVisualTarget target) noexcept -> bool {
    switch (target) {
    case ProjectManagerVisualTarget::ChromeMinimize:
    case ProjectManagerVisualTarget::ChromeMaximize:
    case ProjectManagerVisualTarget::ChromeClose:
        return true;
    case ProjectManagerVisualTarget::SettingsLanguage:
        return scenario == ProjectManagerPreviewScenario::Settings;
    case ProjectManagerVisualTarget::ProjectListScrollbarThumb:
        return scenario == ProjectManagerPreviewScenario::Projects;
    }
    return false;
}

[[nodiscard]] auto DguiSemanticTargetId(ProjectManagerVisualTarget target) noexcept
    -> std::string_view {
    switch (target) {
    case ProjectManagerVisualTarget::SettingsLanguage:
        return kSettingsLanguageSemanticTarget;
    case ProjectManagerVisualTarget::ProjectListScrollbarThumb:
        return kProjectListScrollbarSemanticTarget;
    case ProjectManagerVisualTarget::ChromeMinimize:
    case ProjectManagerVisualTarget::ChromeMaximize:
    case ProjectManagerVisualTarget::ChromeClose:
        return {};
    }
    return {};
}

[[nodiscard]] auto SelectedProjectId(ProjectManagerSurfaceState& state,
                                     ProjectManagerProductSession& session) -> std::string {
    const auto content = session.ContentView();
    if (state.selectedIndex < 0 ||
        state.selectedIndex >= static_cast<int>(content.projects.size())) {
        return {};
    }
    return std::string(content.projects[static_cast<std::size_t>(state.selectedIndex)].stableId);
}

class ProjectManagerWorkspaceTransitionCoordinator final
    : public IProjectManagerWorkspaceTransition {
  public:
    ProjectManagerWorkspaceTransitionCoordinator(ProjectManagerLaunchRequestSink& launchRequestSink,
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

[[nodiscard]] auto RequiresWorkspaceTransition(const ProjectManagerExternalIntent& intent) noexcept
    -> bool {
    return std::holds_alternative<ProjectManagerOpenProject>(intent) ||
           std::holds_alternative<ProjectManagerCreateProject>(intent);
}

[[nodiscard]] auto ApplyProductEffect(ProjectManagerSurfaceState& state,
                                      ProjectManagerProductSession& session,
                                      const ProjectManagerProductEffect& effect,
                                      std::string_view previousProjectId) -> Result<void> {
    if (std::holds_alternative<ProjectManagerContentChanged>(effect)) {
        detail::RemapProjectManagerSelection(state, session.ContentView().projects,
                                             previousProjectId);
        return Result<void>::Ok();
    }
    const auto* location = std::get_if<ProjectManagerLocationSelected>(&effect);
    if (location == nullptr) {
        return Result<void>::Ok();
    }
    auto applied = detail::ApplyProjectManagerLocationSelection(state, *location);
    if (applied.IsErr()) {
        session.RecordOperationFailure("Project Location Not Updated", applied.GetError());
    }
    return Result<void>::Ok();
}

} // namespace

auto detail::CommitProjectManagerProductActions(ProjectManagerSurfaceState& state,
                                                ProjectManagerProductSession& session,
                                                ProjectManagerLaunchRequestSink& launchRequestSink,
                                                std::vector<ProjectManagerExternalIntent> actions,
                                                app::EngineContext& engine) -> Result<void> {
    for (auto& intent : actions) {
        std::optional<ProjectManagerWorkspaceTransitionCoordinator> workspaceTransition;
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
            ProjectManagerActionContext{
                .ownerWindow = engine.window,
                .workspaceTransition =
                    workspaceTransition.has_value() ? &*workspaceTransition : nullptr,
                .defaultLocation = state.settingsProjectLocation,
                .newProjectLocation = state.newProjectLocation,
            });
        if (effect.IsErr()) {
            return Result<void>::Err(std::move(effect).TakeError());
        }
        if (std::holds_alternative<ProjectManagerWorkspaceLaunchRequested>(effect.Unwrap())) {
            SyncProjectManagerOperationFeedbackPresentation(
                state, session.OperationFeedbackView().has_value());
            return Result<void>::Ok();
        }
        auto applied = ApplyProductEffect(state, session, effect.Unwrap(), previousProjectId);
        if (applied.IsErr()) {
            return applied;
        }
        SyncProjectManagerOperationFeedbackPresentation(
            state, session.OperationFeedbackView().has_value());
    }
    return Result<void>::Ok();
}

auto ProjectManagerSurfaceRoute::CreatePreview(
    ProjectManagerPreviewScenario scenario, std::optional<ProjectManagerStartupError> startupError,
    std::optional<ProjectManagerVisualTarget> visualTarget) -> Result<ProjectManagerSurfaceRoute> {
    if (auto valid = ValidateStartupError(startupError); valid.IsErr()) {
        return Result<ProjectManagerSurfaceRoute>::Err(std::move(valid).TakeError());
    }
    if (visualTarget.has_value() && !IsCompatibleVisualTarget(scenario, *visualTarget)) {
        return Result<ProjectManagerSurfaceRoute>::Err(
            ErrorCode::InvalidData,
            "Project Manager visual target is incompatible with the preview scenario",
            ErrorSubsystem::Editor);
    }

    ProjectManagerSurfaceRoute route;
    auto initialized = InitializeProjectManagerPreviewScenario(scenario, route.state_);
    if (initialized.IsErr()) {
        return Result<ProjectManagerSurfaceRoute>::Err(std::move(initialized).TakeError());
    }
    route.mode_ = PreviewMode{.scenario = scenario, .visualTarget = visualTarget};
    route.startupError_ = std::move(startupError);
    route.state_.startupErrorOpen = route.startupError_.has_value();
    return Result<ProjectManagerSurfaceRoute>::Ok(std::move(route));
}

auto ProjectManagerSurfaceRoute::CreateFormal(
    std::filesystem::path indexPath, ProjectManagerLaunchRequestSink& launchRequestSink,
    std::optional<ProjectManagerStartupError> startupError,
    std::optional<ProjectManagerWorkspaceLaunchRecovery> workspaceRecovery)
    -> Result<ProjectManagerSurfaceRoute> {
    if (auto valid = ValidateStartupError(startupError); valid.IsErr()) {
        return Result<ProjectManagerSurfaceRoute>::Err(std::move(valid).TakeError());
    }
    if (workspaceRecovery.has_value() && !startupError.has_value()) {
        return Result<ProjectManagerSurfaceRoute>::Err(
            ErrorCode::InvalidData,
            "Project Manager workspace recovery requires a startup error presentation",
            ErrorSubsystem::Editor);
    }
    if (workspaceRecovery.has_value()) {
        auto valid = ValidateProjectManagerWorkspaceLaunchRecovery(*workspaceRecovery);
        if (valid.IsErr()) {
            return Result<ProjectManagerSurfaceRoute>::Err(std::move(valid).TakeError());
        }
    }
    auto launchAvailable = launchRequestSink.ValidateWorkspaceRequestAvailability();
    if (launchAvailable.IsErr()) {
        return Result<ProjectManagerSurfaceRoute>::Err(std::move(launchAvailable).TakeError());
    }
    auto session =
        ProjectManagerProductSession::Create(std::move(indexPath), std::move(workspaceRecovery));
    if (session.IsErr()) {
        return Result<ProjectManagerSurfaceRoute>::Err(std::move(session).TakeError());
    }

    ProjectManagerSurfaceRoute route;
    route.state_.settingsProjectLocation.clear();
    route.state_.newProjectLocation.clear();
    auto productSession = std::move(session).Unwrap();
    detail::SyncProjectManagerOperationFeedbackPresentation(
        route.state_, productSession.OperationFeedbackView().has_value());
    route.mode_ = FormalMode{
        .session = std::move(productSession),
        .launchRequestSink = launchRequestSink,
    };
    route.startupError_ = std::move(startupError);
    route.state_.startupErrorOpen = route.startupError_.has_value();
    return Result<ProjectManagerSurfaceRoute>::Ok(std::move(route));
}

auto ProjectManagerSurfaceRoute::Draw(app::EngineContext& engine, dgui::DguiFrame& frame,
                                      EditorChromeController& chromeController, float chromeHeight,
                                      bool executeWindowChromeCommands) -> Result<void> {
    const auto* ui = frame.Context().Ui();
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface route requires an active theme",
                                 duct::ErrorSubsystem::Editor);
    }
    auto fontsResult = ResolveProjectManagerSurfaceFonts(*ui->theme);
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
        auto strip = editor_widgets::DuctWindowChromeButtonStrip(
            editor_widgets::DuctWindowChromeButtonStripDesc{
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
        detail::ConfigureProjectManagerMaximizeButtonPresentation(hitTestProvider);
        if (preview != nullptr && preview->visualTarget.has_value() &&
            DguiSemanticTargetId(*preview->visualTarget).empty()) {
            auto captured = detail::CaptureProjectManagerChromeVisualTarget(
                *preview->visualTarget, strip.Unwrap(), hitTestProvider);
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

        auto chrome = DrawProjectManagerChrome(
            frame, fonts,
            ProjectManagerChromeDesc{.height = chromeHeight, .maximized = maximized.Unwrap()});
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
                if (detail::ShouldExecuteProjectManagerMaximizeAction(capabilities.Unwrap())) {
                    chromeAction = chromeController.MaximizeOrRestore(*engine.window);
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
    ProjectManagerContentView content;
    if (preview != nullptr) {
        auto previewContent = ProjectManagerPreviewContentView(preview->scenario);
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
    auto projectedDraft = detail::BuildProjectManagerCreateDraftProjection(
        state_.newProjectName, state_.newProjectLocation, content.capabilities.createProject);
    if (projectedDraft.IsErr()) {
        return duct::PropagateError(std::move(projectedDraft).TakeError(),
                                    "ProjectManager surface create draft projection");
    }
    auto createDraftProjection = std::move(projectedDraft).Unwrap();
    content.createDraft = createDraftProjection.View();
    std::optional<ProjectManagerStartupErrorView> startupErrorView;
    if (startupError_.has_value()) {
        startupErrorView = ProjectManagerStartupErrorView{
            .summary = startupError_->summary,
            .detail = startupError_->detail,
        };
    }
    std::optional<ProjectManagerOperationFeedbackView> operationFeedbackView;
    if (preview != nullptr &&
        preview->scenario == ProjectManagerPreviewScenario::RecentIndexError) {
        operationFeedbackView = ProjectManagerOperationFeedbackView{
            .title = "Recent Projects List Is Unavailable",
            .summary = "Duct couldn't read the recent projects list.",
            .detail = "recent_projects.toml\nThe file contains invalid data.",
            .recovery = ProjectManagerRecoveryAction::ResetRecentProjects,
        };
    } else if (formal != nullptr) {
        operationFeedbackView = formal->session.OperationFeedbackView();
    }
    auto surface = DrawProjectManagerSurface(frame, fonts, content, state_, startupErrorView,
                                             chromeHeight, operationFeedbackView);
    if (surface.IsErr()) {
        return Result<void>::Err(std::move(surface).TakeError());
    }
    if (preview != nullptr && preview->visualTarget.has_value() &&
        !DguiSemanticTargetId(*preview->visualTarget).empty()) {
        auto observed = frame.ObservedSemanticTarget();
        if (observed.IsOk()) {
            const auto& semanticTarget = observed.Unwrap();
            const auto expectedKind =
                *preview->visualTarget == ProjectManagerVisualTarget::SettingsLanguage
                    ? dgui::DguiSemanticTargetKind::HitTarget
                    : dgui::DguiSemanticTargetKind::VerticalScrollbarThumb;
            if (semanticTarget.kind != expectedKind) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Project Manager visual target resolved to an unexpected DGUI target kind",
                    ErrorSubsystem::Editor);
            }
            currentVisualTargetSnapshot_ = ProjectManagerVisualTargetSnapshot{
                .target = *preview->visualTarget,
                .kind = expectedKind == dgui::DguiSemanticTargetKind::HitTarget
                            ? ProjectManagerVisualTargetGeometryKind::DguiHitTarget
                            : ProjectManagerVisualTargetGeometryKind::DguiVerticalScrollbarThumb,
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

auto ProjectManagerSurfaceRoute::RequestedVisualTarget() const noexcept
    -> std::optional<ProjectManagerVisualTarget> {
    const auto* preview = std::get_if<PreviewMode>(&mode_);
    return preview != nullptr ? preview->visualTarget : std::nullopt;
}

auto ProjectManagerSurfaceRoute::AdvancePendingOperations(app::EngineContext& engine)
    -> Result<void> {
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
            detail::SyncProjectManagerOperationFeedbackPresentation(
                state_, formal->session.OperationFeedbackView().has_value());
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
    detail::SyncProjectManagerOperationFeedbackPresentation(
        state_, formal->session.OperationFeedbackView().has_value());
    return Result<void>::Ok();
}

auto ProjectManagerSurfaceRoute::HasPendingNativeDialog() const noexcept -> bool {
    const auto* formal = std::get_if<FormalMode>(&mode_);
    return formal != nullptr && formal->session.HasPendingNativeDialog();
}

void ProjectManagerSurfaceRoute::CancelActiveProjectScan() noexcept {
    auto* formal = std::get_if<FormalMode>(&mode_);
    if (formal != nullptr) {
        formal->session.RequestProjectScanCancellation();
    }
}

auto ProjectManagerSurfaceRoute::BeginActionFrame() -> Result<void> {
    return actionQueue_.BeginFrame();
}

auto ProjectManagerSurfaceRoute::AbortActionFrame() -> Result<void> {
    return actionQueue_.AbortFrame();
}

auto ProjectManagerSurfaceRoute::FinalizeActionFrame() -> Result<void> {
    return actionQueue_.FinalizeFrame();
}

auto ProjectManagerSurfaceRoute::CommitFinalizedFrameActions(app::EngineContext& engine,
                                                             EditorSettingsSession& settings)
    -> Result<void> {
    auto actions = actionQueue_.ConsumeFinalized();
    if (actions.IsErr()) {
        return Result<void>::Err(std::move(actions).TakeError());
    }
    auto* preview = std::get_if<PreviewMode>(&mode_);
    auto finalizedActions = std::move(actions).Unwrap();
    std::vector<ProjectManagerExternalIntent> productActions;
    productActions.reserve(finalizedActions.size());
    for (auto& intent : finalizedActions) {
        if (const auto* scale = std::get_if<ProjectManagerSelectUiScale>(&intent)) {
            auto validScale = ui_runtime::ResolveUiUserScaleMultiplier(scale->scale);
            if (validScale.IsErr()) {
                return Result<void>::Err(std::move(validScale).TakeError());
            }
            settings.SetUiScale(scale->scale);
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
    return detail::CommitProjectManagerProductActions(
        state_, formal.session, formal.launchRequestSink.get(), std::move(productActions), engine);
}

} // namespace duct::editor
