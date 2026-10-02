#include "editor-app/app/manager/project_manager_controller.h"

#include "engine/core/log/log.h"
#include "engine/core/log/log_sinks.h"
#include "engine/tools/editor_project/project_template.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifndef DUCT_PROJECT_COMPAT_FIXTURE_DIR
#error "DUCT_PROJECT_COMPAT_FIXTURE_DIR must point to the checked-in project compatibility fixtures"
#endif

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

auto CreateProject(duct::tests::TempDir& temp, std::string_view name) -> duct::config::Project {
    auto created =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = std::string{name},
            .targetParentDir = temp.Path(),
        });
    EXPECT_TRUE(created.IsOk()) << created.GetError().Message();
    return created.Unwrap();
}

void WriteText(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

auto ReadText(const std::filesystem::path& path) -> std::string {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

[[nodiscard]] auto FixturePath(std::string_view relativePath) -> std::filesystem::path {
    return std::filesystem::path{DUCT_PROJECT_COMPAT_FIXTURE_DIR} /
           std::filesystem::path{relativePath};
}

auto ScanAndCommit(duct::editor::project_manager::Controller& controller,
                   const std::filesystem::path& rootFolder, std::uint64_t generation = 1)
    -> duct::Result<duct::editor::project_manager::ScanResult> {
    auto request = controller.PrepareProjectFolderScan(rootFolder, generation);
    if (request.IsErr()) {
        return duct::Result<duct::editor::project_manager::ScanResult>::Err(
            std::move(request).TakeError());
    }
    const std::atomic_bool cancelRequested = false;
    auto scanned =
        duct::editor::project_manager::ExecuteScan(std::move(request).Unwrap(), cancelRequested);
    if (scanned.IsErr()) {
        return duct::Result<duct::editor::project_manager::ScanResult>::Err(
            std::move(scanned).TakeError());
    }
    return controller.CommitProjectFolderScan(std::move(scanned).Unwrap());
}

} // namespace

TEST(ProjectManagerController, HistoricalV1IndexEntersFormalReadyListWithoutRewritingBytes) {
    const std::string sourceBytes =
        ReadText(FixturePath("project_index/historical-valid-186e6cac.toml"));
    auto temp = duct::tests::TempDir::Create("project_manager_historical_index_v1").Unwrap();
    const auto indexPath = temp.Subpath("recent_projects.toml");
    WriteText(indexPath, sourceBytes);

    duct::editor::project_manager::Controller controller;
    auto initialized =
        controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath});

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_EQ(controller.IndexState(), duct::editor::project_manager::IndexState::ReadyList);
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(duct::core::FormatGuid(controller.Index().entries.front().projectId),
              "8f657739-57db-4fc8-b0a8-46fd018ae5e8");
    EXPECT_EQ(controller.Index().entries.front().state,
              duct::editor_project::ProjectIndexEntryState::Valid);
    EXPECT_EQ(ReadText(indexPath), sourceBytes);
}

TEST(ProjectManagerController, HistoricalV1ManifestOpensAndPersistsCurrentV1Index) {
    const std::string manifestBytes =
        ReadText(FixturePath("manifest/historical-valid-9df3ccd6.ductproj"));
    auto temp = duct::tests::TempDir::Create("project_manager_historical_manifest_v1").Unwrap();
    std::filesystem::create_directories(temp.Subpath("content/scenes"));
    WriteText(temp.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto projectPath = temp.Subpath("sample.ductproj");
    WriteText(projectPath, manifestBytes);
    const auto indexPath = temp.Subpath("recent_projects.toml");

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath}).IsOk());

    auto opened = controller.OpenProjectPath(projectPath);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_EQ(duct::core::FormatGuid(opened.Unwrap().project.id),
              "8f657739-57db-4fc8-b0a8-46fd018ae5e8");
    EXPECT_EQ(ReadText(projectPath), manifestBytes);
    auto persisted = duct::editor_project::LoadProjectIndex(indexPath);
    ASSERT_TRUE(persisted.IsOk()) << persisted.GetError().Message();
    EXPECT_EQ(persisted.Unwrap().version, 1U);
    ASSERT_EQ(persisted.Unwrap().entries.size(), 1U);
    EXPECT_EQ(persisted.Unwrap().entries.front().projectId, opened.Unwrap().project.id);
}

