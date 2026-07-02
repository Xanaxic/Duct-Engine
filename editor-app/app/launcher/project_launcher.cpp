#include "project_launcher.h"

#include "engine/core/core.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/tools/editor_project/project_template.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"ProjectLauncher"};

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

void LogProjectLauncherIndexWarning(std::string_view operation, std::string_view indexWarning) {
    if (indexWarning.empty()) {
        return;
    }

    const std::string operationText{operation};
    const std::string warningText{indexWarning};
    DUCT_LOG_WARN(kLogCategory, "%s succeeded with recent index warning: %s", operationText.c_str(),
                  warningText.c_str());
}

auto ProjectLauncherController::Initialize(ProjectLauncherDesc desc) -> Result<void> {
    if (desc.indexPath.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "ProjectLauncher index path is empty");
    }

    indexPath_ = std::move(desc.indexPath);
    lastError_ = std::move(desc.initialError);

    auto loaded = editor_project::LoadProjectIndex(indexPath_);
    if (loaded.IsErr()) {
        state_ = ProjectLauncherIndexState::IndexError;
        index_ = editor_project::EditorProjectIndex{};
        if (!lastError_.empty()) {
            lastError_ += "\n";
        }
        lastError_ += "Recent projects index failed to load: ";
        lastError_ += loaded.GetMessage();
        return Result<void>::Ok();
    }

    index_ = std::move(loaded).Unwrap();
    state_ = index_.entries.empty() ? ProjectLauncherIndexState::ReadyEmpty
                                    : ProjectLauncherIndexState::ReadyList;
    return Result<void>::Ok();
}

auto ProjectLauncherController::IndexState() const noexcept -> ProjectLauncherIndexState {
    return state_;
}

auto ProjectLauncherController::Index() const noexcept
    -> const editor_project::EditorProjectIndex& {
    return index_;
}

auto ProjectLauncherController::LastError() const noexcept -> const std::string& {
    return lastError_;
}

auto ProjectLauncherController::IndexPath() const noexcept -> const std::filesystem::path& {
    return indexPath_;
}

auto ProjectLauncherController::OpenProjectPath(const std::filesystem::path& projectPath)
    -> Result<ProjectLauncherActionResult> {
    return LoadProjectForManager(projectPath, "Open project");
}

auto ProjectLauncherController::ImportProjectPath(const std::filesystem::path& projectPath)
    -> Result<ProjectLauncherActionResult> {
    return LoadProjectForManager(projectPath, "Import project");
}

