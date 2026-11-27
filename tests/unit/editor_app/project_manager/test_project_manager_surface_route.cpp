#include "editor-app/app/bootstrap/editor_app.h"
#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/manager/project_manager_render_path.h"
#include "editor-app/app/manager/project_manager_surface_route.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/path_codec.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

namespace {

using namespace duct::editor;

class RecordingApplicationControl final : public duct::app::IApplicationControl {
  public:
    auto GetFrameTiming() const noexcept -> std::optional<duct::app::FrameTiming> override {
        return std::nullopt;
    }
    auto GetCpuScopeTiming() const noexcept
        -> std::optional<duct::app::CpuScopeFrameTiming> override {
        return std::nullopt;
    }
    void SetCpuScopeRecordingEnabled(bool) noexcept override {}
    auto GetGpuFrameTiming() const noexcept -> const duct::app::GpuFrameTiming& override {
        static const duct::app::GpuFrameTiming kUnavailable;
        return kUnavailable;
    }
    void RequestQuit() override { ++requestCount; }
    auto RequestPlaySession(duct::app::PlaySessionAction) -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                       "Manager test does not own a Play session",
                                       duct::ErrorSubsystem::Application);
    }
    auto TakePlaySessionError() -> std::optional<duct::Error> override { return std::nullopt; }
    void ReleaseGameInput() noexcept override {}

    int requestCount = 0;
};

TEST(ProjectManagerWindowTransition, MinimizedWindowDefersSurfaceWork) {
    const duct::platform::WindowSizeConstraints constraints{
        .minimumWidth = 760,
        .minimumHeight = 624,
    };

    EXPECT_FALSE(project_manager::CanEnterSurfaceFrame(true, {1360, 980}, constraints));
}

TEST(ProjectManagerWindowTransition, TransientRestoreExtentDefersSurfaceDraw) {
    const duct::platform::WindowSizeConstraints constraints{
        .minimumWidth = 760,
        .minimumHeight = 624,
    };

    EXPECT_FALSE(project_manager::CanEnterSurfaceFrame(false, {160, 28}, constraints));
    EXPECT_TRUE(project_manager::CanEnterSurfaceFrame(false, {1360, 980}, constraints));
}

TEST(ProjectManagerSurfaceRoute, AcceptsStartupWithoutError) {
    auto route = project_manager::SurfaceRoute::CreatePreview(
        project_manager::PreviewScenario::Projects, std::nullopt);

    EXPECT_TRUE(route.IsOk()) << route.GetError().Message();
}

TEST(ProjectManagerSurfaceRoute, AcceptsStartupErrorWithSummary) {
    auto route = project_manager::SurfaceRoute::CreatePreview(
        project_manager::PreviewScenario::Projects,
        project_manager::StartupError{
            .summary = "The project file could not be found.",
            .detail = R"(D:\Projects\Missing\project.toml)",
        });

    EXPECT_TRUE(route.IsOk()) << route.GetError().Message();
}