TEST(ProjectManagerController, MissingIndexLoadsReadyEmpty) {
    auto temp = duct::tests::TempDir::Create("project_manager_missing_index").Unwrap();
    duct::editor::project_manager::Controller controller;

    auto init = controller.Initialize(duct::editor::project_manager::Desc{
        .indexPath = temp.Path() / "recent_projects.toml",
    });

    ASSERT_TRUE(init.IsOk()) << init.GetError().Message();
    EXPECT_EQ(controller.IndexState(), duct::editor::project_manager::IndexState::ReadyEmpty);
    EXPECT_TRUE(controller.Index().entries.empty());
}

TEST(ProjectManagerController, CorruptIndexIsVisibleState) {
    auto temp = duct::tests::TempDir::Create("project_manager_corrupt_index").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    std::ofstream out(indexPath);
    out << "not a project index";
    out.close();

    duct::editor::project_manager::Controller controller;
    auto init = controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath});

    ASSERT_TRUE(init.IsOk()) << init.GetError().Message();
    EXPECT_EQ(controller.IndexState(), duct::editor::project_manager::IndexState::IndexError);
    EXPECT_NE(controller.LastError().find("Recent projects index failed"), std::string::npos);
}

TEST(ProjectManagerController, OpenProjectUpdatesIndexByStableProjectId) {
    auto temp = duct::tests::TempDir::Create("project_manager_open_updates_index").Unwrap();
    const auto project = CreateProject(temp, "OpenMe");

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto opened = controller.OpenProjectPath(project.projectPath);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_EQ(opened.Unwrap().project.id, project.id);
    EXPECT_TRUE(opened.Unwrap().indexWarning.empty());
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].projectId, project.id);
    EXPECT_EQ(controller.Index().entries[0].projectFilePath,
              std::filesystem::weakly_canonical(project.projectPath));
}

TEST(ProjectManagerController, ImportProjectUpdatesIndexWithoutLaunchingPolicy) {
    auto temp = duct::tests::TempDir::Create("project_manager_import_updates_index").Unwrap();
    const auto project = CreateProject(temp, "ImportMe");

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto imported = controller.ImportProjectPath(project.projectPath);

    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    EXPECT_EQ(imported.Unwrap().project.id, project.id);
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].projectId, project.id);
    EXPECT_EQ(controller.Index().entries[0].state,
              duct::editor_project::ProjectIndexEntryState::Valid);
}

TEST(ProjectManagerController, CreateProjectUpdatesIndexAndReturnsValidatedProject) {
    auto temp = duct::tests::TempDir::Create("project_manager_create_updates_index").Unwrap();
    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto created = controller.CreateProject("CreatedProject", temp.Path());

    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto project = created.Unwrap().project;
    ASSERT_FALSE(project.id.IsNull());
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].projectId, project.id);

    duct::editor::project_manager::Controller reloaded;
    ASSERT_TRUE(reloaded
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_EQ(reloaded.Index().entries.size(), 1U);
    EXPECT_EQ(reloaded.Index().entries[0].projectId, project.id);
}

TEST(ProjectManagerController, CreateProjectRequiresMissingTargetAndPreservesStructuredError) {
    auto temp = duct::tests::TempDir::Create("project_manager_create_existing_empty").Unwrap();
    std::filesystem::create_directories(temp.Path() / "ExistingEmpty");
    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto created = controller.CreateProject("ExistingEmpty", temp.Path());

    ASSERT_TRUE(created.IsErr());
    EXPECT_EQ(created.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_NE(created.GetError().Message().find("target directory already exists"),
              std::string_view::npos);
    const auto contexts = created.GetError().Contexts();
    ASSERT_EQ(contexts.size(), 2U);
    EXPECT_TRUE(contexts[0].message.empty());
    EXPECT_NE(std::string_view(contexts[0].location.file_name()).find("project_template.cpp"),
              std::string_view::npos);
    EXPECT_EQ(contexts[1].message, "project_manager::Controller::CreateProject");
    EXPECT_TRUE(std::filesystem::is_empty(temp.Path() / "ExistingEmpty"));
}

TEST(ProjectManagerController, ScanFolderImportsValidProjectsAndReportsCorruptFiles) {
    auto temp = duct::tests::TempDir::Create("project_manager_scan_folder").Unwrap();
    const auto first = CreateProject(temp, "ScanFirst");
    const auto second = CreateProject(temp, "ScanSecond");
    const auto corruptPath = temp.Path() / "Broken.ductproj";
    WriteText(corruptPath, "[project]\nversion = 1\n");

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto scanned = ScanAndCommit(controller, temp.Path());

    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    const auto scan = scanned.Unwrap();
    EXPECT_EQ(scan.scannedProjectFiles, 3U);
    EXPECT_EQ(scan.importedProjects, 2U);
    EXPECT_EQ(scan.failedProjects, 1U);
    ASSERT_EQ(scan.diagnostics.size(), 1U);
    EXPECT_EQ(scan.diagnostics[0].projectPath, std::filesystem::weakly_canonical(corruptPath));
    ASSERT_EQ(controller.Index().entries.size(), 2U);

    std::vector<duct::core::ProjectId> ids;
    for (const auto& entry : controller.Index().entries) {
        ids.push_back(entry.projectId);
    }
    EXPECT_NE(std::find(ids.begin(), ids.end(), first.id), ids.end());
    EXPECT_NE(std::find(ids.begin(), ids.end(), second.id), ids.end());
}

TEST(ProjectManagerController, ScanFolderRequiresRepairBeforeWritingCorruptIndex) {
    auto temp = duct::tests::TempDir::Create("project_manager_scan_corrupt_index").Unwrap();
    const auto project = CreateProject(temp, "ScanBlockedByIndex");
    const auto indexPath = temp.Path() / "recent_projects.toml";
    WriteText(indexPath, "not a project index");

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath}).IsOk());
    ASSERT_EQ(controller.IndexState(), duct::editor::project_manager::IndexState::IndexError);

    auto scanned = controller.PrepareProjectFolderScan(project.projectRoot, 1);

    ASSERT_TRUE(scanned.IsErr());
    EXPECT_EQ(scanned.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(ReadText(indexPath), "not a project index");
}

