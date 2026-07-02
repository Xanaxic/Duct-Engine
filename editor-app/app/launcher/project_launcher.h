#pragma once

#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/tools/editor_project/project_index.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace duct::editor {

enum class ProjectLauncherIndexState {
    ReadyEmpty,
    ReadyList,
    IndexError,
};

struct ProjectLauncherDesc {
    std::filesystem::path indexPath;
    std::string initialError;
};

struct ProjectLauncherResult {
    std::optional<config::Project> selectedProject;
};

struct ProjectLauncherActionResult {
    config::Project project;
    std::string indexWarning;
};

void LogProjectLauncherIndexWarning(std::string_view operation, std::string_view indexWarning);

class ProjectLauncherController {
  public:
    [[nodiscard]] auto Initialize(ProjectLauncherDesc desc) -> Result<void>;

    [[nodiscard]] auto IndexState() const noexcept -> ProjectLauncherIndexState;
    [[nodiscard]] auto Index() const noexcept -> const editor_project::EditorProjectIndex&;
    [[nodiscard]] auto LastError() const noexcept -> const std::string&;
    [[nodiscard]] auto IndexPath() const noexcept -> const std::filesystem::path&;

    [[nodiscard]] auto OpenProjectPath(const std::filesystem::path& projectPath)
        -> Result<ProjectLauncherActionResult>;
    [[nodiscard]] auto CreateProject(std::string projectName,
                                     const std::filesystem::path& targetParentDir)
        -> Result<ProjectLauncherActionResult>;
    [[nodiscard]] auto RecordRecentOpenFailure(core::ProjectId projectId, ErrorCode error,
                                               std::string diagnostic) -> Result<void>;
    [[nodiscard]] auto ToggleFavorite(core::ProjectId projectId) -> Result<void>;
    [[nodiscard]] auto RemoveRecent(core::ProjectId projectId) -> Result<void>;
    [[nodiscard]] auto MarkMissing(core::ProjectId projectId, std::string diagnostic)
        -> Result<void>;
    [[nodiscard]] auto ResetRecentIndex() -> Result<void>;

  private:
    [[nodiscard]] auto UpsertAndSave(const config::Project& project) -> Result<void>;
    [[nodiscard]] auto SetRecentStateAndSave(core::ProjectId projectId,
                                             editor_project::EditorProjectIndexEntryState state,
                                             std::string diagnostic, bool keepDiagnosticVisible)
        -> Result<void>;
    [[nodiscard]] auto CommitIndex(editor_project::EditorProjectIndex nextIndex) -> Result<void>;
    [[nodiscard]] auto EnsureIndexWritable() const -> Result<void>;

    ProjectLauncherIndexState state_ = ProjectLauncherIndexState::ReadyEmpty;
    std::filesystem::path indexPath_;
    editor_project::EditorProjectIndex index_{};
    std::string lastError_;
};

} // namespace duct::editor
