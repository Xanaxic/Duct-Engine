#include "project_manager_controller.h"

#include "engine/core/core.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/tools/editor_project/project_template.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"ProjectManager"};

[[nodiscard]] auto NowUnixSeconds() noexcept -> std::uint64_t {
    using Clock = std::chrono::system_clock;
    const auto now = Clock::now().time_since_epoch();
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now).count();
    if (seconds <= 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(seconds);
}

[[nodiscard]] auto MakeIndexEntry(const config::Project& project)
    -> editor_project::EditorProjectIndexEntry {
    const auto now = NowUnixSeconds();
    return editor_project::EditorProjectIndexEntry{
        .projectId = project.id,
        .displayName = project.name,
        .projectFilePath = project.projectPath,
        .projectRootPath = project.projectRoot,
        .engineVersion = core::VersionString(),
        .lastOpenedUnixSeconds = now,
        .lastSeenUnixSeconds = now,
        .favorite = false,
        .state = editor_project::EditorProjectIndexEntryState::Valid,
    };
}

[[nodiscard]] auto HasDuctProjectExtension(const std::filesystem::path& path) -> bool {
    auto extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return extension == ".ductproj";
}

} // namespace

void LogProjectManagerIndexWarning(std::string_view operation, std::string_view indexWarning) {
    if (indexWarning.empty()) {
        return;
    }

    const std::string operationText{operation};
    const std::string warningText{indexWarning};
    DUCT_LOG_WARN(kLogCategory, "%s succeeded with recent index warning: %s", operationText.c_str(),
                  warningText.c_str());
}

auto ProjectManagerController::Initialize(ProjectManagerDesc desc) -> Result<void> {
    if (desc.indexPath.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "ProjectManager index path is empty",
                                 duct::ErrorSubsystem::Editor);
    }

    indexPath_ = std::move(desc.indexPath);
    lastError_.clear();

    auto loaded = editor_project::LoadProjectIndex(indexPath_);
    if (loaded.IsErr()) {
        state_ = ProjectManagerIndexState::IndexError;
        index_ = editor_project::EditorProjectIndex{};
        if (!lastError_.empty()) {
            lastError_ += "\n";
        }
        lastError_ += "Recent projects index failed to load: ";
        lastError_ += loaded.GetError().Message();
        return Result<void>::Ok();
    }

    index_ = std::move(loaded).Unwrap();
    state_ = index_.entries.empty() ? ProjectManagerIndexState::ReadyEmpty
                                    : ProjectManagerIndexState::ReadyList;
    return Result<void>::Ok();
}

auto ProjectManagerController::IndexState() const noexcept -> ProjectManagerIndexState {
    return state_;
}

auto ProjectManagerController::Index() const noexcept -> const editor_project::EditorProjectIndex& {
    return index_;
}

auto ProjectManagerController::LastError() const noexcept -> const std::string& {
    return lastError_;
}

auto ProjectManagerController::IndexPath() const noexcept -> const std::filesystem::path& {
    return indexPath_;
}

auto ProjectManagerController::OpenProjectPath(const std::filesystem::path& projectPath)
    -> Result<ProjectManagerActionResult> {
    return LoadProjectForManager(projectPath, "Open project");
}

auto ProjectManagerController::ImportProjectPath(const std::filesystem::path& projectPath)
    -> Result<ProjectManagerActionResult> {
    return LoadProjectForManager(projectPath, "Import project");
}

