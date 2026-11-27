#include "editor-app/app/bootstrap/editor_app.h"
#include "editor-app/app/manager/project_manager/product/project_manager_product_session.h"

#include "engine/core/core.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"
#include "engine/core/log/log_sinks.h"
#include "engine/jobs/job_system.h"
#include "engine/tools/editor_project/project_index.h"
#include "engine/tools/editor_project/project_template.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

class LogSessionGuard {
  public:
    LogSessionGuard() { (void)duct::log::Shutdown(); }
    ~LogSessionGuard() { (void)duct::log::Shutdown(); }

    LogSessionGuard(const LogSessionGuard&) = delete;
    auto operator=(const LogSessionGuard&) -> LogSessionGuard& = delete;
};

class CapturingLogSink final : public duct::log::Sink {
  public:
    auto Write(const duct::log::Entry& entry) -> duct::Result<void> override {
        entries.push_back(duct::log::OwnedEntry::From(entry));
        return duct::Result<void>::Ok();
    }

    auto Flush() -> duct::Result<void> override { return duct::Result<void>::Ok(); }

    std::vector<duct::log::OwnedEntry> entries;
};

class RecordingWorkspaceTransition final
    : public duct::editor::project_manager::IWorkspaceTransition {
  public:
    [[nodiscard]] auto RequestWorkspace(duct::editor::ProjectManagerWorkspaceLaunchRequest request)
        -> duct::Result<void> override {
        requests.push_back(std::move(request));
        return duct::Result<void>::Ok();
    }

    std::vector<duct::editor::ProjectManagerWorkspaceLaunchRequest> requests;
};

[[nodiscard]] auto WorkspaceTransitionContext(RecordingWorkspaceTransition& transition)
    -> duct::editor::project_manager::ActionContext {
    return duct::editor::project_manager::ActionContext{
        .ownerWindow = nullptr,
        .workspaceTransition = &transition,
        .defaultLocation = {},
        .newProjectLocation = {},
    };
}

auto CreateIndexedProject(duct::tests::TempDir& temp, const std::filesystem::path& indexPath)
    -> duct::config::Project {
    auto created =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = "IndexedProject",
            .targetParentDir = temp.Path(),
        });
    EXPECT_TRUE(created.IsOk()) << created.GetError().Message();
    auto project = created.Unwrap();
    duct::editor_project::ProjectIndex index;
    index.entries.push_back(duct::editor_project::ProjectIndexEntry{
        .projectId = project.id,
        .displayName = project.name,
        .projectFilePath = project.projectPath,
        .projectRootPath = project.projectRoot,
        .engineVersion = duct::core::VersionString(),
    });
    EXPECT_TRUE(duct::editor_project::SaveProjectIndexAtomic(index, indexPath).IsOk());
    return project;
}

void CompleteQueuedProjectScan(duct::editor::project_manager::ProductSession& session) {
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.singleThread = true}).IsOk());
    auto started = session.AdvanceProjectScan(jobs);
    ASSERT_TRUE(started.IsOk()) << started.GetError().Message();
    auto completed = session.AdvanceProjectScan(jobs);
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

} // namespace

TEST(ProjectManagerProductSession, CorruptIndexExposesRecoveryWithoutWritableActions) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_corrupt").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    std::ofstream out(indexPath, std::ios::binary | std::ios::trunc);
    out << "not a project index";
    out.close();

    auto session = duct::editor::project_manager::ProductSession::Create(indexPath);

    ASSERT_TRUE(session.IsOk()) << session.GetError().Message();
    EXPECT_EQ(session.Unwrap().IndexState(), duct::editor::project_manager::IndexState::IndexError);
    const auto feedback = session.Unwrap().OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Recent Projects List Is Unavailable");
    EXPECT_EQ(feedback->summary, "Duct couldn't read the recent projects list.");
    EXPECT_EQ(feedback->recovery,
              duct::editor::project_manager::RecoveryAction::ResetRecentProjects);
    EXPECT_FALSE(feedback->summary.empty());
    EXPECT_NE(feedback->detail.find(indexPath.string()), std::string_view::npos);
    const auto content = session.Unwrap().ContentView();
    EXPECT_FALSE(content.capabilities.newProject);
    EXPECT_FALSE(content.capabilities.importProject);
    EXPECT_FALSE(content.capabilities.scanFolder);
}

