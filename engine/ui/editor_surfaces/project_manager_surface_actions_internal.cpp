#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_surfaces/project_manager_surface.h"

#include <string>

namespace duct::editor::detail {

namespace {

[[nodiscard]] auto ValidateModalIdentityIndex(int index, std::size_t count, std::string_view label)
    -> Result<void> {
    if (index < 0 || static_cast<std::size_t>(index) >= count) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface " + std::string{label} +
                                     " index is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

void AppendProjectManagerToolbarIntents(const ProjectManagerProjectToolbarResult& controls,
                                        bool scanInProgress, ProjectManagerSurfaceResult& result) {
    if (controls.importProjectClicked) {
        result.intents.emplace_back(ProjectManagerRequestImportProject{});
    }
    if (controls.scanFolderClicked) {
        if (scanInProgress) {
            result.intents.emplace_back(ProjectManagerRequestCancelScan{});
        } else {
            result.intents.emplace_back(ProjectManagerRequestScanFolder{});
        }
    }
}

void AppendProjectManagerProjectDetailIntents(const ProjectManagerProjectDetailResult& controls,
                                              std::string_view projectId,
                                              ProjectManagerSurfaceResult& result) {
    if (controls.openProjectClicked) {
        result.intents.emplace_back(ProjectManagerOpenProject{.projectId = std::string{projectId}});
    }
    if (controls.openProjectFolderClicked) {
        result.intents.emplace_back(
            ProjectManagerOpenProjectFolder{.projectId = std::string{projectId}});
    }
    if (controls.duplicateProjectClicked) {
        result.intents.emplace_back(
            ProjectManagerRequestDuplicateProject{.projectId = std::string{projectId}});
    }
    if (controls.renameProjectClicked) {
        result.intents.emplace_back(
            ProjectManagerRequestRenameProject{.projectId = std::string{projectId}});
    }
}

void AppendProjectManagerTemplateDetailIntents(const ProjectManagerTemplateDetailResult& controls,
                                               std::string_view templateId,
                                               ProjectManagerSurfaceResult& result) {
    if (controls.openTemplateFolderClicked) {
        result.intents.emplace_back(
            ProjectManagerOpenTemplateFolder{.templateId = std::string{templateId}});
    }
}

void AppendProjectManagerStatusBarIntents(const ProjectManagerStatusBarResult& controls,
                                          ProjectManagerSurfaceResult& result) {
    if (controls.updateClicked) {
        result.intents.emplace_back(ProjectManagerCheckForUpdates{});
    }
}

void AppendProjectManagerBrowseIntent(const ProjectManagerPathFieldResult& controls,
                                      ProjectManagerBrowseTarget target,
                                      ProjectManagerSurfaceResult& result) {
    if (controls.browseClicked) {
        result.intents.emplace_back(ProjectManagerBrowseProjectLocation{.target = target});
    }
}

auto AppendProjectManagerCreateProjectIntent(bool committed,
                                             const ProjectManagerContentView& content,
                                             const ProjectManagerSurfaceState& state,
                                             ProjectManagerSurfaceResult& result) -> Result<void> {
    if (!committed) {
        return Result<void>::Ok();
    }
    if (!IsProjectManagerCreateDraftReady(content.createDraft, state.newProjectName,
                                          state.newProjectLocation)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ProjectManager create draft is not ready for commit",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateModalIdentityIndex(state.newProjectTemplateIndex, content.templates.size(),
                                            "create template");
    if (valid.IsErr()) {
        return valid;
    }
    const auto index = static_cast<std::size_t>(state.newProjectTemplateIndex);
    result.intents.emplace_back(ProjectManagerCreateProject{
        .templateId = std::string{content.templates[index].stableId},
        .projectName = state.newProjectName,
        .parentLocation = state.newProjectLocation,
    });
    return Result<void>::Ok();
}

auto AppendProjectManagerSaveTemplateIntent(bool committed,
                                            const ProjectManagerContentView& content,
                                            const ProjectManagerSurfaceState& state,
                                            ProjectManagerSurfaceResult& result) -> Result<void> {
    if (!committed) {
        return Result<void>::Ok();
    }
    auto valid = ValidateModalIdentityIndex(state.saveTemplateSourceProjectIndex,
                                            content.projects.size(), "template source project");
    if (valid.IsErr()) {
        return valid;
    }
    const auto index = static_cast<std::size_t>(state.saveTemplateSourceProjectIndex);
    result.intents.emplace_back(ProjectManagerSaveProjectAsTemplate{
        .sourceProjectId = std::string{content.projects[index].stableId},
        .name = state.saveTemplateName,
        .description = state.saveTemplateDescription,
        .includeContent = state.saveTemplateIncludeContent,
        .includeConfig = state.saveTemplateIncludeConfig,
        .includeDefaultScene = state.saveTemplateIncludeDefaultScene,
    });
    return Result<void>::Ok();
}

auto AppendProjectManagerConfirmationIntent(bool committed,
                                            const ProjectManagerContentView& content,
                                            const ProjectManagerSurfaceState& state,
                                            ProjectManagerSurfaceResult& result) -> Result<void> {
    if (!committed) {
        return Result<void>::Ok();
    }
    switch (state.pendingConfirmation) {
    case ProjectManagerConfirmation::ResetRecentProjects:
        result.intents.emplace_back(ProjectManagerRequestResetRecentIndex{});
        return Result<void>::Ok();
    case ProjectManagerConfirmation::RemoveProject: {
        auto valid = ValidateModalIdentityIndex(state.pendingConfirmationIndex,
                                                content.projects.size(), "remove project");
        if (valid.IsErr()) {
            return valid;
        }
        const auto index = static_cast<std::size_t>(state.pendingConfirmationIndex);
        result.intents.emplace_back(ProjectManagerRemoveProject{
            .projectId = std::string{content.projects[index].stableId},
        });
        return Result<void>::Ok();
    }
    case ProjectManagerConfirmation::DeleteCustomTemplate: {
        auto valid = ValidateModalIdentityIndex(state.pendingConfirmationIndex,
                                                content.templates.size(), "delete template");
        if (valid.IsErr()) {
            return valid;
        }
        const auto index = static_cast<std::size_t>(state.pendingConfirmationIndex);
        result.intents.emplace_back(ProjectManagerDeleteTemplate{
            .templateId = std::string{content.templates[index].stableId},
        });
        return Result<void>::Ok();
    }
    case ProjectManagerConfirmation::None:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface confirmation kind is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "ProjectManager surface confirmation kind is unknown",
                             duct::ErrorSubsystem::Editor);
}

} // namespace duct::editor::detail