auto ProjectManagerController::ScanProjectFolder(const std::filesystem::path& rootFolder)
    -> Result<ProjectManagerScanResult> {
    auto writable = EnsureIndexWritable();
    if (writable.IsErr()) {
        lastError_ = "Scan project folder failed: " + std::string(writable.GetError().Message());
        return Result<ProjectManagerScanResult>::Err(std::move(writable).TakeError().Code(),
                                                     lastError_, duct::ErrorSubsystem::Editor);
    }
    if (rootFolder.empty()) {
        lastError_ = "Scan project folder failed: folder path is empty";
        return Result<ProjectManagerScanResult>::Err(ErrorCode::InvalidPath, lastError_,
                                                     duct::ErrorSubsystem::Editor);
    }

    std::error_code ec;
    auto root = std::filesystem::weakly_canonical(rootFolder, ec);
    if (ec) {
        lastError_ = "Scan project folder failed: folder does not exist or cannot be resolved: " +
                     rootFolder.string();
        return Result<ProjectManagerScanResult>::Err(ErrorCode::FileNotFound, lastError_,
                                                     duct::ErrorSubsystem::Editor);
    }
    const auto status = std::filesystem::status(root, ec);
    if (ec || !std::filesystem::exists(status) || !std::filesystem::is_directory(status)) {
        lastError_ = "Scan project folder failed: path is not a directory: " + root.string();
        return Result<ProjectManagerScanResult>::Err(ErrorCode::InvalidPath, lastError_,
                                                     duct::ErrorSubsystem::Editor);
    }

    ProjectManagerScanResult result;
    auto draft = index_;
    const std::filesystem::directory_options options =
        std::filesystem::directory_options::skip_permission_denied;
    std::filesystem::recursive_directory_iterator it{root, options, ec};
    if (ec) {
        lastError_ = "Scan project folder failed: cannot enumerate folder: " + ec.message();
        return Result<ProjectManagerScanResult>::Err(ErrorCode::PermissionDenied, lastError_,
                                                     duct::ErrorSubsystem::Editor);
    }
    const std::filesystem::recursive_directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (ec) {
            result.diagnostics.push_back(ProjectManagerScanDiagnostic{
                .projectPath = root,
                .error = Error(ErrorCode::PermissionDenied, "Scan skipped a path: " + ec.message(),
                               ErrorSubsystem::Editor),
            });
            ec.clear();
            continue;
        }
        const auto& entry = *it;
        if (!entry.is_regular_file(ec) || ec || !HasDuctProjectExtension(entry.path())) {
            ec.clear();
            continue;
        }

        ++result.scannedProjectFiles;
        const auto projectPathText = entry.path().string();
        auto project = config::LoadProject(projectPathText.c_str());
        if (project.IsErr()) {
            ++result.failedProjects;
            result.diagnostics.push_back(ProjectManagerScanDiagnostic{
                .projectPath = entry.path(),
                .error = project.GetError(),
            });
            continue;
        }

        auto upsert = UpsertIntoDraft(draft, project.Unwrap());
        if (upsert.IsErr()) {
            ++result.failedProjects;
            result.diagnostics.push_back(ProjectManagerScanDiagnostic{
                .projectPath = entry.path(),
                .error = upsert.GetError(),
            });
            continue;
        }
        ++result.importedProjects;
    }

    if (result.importedProjects > 0) {
        auto saved = CommitIndex(std::move(draft));
        if (saved.IsErr()) {
            result.indexWarning = "Project scan found valid projects, but recent projects index "
                                  "was not updated: " +
                                  std::string(saved.GetError().Message());
            lastError_ = result.indexWarning;
            return Result<ProjectManagerScanResult>::Ok(std::move(result));
        }
    }

    if (result.failedProjects > 0) {
        lastError_ = "Project scan completed with " + std::to_string(result.failedProjects) +
                     " failed project file(s)";
    } else {
        lastError_.clear();
    }
    return Result<ProjectManagerScanResult>::Ok(std::move(result));
}

auto ProjectManagerController::LoadProjectForManager(const std::filesystem::path& projectPath,
                                                     std::string_view operation)
    -> Result<ProjectManagerActionResult> {
    const auto projectPathText = projectPath.string();
    auto project = config::LoadProject(projectPathText.c_str());
    if (project.IsErr()) {
        lastError_ =
            std::string(operation) + " failed: " + std::string(project.GetError().Message());
        return Result<ProjectManagerActionResult>::Err(std::move(project).TakeError().Code(),
                                                       lastError_, duct::ErrorSubsystem::Editor);
    }

    auto value = std::move(project).Unwrap();
    auto indexWrite = UpsertAndSave(value);
    ProjectManagerActionResult result{.project = std::move(value)};
    if (indexWrite.IsErr()) {
        result.indexWarning = std::string(operation) +
                              " succeeded, but recent projects index was not updated: " +
                              std::string(indexWrite.GetError().Message());
        lastError_ = result.indexWarning;
        return Result<ProjectManagerActionResult>::Ok(std::move(result));
    }

    lastError_.clear();
    return Result<ProjectManagerActionResult>::Ok(std::move(result));
}

auto ProjectManagerController::CreateProject(std::string projectName,
                                             const std::filesystem::path& targetParentDir)
    -> Result<ProjectManagerActionResult> {
    auto created =
        editor_project::CreateProjectFromTemplate(editor_project::CreateProjectTemplateDesc{
            .projectName = std::move(projectName),
            .targetParentDir = targetParentDir,
            .targetPolicy = editor_project::CreateProjectTargetPolicy::RequireMissingTarget,
        });
    if (created.IsErr()) {
        auto error =
            std::move(created).TakeError().WithContext("ProjectManagerController::CreateProject");
        lastError_ = "Create project failed: " + FormatError(error);
        return Result<ProjectManagerActionResult>::Err(std::move(error));
    }

    auto value = std::move(created).Unwrap();
    auto indexWrite = UpsertAndSave(value);
    ProjectManagerActionResult result{.project = std::move(value)};
    if (indexWrite.IsErr()) {
        result.indexWarning = "Project created, but recent projects index was not updated: " +
                              std::string(indexWrite.GetError().Message());
        lastError_ = result.indexWarning;
        return Result<ProjectManagerActionResult>::Ok(std::move(result));
    }

    lastError_.clear();
    return Result<ProjectManagerActionResult>::Ok(std::move(result));
}