TEST(ProjectManagerProductSession, ResetRecentIndexRepairsCorruptIndexAndRebuildsContent) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_reset").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    std::ofstream out(indexPath, std::ios::binary | std::ios::trunc);
    out << "not a project index";
    out.close();
    auto session = duct::editor::project_manager::ProductSession::Create(indexPath).Unwrap();

    auto effect =
        session.HandleFinalizedIntent(duct::editor::project_manager::RequestResetRecentIndex{},
                                      duct::editor::project_manager::ActionContext{});

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::project_manager::ContentChanged>(effect.Unwrap()));
    EXPECT_EQ(session.IndexState(), duct::editor::project_manager::IndexState::ReadyEmpty);
    EXPECT_TRUE(session.ContentView().projects.empty());
    EXPECT_FALSE(session.OperationFeedbackView().has_value());
}

TEST(ProjectManagerProductSession, RemoveRecentUsesStableProjectIdAndRebuildsContent) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_remove").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    const auto project = CreateIndexedProject(temp, indexPath);
    auto session = duct::editor::project_manager::ProductSession::Create(indexPath).Unwrap();
    ASSERT_EQ(session.ContentView().projects.size(), 1U);

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::RemoveProject{
            .projectId = duct::core::FormatGuid(project.id),
        },
        duct::editor::project_manager::ActionContext{});

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::project_manager::ContentChanged>(effect.Unwrap()));
    EXPECT_TRUE(session.ContentView().projects.empty());
}

TEST(ProjectManagerProductSession, OpenStagesOwnedWorkspaceLaunch) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_open").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    const auto project = CreateIndexedProject(temp, indexPath);
    auto session = duct::editor::project_manager::ProductSession::Create(indexPath).Unwrap();
    RecordingWorkspaceTransition transition;

    EXPECT_TRUE(session.ContentView().capabilities.openProject);
    EXPECT_TRUE(session.ContentView().capabilities.createProject);

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::OpenProject{
            .projectId = duct::core::FormatGuid(project.id),
        },
        WorkspaceTransitionContext(transition));

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<duct::editor::project_manager::WorkspaceLaunchRequested>(
        effect.Unwrap()));
    ASSERT_EQ(transition.requests.size(), 1U);
    EXPECT_EQ(transition.requests.front().projectId, project.id);
    EXPECT_EQ(transition.requests.front().canonicalProjectPath, project.projectPath);
    EXPECT_EQ(transition.requests.front().origin,
              duct::editor::ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen);
}

TEST(ProjectManagerProductSession, DialogBeginDecisionRejectsConcurrentRequest) {
    EXPECT_EQ(duct::editor::project_manager::DecideDialogBegin(false),
              duct::editor::project_manager::DialogBeginDecision::Start);
    EXPECT_EQ(duct::editor::project_manager::DecideDialogBegin(true),
              duct::editor::project_manager::DialogBeginDecision::Busy);
}

TEST(ProjectManagerProductSession, PendingAndCancelledDialogResultsDoNotMutateSession) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_dialog_cancel").Unwrap();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto pending = session.HandleDialogResult(
        duct::editor::project_manager::PendingDialogKind::BrowseDefaultLocation,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Pending,
            .path = std::nullopt,
        });
    ASSERT_TRUE(pending.IsOk()) << pending.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(pending.Unwrap()));

    auto cancelled = session.HandleDialogResult(
        duct::editor::project_manager::PendingDialogKind::BrowseDefaultLocation,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Completed,
            .path = std::nullopt,
        });
    ASSERT_TRUE(cancelled.IsOk()) << cancelled.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(cancelled.Unwrap()));
    EXPECT_TRUE(session.ContentView().projects.empty());
    EXPECT_FALSE(session.OperationFeedbackView().has_value());
}

