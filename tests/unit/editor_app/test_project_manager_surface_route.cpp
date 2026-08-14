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
    void RequestQuit() override { ++requestCount; }

    int requestCount = 0;
};

TEST(ProjectManagerWindowTransition, MinimizedWindowDefersSurfaceWork) {
    const duct::platform::WindowSizeConstraints constraints{
        .minimumWidth = 760,
        .minimumHeight = 624,
    };

    EXPECT_FALSE(detail::CanEnterProjectManagerSurfaceFrame(true, {1360, 980}, constraints));
}

TEST(ProjectManagerWindowTransition, TransientRestoreExtentDefersSurfaceDraw) {
    const duct::platform::WindowSizeConstraints constraints{
        .minimumWidth = 760,
        .minimumHeight = 624,
    };

    EXPECT_FALSE(detail::CanEnterProjectManagerSurfaceFrame(false, {160, 28}, constraints));
    EXPECT_TRUE(detail::CanEnterProjectManagerSurfaceFrame(false, {1360, 980}, constraints));
}

TEST(ProjectManagerSurfaceRoute, AcceptsStartupWithoutError) {
    auto route = ProjectManagerSurfaceRoute::CreatePreview(ProjectManagerPreviewScenario::Projects,
                                                           std::nullopt);

    EXPECT_TRUE(route.IsOk()) << route.GetError().Message();
}

TEST(ProjectManagerSurfaceRoute, AcceptsStartupErrorWithSummary) {
    auto route = ProjectManagerSurfaceRoute::CreatePreview(
        ProjectManagerPreviewScenario::Projects,
        ProjectManagerStartupError{
            .summary = "The project file could not be found.",
            .detail = R"(D:\Projects\Missing\project.toml)",
        });

    EXPECT_TRUE(route.IsOk()) << route.GetError().Message();
}

