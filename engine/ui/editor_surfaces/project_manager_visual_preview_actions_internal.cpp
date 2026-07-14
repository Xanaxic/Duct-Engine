#include "engine/ui/editor_surfaces/project_manager_visual_preview_actions_internal.h"

#include <string>

namespace duct::editor::detail {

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

} // namespace duct::editor::detail
