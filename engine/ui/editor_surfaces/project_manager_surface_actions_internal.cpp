#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_surfaces/project_manager_surface.h"

#include <string>

namespace duct::editor::project_manager {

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

void AppendToolbarIntents(const ProjectToolbarResult& controls, bool scanInProgress,
                          SurfaceResult& result) {
    if (controls.importProjectClicked) {
        result.intents.emplace_back(RequestImportProject{});
    }
    if (controls.scanFolderClicked) {
        if (scanInProgress) {
            result.intents.emplace_back(RequestCancelScan{});
        } else {
            result.intents.emplace_back(RequestScanFolder{});
        }
    }
}

void AppendProjectDetailIntents(const ProjectDetailResult& controls, std::string_view projectId,
                                SurfaceResult& result) {
    if (controls.openProjectClicked) {
        result.intents.emplace_back(OpenProject{.projectId = std::string{projectId}});
    }
    if (controls.openProjectFolderClicked) {
        result.intents.emplace_back(OpenProjectFolder{.projectId = std::string{projectId}});
    }
    if (controls.duplicateProjectClicked) {
        result.intents.emplace_back(RequestDuplicateProject{.projectId = std::string{projectId}});
    }
    if (controls.renameProjectClicked) {
        result.intents.emplace_back(RequestRenameProject{.projectId = std::string{projectId}});
    }
}

void AppendTemplateDetailIntents(const TemplateDetailResult& controls, std::string_view templateId,
                                 SurfaceResult& result) {
    if (controls.openTemplateFolderClicked) {
        result.intents.emplace_back(OpenTemplateFolder{.templateId = std::string{templateId}});
    }
}

void AppendStatusBarIntents(const StatusBarResult& controls, SurfaceResult& result) {
    if (controls.updateClicked) {
        result.intents.emplace_back(CheckForUpdates{});
    }
}

void AppendBrowseIntent(const PathFieldResult& controls, BrowseTarget target,
                        SurfaceResult& result) {
    if (controls.browseClicked) {
        result.intents.emplace_back(BrowseProjectLocation{.target = target});
    }
}

auto AppendCreateProjectIntent(bool committed, const ContentView& content,
                               const SurfaceState& state, SurfaceResult& result) -> Result<void> {
    if (!committed) {
        return Result<void>::Ok();
    }
    if (!IsCreateDraftReady(content.createDraft, state.newProjectName, state.newProjectLocation)) {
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
    result.intents.emplace_back(CreateProject{
        .templateId = std::string{content.templates[index].stableId},
        .projectName = state.newProjectName,
        .parentLocation = state.newProjectLocation,
    });
    return Result<void>::Ok();
}

auto AppendSaveTemplateIntent(bool committed, const ContentView& content, const SurfaceState& state,
                              SurfaceResult& result) -> Result<void> {
    if (!committed) {
        return Result<void>::Ok();
    }
    auto valid = ValidateModalIdentityIndex(state.saveTemplateSourceProjectIndex,
                                            content.projects.size(), "template source project");
    if (valid.IsErr()) {
        return valid;
    }
    const auto index = static_cast<std::size_t>(state.saveTemplateSourceProjectIndex);
    result.intents.emplace_back(SaveProjectAsTemplate{
        .sourceProjectId = std::string{content.projects[index].stableId},
        .name = state.saveTemplateName,
        .description = state.saveTemplateDescription,
        .includeContent = state.saveTemplateIncludeContent,
        .includeConfig = state.saveTemplateIncludeConfig,
        .includeDefaultScene = state.saveTemplateIncludeDefaultScene,
    });
    return Result<void>::Ok();
}

auto AppendConfirmationIntent(bool committed, const ContentView& content, const SurfaceState& state,
                              SurfaceResult& result) -> Result<void> {
    if (!committed) {
        return Result<void>::Ok();
    }
    switch (state.pendingConfirmation) {
    case Confirmation::ResetRecentProjects:
        result.intents.emplace_back(RequestResetRecentIndex{});
        return Result<void>::Ok();
    case Confirmation::RemoveProject: {
        auto valid = ValidateModalIdentityIndex(state.pendingConfirmationIndex,
                                                content.projects.size(), "remove project");
        if (valid.IsErr()) {
            return valid;
        }
        const auto index = static_cast<std::size_t>(state.pendingConfirmationIndex);
        result.intents.emplace_back(RemoveProject{
            .projectId = std::string{content.projects[index].stableId},
        });
        return Result<void>::Ok();
    }
    case Confirmation::DeleteCustomTemplate: {
        auto valid = ValidateModalIdentityIndex(state.pendingConfirmationIndex,
                                                content.templates.size(), "delete template");
        if (valid.IsErr()) {
            return valid;
        }
        const auto index = static_cast<std::size_t>(state.pendingConfirmationIndex);
        result.intents.emplace_back(DeleteTemplate{
            .templateId = std::string{content.templates[index].stableId},
        });
        return Result<void>::Ok();
    }
    case Confirmation::None:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface confirmation kind is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "ProjectManager surface confirmation kind is unknown",
                             duct::ErrorSubsystem::Editor);
}

} // namespace duct::editor::project_manager