TEST(ProjectManagerController, CancelledScanNeverCommitsItsIndexDraft) {
    auto temp = duct::tests::TempDir::Create("project_manager_scan_cancelled").Unwrap();
    CreateProject(temp, "CancelledScanProject");
    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    auto request = controller.PrepareProjectFolderScan(temp.Path(), 7);
    ASSERT_TRUE(request.IsOk()) << request.GetError().Message();
    const std::atomic_bool cancelRequested = true;

    auto scanned =
        duct::editor::project_manager::ExecuteScan(std::move(request).Unwrap(), cancelRequested);

    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    EXPECT_TRUE(scanned.Unwrap().cancelled);
    auto committed = controller.CommitProjectFolderScan(std::move(scanned).Unwrap());
    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_TRUE(controller.Index().entries.empty());
    EXPECT_FALSE(std::filesystem::exists(temp.Path() / "recent_projects.toml"));
}

TEST(ProjectManagerController, ScanDraftRejectsAChangedLiveIndexRevision) {
    auto temp = duct::tests::TempDir::Create("project_manager_scan_stale_revision").Unwrap();
    const auto project = CreateProject(temp, "RevisionProject");
    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    auto request = controller.PrepareProjectFolderScan(temp.Path(), 9);
    ASSERT_TRUE(request.IsOk()) << request.GetError().Message();
    const std::atomic_bool cancelRequested = false;
    auto scanned =
        duct::editor::project_manager::ExecuteScan(std::move(request).Unwrap(), cancelRequested);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    ASSERT_TRUE(controller.ImportProjectPath(project.projectPath).IsOk());

    auto committed = controller.CommitProjectFolderScan(std::move(scanned).Unwrap());

    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), duct::ErrorCode::InvalidState);
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries.front().projectId, project.id);
}

TEST(ProjectManagerController, InvalidOpenDoesNotLaunchOrMutateIndex) {
    auto temp = duct::tests::TempDir::Create("project_manager_invalid_open").Unwrap();
    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto opened = controller.OpenProjectPath(temp.Path() / "missing.ductproj");

    ASSERT_TRUE(opened.IsErr());
    EXPECT_TRUE(controller.Index().entries.empty());
    EXPECT_NE(controller.LastError().find("Open project failed"), std::string::npos);
}

TEST(ProjectManagerController, CorruptIndexOpenDoesNotOverwriteRecoverableFile) {
    auto temp = duct::tests::TempDir::Create("project_manager_corrupt_index_open_guard").Unwrap();
    const auto project = CreateProject(temp, "OpenWithCorruptIndex");
    const auto indexPath = temp.Path() / "recent_projects.toml";
    constexpr std::string_view kCorruptText = "not a project index\n";
    WriteText(indexPath, kCorruptText);

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath}).IsOk());

    auto opened = controller.OpenProjectPath(project.projectPath);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_EQ(opened.Unwrap().project.id, project.id);
    EXPECT_NE(opened.Unwrap().indexWarning.find("repair"), std::string::npos);
    EXPECT_EQ(controller.IndexState(), duct::editor::project_manager::IndexState::IndexError);
    EXPECT_EQ(ReadText(indexPath), kCorruptText);
}

