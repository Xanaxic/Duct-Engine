#include "editor-app/app/launcher/project_launcher.h"

#include "engine/core/log/log.h"
#include "engine/core/log/log_sinks.h"
#include "engine/tools/editor_project/project_template.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

class LogSessionGuard {
  public:
    LogSessionGuard() { (void)duct::log::Shutdown(); }
    ~LogSessionGuard() { (void)duct::log::Shutdown(); }

    LogSessionGuard(const LogSessionGuard&) = delete;
    auto operator=(const LogSessionGuard&) -> LogSessionGuard& = delete;
};

class CapturingLogSink final : public duct::log::LogSink {
  public:
    auto Write(const duct::log::LogEntry& entry) -> duct::Result<void> override {
        entries.push_back(duct::log::OwnedLogEntry::From(entry));
        return duct::Result<void>::Ok();
    }

    auto Flush() -> duct::Result<void> override { return duct::Result<void>::Ok(); }

    std::vector<duct::log::OwnedLogEntry> entries;
};

auto CreateProject(duct::tests::TempDir& temp, std::string_view name) -> duct::config::Project {
    auto created = duct::editor_project::CreateProjectFromTemplate(
        duct::editor_project::CreateProjectTemplateDesc{
            .projectName = std::string{name},
            .targetParentDir = temp.Path(),
        });
    EXPECT_TRUE(created.IsOk()) << created.GetMessage();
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

} // namespace

TEST(ProjectLauncherController, MissingIndexLoadsReadyEmpty) {
    auto temp = duct::tests::TempDir::Create("project_launcher_missing_index").Unwrap();
    duct::editor::ProjectLauncherController controller;

    auto init = controller.Initialize(duct::editor::ProjectLauncherDesc{
        .indexPath = temp.Path() / "recent_projects.toml",
    });

    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    EXPECT_EQ(controller.IndexState(), duct::editor::ProjectLauncherIndexState::ReadyEmpty);
    EXPECT_TRUE(controller.Index().entries.empty());
}

TEST(ProjectLauncherController, CorruptIndexIsVisibleState) {
    auto temp = duct::tests::TempDir::Create("project_launcher_corrupt_index").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    std::ofstream out(indexPath);
    out << "not a project index";
    out.close();

    duct::editor::ProjectLauncherController controller;
    auto init = controller.Initialize(duct::editor::ProjectLauncherDesc{.indexPath = indexPath});

    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    EXPECT_EQ(controller.IndexState(), duct::editor::ProjectLauncherIndexState::IndexError);
    EXPECT_NE(controller.LastError().find("Recent projects index failed"), std::string::npos);
}

TEST(ProjectLauncherController, OpenProjectUpdatesIndexByStableProjectId) {
    auto temp = duct::tests::TempDir::Create("project_launcher_open_updates_index").Unwrap();
    const auto project = CreateProject(temp, "OpenMe");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto opened = controller.OpenProjectPath(project.projectPath);

    ASSERT_TRUE(opened.IsOk()) << opened.GetMessage();
    EXPECT_EQ(opened.Unwrap().project.id, project.id);
    EXPECT_TRUE(opened.Unwrap().indexWarning.empty());
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].projectId, project.id);
    EXPECT_EQ(controller.Index().entries[0].projectFilePath,
              std::filesystem::weakly_canonical(project.projectPath));
}

TEST(ProjectLauncherController, ImportProjectUpdatesIndexWithoutLaunchingPolicy) {
    auto temp = duct::tests::TempDir::Create("project_launcher_import_updates_index").Unwrap();
    const auto project = CreateProject(temp, "ImportMe");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto imported = controller.ImportProjectPath(project.projectPath);

    ASSERT_TRUE(imported.IsOk()) << imported.GetMessage();
    EXPECT_EQ(imported.Unwrap().project.id, project.id);
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].projectId, project.id);
    EXPECT_EQ(controller.Index().entries[0].state,
              duct::editor_project::EditorProjectIndexEntryState::Valid);
}

TEST(ProjectLauncherController, CreateProjectUpdatesIndexAndReturnsValidatedProject) {
    auto temp = duct::tests::TempDir::Create("project_launcher_create_updates_index").Unwrap();
    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto created = controller.CreateProject("CreatedProject", temp.Path());

    ASSERT_TRUE(created.IsOk()) << created.GetMessage();
    const auto project = created.Unwrap().project;
    ASSERT_FALSE(project.id.IsNull());
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].projectId, project.id);

    duct::editor::ProjectLauncherController reloaded;
    ASSERT_TRUE(reloaded
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_EQ(reloaded.Index().entries.size(), 1U);
    EXPECT_EQ(reloaded.Index().entries[0].projectId, project.id);
}