TEST(ProjectManagerSurfaceRoute, RejectsStartupErrorWithoutSummary) {
    auto route = project_manager::SurfaceRoute::CreatePreview(
        project_manager::PreviewScenario::Projects,
        project_manager::StartupError{
            .summary = {},
            .detail = R"(D:\Projects\Missing\project.toml)",
        });

    ASSERT_TRUE(route.IsErr());
    EXPECT_EQ(route.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceRoute, CreateDraftProjectionUsesDomainNameValidationForCapability) {
#if defined(DUCT_PLATFORM_WINDOWS)
    constexpr std::string_view kParentLocation = R"(C:\Projects)";
#else
    constexpr std::string_view kParentLocation = "/home/duct/Projects";
#endif
    struct TestCase {
        std::string_view projectName;
        project_manager::DraftFieldState expectedState;
        bool canCreate;
    };
    constexpr TestCase kCases[]{
        {.projectName = "Project",
         .expectedState = project_manager::DraftFieldState::Valid,
         .canCreate = true},
        {.projectName = "",
         .expectedState = project_manager::DraftFieldState::Missing,
         .canCreate = false},
        {.projectName = ".",
         .expectedState = project_manager::DraftFieldState::Invalid,
         .canCreate = false},
        {.projectName = "..",
         .expectedState = project_manager::DraftFieldState::Invalid,
         .canCreate = false},
        {.projectName = "Project ",
         .expectedState = project_manager::DraftFieldState::Invalid,
         .canCreate = false},
        {.projectName = "Project.",
         .expectedState = project_manager::DraftFieldState::Invalid,
         .canCreate = false},
        {.projectName = "CON",
         .expectedState = project_manager::DraftFieldState::Invalid,
         .canCreate = false},
    };

    for (const auto& testCase : kCases) {
        SCOPED_TRACE(testCase.projectName);
        auto projection = project_manager::BuildCreateDraftProjection(testCase.projectName,
                                                                      kParentLocation, true);
        ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
        EXPECT_EQ(projection.Unwrap().projectNameState, testCase.expectedState);
        EXPECT_EQ(projection.Unwrap().canCreate, testCase.canCreate);
    }
}

TEST(ProjectManagerSurfaceRoute, CreateDraftProjectionUsesNativeDisplayPath) {
#if defined(DUCT_PLATFORM_WINDOWS)
    constexpr std::string_view kParentLocation = R"(C:\Projects)";
    constexpr std::string_view kExpectedDisplayPath = R"(C:\Projects\Ocean)";
#else
    constexpr std::string_view kParentLocation = "/home/duct/Projects";
    constexpr std::string_view kExpectedDisplayPath = "/home/duct/Projects/Ocean";
#endif

    auto projection = project_manager::BuildCreateDraftProjection("Ocean", kParentLocation, true);

    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    const auto view = projection.Unwrap().View();
    EXPECT_EQ(view.displayPath, kExpectedDisplayPath);
    EXPECT_TRUE(view.canCreate);
    EXPECT_TRUE(project_manager::IsCreateDraftReady(view, "Ocean", kParentLocation));
}

TEST(ProjectManagerSurfaceRoute, CreateDraftProjectionRespectsBaseCapabilityAndInvalidLocation) {
    auto unavailable = project_manager::BuildCreateDraftProjection("Ocean", "Projects", false);
    ASSERT_TRUE(unavailable.IsOk()) << unavailable.GetError().Message();
    EXPECT_EQ(unavailable.Unwrap().projectNameState, project_manager::DraftFieldState::Valid);
    EXPECT_EQ(unavailable.Unwrap().parentLocationState, project_manager::DraftFieldState::Valid);
    EXPECT_FALSE(unavailable.Unwrap().canCreate);

    const std::string invalidUtf8{"\xC3\x28", 2};
    auto invalidLocation = project_manager::BuildCreateDraftProjection("Ocean", invalidUtf8, true);
    ASSERT_TRUE(invalidLocation.IsOk()) << invalidLocation.GetError().Message();
    EXPECT_EQ(invalidLocation.Unwrap().parentLocationState,
              project_manager::DraftFieldState::Invalid);
    EXPECT_FALSE(invalidLocation.Unwrap().canCreate);
    EXPECT_TRUE(invalidLocation.Unwrap().displayPath.empty());
}

TEST(ProjectManagerSurfaceRoute, PreviewOwnsRequestedVisualTarget) {
    auto route = project_manager::SurfaceRoute::CreatePreview(
        project_manager::PreviewScenario::Settings, std::nullopt,
        project_manager::VisualTarget::SettingsLanguage);

    ASSERT_TRUE(route.IsOk()) << route.GetError().Message();
    ASSERT_TRUE(route.Unwrap().RequestedVisualTarget().has_value());
    EXPECT_EQ(*route.Unwrap().RequestedVisualTarget(),
              project_manager::VisualTarget::SettingsLanguage);
}

TEST(ProjectManagerSurfaceRoute, ProjectsOwnListScrollbarVisualTarget) {
    auto route = project_manager::SurfaceRoute::CreatePreview(
        project_manager::PreviewScenario::Projects, std::nullopt,
        project_manager::VisualTarget::ProjectListScrollbarThumb);

    ASSERT_TRUE(route.IsOk()) << route.GetError().Message();
    ASSERT_TRUE(route.Unwrap().RequestedVisualTarget().has_value());
    EXPECT_EQ(*route.Unwrap().RequestedVisualTarget(),
              project_manager::VisualTarget::ProjectListScrollbarThumb);
}

TEST(ProjectManagerSurfaceRoute, ChromeVisualTargetsFollowSubmittedHitTestSemantics) {
    ChromeController controller;
    auto tokens = controller.LayoutTokens();
    tokens.titleBarHeight = 64;
    tokens.buttonWidth = 46;
    ASSERT_TRUE(controller.SetLayoutTokens(tokens).IsOk());
    auto strip = duct::editor_widgets::WindowChromeButtonStrip(
        duct::editor_widgets::WindowChromeButtonStripDesc{
            .logicalWidth = 1360,
            .titleBarHeight = tokens.titleBarHeight,
            .buttonWidth = tokens.buttonWidth,
        });
    ASSERT_TRUE(strip.IsOk()) << strip.GetError().Message();
    auto provider = controller.BuildHitTestProvider(1360, strip.Unwrap());
    ASSERT_TRUE(provider.IsOk()) << provider.GetError().Message();

    for (const auto target : {
             project_manager::VisualTarget::ChromeMinimize,
             project_manager::VisualTarget::ChromeMaximize,
             project_manager::VisualTarget::ChromeClose,
         }) {
        auto snapshot =
            project_manager::CaptureChromeVisualTarget(target, strip.Unwrap(), provider.Unwrap());
        ASSERT_TRUE(snapshot.IsOk())
            << project_manager::VisualTargetId(target) << ": " << snapshot.GetError().Message();
        EXPECT_EQ(snapshot.Unwrap().target, target);
        EXPECT_EQ(snapshot.Unwrap().kind, project_manager::VisualTargetGeometryKind::WindowHitTest);
        EXPECT_GE(snapshot.Unwrap().clientRect.min.x, 0.0F);
        EXPECT_GT(snapshot.Unwrap().clientRect.max.x, snapshot.Unwrap().clientRect.min.x);
        EXPECT_LE(snapshot.Unwrap().clientRect.max.x, 1360.0F);
    }
}

TEST(ProjectManagerSurfaceRoute, RejectsVisualTargetForIncompatibleScenario) {
    auto route = project_manager::SurfaceRoute::CreatePreview(
        project_manager::PreviewScenario::Projects, std::nullopt,
        project_manager::VisualTarget::SettingsLanguage);

    ASSERT_TRUE(route.IsErr());
    EXPECT_EQ(route.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceRoute, FormalRouteRejectsEmptyIndexPath) {
    ProjectManagerLaunchRequestSink launchSink;
    auto route = project_manager::SurfaceRoute::CreateFormal({}, launchSink, std::nullopt);

    ASSERT_TRUE(route.IsErr());
    EXPECT_EQ(route.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(ProjectManagerSurfaceRoute, FormalRouteAcceptsMissingIndexAsEmptyProductState) {
    auto temp = duct::tests::TempDir::Create("project_manager_formal_route_empty").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;

    auto route = project_manager::SurfaceRoute::CreateFormal(temp.Path() / "recent_projects.toml",
                                                             launchSink, std::nullopt);

    EXPECT_TRUE(route.IsOk()) << route.GetError().Message();
}

TEST(ProjectManagerSurfaceRoute, FormalRouteRejectsAnOccupiedLaunchSink) {
    auto temp = duct::tests::TempDir::Create("project_manager_formal_route_occupied_sink").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;
    ASSERT_TRUE(launchSink
                    .RequestWorkspace(ProjectManagerWorkspaceLaunchRequest{
                        .projectId = duct::core::GenerateProjectIdV4(),
                        .canonicalProjectPath = temp.Path() / "Existing.ductproj",
                        .origin = ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen,
                    })
                    .IsOk());

    auto route = project_manager::SurfaceRoute::CreateFormal(temp.Path() / "recent_projects.toml",
                                                             launchSink, std::nullopt);

    ASSERT_TRUE(route.IsErr());
    EXPECT_EQ(route.GetError().Code(), duct::ErrorCode::InvalidState);
}

TEST(ProjectManagerSurfaceRoute, FormalRouteRejectsRecoveryWithoutStartupError) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_formal_route_recovery_guard").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;

    auto route = project_manager::SurfaceRoute::CreateFormal(
        temp.Path() / "recent_projects.toml", launchSink, std::nullopt,
        ProjectManagerWorkspaceLaunchRecovery{
            .projectId = duct::core::GenerateProjectIdV4(),
            .origin = ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen,
            .failure = duct::Error(duct::ErrorCode::FileNotFound, "handoff failed",
                                   duct::ErrorSubsystem::Core),
        });

    ASSERT_TRUE(route.IsErr());
    EXPECT_EQ(route.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceRoute, SelectionRemapsByStableProjectIdAfterContentRebuild) {
    project_manager::SurfaceState state;
    state.selectedIndex = 0;
    const std::vector<project_manager::ProjectView> projects = {
        project_manager::ProjectView{.stableId = "project-b"},
        project_manager::ProjectView{.stableId = "project-a"},
    };

    project_manager::RemapSelection(state, projects, "project-a");

    EXPECT_EQ(state.selectedIndex, 1);
}

TEST(ProjectManagerSurfaceRoute, RemovedSelectionFallsBackToFirstOrEmpty) {
    project_manager::SurfaceState state;
    state.selectedIndex = 1;
    const std::vector<project_manager::ProjectView> projects = {
        project_manager::ProjectView{.stableId = "project-b"},
    };

    project_manager::RemapSelection(state, projects, "removed-project");
    EXPECT_EQ(state.selectedIndex, 0);

    project_manager::RemapSelection(state, {}, "project-b");
    EXPECT_EQ(state.selectedIndex, -1);
}

TEST(ProjectManagerSurfaceRoute, LocationEffectCopiesOwnedPathWithoutTruncation) {
    project_manager::SurfaceState state;
    const auto effect = project_manager::LocationSelected{
        .target = project_manager::BrowseTarget::NewProjectLocation,
        .path = "D:/Projects/Selected",
    };

    auto applied = project_manager::ApplyProjectManagerLocationSelection(state, effect);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_EQ(state.newProjectLocation, "D:/Projects/Selected");
}

TEST(ProjectManagerSurfaceRoute, LocationEffectPreservesLongUnicodePathWithoutCapacityLimit) {
    project_manager::SurfaceState state;
    const std::string pathText =
        "D:/Projects/\xE9\xA1\xB9\xE7\x9B\xAE/\xF0\x9F\x98\x80/" + std::string(300, 'x');
    auto path = duct::io::PathFromUtf8(pathText);
    ASSERT_TRUE(path.IsOk()) << path.GetError().Message();
    const auto effect = project_manager::LocationSelected{
        .target = project_manager::BrowseTarget::DefaultLocation,
        .path = std::move(path).Unwrap(),
    };

    auto applied = project_manager::ApplyProjectManagerLocationSelection(state, effect);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_EQ(state.settingsProjectLocation, pathText);
}

TEST(ProjectManagerSurfaceRoute, NewOperationFeedbackRequestsOneScrollReset) {
    project_manager::SurfaceState state;

    project_manager::SyncOperationFeedback(state, true);
    EXPECT_TRUE(state.operationFeedbackOpen);
    EXPECT_TRUE(state.operationFeedbackDetailScrollResetPending);

    state.operationFeedbackDetailScrollResetPending = false;
    project_manager::SyncOperationFeedback(state, true);
    EXPECT_TRUE(state.operationFeedbackOpen);
    EXPECT_FALSE(state.operationFeedbackDetailScrollResetPending);

    project_manager::SyncOperationFeedback(state, false);
    EXPECT_FALSE(state.operationFeedbackOpen);
    EXPECT_FALSE(state.operationFeedbackDetailScrollResetPending);
}

TEST(ProjectManagerSurfaceRoute, FinalizedDismissClearsFeedbackOwnerAndPresentationState) {
    auto temp = duct::tests::TempDir::Create("project_manager_route_dismiss_feedback").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;
    auto session =
        project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml").Unwrap();
    session.RecordOperationFailure("Open Project Failed",
                                   duct::Error{duct::ErrorCode::FileNotFound,
                                               "Project path does not exist",
                                               duct::ErrorSubsystem::Editor});
    project_manager::SurfaceState state;
    project_manager::SyncOperationFeedback(state, true);
    duct::app::EngineContext engine;
    std::vector<project_manager::ExternalIntent> actions;
    actions.emplace_back(project_manager::DismissOperationFeedback{});

    auto committed = project_manager::CommitProductActions(state, session, launchSink,
                                                           std::move(actions), engine);

    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_FALSE(session.OperationFeedbackView().has_value());
    EXPECT_FALSE(state.operationFeedbackOpen);
    EXPECT_FALSE(state.operationFeedbackDetailScrollResetPending);
}

TEST(ProjectManagerSurfaceRoute, FinalizedEmptyActionFrameCommitsExactlyOnce) {
    auto temp = duct::tests::TempDir::Create("project_manager_route_action_commit").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;
    auto route = project_manager::SurfaceRoute::CreateFormal(temp.Path() / "recent_projects.toml",
                                                             launchSink, std::nullopt)
                     .Unwrap();
    duct::app::EngineContext engine;
    SettingsSession settings;

    ASSERT_TRUE(route.BeginActionFrame().IsOk());
    ASSERT_TRUE(route.FinalizeActionFrame().IsOk());
    EXPECT_TRUE(route.CommitFinalizedFrameActions(engine, settings).IsOk());
    EXPECT_TRUE(route.CommitFinalizedFrameActions(engine, settings).IsErr());
}

TEST(ProjectManagerSurfaceRoute, AbortedActionFrameCannotCommit) {
    auto temp = duct::tests::TempDir::Create("project_manager_route_action_abort").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;
    auto route = project_manager::SurfaceRoute::CreateFormal(temp.Path() / "recent_projects.toml",
                                                             launchSink, std::nullopt)
                     .Unwrap();
    duct::app::EngineContext engine;
    SettingsSession settings;

    ASSERT_TRUE(route.BeginActionFrame().IsOk());
    ASSERT_TRUE(route.AbortActionFrame().IsOk());
    EXPECT_TRUE(route.CommitFinalizedFrameActions(engine, settings).IsErr());
}

TEST(ProjectManagerSurfaceRoute, WorkspaceLaunchRequestsQuitAndStopsRemainingActions) {
    auto temp = duct::tests::TempDir::Create("project_manager_route_workspace_launch").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;
    auto session =
        project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml").Unwrap();
    project_manager::SurfaceState state;
    RecordingApplicationControl applicationControl;
    duct::app::EngineContext engine{.applicationControl = &applicationControl};
    std::vector<project_manager::ExternalIntent> actions;
    actions.emplace_back(project_manager::CreateProject{
        .templateId = "empty-project",
        .projectName = "FirstProject",
        .parentLocation = temp.Path().string(),
    });
    actions.emplace_back(project_manager::CreateProject{
        .templateId = "empty-project",
        .projectName = "MustNotRun",
        .parentLocation = temp.Path().string(),
    });

    auto committed = project_manager::CommitProductActions(state, session, launchSink,
                                                           std::move(actions), engine);

    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_EQ(applicationControl.requestCount, 1);
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "FirstProject"));
    EXPECT_FALSE(std::filesystem::exists(temp.Path() / "MustNotRun"));
    auto runResult = launchSink.TakeRunResult();
    const auto* request = std::get_if<ProjectManagerWorkspaceLaunchRequest>(&runResult);
    ASSERT_NE(request, nullptr);
    EXPECT_EQ(request->canonicalProjectPath.filename(), "FirstProject.ductproj");
    EXPECT_EQ(request->origin, ProjectManagerWorkspaceLaunchOrigin::ProjectCreation);
}

TEST(ProjectManagerSurfaceRoute, MissingApplicationControlRejectsLaunchBeforeSideEffects) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_route_missing_application_control").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;
    auto session =
        project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml").Unwrap();
    project_manager::SurfaceState state;
    duct::app::EngineContext engine;
    std::vector<project_manager::ExternalIntent> actions;
    actions.emplace_back(project_manager::CreateProject{
        .templateId = "empty-project",
        .projectName = "MustNotExist",
        .parentLocation = temp.Path().string(),
    });

    auto committed = project_manager::CommitProductActions(state, session, launchSink,
                                                           std::move(actions), engine);

    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_FALSE(std::filesystem::exists(temp.Path() / "MustNotExist"));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerUserExit>(launchSink.TakeRunResult()));
}