TEST(ProjectManagerSurfaceRoute, RejectsStartupErrorWithoutSummary) {
    auto route = ProjectManagerSurfaceRoute::CreatePreview(
        ProjectManagerPreviewScenario::Projects,
        ProjectManagerStartupError{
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
        ProjectManagerDraftFieldState expectedState;
        bool canCreate;
    };
    constexpr TestCase kCases[]{
        {.projectName = "Project",
         .expectedState = ProjectManagerDraftFieldState::Valid,
         .canCreate = true},
        {.projectName = "",
         .expectedState = ProjectManagerDraftFieldState::Missing,
         .canCreate = false},
        {.projectName = ".",
         .expectedState = ProjectManagerDraftFieldState::Invalid,
         .canCreate = false},
        {.projectName = "..",
         .expectedState = ProjectManagerDraftFieldState::Invalid,
         .canCreate = false},
        {.projectName = "Project ",
         .expectedState = ProjectManagerDraftFieldState::Invalid,
         .canCreate = false},
        {.projectName = "Project.",
         .expectedState = ProjectManagerDraftFieldState::Invalid,
         .canCreate = false},
        {.projectName = "CON",
         .expectedState = ProjectManagerDraftFieldState::Invalid,
         .canCreate = false},
    };

    for (const auto& testCase : kCases) {
        SCOPED_TRACE(testCase.projectName);
        auto projection = detail::BuildProjectManagerCreateDraftProjection(testCase.projectName,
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

    auto projection =
        detail::BuildProjectManagerCreateDraftProjection("Ocean", kParentLocation, true);

    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    const auto view = projection.Unwrap().View();
    EXPECT_EQ(view.displayPath, kExpectedDisplayPath);
    EXPECT_TRUE(view.canCreate);
    EXPECT_TRUE(IsProjectManagerCreateDraftReady(view, "Ocean", kParentLocation));
}

TEST(ProjectManagerSurfaceRoute, CreateDraftProjectionRespectsBaseCapabilityAndInvalidLocation) {
    auto unavailable = detail::BuildProjectManagerCreateDraftProjection("Ocean", "Projects", false);
    ASSERT_TRUE(unavailable.IsOk()) << unavailable.GetError().Message();
    EXPECT_EQ(unavailable.Unwrap().projectNameState, ProjectManagerDraftFieldState::Valid);
    EXPECT_EQ(unavailable.Unwrap().parentLocationState, ProjectManagerDraftFieldState::Valid);
    EXPECT_FALSE(unavailable.Unwrap().canCreate);

    const std::string invalidUtf8{"\xC3\x28", 2};
    auto invalidLocation =
        detail::BuildProjectManagerCreateDraftProjection("Ocean", invalidUtf8, true);
    ASSERT_TRUE(invalidLocation.IsOk()) << invalidLocation.GetError().Message();
    EXPECT_EQ(invalidLocation.Unwrap().parentLocationState, ProjectManagerDraftFieldState::Invalid);
    EXPECT_FALSE(invalidLocation.Unwrap().canCreate);
    EXPECT_TRUE(invalidLocation.Unwrap().displayPath.empty());
}

TEST(ProjectManagerSurfaceRoute, PreviewOwnsRequestedVisualTarget) {
    auto route = ProjectManagerSurfaceRoute::CreatePreview(
        ProjectManagerPreviewScenario::Settings, std::nullopt,
        ProjectManagerVisualTarget::SettingsLanguage);

    ASSERT_TRUE(route.IsOk()) << route.GetError().Message();
    ASSERT_TRUE(route.Unwrap().RequestedVisualTarget().has_value());
    EXPECT_EQ(*route.Unwrap().RequestedVisualTarget(),
              ProjectManagerVisualTarget::SettingsLanguage);
}

TEST(ProjectManagerSurfaceRoute, ProjectsOwnListScrollbarVisualTarget) {
    auto route = ProjectManagerSurfaceRoute::CreatePreview(
        ProjectManagerPreviewScenario::Projects, std::nullopt,
        ProjectManagerVisualTarget::ProjectListScrollbarThumb);

    ASSERT_TRUE(route.IsOk()) << route.GetError().Message();
    ASSERT_TRUE(route.Unwrap().RequestedVisualTarget().has_value());
    EXPECT_EQ(*route.Unwrap().RequestedVisualTarget(),
              ProjectManagerVisualTarget::ProjectListScrollbarThumb);
}

TEST(ProjectManagerSurfaceRoute, ChromeVisualTargetsFollowSubmittedHitTestSemantics) {
    EditorChromeController controller;
    auto tokens = controller.LayoutTokens();
    tokens.titleBarHeight = 64;
    tokens.buttonWidth = 46;
    ASSERT_TRUE(controller.SetLayoutTokens(tokens).IsOk());
    auto strip = duct::editor_widgets::DuctWindowChromeButtonStrip(
        duct::editor_widgets::DuctWindowChromeButtonStripDesc{
            .logicalWidth = 1360,
            .titleBarHeight = tokens.titleBarHeight,
            .buttonWidth = tokens.buttonWidth,
        });
    ASSERT_TRUE(strip.IsOk()) << strip.GetError().Message();
    auto provider = controller.BuildHitTestProvider(1360, strip.Unwrap());
    ASSERT_TRUE(provider.IsOk()) << provider.GetError().Message();

    for (const auto target : {
             ProjectManagerVisualTarget::ChromeMinimize,
             ProjectManagerVisualTarget::ChromeMaximize,
             ProjectManagerVisualTarget::ChromeClose,
         }) {
        auto snapshot = detail::CaptureProjectManagerChromeVisualTarget(target, strip.Unwrap(),
                                                                        provider.Unwrap());
        ASSERT_TRUE(snapshot.IsOk())
            << ProjectManagerVisualTargetId(target) << ": " << snapshot.GetError().Message();
        EXPECT_EQ(snapshot.Unwrap().target, target);
        EXPECT_EQ(snapshot.Unwrap().kind, ProjectManagerVisualTargetGeometryKind::WindowHitTest);
        EXPECT_GE(snapshot.Unwrap().clientRect.min.x, 0.0F);
        EXPECT_GT(snapshot.Unwrap().clientRect.max.x, snapshot.Unwrap().clientRect.min.x);
        EXPECT_LE(snapshot.Unwrap().clientRect.max.x, 1360.0F);
    }
}

TEST(ProjectManagerSurfaceRoute, RejectsVisualTargetForIncompatibleScenario) {
    auto route = ProjectManagerSurfaceRoute::CreatePreview(
        ProjectManagerPreviewScenario::Projects, std::nullopt,
        ProjectManagerVisualTarget::SettingsLanguage);

    ASSERT_TRUE(route.IsErr());
    EXPECT_EQ(route.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceRoute, FormalRouteRejectsEmptyIndexPath) {
    ProjectManagerLaunchRequestSink launchSink;
    auto route = ProjectManagerSurfaceRoute::CreateFormal({}, launchSink, std::nullopt);

    ASSERT_TRUE(route.IsErr());
    EXPECT_EQ(route.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(ProjectManagerSurfaceRoute, FormalRouteAcceptsMissingIndexAsEmptyProductState) {
    auto temp = duct::tests::TempDir::Create("project_manager_formal_route_empty").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;

    auto route = ProjectManagerSurfaceRoute::CreateFormal(temp.Path() / "recent_projects.toml",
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

    auto route = ProjectManagerSurfaceRoute::CreateFormal(temp.Path() / "recent_projects.toml",
                                                          launchSink, std::nullopt);

    ASSERT_TRUE(route.IsErr());
    EXPECT_EQ(route.GetError().Code(), duct::ErrorCode::InvalidState);
}

TEST(ProjectManagerSurfaceRoute, FormalRouteRejectsRecoveryWithoutStartupError) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_formal_route_recovery_guard").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;

    auto route = ProjectManagerSurfaceRoute::CreateFormal(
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
    ProjectManagerSurfaceState state;
    state.selectedIndex = 0;
    const std::vector<ProjectManagerProjectView> projects = {
        ProjectManagerProjectView{.stableId = "project-b"},
        ProjectManagerProjectView{.stableId = "project-a"},
    };

    detail::RemapProjectManagerSelection(state, projects, "project-a");

    EXPECT_EQ(state.selectedIndex, 1);
}

TEST(ProjectManagerSurfaceRoute, RemovedSelectionFallsBackToFirstOrEmpty) {
    ProjectManagerSurfaceState state;
    state.selectedIndex = 1;
    const std::vector<ProjectManagerProjectView> projects = {
        ProjectManagerProjectView{.stableId = "project-b"},
    };

    detail::RemapProjectManagerSelection(state, projects, "removed-project");
    EXPECT_EQ(state.selectedIndex, 0);

    detail::RemapProjectManagerSelection(state, {}, "project-b");
    EXPECT_EQ(state.selectedIndex, -1);
}

TEST(ProjectManagerSurfaceRoute, LocationEffectCopiesOwnedPathWithoutTruncation) {
    ProjectManagerSurfaceState state;
    const auto effect = ProjectManagerLocationSelected{
        .target = ProjectManagerBrowseTarget::NewProjectLocation,
        .path = "D:/Projects/Selected",
    };

    auto applied = detail::ApplyProjectManagerLocationSelection(state, effect);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_EQ(state.newProjectLocation, "D:/Projects/Selected");
}

TEST(ProjectManagerSurfaceRoute, LocationEffectPreservesLongUnicodePathWithoutCapacityLimit) {
    ProjectManagerSurfaceState state;
    const std::string pathText =
        "D:/Projects/\xE9\xA1\xB9\xE7\x9B\xAE/\xF0\x9F\x98\x80/" + std::string(300, 'x');
    auto path = duct::io::PathFromUtf8(pathText);
    ASSERT_TRUE(path.IsOk()) << path.GetError().Message();
    const auto effect = ProjectManagerLocationSelected{
        .target = ProjectManagerBrowseTarget::DefaultLocation,
        .path = std::move(path).Unwrap(),
    };

    auto applied = detail::ApplyProjectManagerLocationSelection(state, effect);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_EQ(state.settingsProjectLocation, pathText);
}

TEST(ProjectManagerSurfaceRoute, NewOperationFeedbackRequestsOneScrollReset) {
    ProjectManagerSurfaceState state;

    detail::SyncProjectManagerOperationFeedbackPresentation(state, true);
    EXPECT_TRUE(state.operationFeedbackOpen);
    EXPECT_TRUE(state.operationFeedbackDetailScrollResetPending);

    state.operationFeedbackDetailScrollResetPending = false;
    detail::SyncProjectManagerOperationFeedbackPresentation(state, true);
    EXPECT_TRUE(state.operationFeedbackOpen);
    EXPECT_FALSE(state.operationFeedbackDetailScrollResetPending);

    detail::SyncProjectManagerOperationFeedbackPresentation(state, false);
    EXPECT_FALSE(state.operationFeedbackOpen);
    EXPECT_FALSE(state.operationFeedbackDetailScrollResetPending);
}

TEST(ProjectManagerSurfaceRoute, FinalizedDismissClearsFeedbackOwnerAndPresentationState) {
    auto temp = duct::tests::TempDir::Create("project_manager_route_dismiss_feedback").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;
    auto session =
        ProjectManagerProductSession::Create(temp.Path() / "recent_projects.toml").Unwrap();
    session.RecordOperationFailure("Open Project Failed",
                                   duct::Error{duct::ErrorCode::FileNotFound,
                                               "Project path does not exist",
                                               duct::ErrorSubsystem::Editor});
    ProjectManagerSurfaceState state;
    detail::SyncProjectManagerOperationFeedbackPresentation(state, true);
    duct::app::EngineContext engine;
    std::vector<ProjectManagerExternalIntent> actions;
    actions.emplace_back(ProjectManagerDismissOperationFeedback{});

    auto committed = detail::CommitProjectManagerProductActions(state, session, launchSink,
                                                                std::move(actions), engine);

    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_FALSE(session.OperationFeedbackView().has_value());
    EXPECT_FALSE(state.operationFeedbackOpen);
    EXPECT_FALSE(state.operationFeedbackDetailScrollResetPending);
}

TEST(ProjectManagerSurfaceRoute, FinalizedEmptyActionFrameCommitsExactlyOnce) {
    auto temp = duct::tests::TempDir::Create("project_manager_route_action_commit").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;
    auto route = ProjectManagerSurfaceRoute::CreateFormal(temp.Path() / "recent_projects.toml",
                                                          launchSink, std::nullopt)
                     .Unwrap();
    duct::app::EngineContext engine;
    EditorSettingsSession settings;

    ASSERT_TRUE(route.BeginActionFrame().IsOk());
    ASSERT_TRUE(route.FinalizeActionFrame().IsOk());
    EXPECT_TRUE(route.CommitFinalizedFrameActions(engine, settings).IsOk());
    EXPECT_TRUE(route.CommitFinalizedFrameActions(engine, settings).IsErr());
}

TEST(ProjectManagerSurfaceRoute, AbortedActionFrameCannotCommit) {
    auto temp = duct::tests::TempDir::Create("project_manager_route_action_abort").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;
    auto route = ProjectManagerSurfaceRoute::CreateFormal(temp.Path() / "recent_projects.toml",
                                                          launchSink, std::nullopt)
                     .Unwrap();
    duct::app::EngineContext engine;
    EditorSettingsSession settings;

    ASSERT_TRUE(route.BeginActionFrame().IsOk());
    ASSERT_TRUE(route.AbortActionFrame().IsOk());
    EXPECT_TRUE(route.CommitFinalizedFrameActions(engine, settings).IsErr());
}

TEST(ProjectManagerSurfaceRoute, WorkspaceLaunchRequestsQuitAndStopsRemainingActions) {
    auto temp = duct::tests::TempDir::Create("project_manager_route_workspace_launch").Unwrap();
    ProjectManagerLaunchRequestSink launchSink;
    auto session =
        ProjectManagerProductSession::Create(temp.Path() / "recent_projects.toml").Unwrap();
    ProjectManagerSurfaceState state;
    RecordingApplicationControl applicationControl;
    duct::app::EngineContext engine{.applicationControl = &applicationControl};
    std::vector<ProjectManagerExternalIntent> actions;
    actions.emplace_back(ProjectManagerCreateProject{
        .templateId = "empty-project",
        .projectName = "FirstProject",
        .parentLocation = temp.Path().string(),
    });
    actions.emplace_back(ProjectManagerCreateProject{
        .templateId = "empty-project",
        .projectName = "MustNotRun",
        .parentLocation = temp.Path().string(),
    });

    auto committed = detail::CommitProjectManagerProductActions(state, session, launchSink,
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
        ProjectManagerProductSession::Create(temp.Path() / "recent_projects.toml").Unwrap();
    ProjectManagerSurfaceState state;
    duct::app::EngineContext engine;
    std::vector<ProjectManagerExternalIntent> actions;
    actions.emplace_back(ProjectManagerCreateProject{
        .templateId = "empty-project",
        .projectName = "MustNotExist",
        .parentLocation = temp.Path().string(),
    });

    auto committed = detail::CommitProjectManagerProductActions(state, session, launchSink,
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
        ProjectManagerProductSession::Create(temp.Path() / "recent_projects.toml").Unwrap();
    ProjectManagerSurfaceState state;
    RecordingApplicationControl applicationControl;
    duct::app::EngineContext engine{.applicationControl = &applicationControl};
    std::vector<ProjectManagerExternalIntent> actions;
    actions.emplace_back(ProjectManagerCreateProject{
        .templateId = "empty-project",
        .projectName = "MustNotExist",
        .parentLocation = temp.Path().string(),
    });

    auto committed = detail::CommitProjectManagerProductActions(state, session, launchSink,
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
    detail::ProjectManagerNativeDialogCloseGuard closeGuard;

    EXPECT_EQ(closeGuard.OnCloseRequested(true), duct::app::CloseDecision::Defer);
    EXPECT_FALSE(closeGuard.TakeDeferredQuitRequest(true));
    EXPECT_TRUE(closeGuard.TakeDeferredQuitRequest(false));
    EXPECT_FALSE(closeGuard.TakeDeferredQuitRequest(false));
}

TEST(ProjectManagerSurfaceRoute, PendingNativeDialogConsumesInputButPassesWindowLifecycleEvents) {
    using duct::platform::EventType;

    EXPECT_TRUE(detail::ShouldConsumeUiInteractionEvent(EventType::KeyDown));
    EXPECT_TRUE(detail::ShouldConsumeUiInteractionEvent(EventType::MouseButtonDown));
    EXPECT_FALSE(detail::ShouldConsumeUiInteractionEvent(EventType::Quit));
    EXPECT_FALSE(detail::ShouldConsumeUiInteractionEvent(EventType::WindowClose));
    EXPECT_FALSE(detail::ShouldConsumeUiInteractionEvent(EventType::WindowFramebufferResize));
    EXPECT_FALSE(detail::ShouldConsumeUiInteractionEvent(EventType::WindowDisplayScaleChanged));
    EXPECT_FALSE(detail::ShouldConsumeUiInteractionEvent(EventType::WindowMoved));
    EXPECT_FALSE(detail::ShouldConsumeUiInteractionEvent(EventType::WindowMinimized));
    EXPECT_FALSE(detail::ShouldConsumeUiInteractionEvent(EventType::WindowRestored));
    EXPECT_TRUE(detail::ShouldConsumeUiInteractionEvent(EventType::WindowPointerEnter));
    EXPECT_TRUE(detail::ShouldConsumeUiInteractionEvent(EventType::WindowPointerLeave));
}

} // namespace