auto ProjectLauncherController::ScanProjectFolder(const std::filesystem::path& rootFolder)
    -> Result<ProjectLauncherScanResult> {
    auto writable = EnsureIndexWritable();
    if (writable.IsErr()) {
        lastError_ = "Scan project folder failed: " + std::string(writable.GetMessage());
        return Result<ProjectLauncherScanResult>::Err(writable.GetError(), lastError_);
    }
    if (rootFolder.empty()) {
        lastError_ = "Scan project folder failed: folder path is empty";
        return Result<ProjectLauncherScanResult>::Err(ErrorCode::InvalidPath, lastError_);
    }

    std::error_code ec;
    auto root = std::filesystem::weakly_canonical(rootFolder, ec);
    if (ec) {
        lastError_ = "Scan project folder failed: folder does not exist or cannot be resolved: " +
                     rootFolder.string();
        return Result<ProjectLauncherScanResult>::Err(ErrorCode::FileNotFound, lastError_);
    }
    const auto status = std::filesystem::status(root, ec);
    if (ec || !std::filesystem::exists(status) || !std::filesystem::is_directory(status)) {
        lastError_ = "Scan project folder failed: path is not a directory: " + root.string();
        return Result<ProjectLauncherScanResult>::Err(ErrorCode::InvalidPath, lastError_);
    }

    ProjectLauncherScanResult result;
    auto draft = index_;
    const std::filesystem::directory_options options =
        std::filesystem::directory_options::skip_permission_denied;
    std::filesystem::recursive_directory_iterator it{root, options, ec};
    if (ec) {
        lastError_ = "Scan project folder failed: cannot enumerate folder: " + ec.message();
        return Result<ProjectLauncherScanResult>::Err(ErrorCode::PermissionDenied, lastError_);
    }
    const std::filesystem::recursive_directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (ec) {
            result.diagnostics.push_back(ProjectLauncherScanDiagnostic{
                .projectPath = root,
                .error = ErrorCode::PermissionDenied,
                .message = "Scan skipped a path: " + ec.message(),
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
            result.diagnostics.push_back(ProjectLauncherScanDiagnostic{
                .projectPath = entry.path(),
                .error = project.GetError(),
                .message = std::string(project.GetMessage()),
            });
            continue;
        }

        auto upsert = UpsertIntoDraft(draft, project.Unwrap());
        if (upsert.IsErr()) {
            ++result.failedProjects;
            result.diagnostics.push_back(ProjectLauncherScanDiagnostic{
                .projectPath = entry.path(),
                .error = upsert.GetError(),
                .message = std::string(upsert.GetMessage()),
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
                                  std::string(saved.GetMessage());
            lastError_ = result.indexWarning;
            return Result<ProjectLauncherScanResult>::Ok(std::move(result));
        }
    }

    if (result.failedProjects > 0) {
        lastError_ = "Project scan completed with " + std::to_string(result.failedProjects) +
                     " failed project file(s)";
    } else {
        lastError_.clear();
    }
    return Result<ProjectLauncherScanResult>::Ok(std::move(result));
}

auto ProjectLauncherController::LoadProjectForManager(const std::filesystem::path& projectPath,
                                                      std::string_view operation)
    -> Result<ProjectLauncherActionResult> {
    const auto projectPathText = projectPath.string();
    auto project = config::LoadProject(projectPathText.c_str());
    if (project.IsErr()) {
        lastError_ = std::string(operation) + " failed: " + std::string(project.GetMessage());
        return Result<ProjectLauncherActionResult>::Err(project.GetError(), lastError_);
    }

    auto value = std::move(project).Unwrap();
    auto indexWrite = UpsertAndSave(value);
    ProjectLauncherActionResult result{.project = std::move(value)};
    if (indexWrite.IsErr()) {
        result.indexWarning = std::string(operation) +
                              " succeeded, but recent projects index was not updated: " +
                              std::string(indexWrite.GetMessage());
        lastError_ = result.indexWarning;
        return Result<ProjectLauncherActionResult>::Ok(std::move(result));
    }

    lastError_.clear();
    return Result<ProjectLauncherActionResult>::Ok(std::move(result));
}

auto ProjectLauncherController::CreateProject(std::string projectName,
                                              const std::filesystem::path& targetParentDir)
    -> Result<ProjectLauncherActionResult> {
    auto created =
        editor_project::CreateProjectFromTemplate(editor_project::CreateProjectTemplateDesc{
            .projectName = std::move(projectName),
            .targetParentDir = targetParentDir,
        });
    if (created.IsErr()) {
        lastError_ = "Create project failed: " + std::string(created.GetMessage());
        return Result<ProjectLauncherActionResult>::Err(created.GetError(), lastError_);
    }

    auto value = std::move(created).Unwrap();
    auto indexWrite = UpsertAndSave(value);
    ProjectLauncherActionResult result{.project = std::move(value)};
    if (indexWrite.IsErr()) {
        result.indexWarning = "Project created, but recent projects index was not updated: " +
                              std::string(indexWrite.GetMessage());
        lastError_ = result.indexWarning;
        return Result<ProjectLauncherActionResult>::Ok(std::move(result));
    }

    lastError_.clear();
    return Result<ProjectLauncherActionResult>::Ok(std::move(result));
}

auto ProjectLauncherController::RecordRecentOpenFailure(core::ProjectId projectId, ErrorCode error,
                                                        std::string diagnostic) -> Result<void> {
    if (projectId.IsNull()) {
        lastError_ = "ProjectLauncher recent failure requires ProjectId";
        return Result<void>::Err(ErrorCode::InvalidData, lastError_);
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

auto ProjectLauncherController::RefreshProjectStatus(core::ProjectId projectId) -> Result<void> {
    const auto* entry = FindEntry(projectId);
    if (entry == nullptr) {
        lastError_ = "Refresh project failed: ProjectId not found";
        return Result<void>::Err(ErrorCode::FileNotFound, lastError_);
    }

    auto project = config::LoadProject(entry->projectFilePath.string().c_str());
    if (project.IsOk()) {
        auto saved = UpsertAndSave(project.Unwrap());
        if (saved.IsErr()) {
            lastError_ = "Refresh project failed: " + std::string(saved.GetMessage());
            return Result<void>::Err(saved.GetError(), lastError_);
        }
        lastError_.clear();
        return Result<void>::Ok();
    }

    return RecordRecentOpenFailure(projectId, project.GetError(), std::string(project.GetMessage()));
}

auto ProjectLauncherController::ToggleFavorite(core::ProjectId projectId) -> Result<void> {
    auto writable = EnsureIndexWritable();
    if (writable.IsErr()) {
        lastError_ = "Favorite update failed: " + std::string(writable.GetMessage());
        return Result<void>::Err(writable.GetError(), lastError_);
    }
    if (projectId.IsNull()) {
        lastError_ = "ProjectLauncher favorite requires ProjectId";
        return Result<void>::Err(ErrorCode::InvalidData, lastError_);
    }

    auto draft = index_;
    for (auto& entry : draft.entries) {
        if (entry.projectId == projectId) {
            entry.favorite = !entry.favorite;
            auto saved = CommitIndex(std::move(draft));
            if (saved.IsErr()) {
                lastError_ = "Favorite update failed: " + std::string(saved.GetMessage());
                return Result<void>::Err(saved.GetError(), lastError_);
            }
            lastError_.clear();
            return Result<void>::Ok();
        }
    }
    lastError_ = "ProjectLauncher favorite ProjectId not found";
    return Result<void>::Err(ErrorCode::FileNotFound, lastError_);
}

auto ProjectLauncherController::RemoveRecent(core::ProjectId projectId) -> Result<void> {
    auto writable = EnsureIndexWritable();
    if (writable.IsErr()) {
        lastError_ = "Remove recent project failed: " + std::string(writable.GetMessage());
        return Result<void>::Err(writable.GetError(), lastError_);
    }

    auto draft = index_;
    auto removed = editor_project::RemoveProjectIndexEntry(draft, projectId);
    if (removed.IsErr()) {
        lastError_ = "Remove recent project failed: " + std::string(removed.GetMessage());
        return Result<void>::Err(removed.GetError(), lastError_);
    }
    auto saved = CommitIndex(std::move(draft));
    if (saved.IsErr()) {
        lastError_ = "Remove recent project failed: " + std::string(saved.GetMessage());
        return Result<void>::Err(saved.GetError(), lastError_);
    }
    lastError_.clear();
    return Result<void>::Ok();
}

auto ProjectLauncherController::MarkMissing(core::ProjectId projectId, std::string diagnostic)
    -> Result<void> {
    return SetRecentStateAndSave(projectId, editor_project::EditorProjectIndexEntryState::Missing,
                                 std::move(diagnostic), false);
}

auto ProjectLauncherController::ResetRecentIndex() -> Result<void> {
    editor_project::EditorProjectIndex emptyIndex;
    auto saved = CommitIndex(std::move(emptyIndex));
    if (saved.IsErr()) {
        lastError_ = "Recent projects reset failed: " + std::string(saved.GetMessage());
        return Result<void>::Err(saved.GetError(), lastError_);
    }
    lastError_.clear();
    return Result<void>::Ok();
}

auto ProjectLauncherController::ProjectRootForReveal(core::ProjectId projectId) const
    -> Result<std::filesystem::path> {
    const auto* entry = FindEntry(projectId);
    if (entry == nullptr) {
        return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                  "ProjectId not found in recent projects index");
    }
    if (entry->projectRootPath.empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Project root path is empty");
    }
    return Result<std::filesystem::path>::Ok(entry->projectRootPath);
}

auto ProjectLauncherController::UpsertAndSave(const config::Project& project) -> Result<void> {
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

auto ProjectLauncherController::UpsertIntoDraft(editor_project::EditorProjectIndex& draft,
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

auto ProjectLauncherController::SetRecentStateAndSave(
    core::ProjectId projectId, editor_project::EditorProjectIndexEntryState state,
    std::string diagnostic, bool keepDiagnosticVisible) -> Result<void> {
    auto writable = EnsureIndexWritable();
    if (writable.IsErr()) {
        lastError_ = "Recent project state update failed: " + std::string(writable.GetMessage());
        return Result<void>::Err(writable.GetError(), lastError_);
    }

    auto draft = index_;
    auto marked =
        editor_project::SetProjectIndexEntryState(draft, projectId, state, std::move(diagnostic));
    if (marked.IsErr()) {
        lastError_ = "Recent project state update failed: " + std::string(marked.GetMessage());
        return Result<void>::Err(marked.GetError(), lastError_);
    }

    auto saved = CommitIndex(std::move(draft));
    if (saved.IsErr()) {
        lastError_ = "Recent project state update failed: " + std::string(saved.GetMessage());
        return Result<void>::Err(saved.GetError(), lastError_);
    }
    if (!keepDiagnosticVisible) {
        lastError_.clear();
    }
    return Result<void>::Ok();
}

auto ProjectLauncherController::FindEntry(core::ProjectId projectId) const
    -> const editor_project::EditorProjectIndexEntry* {
    const auto entry =
        std::find_if(index_.entries.begin(), index_.entries.end(),
                     [projectId](const editor_project::EditorProjectIndexEntry& candidate) {
                         return candidate.projectId == projectId;
                     });
    return entry == index_.entries.end() ? nullptr : &*entry;
}

auto ProjectLauncherController::CommitIndex(editor_project::EditorProjectIndex nextIndex)
    -> Result<void> {
    auto saved = editor_project::SaveProjectIndexAtomic(nextIndex, indexPath_);
    if (saved.IsErr()) {
        return saved;
    }
    index_ = std::move(nextIndex);
    state_ = index_.entries.empty() ? ProjectLauncherIndexState::ReadyEmpty
                                    : ProjectLauncherIndexState::ReadyList;
    return Result<void>::Ok();
}

auto ProjectLauncherController::EnsureIndexWritable() const -> Result<void> {
    if (state_ == ProjectLauncherIndexState::IndexError) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "recent projects index repair required before writing " +
                                     indexPath_.string());
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