TEST(ProjectManagerProductSession, BrowseDialogReturnsOwnedLocationEffect) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_browse").Unwrap();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    const auto selected = temp.Path() / "Selected";

    auto effect = session.HandleDialogResult(
        duct::editor::project_manager::PendingDialogKind::BrowseNewProjectLocation,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Completed,
            .path = selected,
        });

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    ASSERT_TRUE(
        std::holds_alternative<duct::editor::project_manager::LocationSelected>(effect.Unwrap()));
    const auto& location =
        std::get<duct::editor::project_manager::LocationSelected>(effect.Unwrap());
    EXPECT_EQ(location.target, duct::editor::project_manager::BrowseTarget::NewProjectLocation);
    EXPECT_EQ(location.path, selected);
}

TEST(ProjectManagerProductSession, ImportDialogCompletionRebuildsContentWithoutSuccessModal) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_import").Unwrap();
    auto created =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = "ImportedProject",
            .targetParentDir = temp.Path(),
        });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto effect = session.HandleDialogResult(
        duct::editor::project_manager::PendingDialogKind::ImportProject,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Completed,
            .path = created.Unwrap().projectPath,
        });

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::project_manager::ContentChanged>(effect.Unwrap()));
    ASSERT_EQ(session.ContentView().projects.size(), 1U);
    EXPECT_EQ(session.ContentView().projects.front().stableId,
              duct::core::FormatGuid(created.Unwrap().id));
    EXPECT_FALSE(session.OperationFeedbackView().has_value());
}

TEST(ProjectManagerProductSession, ImportIndexSaveWarningRemainsVisible) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_import_warning").Unwrap();
    auto created =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = "ImportedProject",
            .targetParentDir = temp.Path(),
        });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto indexDirectory = temp.Path() / "index";
    const auto indexPath = indexDirectory / "recent_projects.toml";
    std::filesystem::create_directories(indexDirectory);
    auto session = duct::editor::project_manager::ProductSession::Create(indexPath).Unwrap();
    std::filesystem::remove_all(indexDirectory);
    std::ofstream blocker(indexDirectory, std::ios::binary | std::ios::trunc);
    blocker << "blocks index directory recreation";
    blocker.close();

    auto effect = session.HandleDialogResult(
        duct::editor::project_manager::PendingDialogKind::ImportProject,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Completed,
            .path = created.Unwrap().projectPath,
        });

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(session.ContentView().projects.empty());
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Project Was Not Added to Recent Projects");
    EXPECT_NE(feedback->summary.find("valid"), std::string_view::npos);
    EXPECT_FALSE(feedback->detail.empty());
}

TEST(ProjectManagerProductSession, ScanDialogCompletionReportsPartialDiagnostics) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_scan").Unwrap();
    auto created =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = "ScannedProject",
            .targetParentDir = temp.Path(),
        });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    for (int i = 0; i < 103; ++i) {
        std::ofstream(temp.Subpath("Broken" + std::to_string(i) + ".ductproj"))
            << "[project]\nversion = 1\n";
    }
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto effect = session.HandleDialogResult(
        duct::editor::project_manager::PendingDialogKind::ScanFolder,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Completed,
            .path = temp.Path(),
        });

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::project_manager::ContentChanged>(effect.Unwrap()));
    EXPECT_TRUE(session.ContentView().scanInProgress);
    CompleteQueuedProjectScan(session);
    ASSERT_EQ(session.ContentView().projects.size(), 1U);
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Folder Scan Completed with Issues");
    EXPECT_NE(feedback->summary.find("1 imported"), std::string_view::npos);
    EXPECT_NE(feedback->summary.find("103 failed"), std::string_view::npos);
    EXPECT_NE(feedback->detail.find("Broken"), std::string_view::npos);
    EXPECT_NE(feedback->detail.find("3 additional diagnostics omitted."), std::string_view::npos);
}

TEST(ProjectManagerProductSession, SuccessfulScanUsesStatusSummaryWithoutModal) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_scan_success").Unwrap();
    auto created =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = "ScannedProject",
            .targetParentDir = temp.Path(),
        });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto effect = session.HandleDialogResult(
        duct::editor::project_manager::PendingDialogKind::ScanFolder,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Completed,
            .path = temp.Path(),
        });

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::project_manager::ContentChanged>(effect.Unwrap()));
    EXPECT_TRUE(session.ContentView().scanInProgress);
    CompleteQueuedProjectScan(session);
    ASSERT_EQ(session.ContentView().projects.size(), 1U);
    EXPECT_FALSE(session.OperationFeedbackView().has_value());
    EXPECT_NE(session.ContentView().summary.lastScanText.find("1 imported"),
              std::string_view::npos);
}