TEST(ProjectLauncherController, ScanFolderImportsValidProjectsAndReportsCorruptFiles) {
    auto temp = duct::tests::TempDir::Create("project_launcher_scan_folder").Unwrap();
    const auto first = CreateProject(temp, "ScanFirst");
    const auto second = CreateProject(temp, "ScanSecond");
    const auto corruptPath = temp.Path() / "Broken.ductproj";
    WriteText(corruptPath, "[project]\nversion = 1\n");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto scanned = controller.ScanProjectFolder(temp.Path());

    ASSERT_TRUE(scanned.IsOk()) << scanned.GetMessage();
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

TEST(ProjectLauncherController, ScanFolderRequiresRepairBeforeWritingCorruptIndex) {
    auto temp = duct::tests::TempDir::Create("project_launcher_scan_corrupt_index").Unwrap();
    const auto project = CreateProject(temp, "ScanBlockedByIndex");
    const auto indexPath = temp.Path() / "recent_projects.toml";
    WriteText(indexPath, "not a project index");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::ProjectLauncherDesc{.indexPath = indexPath}).IsOk());
    ASSERT_EQ(controller.IndexState(), duct::editor::ProjectLauncherIndexState::IndexError);

    auto scanned = controller.ScanProjectFolder(project.projectRoot);

    ASSERT_TRUE(scanned.IsErr());
    EXPECT_EQ(scanned.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(ReadText(indexPath), "not a project index");
}

TEST(ProjectLauncherController, InvalidOpenDoesNotLaunchOrMutateIndex) {
    auto temp = duct::tests::TempDir::Create("project_launcher_invalid_open").Unwrap();
    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto opened = controller.OpenProjectPath(temp.Path() / "missing.ductproj");

    ASSERT_TRUE(opened.IsErr());
    EXPECT_TRUE(controller.Index().entries.empty());
    EXPECT_NE(controller.LastError().find("Open project failed"), std::string::npos);
}

TEST(ProjectLauncherController, CorruptIndexOpenDoesNotOverwriteRecoverableFile) {
    auto temp = duct::tests::TempDir::Create("project_launcher_corrupt_index_open_guard").Unwrap();
    const auto project = CreateProject(temp, "OpenWithCorruptIndex");
    const auto indexPath = temp.Path() / "recent_projects.toml";
    constexpr std::string_view kCorruptText = "not a project index\n";
    WriteText(indexPath, kCorruptText);

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::ProjectLauncherDesc{.indexPath = indexPath}).IsOk());

    auto opened = controller.OpenProjectPath(project.projectPath);

    ASSERT_TRUE(opened.IsOk()) << opened.GetMessage();
    EXPECT_EQ(opened.Unwrap().project.id, project.id);
    EXPECT_NE(opened.Unwrap().indexWarning.find("repair"), std::string::npos);
    EXPECT_EQ(controller.IndexState(), duct::editor::ProjectLauncherIndexState::IndexError);
    EXPECT_EQ(ReadText(indexPath), kCorruptText);
}

TEST(ProjectLauncherController, CorruptIndexCreateDoesNotOverwriteRecoverableFile) {
    auto temp =
        duct::tests::TempDir::Create("project_launcher_corrupt_index_create_guard").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    constexpr std::string_view kCorruptText = "still not a project index\n";
    WriteText(indexPath, kCorruptText);

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::ProjectLauncherDesc{.indexPath = indexPath}).IsOk());

    auto created = controller.CreateProject("CreatedWithCorruptIndex", temp.Path());

    ASSERT_TRUE(created.IsOk()) << created.GetMessage();
    EXPECT_FALSE(created.Unwrap().project.id.IsNull());
    EXPECT_NE(created.Unwrap().indexWarning.find("repair"), std::string::npos);
    EXPECT_EQ(controller.IndexState(), duct::editor::ProjectLauncherIndexState::IndexError);
    EXPECT_EQ(ReadText(indexPath), kCorruptText);
}