TEST(ProjectManagerSurfaceRoute, OccupiedLaunchSinkRejectsCreateBeforeSideEffects) {
    auto temp = duct::tests::TempDir::Create("project_manager_route_occupied_launch_sink").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;
    const ProjectManagerWorkspaceLaunchRequest existingRequest{
        .projectId = duct::core::GenerateProjectIdV4(),
        .canonicalProjectPath = temp.Path() / "Existing.ductproj",
        .origin = ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen,
    };
    ASSERT_TRUE(launchSink.RequestWorkspace(existingRequest).IsOk());
    auto session =
        project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml").Unwrap();
    project_manager::SurfaceState state;
    RecordingApplicationControl applicationControl;
    duct::app::EngineContext engine{.applicationControl = &applicationControl};
    std::vector<project_manager::ExternalIntent> actions;
    actions.emplace_back(project_manager::CreateProject{
        .templateId = "empty-project",
        .projectName = "MustNotExist",
        .parentLocation = temp.Path().string(),
    });

    auto committed = project_manager::CommitProductActions(state, session, launchSink,
                                                           std::move(actions), engine);

    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(applicationControl.requestCount, 0);
    EXPECT_FALSE(std::filesystem::exists(temp.Path() / "MustNotExist"));
    auto runResult = launchSink.TakeRunResult();
    const auto* request = std::get_if<ProjectManagerWorkspaceLaunchRequest>(&runResult);
    ASSERT_NE(request, nullptr);
    EXPECT_EQ(request->projectId, existingRequest.projectId);
    EXPECT_EQ(request->canonicalProjectPath, existingRequest.canonicalProjectPath);
    EXPECT_EQ(request->origin, existingRequest.origin);
}