TEST(ProjectManagerController, CorruptIndexCreateDoesNotOverwriteRecoverableFile) {
    auto temp = duct::tests::TempDir::Create("project_manager_corrupt_index_create_guard").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    constexpr std::string_view kCorruptText = "still not a project index\n";
    WriteText(indexPath, kCorruptText);

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath}).IsOk());

    auto created = controller.CreateProject("CreatedWithCorruptIndex", temp.Path());

    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    EXPECT_FALSE(created.Unwrap().project.id.IsNull());
    EXPECT_NE(created.Unwrap().indexWarning.find("repair"), std::string::npos);
    EXPECT_EQ(controller.IndexState(), duct::editor::project_manager::IndexState::IndexError);
    EXPECT_EQ(ReadText(indexPath), kCorruptText);
}

TEST(ProjectManagerController, ResetRecentIndexExplicitlyReplacesCorruptIndex) {
    auto temp = duct::tests::TempDir::Create("project_manager_corrupt_index_reset").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    WriteText(indexPath, "not a project index");

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath}).IsOk());
    ASSERT_EQ(controller.IndexState(), duct::editor::project_manager::IndexState::IndexError);

    auto reset = controller.ResetRecentIndex();

    ASSERT_TRUE(reset.IsOk()) << reset.GetError().Message();
    EXPECT_EQ(controller.IndexState(), duct::editor::project_manager::IndexState::ReadyEmpty);
    EXPECT_TRUE(controller.Index().entries.empty());
    EXPECT_TRUE(controller.LastError().empty());

    duct::editor::project_manager::Controller reloaded;
    ASSERT_TRUE(
        reloaded.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath}).IsOk());
    EXPECT_EQ(reloaded.IndexState(), duct::editor::project_manager::IndexState::ReadyEmpty);
    EXPECT_TRUE(reloaded.Index().entries.empty());
}

TEST(ProjectManagerController, CreatedProjectCanLaunchWhenIndexSaveFails) {
    auto temp = duct::tests::TempDir::Create("project_manager_create_index_save_failure").Unwrap();
    const auto parentFile = temp.Path() / "index_parent_is_file";
    WriteText(parentFile, "not a directory");

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = parentFile / "recent_projects.toml",
                    })
                    .IsOk());

    auto created = controller.CreateProject("CreatedDespiteIndexFailure", temp.Path());

    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    EXPECT_FALSE(created.Unwrap().project.id.IsNull());
    EXPECT_NE(created.Unwrap().indexWarning.find("recent projects index"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(created.Unwrap().project.projectPath));
    EXPECT_TRUE(controller.Index().entries.empty());
}

TEST(ProjectManagerController, LoadedProjectCanLaunchWhenIndexSaveFails) {
    auto temp = duct::tests::TempDir::Create("project_manager_open_index_save_failure").Unwrap();
    const auto project = CreateProject(temp, "OpenDespiteIndexFailure");
    const auto parentFile = temp.Path() / "index_parent_is_file";
    WriteText(parentFile, "not a directory");

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = parentFile / "recent_projects.toml",
                    })
                    .IsOk());

    auto opened = controller.OpenProjectPath(project.projectPath);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_EQ(opened.Unwrap().project.id, project.id);
    EXPECT_NE(opened.Unwrap().indexWarning.find("recent projects index"), std::string::npos);
    EXPECT_TRUE(controller.Index().entries.empty());
}

TEST(ProjectManagerController, IndexWarningLoggerEmitsWarnForProductRenderPath) {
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

    duct::editor::project_manager::LogIndexWarning("Project path open", "");
    ASSERT_TRUE(duct::log::Flush().IsOk());
    EXPECT_TRUE(capture->entries.empty());

    duct::editor::project_manager::LogIndexWarning(
        "Project path open", "Project loaded, but recent projects index was not updated");
    ASSERT_TRUE(duct::log::Flush().IsOk());

    ASSERT_EQ(capture->entries.size(), 1U);
    EXPECT_EQ(capture->entries.front().level, duct::log::Level::Warn);
    EXPECT_EQ(capture->entries.front().category, "ProjectManager");
    EXPECT_NE(capture->entries.front().message.find("Project path open"), std::string::npos);
    EXPECT_NE(capture->entries.front().message.find("recent projects index"), std::string::npos);
}