TEST(ProjectLauncherController, ResetRecentIndexExplicitlyReplacesCorruptIndex) {
    auto temp = duct::tests::TempDir::Create("project_launcher_corrupt_index_reset").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    WriteText(indexPath, "not a project index");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::ProjectLauncherDesc{.indexPath = indexPath}).IsOk());
    ASSERT_EQ(controller.IndexState(), duct::editor::ProjectLauncherIndexState::IndexError);

    auto reset = controller.ResetRecentIndex();

    ASSERT_TRUE(reset.IsOk()) << reset.GetMessage();
    EXPECT_EQ(controller.IndexState(), duct::editor::ProjectLauncherIndexState::ReadyEmpty);
    EXPECT_TRUE(controller.Index().entries.empty());
    EXPECT_TRUE(controller.LastError().empty());

    duct::editor::ProjectLauncherController reloaded;
    ASSERT_TRUE(
        reloaded.Initialize(duct::editor::ProjectLauncherDesc{.indexPath = indexPath}).IsOk());
    EXPECT_EQ(reloaded.IndexState(), duct::editor::ProjectLauncherIndexState::ReadyEmpty);
    EXPECT_TRUE(reloaded.Index().entries.empty());
}

TEST(ProjectLauncherController, CreatedProjectCanLaunchWhenIndexSaveFails) {
    auto temp = duct::tests::TempDir::Create("project_launcher_create_index_save_failure").Unwrap();
    const auto parentFile = temp.Path() / "index_parent_is_file";
    WriteText(parentFile, "not a directory");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = parentFile / "recent_projects.toml",
                    })
                    .IsOk());

    auto created = controller.CreateProject("CreatedDespiteIndexFailure", temp.Path());

    ASSERT_TRUE(created.IsOk()) << created.GetMessage();
    EXPECT_FALSE(created.Unwrap().project.id.IsNull());
    EXPECT_NE(created.Unwrap().indexWarning.find("recent projects index"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(created.Unwrap().project.projectPath));
    EXPECT_TRUE(controller.Index().entries.empty());
}

TEST(ProjectLauncherController, LoadedProjectCanLaunchWhenIndexSaveFails) {
    auto temp = duct::tests::TempDir::Create("project_launcher_open_index_save_failure").Unwrap();
    const auto project = CreateProject(temp, "OpenDespiteIndexFailure");
    const auto parentFile = temp.Path() / "index_parent_is_file";
    WriteText(parentFile, "not a directory");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = parentFile / "recent_projects.toml",
                    })
                    .IsOk());

    auto opened = controller.OpenProjectPath(project.projectPath);

    ASSERT_TRUE(opened.IsOk()) << opened.GetMessage();
    EXPECT_EQ(opened.Unwrap().project.id, project.id);
    EXPECT_NE(opened.Unwrap().indexWarning.find("recent projects index"), std::string::npos);
    EXPECT_TRUE(controller.Index().entries.empty());
}

TEST(ProjectLauncherController, IndexWarningLoggerEmitsWarnForProductRenderPath) {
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

    duct::editor::LogProjectLauncherIndexWarning("Project path open", "");
    ASSERT_TRUE(duct::log::Flush().IsOk());
    EXPECT_TRUE(capture->entries.empty());

    duct::editor::LogProjectLauncherIndexWarning(
        "Project path open", "Project loaded, but recent projects index was not updated");
    ASSERT_TRUE(duct::log::Flush().IsOk());

    ASSERT_EQ(capture->entries.size(), 1U);
    EXPECT_EQ(capture->entries.front().level, duct::log::Level::Warn);
    EXPECT_EQ(capture->entries.front().category, "ProjectLauncher");
    EXPECT_NE(capture->entries.front().message.find("Project path open"), std::string::npos);
    EXPECT_NE(capture->entries.front().message.find("recent projects index"), std::string::npos);
}

TEST(ProjectLauncherController, RecentOpenFailureClassifiesMissingAndCorruptProjects) {
    auto temp =
        duct::tests::TempDir::Create("project_launcher_recent_failure_classification").Unwrap();
    const auto missingProject = CreateProject(temp, "MissingRecentProject");
    const auto corruptProject = CreateProject(temp, "CorruptRecentProject");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_TRUE(controller.OpenProjectPath(missingProject.projectPath).IsOk());
    ASSERT_TRUE(controller.OpenProjectPath(corruptProject.projectPath).IsOk());

    std::filesystem::remove(missingProject.projectPath);
    auto missing = controller.OpenProjectPath(missingProject.projectPath);
    ASSERT_TRUE(missing.IsErr());
    ASSERT_TRUE(controller
                    .RecordRecentOpenFailure(missingProject.id, missing.GetError(),
                                             std::string(missing.GetMessage()))
                    .IsOk());

    WriteText(corruptProject.projectPath, "[project]\nversion = 1\n");
    auto corrupt = controller.OpenProjectPath(corruptProject.projectPath);
    ASSERT_TRUE(corrupt.IsErr());
    ASSERT_TRUE(controller
                    .RecordRecentOpenFailure(corruptProject.id, corrupt.GetError(),
                                             std::string(corrupt.GetMessage()))
                    .IsOk());

    const auto missingIt =
        std::find_if(controller.Index().entries.begin(), controller.Index().entries.end(),
                     [&missingProject](const duct::editor_project::EditorProjectIndexEntry& entry) {
                         return entry.projectId == missingProject.id;
                     });
    const auto corruptIt =
        std::find_if(controller.Index().entries.begin(), controller.Index().entries.end(),
                     [&corruptProject](const duct::editor_project::EditorProjectIndexEntry& entry) {
                         return entry.projectId == corruptProject.id;
                     });
    ASSERT_NE(missingIt, controller.Index().entries.end());
    ASSERT_NE(corruptIt, controller.Index().entries.end());
    EXPECT_EQ(missingIt->state, duct::editor_project::EditorProjectIndexEntryState::Missing);
    EXPECT_EQ(corruptIt->state, duct::editor_project::EditorProjectIndexEntryState::Corrupt);
}

