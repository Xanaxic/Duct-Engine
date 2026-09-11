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

namespace duct::editor::project_manager {

enum class IndexState {
    ReadyEmpty,
    ReadyList,
    IndexError,
};

struct Desc {
    std::filesystem::path indexPath;
};

struct ActionResult {
    config::Project project;
    std::string indexWarning{};
};

void LogIndexWarning(std::string_view operation, std::string_view indexWarning);

class Controller {
  public:
    [[nodiscard]] auto Initialize(Desc desc) -> Result<void>;

    [[nodiscard]] auto IndexState() const noexcept -> project_manager::IndexState;
    [[nodiscard]] auto Index() const noexcept -> const editor_project::ProjectIndex&;
    [[nodiscard]] auto LastError() const noexcept -> const std::string&;
    [[nodiscard]] auto IndexPath() const noexcept -> const std::filesystem::path&;

    [[nodiscard]] auto OpenProjectPath(const std::filesystem::path& projectPath)
        -> Result<ActionResult>;
    [[nodiscard]] auto ImportProjectPath(const std::filesystem::path& projectPath)
        -> Result<ActionResult>;
    [[nodiscard]] auto PrepareProjectFolderScan(std::filesystem::path rootFolder,
                                                std::uint64_t generation) const
        -> Result<ScanRequest>;
    [[nodiscard]] auto CommitProjectFolderScan(ScanWorkerResult result) -> Result<ScanResult>;
    [[nodiscard]] auto CreateProject(std::string projectName,
                                     const std::filesystem::path& targetParentDir)
        -> Result<ActionResult>;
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
                                             std::string_view operation) -> Result<ActionResult>;
    [[nodiscard]] auto UpsertAndSave(const config::Project& project) -> Result<void>;
    [[nodiscard]] auto UpsertIntoDraft(editor_project::ProjectIndex& draft,
                                       const config::Project& project) const -> Result<void>;
    [[nodiscard]] auto SetRecentStateAndSave(core::ProjectId projectId,
                                             editor_project::ProjectIndexEntryState state,
                                             std::string diagnostic, bool keepDiagnosticVisible)
        -> Result<void>;
    [[nodiscard]] auto FindEntry(core::ProjectId projectId) const
        -> const editor_project::ProjectIndexEntry*;
    [[nodiscard]] auto CommitIndex(editor_project::ProjectIndex nextIndex) -> Result<void>;
    [[nodiscard]] auto EnsureIndexWritable() const -> Result<void>;

    project_manager::IndexState state_ = project_manager::IndexState::ReadyEmpty;
    std::filesystem::path indexPath_;
    editor_project::ProjectIndex index_{};
    std::string lastError_;
    std::uint64_t indexRevision_ = 1;
};

} // namespace duct::editor::project_manager