TEST(ProjectManagerController, RecentOpenFailureClassifiesMissingAndCorruptProjects) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_recent_failure_classification").Unwrap();
    const auto missingProject = CreateProject(temp, "MissingRecentProject");
    const auto corruptProject = CreateProject(temp, "CorruptRecentProject");

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_TRUE(controller.OpenProjectPath(missingProject.projectPath).IsOk());
    ASSERT_TRUE(controller.OpenProjectPath(corruptProject.projectPath).IsOk());

    std::filesystem::remove(missingProject.projectPath);
    auto missing = controller.OpenProjectPath(missingProject.projectPath);
    ASSERT_TRUE(missing.IsErr());
    ASSERT_TRUE(controller.RecordRecentOpenFailure(missingProject.id, missing.GetError()).IsOk());

    WriteText(corruptProject.projectPath, "[project]\nversion = 1\n");
    auto corrupt = controller.OpenProjectPath(corruptProject.projectPath);
    ASSERT_TRUE(corrupt.IsErr());
    ASSERT_TRUE(controller.RecordRecentOpenFailure(corruptProject.id, corrupt.GetError()).IsOk());

    const auto missingIt =
        std::find_if(controller.Index().entries.begin(), controller.Index().entries.end(),
                     [&missingProject](const duct::editor_project::ProjectIndexEntry& entry) {
                         return entry.projectId == missingProject.id;
                     });
    const auto corruptIt =
        std::find_if(controller.Index().entries.begin(), controller.Index().entries.end(),
                     [&corruptProject](const duct::editor_project::ProjectIndexEntry& entry) {
                         return entry.projectId == corruptProject.id;
                     });
    ASSERT_NE(missingIt, controller.Index().entries.end());
    ASSERT_NE(corruptIt, controller.Index().entries.end());
    EXPECT_EQ(missingIt->state, duct::editor_project::ProjectIndexEntryState::Missing);
    EXPECT_EQ(corruptIt->state, duct::editor_project::ProjectIndexEntryState::Corrupt);
}

TEST(ProjectManagerController, InvalidManifestPathFailureClassifiesProjectAsCorrupt) {
    auto temp =
        duct::tests::TempDir::Create("project_manager_invalid_path_classification").Unwrap();
    const auto project = CreateProject(temp, "InvalidPathRecentProject");
    const auto indexPath = temp.Path() / "recent_projects.toml";
    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath}).IsOk());
    ASSERT_TRUE(controller.OpenProjectPath(project.projectPath).IsOk());

    auto recorded = controller.RecordRecentOpenFailure(
        project.id, duct::ErrorCode::InvalidPath,
        "Project content_root became invalid during workspace handoff");

    ASSERT_TRUE(recorded.IsOk()) << recorded.GetError().Message();
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries.front().state,
              duct::editor_project::ProjectIndexEntryState::Corrupt);
}

TEST(ProjectManagerController, RefreshProjectStatusUpdatesRecentRowState) {
    auto temp = duct::tests::TempDir::Create("project_manager_refresh_status").Unwrap();
    const auto project = CreateProject(temp, "RefreshMe");
    const auto originalManifest = ReadText(project.projectPath);

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_TRUE(controller.ImportProjectPath(project.projectPath).IsOk());

    WriteText(project.projectPath, "[project]\nversion = 1\n");
    auto corruptRefresh = controller.RefreshProjectStatus(project.id);
    ASSERT_TRUE(corruptRefresh.IsOk()) << corruptRefresh.GetError().Message();
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].state,
              duct::editor_project::ProjectIndexEntryState::Corrupt);

    WriteText(project.projectPath, originalManifest);
    auto validRefresh = controller.RefreshProjectStatus(project.id);
    ASSERT_TRUE(validRefresh.IsOk()) << validRefresh.GetError().Message();
    EXPECT_EQ(controller.Index().entries[0].state,
              duct::editor_project::ProjectIndexEntryState::Valid);
}

TEST(ProjectManagerController, ProjectRootForRevealUsesStableProjectId) {
    auto temp = duct::tests::TempDir::Create("project_manager_reveal_root").Unwrap();
    const auto project = CreateProject(temp, "RevealMe");

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_TRUE(controller.ImportProjectPath(project.projectPath).IsOk());

    auto root = controller.ProjectRootForReveal(project.id);

    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    EXPECT_EQ(root.Unwrap(), std::filesystem::weakly_canonical(project.projectRoot));
}