TEST(ProjectManagerProductSession, CancelledQueuedScanNeverStartsOrMutatesIndex) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_scan_cancel").Unwrap();
    auto created =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = "ShouldNotImport",
            .targetParentDir = temp.Path(),
        });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    ASSERT_TRUE(session
                    .HandleDialogResult(
                        duct::editor::project_manager::PendingDialogKind::ScanFolder,
                        duct::platform::NativeDialogOperationResult{
                            .status = duct::platform::NativeDialogOperationStatus::Completed,
                            .path = temp.Path(),
                        })
                    .IsOk());

    auto cancelled =
        session.HandleFinalizedIntent(duct::editor::project_manager::RequestCancelScan{},
                                      duct::editor::project_manager::ActionContext{});

    ASSERT_TRUE(cancelled.IsOk()) << cancelled.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::project_manager::ContentChanged>(cancelled.Unwrap()));
    EXPECT_FALSE(session.ContentView().scanInProgress);
    EXPECT_NE(session.ContentView().summary.lastScanText.find("cancelled"), std::string_view::npos);
    CompleteQueuedProjectScan(session);
    EXPECT_TRUE(session.ContentView().projects.empty());
    EXPECT_FALSE(std::filesystem::exists(temp.Path() / "recent_projects.toml"));
}

TEST(ProjectManagerProductSession, NewQueuedScanSupersedesPreviousFolderSelection) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_scan_supersede").Unwrap();
    const auto firstRoot = temp.Path() / "first";
    const auto secondRoot = temp.Path() / "second";
    std::filesystem::create_directories(firstRoot);
    std::filesystem::create_directories(secondRoot);
    auto first =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = "FirstProject",
            .targetParentDir = firstRoot,
        });
    auto second =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = "SecondProject",
            .targetParentDir = secondRoot,
        });
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    ASSERT_TRUE(session
                    .HandleDialogResult(
                        duct::editor::project_manager::PendingDialogKind::ScanFolder,
                        duct::platform::NativeDialogOperationResult{
                            .status = duct::platform::NativeDialogOperationStatus::Completed,
                            .path = firstRoot,
                        })
                    .IsOk());
    ASSERT_TRUE(session
                    .HandleDialogResult(
                        duct::editor::project_manager::PendingDialogKind::ScanFolder,
                        duct::platform::NativeDialogOperationResult{
                            .status = duct::platform::NativeDialogOperationStatus::Completed,
                            .path = secondRoot,
                        })
                    .IsOk());

    CompleteQueuedProjectScan(session);

    ASSERT_EQ(session.ContentView().projects.size(), 1U);
    EXPECT_EQ(session.ContentView().projects.front().stableId,
              duct::core::FormatGuid(second.Unwrap().id));
}

TEST(ProjectManagerProductSession, CompletedStaleGenerationNeverCommitsBeforeLatestScan) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_scan_stale").Unwrap();
    const auto firstRoot = temp.Path() / "first";
    const auto secondRoot = temp.Path() / "second";
    std::filesystem::create_directories(firstRoot);
    std::filesystem::create_directories(secondRoot);
    auto first =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = "StaleProject",
            .targetParentDir = firstRoot,
        });
    auto second =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = "LatestProject",
            .targetParentDir = secondRoot,
        });
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    auto session = duct::editor::project_manager::ProductSession::Create(indexPath).Unwrap();
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.singleThread = true}).IsOk());

    ASSERT_TRUE(session
                    .HandleDialogResult(
                        duct::editor::project_manager::PendingDialogKind::ScanFolder,
                        duct::platform::NativeDialogOperationResult{
                            .status = duct::platform::NativeDialogOperationStatus::Completed,
                            .path = firstRoot,
                        })
                    .IsOk());
    ASSERT_TRUE(session.AdvanceProjectScan(jobs).IsOk());
    ASSERT_TRUE(session
                    .HandleDialogResult(
                        duct::editor::project_manager::PendingDialogKind::ScanFolder,
                        duct::platform::NativeDialogOperationResult{
                            .status = duct::platform::NativeDialogOperationStatus::Completed,
                            .path = secondRoot,
                        })
                    .IsOk());

    ASSERT_TRUE(session.AdvanceProjectScan(jobs).IsOk());
    EXPECT_TRUE(session.ContentView().projects.empty());
    EXPECT_FALSE(std::filesystem::exists(indexPath));

    ASSERT_TRUE(session.AdvanceProjectScan(jobs).IsOk());
    ASSERT_EQ(session.ContentView().projects.size(), 1U);
    EXPECT_EQ(session.ContentView().projects.front().stableId,
              duct::core::FormatGuid(second.Unwrap().id));
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ProjectManagerProductSession, ForgedRevealIntentProducesVisibleFailure) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_reveal_invalid").Unwrap();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::OpenProjectFolder{.projectId = "not-a-project-id"},
        duct::editor::project_manager::ActionContext{});

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(effect.Unwrap()));
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Reveal Project Folder Failed");
}

