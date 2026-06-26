#pragma once

#include "engine/core/config/project_config.h"
#include "engine/core/error/result.h"
#include "engine/tools/editor_project/project_index.h"

#include <filesystem>
#include <optional>
#include <string>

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

class ProjectLauncherController {
  public:
    [[nodiscard]] auto Initialize(ProjectLauncherDesc desc) -> Result<void>;

    [[nodiscard]] auto IndexState() const noexcept -> ProjectLauncherIndexState;
    [[nodiscard]] auto Index() const noexcept -> const editor_project::EditorProjectIndex&;
    [[nodiscard]] auto LastError() const noexcept -> const std::string&;
    [[nodiscard]] auto IndexPath() const noexcept -> const std::filesystem::path&;

    [[nodiscard]] auto OpenProjectPath(const std::filesystem::path& projectPath)
        -> Result<config::Project>;
    [[nodiscard]] auto CreateProject(std::string projectName,
                                     const std::filesystem::path& targetParentDir)
        -> Result<config::Project>;
    [[nodiscard]] auto ToggleFavorite(core::ProjectId projectId) -> Result<void>;
    [[nodiscard]] auto RemoveRecent(core::ProjectId projectId) -> Result<void>;
    [[nodiscard]] auto MarkMissing(core::ProjectId projectId, std::string diagnostic)
        -> Result<void>;

  private:
    [[nodiscard]] auto UpsertAndSave(const config::Project& project) -> Result<void>;
    [[nodiscard]] auto SaveIndex() -> Result<void>;

    ProjectLauncherIndexState state_ = ProjectLauncherIndexState::ReadyEmpty;
    std::filesystem::path indexPath_;
    editor_project::EditorProjectIndex index_{};
    std::string lastError_;
};

} // namespace duct::editor