TEST(ProjectManagerController, FavoriteRemoveAndMissingUseStableProjectId) {
    auto temp = duct::tests::TempDir::Create("project_manager_project_id_actions").Unwrap();
    const auto first = CreateProject(temp, "FirstProject");
    const auto second = CreateProject(temp, "SecondProject");

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_TRUE(controller.OpenProjectPath(first.projectPath).IsOk());
    ASSERT_TRUE(controller.OpenProjectPath(second.projectPath).IsOk());
    ASSERT_EQ(controller.Index().entries.size(), 2U);

    ASSERT_TRUE(controller.ToggleFavorite(first.id).IsOk());
    const auto firstIt =
        std::find_if(controller.Index().entries.begin(), controller.Index().entries.end(),
                     [&first](const duct::editor_project::ProjectIndexEntry& entry) {
                         return entry.projectId == first.id;
                     });
    ASSERT_NE(firstIt, controller.Index().entries.end());
    EXPECT_TRUE(firstIt->favorite);

    ASSERT_TRUE(controller.MarkMissing(second.id, "manifest not found").IsOk());
    const auto secondIt =
        std::find_if(controller.Index().entries.begin(), controller.Index().entries.end(),
                     [&second](const duct::editor_project::ProjectIndexEntry& entry) {
                         return entry.projectId == second.id;
                     });
    ASSERT_NE(secondIt, controller.Index().entries.end());
    EXPECT_EQ(secondIt->state, duct::editor_project::ProjectIndexEntryState::Missing);
    EXPECT_NE(secondIt->diagnostic.find("manifest not found"), std::string::npos);
    EXPECT_TRUE(controller.LastError().empty());

    ASSERT_TRUE(controller.RemoveRecent(first.id).IsOk());
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].projectId, second.id);
}

TEST(ProjectManagerController, UnicodeNativePathWorksForOpenImportAndScan) {
    auto temp = duct::tests::TempDir::Create("project_manager_unicode_native_path").Unwrap();
    const auto unicodeParent = temp.Path() / std::filesystem::path{std::u8string{u8"中文项目🚀"}};
    ASSERT_TRUE(std::filesystem::create_directories(unicodeParent));
    auto created =
        duct::editor_project::CreateProjectFromTemplate(duct::editor_project::ProjectCreateDesc{
            .projectName = "NativePathProject",
            .targetParentDir = unicodeParent,
        });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto project = created.Unwrap();

    duct::editor::project_manager::Controller openController;
    ASSERT_TRUE(openController
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "open_index.toml",
                    })
                    .IsOk());
    auto opened = openController.OpenProjectPath(project.projectPath);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_EQ(opened.Unwrap().project.projectPath,
              std::filesystem::weakly_canonical(project.projectPath));

    duct::editor::project_manager::Controller importController;
    ASSERT_TRUE(importController
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "import_index.toml",
                    })
                    .IsOk());
    auto imported = importController.ImportProjectPath(project.projectPath);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    EXPECT_EQ(imported.Unwrap().project.id, project.id);

    duct::editor::project_manager::Controller scanController;
    ASSERT_TRUE(scanController
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "scan_index.toml",
                    })
                    .IsOk());
    auto scanned = ScanAndCommit(scanController, unicodeParent);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    EXPECT_EQ(scanned.Unwrap().importedProjects, 1U);
    ASSERT_EQ(scanController.Index().entries.size(), 1U);
    EXPECT_EQ(scanController.Index().entries.front().projectId, project.id);
}

TEST(ProjectManagerController, ScanBoundsDiagnosticsButKeepsCountingAndImporting) {
    auto temp = duct::tests::TempDir::Create("project_scan_diagnostic_limit").Unwrap();
    for (int i = 0; i < 103; ++i) {
        WriteText(temp.Subpath("broken_" + std::to_string(i) + ".ductproj"), "invalid manifest");
    }
    const auto valid = CreateProject(temp, "ValidProject");
    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Subpath("recent_projects.toml")})
                    .IsOk());

    auto scanned = ScanAndCommit(controller, temp.Path());

    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    const auto& report = scanned.Unwrap();
    EXPECT_EQ(report.scannedProjectFiles, 104U);
    EXPECT_EQ(report.failedProjects, 103U);
    EXPECT_EQ(report.diagnostics.size(), 100U);
    EXPECT_EQ(report.omittedDiagnostics, 3U);
    EXPECT_EQ(report.importedProjects, 1U);
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries.front().projectId, valid.id);
}