TEST(ProjectManagerProductSession, OperationFailureSeparatesUserDetailFromSourceDiagnostics) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_error_detail").Unwrap();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    duct::Error related{
        duct::ErrorCode::PermissionDenied,
        "Access is denied.",
        duct::ErrorSubsystem::IO,
        duct::NativeErrorCode{.domain = duct::NativeErrorDomain::Win32, .value = 5},
    };
    auto error = duct::Error{duct::ErrorCode::InvalidData, "Could not update the project location.",
                             duct::ErrorSubsystem::Editor}
                     .WithContext("ProjectManagerSurfaceRoute::ApplyLocation")
                     .WithRelated(std::move(related));

    session.RecordOperationFailure("Project Location Not Updated", error);

    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->summary, "Could not update the project location.");
    EXPECT_EQ(feedback->detail, "[Editor/InvalidData] Could not update the project location.\n"
                                "  related:\n"
                                "    [IO/PermissionDenied] Access is denied. [native=Win32:5]");
    EXPECT_EQ(feedback->detail.find(".cpp:"), std::string_view::npos);
    EXPECT_EQ(feedback->detail.find("ProjectManagerSurfaceRoute::ApplyLocation"),
              std::string_view::npos);
    EXPECT_EQ(feedback->detail.find(" @ "), std::string_view::npos);
}

TEST(ProjectManagerProductSession, OperationFailureWritesFullSourceDiagnosticToLog) {
    const LogSessionGuard logSession;
    ASSERT_TRUE(duct::log::Init({.enableConsoleSink = false,
                                 .enableFileSink = false,
                                 .filePath = "",
                                 .truncateFile = false})
                    .IsOk());
    duct::log::SetLevel(duct::log::Level::Verbose);
    auto sink = std::make_unique<CapturingLogSink>();
    const auto* capture = sink.get();
    ASSERT_TRUE(duct::log::AddSink(std::move(sink)).IsOk());
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_error_log").Unwrap();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    auto error = duct::Error{duct::ErrorCode::InvalidData, "Could not update the project location.",
                             duct::ErrorSubsystem::Editor}
                     .WithContext("ProjectManagerSurfaceRoute::ApplyLocation");

    session.RecordOperationFailure("Project Location Not Updated", error);
    ASSERT_TRUE(duct::log::Flush().IsOk());

    ASSERT_EQ(capture->entries.size(), 1U);
    EXPECT_EQ(capture->entries.front().level, duct::log::Level::Error);
    EXPECT_EQ(capture->entries.front().category, "ProjectManager");
    EXPECT_EQ(capture->entries.front().message.find(".cpp:"), std::string::npos);
    EXPECT_NE(capture->entries.front().detail.find("test_project_manager_product_session.cpp:"),
              std::string::npos);
    EXPECT_NE(capture->entries.front().message.find("ProjectManagerSurfaceRoute::ApplyLocation"),
              std::string::npos);
    EXPECT_NE(capture->entries.front().detail.find("ProjectManagerSurfaceRoute::ApplyLocation"),
              std::string::npos);
}

