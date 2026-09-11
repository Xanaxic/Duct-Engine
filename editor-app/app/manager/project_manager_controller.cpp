#include "project_manager_controller.h"

#include "engine/core/core.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/tools/editor_project/project_template.h"

#include <algorithm>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

namespace duct::editor::project_manager {

namespace {

constexpr log::Category kLogCategory{"ProjectManager"};

} // namespace

void LogIndexWarning(std::string_view operation, std::string_view indexWarning) {
    if (indexWarning.empty()) {
        return;
    }

    const std::string operationText{operation};
    const std::string warningText{indexWarning};
    DUCT_LOG_WARN(kLogCategory, "%s succeeded with recent index warning: %s", operationText.c_str(),
                  warningText.c_str());
}

auto Controller::Initialize(Desc desc) -> Result<void> {
    if (desc.indexPath.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "ProjectManager index path is empty",
                                 duct::ErrorSubsystem::Editor);
    }

    indexPath_ = std::move(desc.indexPath);
    lastError_.clear();

    auto loaded = editor_project::LoadProjectIndex(indexPath_);
    if (loaded.IsErr()) {
        state_ = project_manager::IndexState::IndexError;
        index_ = editor_project::ProjectIndex{};
        if (!lastError_.empty()) {
            lastError_ += "\n";
        }
        lastError_ += "Recent projects index failed to load: ";
        lastError_ += loaded.GetError().Message();
        return Result<void>::Ok();
    }

    index_ = std::move(loaded).Unwrap();
    state_ = index_.entries.empty() ? project_manager::IndexState::ReadyEmpty
                                    : project_manager::IndexState::ReadyList;
    return Result<void>::Ok();
}

auto Controller::IndexState() const noexcept -> project_manager::IndexState {
    return state_;
}

auto Controller::Index() const noexcept -> const editor_project::ProjectIndex& {
    return index_;
}

auto Controller::LastError() const noexcept -> const std::string& {
    return lastError_;
}

auto Controller::IndexPath() const noexcept -> const std::filesystem::path& {
    return indexPath_;
}

auto Controller::OpenProjectPath(const std::filesystem::path& projectPath) -> Result<ActionResult> {
    return LoadProjectForManager(projectPath, "Open project");
}

auto Controller::ImportProjectPath(const std::filesystem::path& projectPath)
    -> Result<ActionResult> {
    return LoadProjectForManager(projectPath, "Import project");
}

auto Controller::PrepareProjectFolderScan(std::filesystem::path rootFolder,
                                          std::uint64_t generation) const -> Result<ScanRequest> {
    DUCT_TRY(EnsureIndexWritable());
    if (rootFolder.empty()) {
        return Result<ScanRequest>::Err(ErrorCode::InvalidPath,
                                        "Scan project folder failed: folder path is empty",
                                        duct::ErrorSubsystem::Editor);
    }
    return Result<ScanRequest>::Ok(ScanRequest{
        .generation = generation,
        .baseIndexRevision = indexRevision_,
        .rootFolder = std::move(rootFolder),
        .indexDraft = index_,
    });
}

auto Controller::CommitProjectFolderScan(ScanWorkerResult result) -> Result<ScanResult> {
    if (result.cancelled) {
        return Result<ScanResult>::Err(ErrorCode::InvalidState,
                                       "Cancelled ProjectManager scan cannot commit an index draft",
                                       duct::ErrorSubsystem::Editor);
    }
    if (result.baseIndexRevision != indexRevision_) {
        return Result<ScanResult>::Err(
            ErrorCode::InvalidState,
            "ProjectManager scan index draft is stale because the live index changed",
            duct::ErrorSubsystem::Editor);
    }

    auto report = std::move(result.report);
    if (report.importedProjects > 0) {
        auto saved = CommitIndex(std::move(result.indexDraft));
        if (saved.IsErr()) {
            report.indexWarning =
                "Project scan found valid projects, but recent projects index was not updated: " +
                std::string(saved.GetError().Message());
            lastError_ = report.indexWarning;
            return Result<ScanResult>::Ok(std::move(report));
        }
    }

    if (report.failedProjects > 0) {
        lastError_ = "Project scan completed with " + std::to_string(report.failedProjects) +
                     " failed project file(s)";
    } else {
        lastError_.clear();
    }
    return Result<ScanResult>::Ok(std::move(report));
}

