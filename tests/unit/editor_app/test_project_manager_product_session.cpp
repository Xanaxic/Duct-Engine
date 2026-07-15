#include "editor-app/app/manager/project_manager/product/project_manager_product_session.h"

#include "engine/core/core.h"
#include "engine/tools/editor_project/project_index.h"
#include "engine/tools/editor_project/project_template.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <variant>

namespace {

auto CreateIndexedProject(duct::tests::TempDir& temp, const std::filesystem::path& indexPath)
    -> duct::config::Project {
    auto created = duct::editor_project::CreateProjectFromTemplate(
        duct::editor_project::CreateProjectTemplateDesc{
            .projectName = "IndexedProject",
            .targetParentDir = temp.Path(),
        });
    EXPECT_TRUE(created.IsOk()) << created.GetError().Message();
    auto project = created.Unwrap();
    duct::editor_project::EditorProjectIndex index;
    index.entries.push_back(duct::editor_project::EditorProjectIndexEntry{
        .projectId = project.id,
        .displayName = project.name,
        .projectFilePath = project.projectPath,
        .projectRootPath = project.projectRoot,
        .engineVersion = duct::core::VersionString(),
    });
    EXPECT_TRUE(duct::editor_project::SaveProjectIndexAtomic(index, indexPath).IsOk());
    return project;
}

} // namespace

TEST(ProjectManagerProductSession, CorruptIndexExposesRecoveryWithoutWritableActions) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_corrupt").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    std::ofstream out(indexPath, std::ios::binary | std::ios::trunc);
    out << "not a project index";
    out.close();

    auto session = duct::editor::ProjectManagerProductSession::Create(indexPath);

    ASSERT_TRUE(session.IsOk()) << session.GetError().Message();
    EXPECT_EQ(session.Unwrap().IndexState(), duct::editor::ProjectManagerIndexState::IndexError);
    const auto feedback = session.Unwrap().OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Recent Projects List Is Unavailable");
    EXPECT_EQ(feedback->summary, "Duct couldn't read the recent projects list.");
    EXPECT_EQ(feedback->recovery, duct::editor::ProjectManagerRecoveryAction::ResetRecentProjects);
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
    auto session = duct::editor::ProjectManagerProductSession::Create(indexPath).Unwrap();

    auto effect =
        session.HandleFinalizedIntent(duct::editor::ProjectManagerRequestResetRecentIndex{},
                                      duct::editor::ProjectManagerActionContext{});

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::ProjectManagerContentChanged>(effect.Unwrap()));
    EXPECT_EQ(session.IndexState(), duct::editor::ProjectManagerIndexState::ReadyEmpty);
    EXPECT_TRUE(session.ContentView().projects.empty());
    EXPECT_FALSE(session.OperationFeedbackView().has_value());
}

TEST(ProjectManagerProductSession, RemoveRecentUsesStableProjectIdAndRebuildsContent) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_remove").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    const auto project = CreateIndexedProject(temp, indexPath);
    auto session = duct::editor::ProjectManagerProductSession::Create(indexPath).Unwrap();
    ASSERT_EQ(session.ContentView().projects.size(), 1U);

    auto effect = session.HandleFinalizedIntent(
        duct::editor::ProjectManagerRemoveProject{
            .projectId = duct::core::FormatGuid(project.id),
        },
        duct::editor::ProjectManagerActionContext{});

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::ProjectManagerContentChanged>(effect.Unwrap()));
    EXPECT_TRUE(session.ContentView().projects.empty());
}

TEST(ProjectManagerProductSession, OpenRemainsUnavailableWithoutWorkspaceHandoff) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_open_disabled").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    const auto project = CreateIndexedProject(temp, indexPath);
    auto session = duct::editor::ProjectManagerProductSession::Create(indexPath).Unwrap();

    auto effect = session.HandleFinalizedIntent(
        duct::editor::ProjectManagerOpenProject{
            .projectId = duct::core::FormatGuid(project.id),
        },
        duct::editor::ProjectManagerActionContext{});

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(effect.Unwrap()));
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Action Unavailable");
    EXPECT_EQ(session.ContentView().projects.size(), 1U);
}

TEST(ProjectManagerProductSession, DialogBeginDecisionRejectsConcurrentRequest) {
    EXPECT_EQ(duct::editor::DecideProjectManagerDialogBegin(false),
              duct::editor::ProjectManagerDialogBeginDecision::Start);
    EXPECT_EQ(duct::editor::DecideProjectManagerDialogBegin(true),
              duct::editor::ProjectManagerDialogBeginDecision::Busy);
}

TEST(ProjectManagerProductSession, PendingAndCancelledDialogResultsDoNotMutateSession) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_dialog_cancel").Unwrap();
    auto session =
        duct::editor::ProjectManagerProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto pending = session.HandleDialogResult(
        duct::editor::ProjectManagerPendingDialogKind::BrowseDefaultLocation,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Pending,
        });
    ASSERT_TRUE(pending.IsOk()) << pending.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(pending.Unwrap()));

    auto cancelled = session.HandleDialogResult(
        duct::editor::ProjectManagerPendingDialogKind::BrowseDefaultLocation,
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
        duct::editor::ProjectManagerProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();
    const auto selected = temp.Path() / "Selected";

    auto effect = session.HandleDialogResult(
        duct::editor::ProjectManagerPendingDialogKind::BrowseNewProjectLocation,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Completed,
            .path = selected,
        });

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    ASSERT_TRUE(
        std::holds_alternative<duct::editor::ProjectManagerLocationSelected>(effect.Unwrap()));
    const auto& location = std::get<duct::editor::ProjectManagerLocationSelected>(effect.Unwrap());
    EXPECT_EQ(location.target, duct::editor::ProjectManagerBrowseTarget::NewProjectLocation);
    EXPECT_EQ(location.path, selected);
}

