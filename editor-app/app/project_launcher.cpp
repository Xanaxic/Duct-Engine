#include "project_launcher.h"

#include "engine/core/core.h"
#include "engine/core/error/error_code.h"
#include "engine/tools/editor_project/project_template.h"

#include <chrono>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto NowUnixSeconds() noexcept -> std::uint64_t {
    using Clock = std::chrono::system_clock;
    const auto now = Clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(now).count());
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

} // namespace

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
    -> Result<config::Project> {
    const auto projectPathText = projectPath.string();
    auto project = config::LoadProject(projectPathText.c_str());
    if (project.IsErr()) {
        lastError_ = "Open project failed: " + std::string(project.GetMessage());
        return Result<config::Project>::Err(project.GetError(), lastError_);
    }

    auto value = std::move(project).Unwrap();
    auto indexWrite = UpsertAndSave(value);
    if (indexWrite.IsErr()) {
        lastError_ = "Project loaded, but recent projects index was not updated: " +
                     std::string(indexWrite.GetMessage());
        return Result<config::Project>::Err(indexWrite.GetError(), lastError_);
    }

    lastError_.clear();
    return Result<config::Project>::Ok(std::move(value));
}

auto ProjectLauncherController::CreateProject(std::string projectName,
                                              const std::filesystem::path& targetParentDir)
    -> Result<config::Project> {
    auto created =
        editor_project::CreateProjectFromTemplate(editor_project::CreateProjectTemplateDesc{
            .projectName = std::move(projectName),
            .targetParentDir = targetParentDir,
        });
    if (created.IsErr()) {
        lastError_ = "Create project failed: " + std::string(created.GetMessage());
        return Result<config::Project>::Err(created.GetError(), lastError_);
    }

    auto value = std::move(created).Unwrap();
    auto indexWrite = UpsertAndSave(value);
    if (indexWrite.IsErr()) {
        lastError_ = "Project created, but recent projects index was not updated: " +
                     std::string(indexWrite.GetMessage());
        return Result<config::Project>::Err(indexWrite.GetError(), lastError_);
    }

    lastError_.clear();
    return Result<config::Project>::Ok(std::move(value));
}

auto ProjectLauncherController::ToggleFavorite(core::ProjectId projectId) -> Result<void> {
    if (projectId.IsNull()) {
        lastError_ = "ProjectLauncher favorite requires ProjectId";
        return Result<void>::Err(ErrorCode::InvalidData,
                                 lastError_);
    }
    for (auto& entry : index_.entries) {
        if (entry.projectId == projectId) {
            entry.favorite = !entry.favorite;
            auto saved = SaveIndex();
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
    auto removed = editor_project::RemoveProjectIndexEntry(index_, projectId);
    if (removed.IsErr()) {
        lastError_ = "Remove recent project failed: " + std::string(removed.GetMessage());
        return Result<void>::Err(removed.GetError(), lastError_);
    }
    auto saved = SaveIndex();
    if (saved.IsErr()) {
        lastError_ = "Remove recent project failed: " + std::string(saved.GetMessage());
        return Result<void>::Err(saved.GetError(), lastError_);
    }
    lastError_.clear();
    return Result<void>::Ok();
}

auto ProjectLauncherController::MarkMissing(core::ProjectId projectId, std::string diagnostic)
    -> Result<void> {
    auto marked =
        editor_project::MarkProjectIndexEntryMissing(index_, projectId, std::move(diagnostic));
    if (marked.IsErr()) {
        lastError_ = "Mark recent project missing failed: " + std::string(marked.GetMessage());
        return Result<void>::Err(marked.GetError(), lastError_);
    }
    auto saved = SaveIndex();
    if (saved.IsErr()) {
        lastError_ = "Mark recent project missing failed: " + std::string(saved.GetMessage());
        return Result<void>::Err(saved.GetError(), lastError_);
    }
    return Result<void>::Ok();
}

auto ProjectLauncherController::UpsertAndSave(const config::Project& project) -> Result<void> {
    auto entry = MakeIndexEntry(project);
    for (const auto& existing : index_.entries) {
        if (existing.projectId == project.id) {
            entry.favorite = existing.favorite;
            break;
        }
    }

    auto upsert = editor_project::UpsertProjectIndexEntry(index_, std::move(entry));
    if (upsert.IsErr()) {
        return upsert;
    }
    return SaveIndex();
}

auto ProjectLauncherController::SaveIndex() -> Result<void> {
    auto saved = editor_project::SaveProjectIndexAtomic(index_, indexPath_);
    if (saved.IsErr()) {
        return saved;
    }
    state_ = index_.entries.empty() ? ProjectLauncherIndexState::ReadyEmpty
                                    : ProjectLauncherIndexState::ReadyList;
    return Result<void>::Ok();
}

} // namespace duct::editor