auto Controller::LoadProjectForManager(const std::filesystem::path& projectPath,
                                       std::string_view operation) -> Result<ActionResult> {
    auto project = config::LoadProject(projectPath);
    if (project.IsErr()) {
        lastError_ =
            std::string(operation) + " failed: " + std::string(project.GetError().Message());
        return Result<ActionResult>::Err(std::move(project).TakeError().Code(), lastError_,
                                         duct::ErrorSubsystem::Editor);
    }

    auto value = std::move(project).Unwrap();
    auto indexWrite = UpsertAndSave(value);
    ActionResult result{.project = std::move(value)};
    if (indexWrite.IsErr()) {
        result.indexWarning = std::string(operation) +
                              " succeeded, but recent projects index was not updated: " +
                              std::string(indexWrite.GetError().Message());
        lastError_ = result.indexWarning;
        return Result<ActionResult>::Ok(std::move(result));
    }

    lastError_.clear();
    return Result<ActionResult>::Ok(std::move(result));
}

auto Controller::CreateProject(std::string projectName,
                               const std::filesystem::path& targetParentDir)
    -> Result<ActionResult> {
    auto created =
        editor_project::CreateProjectFromTemplate(editor_project::ProjectCreateDesc{
            .projectName = std::move(projectName),
            .targetParentDir = targetParentDir,
            .targetPolicy = editor_project::TargetPolicy::RequireMissingTarget,
        });
    if (created.IsErr()) {
        auto error =
            std::move(created).TakeError().WithContext("project_manager::Controller::CreateProject");
        lastError_ = "Create project failed: " + FormatError(error);
        return Result<ActionResult>::Err(std::move(error));
    }

    auto value = std::move(created).Unwrap();
    auto indexWrite = UpsertAndSave(value);
    ActionResult result{.project = std::move(value)};
    if (indexWrite.IsErr()) {
        result.indexWarning = "Project created, but recent projects index was not updated: " +
                              std::string(indexWrite.GetError().Message());
        lastError_ = result.indexWarning;
        return Result<ActionResult>::Ok(std::move(result));
    }

    lastError_.clear();
    return Result<ActionResult>::Ok(std::move(result));
}

auto Controller::RecordRecentOpenFailure(core::ProjectId projectId, ErrorCode error,
                                         std::string diagnostic) -> Result<void> {
    if (projectId.IsNull()) {
        lastError_ = "ProjectManager recent failure requires ProjectId";
        return Result<void>::Err(ErrorCode::InvalidData, lastError_, duct::ErrorSubsystem::Editor);
    }

    lastError_ = std::move(diagnostic);
    if (error == ErrorCode::FileNotFound) {
        return SetRecentStateAndSave(
            projectId, editor_project::ProjectIndexEntryState::Missing, lastError_, true);
    }
    if (error == ErrorCode::FileCorrupted || error == ErrorCode::InvalidData ||
        error == ErrorCode::InvalidPath || error == ErrorCode::SchemaVersionMismatch) {
        return SetRecentStateAndSave(
            projectId, editor_project::ProjectIndexEntryState::Corrupt, lastError_, true);
    }

    return Result<void>::Ok();
}

auto Controller::RecordRecentOpenFailure(core::ProjectId projectId, const Error& error)
    -> Result<void> {
    return RecordRecentOpenFailure(projectId, error.Code(), FormatError(error));
}