TEST(ProjectManagerProductSession, CorruptIndexRejectsForgedImportBeforeDialogStart) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_import_guard").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    constexpr std::string_view kCorruptIndex = "not a project index\n";
    std::ofstream out(indexPath, std::ios::binary | std::ios::trunc);
    out << kCorruptIndex;
    out.close();
    auto session = duct::editor::project_manager::ProductSession::Create(indexPath).Unwrap();

    auto effect =
        session.HandleFinalizedIntent(duct::editor::project_manager::RequestImportProject{},
                                      duct::editor::project_manager::ActionContext{});

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_FALSE(session.HasPendingNativeDialog());
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Reset Recent List Required");
    std::ifstream input(indexPath, std::ios::binary);
    const std::string persisted((std::istreambuf_iterator<char>(input)),
                                std::istreambuf_iterator<char>());
    EXPECT_EQ(persisted, kCorruptIndex);
}

TEST(ProjectManagerProductSession, MissingOpenUpdatesRecentStateWithoutLaunch) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_open_missing").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    const auto project = CreateIndexedProject(temp, indexPath);
    auto session = duct::editor::project_manager::ProductSession::Create(indexPath).Unwrap();
    RecordingWorkspaceTransition transition;
    ASSERT_TRUE(std::filesystem::remove(project.projectPath));

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::OpenProject{
            .projectId = duct::core::FormatGuid(project.id),
        },
        WorkspaceTransitionContext(transition));

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::project_manager::ContentChanged>(effect.Unwrap()));
    ASSERT_EQ(session.ContentView().projects.size(), 1U);
    EXPECT_TRUE(session.ContentView().projects.front().missingPath);
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Open Project Failed");
    EXPECT_TRUE(transition.requests.empty());
}

TEST(ProjectManagerProductSession, StartupRecoveryMarksMissingBeforeFirstContentView) {
    auto temp = duct::tests::TempDir::Create("project_manager_startup_recovery_missing").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    const auto project = CreateIndexedProject(temp, indexPath);
    ASSERT_TRUE(std::filesystem::remove(project.projectPath));

    auto session = duct::editor::project_manager::ProductSession::Create(
        indexPath,
        duct::editor::ProjectManagerWorkspaceLaunchRecovery{
            .projectId = project.id,
            .origin = duct::editor::ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen,
            .failure = duct::Error(duct::ErrorCode::FileNotFound,
                                   "Project disappeared during workspace handoff",
                                   duct::ErrorSubsystem::Core),
        });

    ASSERT_TRUE(session.IsOk()) << session.GetError().Message();
    const auto content = session.Unwrap().ContentView();
    ASSERT_EQ(content.projects.size(), 1U);
    EXPECT_TRUE(content.projects.front().missingPath);
    auto persisted = duct::editor_project::LoadProjectIndex(indexPath);
    ASSERT_TRUE(persisted.IsOk()) << persisted.GetError().Message();
    ASSERT_EQ(persisted.Unwrap().entries.size(), 1U);
    EXPECT_EQ(persisted.Unwrap().entries.front().projectId, project.id);
    EXPECT_EQ(persisted.Unwrap().entries.front().state,
              duct::editor_project::ProjectIndexEntryState::Missing);
}

TEST(ProjectManagerWorkspaceLaunchRecovery, IndexSaveFailureRemainsRelatedToHandoffFailure) {
    auto temp = duct::tests::TempDir::Create("project_manager_recovery_related_error").Unwrap();
    const auto indexDirectory = temp.Path() / "index";
    const auto indexPath = indexDirectory / "recent_projects.toml";
    ASSERT_TRUE(std::filesystem::create_directories(indexDirectory));
    const auto project = CreateIndexedProject(temp, indexPath);
    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath}).IsOk());
    ASSERT_TRUE(std::filesystem::remove_all(indexDirectory) > 0);
    std::ofstream blocker(indexDirectory, std::ios::binary | std::ios::trunc);
    blocker << "blocks index directory recreation";
    blocker.close();

    auto result = duct::editor::project_manager::ApplyProjectManagerWorkspaceLaunchRecovery(
        controller,
        duct::editor::ProjectManagerWorkspaceLaunchRecovery{
            .projectId = project.id,
            .origin = duct::editor::ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen,
            .failure = duct::Error(duct::ErrorCode::FileNotFound,
                                   "Project disappeared during workspace handoff",
                                   duct::ErrorSubsystem::Core),
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileNotFound);
    ASSERT_EQ(result.GetError().RelatedErrors().size(), 1U);
    EXPECT_NE(result.GetError().RelatedErrors().front().Message().find(
                  "Recent project state update failed"),
              std::string_view::npos);
}