TEST(ProjectLauncherController, RefreshProjectStatusUpdatesRecentRowState) {
    auto temp = duct::tests::TempDir::Create("project_launcher_refresh_status").Unwrap();
    const auto project = CreateProject(temp, "RefreshMe");
    const auto originalManifest = ReadText(project.projectPath);

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_TRUE(controller.ImportProjectPath(project.projectPath).IsOk());

    WriteText(project.projectPath, "[project]\nversion = 1\n");
    auto corruptRefresh = controller.RefreshProjectStatus(project.id);
    ASSERT_TRUE(corruptRefresh.IsOk()) << corruptRefresh.GetMessage();
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].state,
              duct::editor_project::EditorProjectIndexEntryState::Corrupt);

    WriteText(project.projectPath, originalManifest);
    auto validRefresh = controller.RefreshProjectStatus(project.id);
    ASSERT_TRUE(validRefresh.IsOk()) << validRefresh.GetMessage();
    EXPECT_EQ(controller.Index().entries[0].state,
              duct::editor_project::EditorProjectIndexEntryState::Valid);
}

TEST(ProjectLauncherController, ProjectRootForRevealUsesStableProjectId) {
    auto temp = duct::tests::TempDir::Create("project_launcher_reveal_root").Unwrap();
    const auto project = CreateProject(temp, "RevealMe");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_TRUE(controller.ImportProjectPath(project.projectPath).IsOk());

    auto root = controller.ProjectRootForReveal(project.id);

    ASSERT_TRUE(root.IsOk()) << root.GetMessage();
    EXPECT_EQ(root.Unwrap(), std::filesystem::weakly_canonical(project.projectRoot));
}

TEST(ProjectLauncherController, FavoriteRemoveAndMissingUseStableProjectId) {
    auto temp = duct::tests::TempDir::Create("project_launcher_project_id_actions").Unwrap();
    const auto first = CreateProject(temp, "FirstProject");
    const auto second = CreateProject(temp, "SecondProject");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_TRUE(controller.OpenProjectPath(first.projectPath).IsOk());
    ASSERT_TRUE(controller.OpenProjectPath(second.projectPath).IsOk());
    ASSERT_EQ(controller.Index().entries.size(), 2U);

    ASSERT_TRUE(controller.ToggleFavorite(first.id).IsOk());
    const auto firstIt =
        std::find_if(controller.Index().entries.begin(), controller.Index().entries.end(),
                     [&first](const duct::editor_project::EditorProjectIndexEntry& entry) {
                         return entry.projectId == first.id;
                     });
    ASSERT_NE(firstIt, controller.Index().entries.end());
    EXPECT_TRUE(firstIt->favorite);

    ASSERT_TRUE(controller.MarkMissing(second.id, "manifest not found").IsOk());
    const auto secondIt =
        std::find_if(controller.Index().entries.begin(), controller.Index().entries.end(),
                     [&second](const duct::editor_project::EditorProjectIndexEntry& entry) {
                         return entry.projectId == second.id;
                     });
    ASSERT_NE(secondIt, controller.Index().entries.end());
    EXPECT_EQ(secondIt->state, duct::editor_project::EditorProjectIndexEntryState::Missing);
    EXPECT_NE(secondIt->diagnostic.find("manifest not found"), std::string::npos);
    EXPECT_TRUE(controller.LastError().empty());

    ASSERT_TRUE(controller.RemoveRecent(first.id).IsOk());
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].projectId, second.id);
}