auto Controller::RefreshProjectStatus(core::ProjectId projectId) -> Result<void> {
    const auto* entry = FindEntry(projectId);
    if (entry == nullptr) {
        lastError_ = "Refresh project failed: ProjectId not found";
        return Result<void>::Err(ErrorCode::FileNotFound, lastError_, duct::ErrorSubsystem::Editor);
    }

    auto project = config::LoadProject(entry->projectFilePath);
    if (project.IsOk()) {
        auto saved = UpsertAndSave(project.Unwrap());
        if (saved.IsErr()) {
            lastError_ = "Refresh project failed: " + std::string(saved.GetError().Message());
            return Result<void>::Err(std::move(saved).TakeError().Code(), lastError_,
                                     duct::ErrorSubsystem::Editor);
        }
        lastError_.clear();
        return Result<void>::Ok();
    }

    return RecordRecentOpenFailure(projectId, project.GetError());
}

auto Controller::ToggleFavorite(core::ProjectId projectId) -> Result<void> {
    auto writable = EnsureIndexWritable();
    if (writable.IsErr()) {
        lastError_ = "Favorite update failed: " + std::string(writable.GetError().Message());
        return Result<void>::Err(std::move(writable).TakeError().Code(), lastError_,
                                 duct::ErrorSubsystem::Editor);
    }
    if (projectId.IsNull()) {
        lastError_ = "ProjectManager favorite requires ProjectId";
        return Result<void>::Err(ErrorCode::InvalidData, lastError_, duct::ErrorSubsystem::Editor);
    }

    auto draft = index_;
    for (auto& entry : draft.entries) {
        if (entry.projectId == projectId) {
            entry.favorite = !entry.favorite;
            auto saved = CommitIndex(std::move(draft));
            if (saved.IsErr()) {
                lastError_ = "Favorite update failed: " + std::string(saved.GetError().Message());
                return Result<void>::Err(std::move(saved).TakeError().Code(), lastError_,
                                         duct::ErrorSubsystem::Editor);
            }
            lastError_.clear();
            return Result<void>::Ok();
        }
    }
    lastError_ = "ProjectManager favorite ProjectId not found";
    return Result<void>::Err(ErrorCode::FileNotFound, lastError_, duct::ErrorSubsystem::Editor);
}

auto Controller::RemoveRecent(core::ProjectId projectId) -> Result<void> {
    auto writable = EnsureIndexWritable();
    if (writable.IsErr()) {
        lastError_ = "Remove recent project failed: " + std::string(writable.GetError().Message());
        return Result<void>::Err(std::move(writable).TakeError().Code(), lastError_,
                                 duct::ErrorSubsystem::Editor);
    }

    auto draft = index_;
    auto removed = editor_project::RemoveProjectIndexEntry(draft, projectId);
    if (removed.IsErr()) {
        lastError_ = "Remove recent project failed: " + std::string(removed.GetError().Message());
        return Result<void>::Err(std::move(removed).TakeError().Code(), lastError_,
                                 duct::ErrorSubsystem::Editor);
    }
    auto saved = CommitIndex(std::move(draft));
    if (saved.IsErr()) {
        lastError_ = "Remove recent project failed: " + std::string(saved.GetError().Message());
        return Result<void>::Err(std::move(saved).TakeError().Code(), lastError_,
                                 duct::ErrorSubsystem::Editor);
    }
    lastError_.clear();
    return Result<void>::Ok();
}

auto Controller::MarkMissing(core::ProjectId projectId, std::string diagnostic) -> Result<void> {
    return SetRecentStateAndSave(projectId, editor_project::ProjectIndexEntryState::Missing,
                                 std::move(diagnostic), false);
}

auto Controller::ResetRecentIndex() -> Result<void> {
    editor_project::ProjectIndex emptyIndex;
    auto saved = CommitIndex(std::move(emptyIndex));
    if (saved.IsErr()) {
        lastError_ = "Recent projects reset failed: " + std::string(saved.GetError().Message());
        return Result<void>::Err(std::move(saved).TakeError().Code(), lastError_,
                                 duct::ErrorSubsystem::Editor);
    }
    lastError_.clear();
    return Result<void>::Ok();
}