TEST(ProjectManagerProductSession, EmptyProjectCreateStagesWorkspaceLaunch) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_create").Unwrap();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    RecordingWorkspaceTransition transition;

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::CreateProject{
            .templateId = "empty-project",
            .projectName = "CreatedViaManager",
            .parentLocation = temp.Path().string(),
        },
        WorkspaceTransitionContext(transition));

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<duct::editor::project_manager::WorkspaceLaunchRequested>(
        effect.Unwrap()));
    ASSERT_EQ(transition.requests.size(), 1U);
    const auto& request = transition.requests.front();
    EXPECT_FALSE(request.projectId.IsNull());
    EXPECT_TRUE(std::filesystem::is_regular_file(request.canonicalProjectPath));
    EXPECT_EQ(request.canonicalProjectPath.filename(), "CreatedViaManager.ductproj");
    EXPECT_EQ(request.origin, duct::editor::ProjectManagerWorkspaceLaunchOrigin::ProjectCreation);
}

TEST(ProjectManagerProductSession, CreateRequiresTransitionBeforeFilesystemMutation) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_missing_transition").Unwrap();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::CreateProject{
            .templateId = "empty-project",
            .projectName = "MustNotExist",
            .parentLocation = temp.Path().string(),
        },
        duct::editor::project_manager::ActionContext{});

    ASSERT_TRUE(effect.IsErr());
    EXPECT_EQ(effect.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_FALSE(std::filesystem::exists(temp.Path() / "MustNotExist"));
}

TEST(ProjectManagerProductSession, UnicodeUtf8CreateLocationReachesNativeControllerPath) {
    auto temp = duct::tests::TempDir::Create("project_manager_unicode_create_location").Unwrap();
    auto unicodeSegment = duct::io::PathFromUtf8("\xE9\xA1\xB9\xE7\x9B\xAE\xF0\x9F\x98\x80");
    ASSERT_TRUE(unicodeSegment.IsOk()) << unicodeSegment.GetError().Message();
    const std::filesystem::path parent = temp.Path() / std::move(unicodeSegment).Unwrap();
    ASSERT_TRUE(std::filesystem::create_directories(parent));
    auto parentText = duct::io::PathToUtf8(parent);
    ASSERT_TRUE(parentText.IsOk()) << parentText.GetError().Message();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    RecordingWorkspaceTransition transition;

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::CreateProject{
            .templateId = "empty-project",
            .projectName = "UnicodeProject",
            .parentLocation = std::move(parentText).Unwrap(),
        },
        WorkspaceTransitionContext(transition));

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<duct::editor::project_manager::WorkspaceLaunchRequested>(
        effect.Unwrap()));
    ASSERT_EQ(transition.requests.size(), 1U);
    EXPECT_EQ(transition.requests.front().canonicalProjectPath.parent_path(),
              std::filesystem::weakly_canonical(parent / "UnicodeProject"));
}

TEST(ProjectManagerProductSession, ExistingEmptyCreateTargetShowsFailureAndDoesNotLaunch) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_create_existing").Unwrap();
    std::filesystem::create_directories(temp.Path() / "ExistingEmpty");
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    RecordingWorkspaceTransition transition;

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::CreateProject{
            .templateId = "empty-project",
            .projectName = "ExistingEmpty",
            .parentLocation = temp.Path().string(),
        },
        WorkspaceTransitionContext(transition));

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(effect.Unwrap()));
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Create Project Failed");
    EXPECT_EQ(feedback->summary,
              "That project folder already exists. Choose another name or location.");
    EXPECT_EQ(feedback->detail.find("project_manager::Controller::CreateProject"),
              std::string_view::npos);
    EXPECT_EQ(feedback->detail.find(".cpp:"), std::string_view::npos);
    const auto canonicalTarget = std::filesystem::weakly_canonical(temp.Path() / "ExistingEmpty");
    EXPECT_NE(feedback->detail.find(canonicalTarget.string()), std::string_view::npos);
    EXPECT_TRUE(transition.requests.empty());
    EXPECT_TRUE(std::filesystem::is_empty(temp.Path() / "ExistingEmpty"));
}

