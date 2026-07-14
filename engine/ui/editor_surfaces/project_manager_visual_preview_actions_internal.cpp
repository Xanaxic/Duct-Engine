#include "engine/ui/editor_surfaces/project_manager_visual_preview_actions_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_surface.h"

#include <string>

namespace duct::editor::detail {

namespace {

[[nodiscard]] auto ValidateModalIdentityIndex(int index, std::size_t count, std::string_view label)
    -> Result<void> {
    if (index < 0 || static_cast<std::size_t>(index) >= count) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager visual " + std::string{label} +
                                     " index is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

void AppendProjectManagerVisualToolbarIntents(
    const ProjectManagerVisualProjectToolbarResult& controls,
    ProjectManagerVisualSurfaceResult& result) {
    if (controls.importProjectClicked) {
        result.intents.emplace_back(ProjectManagerVisualRequestImportProject{});
    }
    if (controls.scanFolderClicked) {
        result.intents.emplace_back(ProjectManagerVisualRequestScanFolder{});
    }
}

void AppendProjectManagerVisualProjectDetailIntents(
    const ProjectManagerVisualProjectDetailResult& controls, std::string_view projectId,
    ProjectManagerVisualSurfaceResult& result) {
    if (controls.openProjectClicked) {
        result.intents.emplace_back(
            ProjectManagerVisualOpenProject{.projectId = std::string{projectId}});
    }
    if (controls.openProjectFolderClicked) {
        result.intents.emplace_back(
            ProjectManagerVisualOpenProjectFolder{.projectId = std::string{projectId}});
    }
    if (controls.duplicateProjectClicked) {
        result.intents.emplace_back(
            ProjectManagerVisualRequestDuplicateProject{.projectId = std::string{projectId}});
    }
    if (controls.renameProjectClicked) {
        result.intents.emplace_back(
            ProjectManagerVisualRequestRenameProject{.projectId = std::string{projectId}});
    }
}

void AppendProjectManagerVisualTemplateDetailIntents(
    const ProjectManagerVisualTemplateDetailResult& controls, std::string_view templateId,
    ProjectManagerVisualSurfaceResult& result) {
    if (controls.openTemplateFolderClicked) {
        result.intents.emplace_back(
            ProjectManagerVisualOpenTemplateFolder{.templateId = std::string{templateId}});
    }
}

void AppendProjectManagerVisualStatusBarIntents(const ProjectManagerVisualStatusBarResult& controls,
                                                ProjectManagerVisualSurfaceResult& result) {
    if (controls.updateClicked) {
        result.intents.emplace_back(ProjectManagerVisualCheckForUpdates{});
    }
}

void AppendProjectManagerVisualBrowseIntent(const ProjectManagerVisualPathFieldResult& controls,
                                            ProjectManagerVisualBrowseTarget target,
                                            ProjectManagerVisualSurfaceResult& result) {
    if (controls.browseClicked) {
        result.intents.emplace_back(ProjectManagerVisualBrowseProjectLocation{.target = target});
    }
}

auto AppendProjectManagerVisualCreateProjectIntent(bool committed,
                                                   const ProjectManagerVisualContentView& content,
                                                   const ProjectManagerVisualPreviewState& state,
                                                   ProjectManagerVisualSurfaceResult& result)
    -> Result<void> {
    if (!committed) {
        return Result<void>::Ok();
    }
    auto valid = ValidateModalIdentityIndex(state.newProjectTemplateIndex, content.templates.size(),
                                            "create template");
    if (valid.IsErr()) {
        return valid;
    }
    const auto index = static_cast<std::size_t>(state.newProjectTemplateIndex);
    result.intents.emplace_back(ProjectManagerVisualCreateProject{
        .templateId = std::string{content.templates[index].stableId},
        .projectName = state.newProjectName,
        .parentLocation = state.newProjectLocation,
    });
    return Result<void>::Ok();
}

auto AppendProjectManagerVisualSaveTemplateIntent(bool committed,
                                                  const ProjectManagerVisualContentView& content,
                                                  const ProjectManagerVisualPreviewState& state,
                                                  ProjectManagerVisualSurfaceResult& result)
    -> Result<void> {
    if (!committed) {
        return Result<void>::Ok();
    }
    auto valid = ValidateModalIdentityIndex(state.saveTemplateSourceProjectIndex,
                                            content.projects.size(), "template source project");
    if (valid.IsErr()) {
        return valid;
    }
    const auto index = static_cast<std::size_t>(state.saveTemplateSourceProjectIndex);
    result.intents.emplace_back(ProjectManagerVisualSaveProjectAsTemplate{
        .sourceProjectId = std::string{content.projects[index].stableId},
        .name = state.saveTemplateName,
        .description = state.saveTemplateDescription,
        .includeContent = state.saveTemplateIncludeContent,
        .includeConfig = state.saveTemplateIncludeConfig,
        .includeDefaultScene = state.saveTemplateIncludeDefaultScene,
    });
    return Result<void>::Ok();
}

auto AppendProjectManagerVisualConfirmationIntent(bool committed,
                                                  const ProjectManagerVisualContentView& content,
                                                  const ProjectManagerVisualPreviewState& state,
                                                  ProjectManagerVisualSurfaceResult& result)
    -> Result<void> {
    if (!committed) {
        return Result<void>::Ok();
    }
    switch (state.pendingConfirmation) {
    case ProjectManagerVisualConfirmation::RemoveProject: {
        auto valid = ValidateModalIdentityIndex(state.pendingConfirmationIndex,
                                                content.projects.size(), "remove project");
        if (valid.IsErr()) {
            return valid;
        }
        const auto index = static_cast<std::size_t>(state.pendingConfirmationIndex);
        result.intents.emplace_back(ProjectManagerVisualRemoveProject{
            .projectId = std::string{content.projects[index].stableId},
        });
        return Result<void>::Ok();
    }
    case ProjectManagerVisualConfirmation::DeleteCustomTemplate: {
        auto valid = ValidateModalIdentityIndex(state.pendingConfirmationIndex,
                                                content.templates.size(), "delete template");
        if (valid.IsErr()) {
            return valid;
        }
        const auto index = static_cast<std::size_t>(state.pendingConfirmationIndex);
        result.intents.emplace_back(ProjectManagerVisualDeleteTemplate{
            .templateId = std::string{content.templates[index].stableId},
        });
        return Result<void>::Ok();
    }
    case ProjectManagerVisualConfirmation::None:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager visual confirmation kind is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "ProjectManager visual confirmation kind is unknown",
                             duct::ErrorSubsystem::Editor);
}

} // namespace duct::editor::detail