auto Controller::ProjectRootForReveal(core::ProjectId projectId) const
    -> Result<std::filesystem::path> {
    const auto* entry = FindEntry(projectId);
    if (entry == nullptr) {
        return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                  "ProjectId not found in recent projects index",
                                                  duct::ErrorSubsystem::Editor);
    }
    if (entry->projectRootPath.empty()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Project root path is empty", duct::ErrorSubsystem::Editor);
    }
    return Result<std::filesystem::path>::Ok(entry->projectRootPath);
}

auto Controller::UpsertAndSave(const config::Project& project) -> Result<void> {
    auto writable = EnsureIndexWritable();
    if (writable.IsErr()) {
        return writable;
    }

    auto draft = index_;
    auto upsert = UpsertIntoDraft(draft, project);
    if (upsert.IsErr()) {
        return upsert;
    }
    return CommitIndex(std::move(draft));
}

auto Controller::UpsertIntoDraft(editor_project::ProjectIndex& draft,
                                 const config::Project& project) const -> Result<void> {
    return UpsertIndexDraft(draft, project);
}

auto Controller::SetRecentStateAndSave(core::ProjectId projectId,
                                       editor_project::ProjectIndexEntryState state,
                                       std::string diagnostic, bool keepDiagnosticVisible)
    -> Result<void> {
    auto writable = EnsureIndexWritable();
    if (writable.IsErr()) {
        lastError_ =
            "Recent project state update failed: " + std::string(writable.GetError().Message());
        return Result<void>::Err(std::move(writable).TakeError().Code(), lastError_,
                                 duct::ErrorSubsystem::Editor);
    }

    auto draft = index_;
    auto marked =
        editor_project::SetProjectIndexEntryState(draft, projectId, state, std::move(diagnostic));
    if (marked.IsErr()) {
        lastError_ =
            "Recent project state update failed: " + std::string(marked.GetError().Message());
        return Result<void>::Err(std::move(marked).TakeError().Code(), lastError_,
                                 duct::ErrorSubsystem::Editor);
    }

    auto saved = CommitIndex(std::move(draft));
    if (saved.IsErr()) {
        lastError_ =
            "Recent project state update failed: " + std::string(saved.GetError().Message());
        return Result<void>::Err(std::move(saved).TakeError().Code(), lastError_,
                                 duct::ErrorSubsystem::Editor);
    }
    if (!keepDiagnosticVisible) {
        lastError_.clear();
    }
    return Result<void>::Ok();
}

auto Controller::FindEntry(core::ProjectId projectId) const
    -> const editor_project::ProjectIndexEntry* {
    const auto entry =
        std::find_if(index_.entries.begin(), index_.entries.end(),
                     [projectId](const editor_project::ProjectIndexEntry& candidate) {
                         return candidate.projectId == projectId;
                     });
    return entry == index_.entries.end() ? nullptr : &*entry;
}

auto Controller::CommitIndex(editor_project::ProjectIndex nextIndex) -> Result<void> {
    auto saved = editor_project::SaveProjectIndexAtomic(nextIndex, indexPath_);
    if (saved.IsErr()) {
        return saved;
    }
    index_ = std::move(nextIndex);
    state_ = index_.entries.empty() ? project_manager::IndexState::ReadyEmpty
                                    : project_manager::IndexState::ReadyList;
    ++indexRevision_;
    if (indexRevision_ == 0) {
        indexRevision_ = 1;
    }
    return Result<void>::Ok();
}

auto Controller::EnsureIndexWritable() const -> Result<void> {
    if (state_ == project_manager::IndexState::IndexError) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "recent projects index repair required before writing " +
                                     indexPath_.string(),
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::project_manager