TEST(ProjectManagerSurfaceRoute, PendingNativeDialogDefersCloseUntilOperationCompletes) {
    project_manager::NativeDialogCloseGuard closeGuard;

    EXPECT_EQ(closeGuard.OnCloseRequested(duct::app::CloseRequestOrigin::UserWindowClose, true),
              duct::app::CloseDecision::Defer);
    EXPECT_FALSE(closeGuard.TakeDeferredQuitRequest(true));
    EXPECT_TRUE(closeGuard.TakeDeferredQuitRequest(false));
    EXPECT_FALSE(closeGuard.TakeDeferredQuitRequest(false));
}

TEST(ProjectManagerSurfaceRoute, OperatingSystemShutdownClosesWithoutWaitingForTheDialog) {
    project_manager::NativeDialogCloseGuard closeGuard;

    EXPECT_EQ(closeGuard.OnCloseRequested(duct::app::CloseRequestOrigin::UserWindowClose, true),
              duct::app::CloseDecision::Defer);
    EXPECT_EQ(
        closeGuard.OnCloseRequested(duct::app::CloseRequestOrigin::OperatingSystemShutdown, true),
        duct::app::CloseDecision::Proceed);
    EXPECT_FALSE(closeGuard.TakeDeferredQuitRequest(true))
        << "with a pending dialog the deferred query is false regardless of guard state";
    EXPECT_FALSE(closeGuard.TakeDeferredQuitRequest(false))
        << "the OS shutdown must clear the deferred user close instead of leaving it behind";
}