TEST(ProjectManagerProductSession, ImportDialogCompletionRebuildsContentWithoutSuccessModal) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_import").Unwrap();
    auto created = duct::editor_project::CreateProjectFromTemplate(
        duct::editor_project::CreateProjectTemplateDesc{
            .projectName = "ImportedProject",
            .targetParentDir = temp.Path(),
        });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto session =
        duct::editor::ProjectManagerProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto effect = session.HandleDialogResult(
        duct::editor::ProjectManagerPendingDialogKind::ImportProject,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Completed,
            .path = created.Unwrap().projectPath,
        });

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::ProjectManagerContentChanged>(effect.Unwrap()));
    ASSERT_EQ(session.ContentView().projects.size(), 1U);
    EXPECT_EQ(session.ContentView().projects.front().stableId,
              duct::core::FormatGuid(created.Unwrap().id));
    EXPECT_FALSE(session.OperationFeedbackView().has_value());
}

TEST(ProjectManagerProductSession, ImportIndexSaveWarningRemainsVisible) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_import_warning").Unwrap();
    auto created = duct::editor_project::CreateProjectFromTemplate(
        duct::editor_project::CreateProjectTemplateDesc{
            .projectName = "ImportedProject",
            .targetParentDir = temp.Path(),
        });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto indexDirectory = temp.Path() / "index";
    const auto indexPath = indexDirectory / "recent_projects.toml";
    std::filesystem::create_directories(indexDirectory);
    auto session = duct::editor::ProjectManagerProductSession::Create(indexPath).Unwrap();
    std::filesystem::remove_all(indexDirectory);
    std::ofstream blocker(indexDirectory, std::ios::binary | std::ios::trunc);
    blocker << "blocks index directory recreation";
    blocker.close();

    auto effect = session.HandleDialogResult(
        duct::editor::ProjectManagerPendingDialogKind::ImportProject,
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
    auto created = duct::editor_project::CreateProjectFromTemplate(
        duct::editor_project::CreateProjectTemplateDesc{
            .projectName = "ScannedProject",
            .targetParentDir = temp.Path(),
        });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    std::ofstream corrupt(temp.Path() / "Broken.ductproj", std::ios::binary | std::ios::trunc);
    corrupt << "[project]\nversion = 1\n";
    corrupt.close();
    auto session =
        duct::editor::ProjectManagerProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto effect = session.HandleDialogResult(
        duct::editor::ProjectManagerPendingDialogKind::ScanFolder,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Completed,
            .path = temp.Path(),
        });

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::ProjectManagerContentChanged>(effect.Unwrap()));
    ASSERT_EQ(session.ContentView().projects.size(), 1U);
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Folder Scan Completed with Issues");
    EXPECT_NE(feedback->summary.find("1 imported"), std::string_view::npos);
    EXPECT_NE(feedback->detail.find("Broken.ductproj"), std::string_view::npos);
}

TEST(ProjectManagerProductSession, SuccessfulScanUsesStatusSummaryWithoutModal) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_scan_success").Unwrap();
    auto created = duct::editor_project::CreateProjectFromTemplate(
        duct::editor_project::CreateProjectTemplateDesc{
            .projectName = "ScannedProject",
            .targetParentDir = temp.Path(),
        });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto session =
        duct::editor::ProjectManagerProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto effect = session.HandleDialogResult(
        duct::editor::ProjectManagerPendingDialogKind::ScanFolder,
        duct::platform::NativeDialogOperationResult{
            .status = duct::platform::NativeDialogOperationStatus::Completed,
            .path = temp.Path(),
        });

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(
        std::holds_alternative<duct::editor::ProjectManagerContentChanged>(effect.Unwrap()));
    ASSERT_EQ(session.ContentView().projects.size(), 1U);
    EXPECT_FALSE(session.OperationFeedbackView().has_value());
    EXPECT_NE(session.ContentView().summary.lastScanText.find("1 imported"),
              std::string_view::npos);
}

TEST(ProjectManagerProductSession, ForgedRevealIntentProducesVisibleFailure) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_reveal_invalid").Unwrap();
    auto session =
        duct::editor::ProjectManagerProductSession::Create(temp.Path() / "recent_projects.toml")
            .Unwrap();

    auto effect = session.HandleFinalizedIntent(
        duct::editor::ProjectManagerOpenProjectFolder{.projectId = "not-a-project-id"},
        duct::editor::ProjectManagerActionContext{});

    ASSERT_TRUE(effect.IsOk()) << effect.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<std::monostate>(effect.Unwrap()));
    const auto feedback = session.OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Reveal Project Folder Failed");
}

TEST(ProjectManagerProductSession, CorruptIndexRejectsForgedImportBeforeDialogStart) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_product_session_import_guard").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    constexpr std::string_view kCorruptIndex = "not a project index\n";
    std::ofstream out(indexPath, std::ios::binary | std::ios::trunc);
    out << kCorruptIndex;
    out.close();
    auto session = duct::editor::ProjectManagerProductSession::Create(indexPath).Unwrap();

    auto effect = session.HandleFinalizedIntent(duct::editor::ProjectManagerRequestImportProject{},
                                                duct::editor::ProjectManagerActionContext{});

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
