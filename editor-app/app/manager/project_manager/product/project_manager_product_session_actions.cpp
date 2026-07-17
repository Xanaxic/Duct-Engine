#include "project_manager_product_session.h"

#include "engine/core/identity/project_id.h"
#include "engine/core/io/path_codec.h"
#include "engine/platform/file_manager.h"

#include <algorithm>
#include <utility>

namespace duct::editor {

auto ProjectManagerProductSession::HandleIntent(ProjectManagerRequestResetRecentIndex,
                                                const ProjectManagerActionContext&)
    -> Result<ProjectManagerProductEffect> {
    InvalidateProjectScan();
    auto reset = controller_.ResetRecentIndex();
    if (reset.IsErr()) {
        RecordFailure("Reset Recent List Failed", reset.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    ClearFeedback();
    return RebuildContent();
}

auto ProjectManagerProductSession::HandleIntent(ProjectManagerOpenProject action,
                                                const ProjectManagerActionContext& context)
    -> Result<ProjectManagerProductEffect> {
    if (context.workspaceTransition == nullptr) {
        return Result<ProjectManagerProductEffect>::Err(
            ErrorCode::InvalidData, "Open project requires a validated workspace transition",
            ErrorSubsystem::Editor);
    }
    InvalidateProjectScan();
    if (controller_.IndexState() == ProjectManagerIndexState::IndexError) {
        RecordIndexRecoveryRequired();
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto projectId = core::ParseProjectId(action.projectId);
    if (projectId.IsErr()) {
        RecordFailure("Open Project Failed", projectId.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    const auto& entries = controller_.Index().entries;
    const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& item) {
        return item.projectId == projectId.Unwrap();
    });
    if (entry == entries.end()) {
        RecordFailure("Open Project Failed",
                      Error(ErrorCode::FileNotFound, "ProjectId is not present in Recent Projects",
                            ErrorSubsystem::Editor));
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    const auto projectPath = entry->projectFilePath;
    auto opened = controller_.OpenProjectPath(projectPath);
    if (opened.IsErr()) {
        auto openError = std::move(opened).TakeError();
        auto recorded = controller_.RecordRecentOpenFailure(projectId.Unwrap(), openError);
        if (recorded.IsErr()) {
            openError =
                std::move(openError).WithRelated(std::move(recorded).TakeError().WithContext(
                    "Recent project failure state update failed"));
        }
        RecordFailure("Open Project Failed", openError);
        return RebuildContent();
    }
    auto result = std::move(opened).Unwrap();
    LogProjectManagerIndexWarning("Open project", result.indexWarning);
    auto requested =
        context.workspaceTransition->RequestWorkspace(ProjectManagerWorkspaceLaunchRequest{
            .projectId = result.project.id,
            .canonicalProjectPath = result.project.projectPath,
            .origin = ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen,
        });
    if (requested.IsErr()) {
        return Result<ProjectManagerProductEffect>::Err(std::move(requested).TakeError());
    }
    ClearFeedback();
    return Result<ProjectManagerProductEffect>::Ok(ProjectManagerWorkspaceLaunchRequested{});
}

auto ProjectManagerProductSession::HandleIntent(ProjectManagerCreateProject action,
                                                const ProjectManagerActionContext& context)
    -> Result<ProjectManagerProductEffect> {
    if (context.workspaceTransition == nullptr) {
        return Result<ProjectManagerProductEffect>::Err(
            ErrorCode::InvalidData, "Create project requires a validated workspace transition",
            ErrorSubsystem::Editor);
    }
    InvalidateProjectScan();
    if (controller_.IndexState() == ProjectManagerIndexState::IndexError) {
        RecordIndexRecoveryRequired();
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    if (action.templateId != "empty-project") {
        RecordUnavailable(ProjectManagerExternalIntent{std::move(action)});
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto parentLocation = io::PathFromUtf8(action.parentLocation);
    if (parentLocation.IsErr()) {
        RecordFailure("Create Project Failed", parentLocation.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto created = controller_.CreateProject(std::move(action.projectName),
                                             std::move(parentLocation).Unwrap());
    if (created.IsErr()) {
        const auto& error = created.GetError();
        if (error.Code() == ErrorCode::AlreadyExists) {
            RecordFailure("Create Project Failed",
                          "That project folder already exists. Choose another name or location.",
                          error);
        } else {
            RecordFailure("Create Project Failed", error);
        }
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto result = std::move(created).Unwrap();
    LogProjectManagerIndexWarning("Create project", result.indexWarning);
    auto requested =
        context.workspaceTransition->RequestWorkspace(ProjectManagerWorkspaceLaunchRequest{
            .projectId = result.project.id,
            .canonicalProjectPath = result.project.projectPath,
            .origin = ProjectManagerWorkspaceLaunchOrigin::ProjectCreation,
        });
    if (requested.IsErr()) {
        return Result<ProjectManagerProductEffect>::Err(std::move(requested).TakeError());
    }
    ClearFeedback();
    return Result<ProjectManagerProductEffect>::Ok(ProjectManagerWorkspaceLaunchRequested{});
}

auto ProjectManagerProductSession::HandleIntent(ProjectManagerOpenProjectFolder action,
                                                const ProjectManagerActionContext&)
    -> Result<ProjectManagerProductEffect> {
    auto projectId = core::ParseProjectId(action.projectId);
    if (projectId.IsErr()) {
        RecordFailure("Reveal Project Folder Failed", projectId.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto projectRoot = controller_.ProjectRootForReveal(projectId.Unwrap());
    if (projectRoot.IsErr()) {
        RecordFailure("Reveal Project Folder Failed", projectRoot.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto revealed = platform::RevealPathInFileManager(projectRoot.Unwrap());
    if (revealed.IsErr()) {
        RecordFailure("Reveal Project Folder Failed", revealed.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    ClearFeedback();
    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
}

auto ProjectManagerProductSession::HandleIntent(ProjectManagerRemoveProject action,
                                                const ProjectManagerActionContext&)
    -> Result<ProjectManagerProductEffect> {
    InvalidateProjectScan();
    if (controller_.IndexState() == ProjectManagerIndexState::IndexError) {
        RecordIndexRecoveryRequired();
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto projectId = core::ParseProjectId(action.projectId);
    if (projectId.IsErr()) {
        RecordFailure("Remove Project Failed", projectId.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto removed = controller_.RemoveRecent(projectId.Unwrap());
    if (removed.IsErr()) {
        RecordFailure("Remove Project Failed", removed.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    ClearFeedback();
    return RebuildContent();
}

} // namespace duct::editor