TEST(ProjectManagerSurfaceRoute, PendingNativeDialogConsumesInputButPassesWindowLifecycleEvents) {
    using duct::platform::EventType;

    EXPECT_TRUE(project_manager::ShouldConsumeUiInteractionEvent(EventType::KeyDown));
    EXPECT_TRUE(project_manager::ShouldConsumeUiInteractionEvent(EventType::MouseButtonDown));
    EXPECT_FALSE(project_manager::ShouldConsumeUiInteractionEvent(EventType::Quit));
    EXPECT_FALSE(project_manager::ShouldConsumeUiInteractionEvent(EventType::WindowClose));
    EXPECT_FALSE(
        project_manager::ShouldConsumeUiInteractionEvent(EventType::WindowFramebufferResize));
    EXPECT_FALSE(
        project_manager::ShouldConsumeUiInteractionEvent(EventType::WindowDisplayScaleChanged));
    EXPECT_FALSE(project_manager::ShouldConsumeUiInteractionEvent(EventType::WindowMoved));
    EXPECT_FALSE(project_manager::ShouldConsumeUiInteractionEvent(EventType::WindowMinimized));
    EXPECT_FALSE(project_manager::ShouldConsumeUiInteractionEvent(EventType::WindowRestored));
    EXPECT_TRUE(project_manager::ShouldConsumeUiInteractionEvent(EventType::WindowPointerEnter));
    EXPECT_TRUE(project_manager::ShouldConsumeUiInteractionEvent(EventType::WindowPointerLeave));
}

} // namespace
