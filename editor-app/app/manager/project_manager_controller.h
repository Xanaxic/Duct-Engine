#pragma once

#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/tools/editor_project/project_index.h"

#include "editor-app/app/manager/project_manager/product/project_manager_scan_operation.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

enum class ProjectManagerIndexState {
    ReadyEmpty,
    ReadyList,
    IndexError,
};

struct ProjectManagerDesc {
    std::filesystem::path indexPath;
};

struct ProjectManagerActionResult {
    config::Project project;
    std::string indexWarning{};
};

void LogProjectManagerIndexWarning(std::string_view operation, std::string_view indexWarning);

class ProjectManagerController {
  public:
    [[nodiscard]] auto Initialize(ProjectManagerDesc desc) -> Result<void>;

    [[nodiscard]] auto IndexState() const noexcept -> ProjectManagerIndexState;
    [[nodiscard]] auto Index() const noexcept -> const editor_project::EditorProjectIndex&;
    [[nodiscard]] auto LastError() const noexcept -> const std::string&;
    [[nodiscard]] auto IndexPath() const noexcept -> const std::filesystem::path&;

    [[nodiscard]] auto OpenProjectPath(const std::filesystem::path& projectPath)
        -> Result<ProjectManagerActionResult>;
    [[nodiscard]] auto ImportProjectPath(const std::filesystem::path& projectPath)
        -> Result<ProjectManagerActionResult>;
    [[nodiscard]] auto PrepareProjectFolderScan(std::filesystem::path rootFolder,
                                                std::uint64_t generation) const
        -> Result<ProjectManagerScanRequest>;
    [[nodiscard]] auto CommitProjectFolderScan(ProjectManagerScanWorkerResult result)
        -> Result<ProjectManagerScanResult>;
    [[nodiscard]] auto CreateProject(std::string projectName,
                                     const std::filesystem::path& targetParentDir)
        -> Result<ProjectManagerActionResult>;
    [[nodiscard]] auto RecordRecentOpenFailure(core::ProjectId projectId, ErrorCode error,
                                               std::string diagnostic) -> Result<void>;
    [[nodiscard]] auto RecordRecentOpenFailure(core::ProjectId projectId, const Error& error)
        -> Result<void>;
    [[nodiscard]] auto RefreshProjectStatus(core::ProjectId projectId) -> Result<void>;
    [[nodiscard]] auto ToggleFavorite(core::ProjectId projectId) -> Result<void>;
    [[nodiscard]] auto RemoveRecent(core::ProjectId projectId) -> Result<void>;
    [[nodiscard]] auto MarkMissing(core::ProjectId projectId, std::string diagnostic)
        -> Result<void>;
    [[nodiscard]] auto ResetRecentIndex() -> Result<void>;
    [[nodiscard]] auto ProjectRootForReveal(core::ProjectId projectId) const
        -> Result<std::filesystem::path>;

  private:
    [[nodiscard]] auto LoadProjectForManager(const std::filesystem::path& projectPath,
                                             std::string_view operation)
        -> Result<ProjectManagerActionResult>;
    [[nodiscard]] auto UpsertAndSave(const config::Project& project) -> Result<void>;
    [[nodiscard]] auto UpsertIntoDraft(editor_project::EditorProjectIndex& draft,
                                       const config::Project& project) const -> Result<void>;
    [[nodiscard]] auto SetRecentStateAndSave(core::ProjectId projectId,
                                             editor_project::EditorProjectIndexEntryState state,
                                             std::string diagnostic, bool keepDiagnosticVisible)
        -> Result<void>;
    [[nodiscard]] auto FindEntry(core::ProjectId projectId) const
        -> const editor_project::EditorProjectIndexEntry*;
    [[nodiscard]] auto CommitIndex(editor_project::EditorProjectIndex nextIndex) -> Result<void>;
    [[nodiscard]] auto EnsureIndexWritable() const -> Result<void>;

    ProjectManagerIndexState state_ = ProjectManagerIndexState::ReadyEmpty;
    std::filesystem::path indexPath_;
    editor_project::EditorProjectIndex index_{};
    std::string lastError_;
    std::uint64_t indexRevision_ = 1;
};

} // namespace duct::editor