TEST(ProjectManagerProductSession, InvalidUtf8CreateLocationProducesVisibleFailure) {
    auto temp = duct::tests::TempDir::Create("project_manager_invalid_utf8_location").Unwrap();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    RecordingWorkspaceTransition transition;
    const std::string invalidUtf8{"\xC3\x28", 2};

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::CreateProject{
            .templateId = "empty-project",
            .projectName = "MustNotExist",
            .parentLocation = invalidUtf8,
        },
        WorkspaceTransitionContext(transition));

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(effect.Unwrap()));
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Create Project Failed");
    EXPECT_NE(feedback->detail.find("InvalidPath"), std::string_view::npos);
    EXPECT_TRUE(transition.requests.empty());
}

TEST(ProjectManagerProductSession, ForgedInvalidProjectNameCannotCreateOrLaunch) {
    auto temp = duct::tests::TempDir::Create("project_manager_invalid_create_name").Unwrap();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    RecordingWorkspaceTransition transition;

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::CreateProject{
            .templateId = "empty-project",
            .projectName = "CON",
            .parentLocation = temp.Path().string(),
        },
        WorkspaceTransitionContext(transition));

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(effect.Unwrap()));
    std::error_code existsError;
    EXPECT_FALSE(std::filesystem::exists(temp.Path() / "CON", existsError));
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Create Project Failed");
    EXPECT_NE(feedback->detail.find("InvalidPath"), std::string_view::npos);
    EXPECT_TRUE(transition.requests.empty());
}

TEST(ProjectManagerProductSession, CreateIndexSaveWarningDoesNotBlockWorkspaceLaunch) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_create_warning").Unwrap();
    const auto indexDirectory = temp.Path() / "index";
    const auto indexPath = indexDirectory / "recent_projects.toml";
    ASSERT_TRUE(std::filesystem::create_directories(indexDirectory));
    auto session = duct::editor::project_manager::ProductSession::Create(indexPath).Unwrap();
    RecordingWorkspaceTransition transition;
    ASSERT_TRUE(std::filesystem::remove_all(indexDirectory) > 0);
    std::ofstream blocker(indexDirectory, std::ios::binary | std::ios::trunc);
    blocker << "blocks index directory recreation";
    blocker.close();

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::CreateProject{
            .templateId = "empty-project",
            .projectName = "CreatedDespiteIndexWarning",
            .parentLocation = temp.Path().string(),
        },
        WorkspaceTransitionContext(transition));

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<duct::editor::project_manager::WorkspaceLaunchRequested>(
        effect.Unwrap()));
    ASSERT_EQ(transition.requests.size(), 1U);
    EXPECT_TRUE(std::filesystem::is_regular_file(transition.requests.front().canonicalProjectPath));
}

TEST(ProjectManagerProductSession, UnsupportedTemplateCannotLaunchWorkspace) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_create_guard").Unwrap();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    RecordingWorkspaceTransition transition;

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::CreateProject{
            .templateId = "forged-template",
            .projectName = "MustNotExist",
            .parentLocation = temp.Path().string(),
        },
        WorkspaceTransitionContext(transition));

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(effect.Unwrap()));
    EXPECT_FALSE(std::filesystem::exists(temp.Path() / "MustNotExist"));
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Action Unavailable");
    EXPECT_TRUE(transition.requests.empty());
}

TEST(ProjectManagerProductSession, UnsupportedIntentProducesFeedbackWithoutProductEffect) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_unsupported_intent").Unwrap();
    auto session =
        duct::editor::project_manager::ProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto effect = session.HandleFinalizedIntent(
        duct::editor::project_manager::DeleteTemplate{.templateId = "custom-template"}, {});

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(effect.Unwrap()));
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Action Unavailable");
    EXPECT_EQ(feedback->summary, "This Project Manager action is not available yet.");
    EXPECT_TRUE(session.ContentView().projects.empty());
}