auto ProjectManagerController::RecordRecentOpenFailure(core::ProjectId projectId, ErrorCode error,
                                                       std::string diagnostic) -> Result<void> {
    if (projectId.IsNull()) {
        lastError_ = "ProjectManager recent failure requires ProjectId";
        return Result<void>::Err(ErrorCode::InvalidData, lastError_, duct::ErrorSubsystem::Editor);
    }

    lastError_ = std::move(diagnostic);
    if (error == ErrorCode::FileNotFound) {
        return SetRecentStateAndSave(
            projectId, editor_project::EditorProjectIndexEntryState::Missing, lastError_, true);
    }
    if (error == ErrorCode::FileCorrupted || error == ErrorCode::InvalidData) {
        return SetRecentStateAndSave(
            projectId, editor_project::EditorProjectIndexEntryState::Corrupt, lastError_, true);
    }

    return Result<void>::Ok();
}

auto ProjectManagerController::RecordRecentOpenFailure(core::ProjectId projectId,
                                                       const Error& error) -> Result<void> {
    return RecordRecentOpenFailure(projectId, error.Code(), FormatError(error));
}

auto ProjectManagerController::RefreshProjectStatus(core::ProjectId projectId) -> Result<void> {
    const auto* entry = FindEntry(projectId);
    if (entry == nullptr) {
        lastError_ = "Refresh project failed: ProjectId not found";
        return Result<void>::Err(ErrorCode::FileNotFound, lastError_, duct::ErrorSubsystem::Editor);
    }

    auto project = config::LoadProject(entry->projectFilePath.string().c_str());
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

auto ProjectManagerController::ToggleFavorite(core::ProjectId projectId) -> Result<void> {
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

auto ProjectManagerController::RemoveRecent(core::ProjectId projectId) -> Result<void> {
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

auto ProjectManagerController::MarkMissing(core::ProjectId projectId, std::string diagnostic)
    -> Result<void> {
    return SetRecentStateAndSave(projectId, editor_project::EditorProjectIndexEntryState::Missing,
                                 std::move(diagnostic), false);
}

auto ProjectManagerController::ResetRecentIndex() -> Result<void> {
    editor_project::EditorProjectIndex emptyIndex;
    auto saved = CommitIndex(std::move(emptyIndex));
    if (saved.IsErr()) {
        lastError_ = "Recent projects reset failed: " + std::string(saved.GetError().Message());
        return Result<void>::Err(std::move(saved).TakeError().Code(), lastError_,
                                 duct::ErrorSubsystem::Editor);
    }
    lastError_.clear();
    return Result<void>::Ok();
}

auto ProjectManagerController::ProjectRootForReveal(core::ProjectId projectId) const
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

auto ProjectManagerController::UpsertAndSave(const config::Project& project) -> Result<void> {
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

auto ProjectManagerController::UpsertIntoDraft(editor_project::EditorProjectIndex& draft,
                                               const config::Project& project) const
    -> Result<void> {
    auto entry = MakeIndexEntry(project);
    const auto existing =
        std::find_if(draft.entries.begin(), draft.entries.end(),
                     [&project](const editor_project::EditorProjectIndexEntry& candidate) {
                         return candidate.projectId == project.id;
                     });
    if (existing != draft.entries.end()) {
        entry.favorite = existing->favorite;
    }
    return editor_project::UpsertProjectIndexEntry(draft, std::move(entry));
}

auto ProjectManagerController::SetRecentStateAndSave(
    core::ProjectId projectId, editor_project::EditorProjectIndexEntryState state,
    std::string diagnostic, bool keepDiagnosticVisible) -> Result<void> {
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

auto ProjectManagerController::FindEntry(core::ProjectId projectId) const
    -> const editor_project::EditorProjectIndexEntry* {
    const auto entry =
        std::find_if(index_.entries.begin(), index_.entries.end(),
                     [projectId](const editor_project::EditorProjectIndexEntry& candidate) {
                         return candidate.projectId == projectId;
                     });
    return entry == index_.entries.end() ? nullptr : &*entry;
}

auto ProjectManagerController::CommitIndex(editor_project::EditorProjectIndex nextIndex)
    -> Result<void> {
    auto saved = editor_project::SaveProjectIndexAtomic(nextIndex, indexPath_);
    if (saved.IsErr()) {
        return saved;
    }
    index_ = std::move(nextIndex);
    state_ = index_.entries.empty() ? ProjectManagerIndexState::ReadyEmpty
                                    : ProjectManagerIndexState::ReadyList;
    return Result<void>::Ok();
}

auto ProjectManagerController::EnsureIndexWritable() const -> Result<void> {
    if (state_ == ProjectManagerIndexState::IndexError) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "recent projects index repair required before writing " +
                                     indexPath_.string(),
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
