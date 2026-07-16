#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::editor {

auto ParseProjectManagerPreviewScenario(std::string_view id)
    -> Result<ProjectManagerPreviewScenario> {
    constexpr ProjectManagerPreviewScenario kScenarios[] = {
        ProjectManagerPreviewScenario::Projects,
        ProjectManagerPreviewScenario::TemplatesAll,
        ProjectManagerPreviewScenario::TemplatesBuiltIn,
        ProjectManagerPreviewScenario::TemplatesCustom,
        ProjectManagerPreviewScenario::Settings,
        ProjectManagerPreviewScenario::NewProject,
        ProjectManagerPreviewScenario::SaveTemplate,
        ProjectManagerPreviewScenario::RemoveProjectConfirmation,
        ProjectManagerPreviewScenario::DeleteTemplateConfirmation,
        ProjectManagerPreviewScenario::ProjectsEmpty,
        ProjectManagerPreviewScenario::RecentIndexError,
    };
    for (const auto scenario : kScenarios) {
        if (ProjectManagerPreviewScenarioId(scenario) == id) {
            return Result<ProjectManagerPreviewScenario>::Ok(scenario);
        }
    }
    return Result<ProjectManagerPreviewScenario>::Err(
        ErrorCode::InvalidData,
        "Unknown Project Manager visual preview scenario: " + std::string(id),
        duct::ErrorSubsystem::Editor);
}

auto ProjectManagerPreviewScenarioId(ProjectManagerPreviewScenario scenario) noexcept
    -> std::string_view {
    switch (scenario) {
    case ProjectManagerPreviewScenario::Projects:
        return "projects";
    case ProjectManagerPreviewScenario::TemplatesAll:
        return "templates-all";
    case ProjectManagerPreviewScenario::TemplatesBuiltIn:
        return "templates-built-in";
    case ProjectManagerPreviewScenario::TemplatesCustom:
        return "templates-custom";
    case ProjectManagerPreviewScenario::Settings:
        return "settings";
    case ProjectManagerPreviewScenario::NewProject:
        return "new-project";
    case ProjectManagerPreviewScenario::SaveTemplate:
        return "save-template";
    case ProjectManagerPreviewScenario::RemoveProjectConfirmation:
        return "remove-project-confirmation";
    case ProjectManagerPreviewScenario::DeleteTemplateConfirmation:
        return "delete-template-confirmation";
    case ProjectManagerPreviewScenario::ProjectsEmpty:
        return "projects-empty";
    case ProjectManagerPreviewScenario::RecentIndexError:
        return "recent-index-error";
    }
    return "unknown";
}

auto ParseProjectManagerVisualTarget(std::string_view id) -> Result<ProjectManagerVisualTarget> {
    constexpr ProjectManagerVisualTarget kTargets[] = {
        ProjectManagerVisualTarget::ChromeMinimize,
        ProjectManagerVisualTarget::ChromeMaximize,
        ProjectManagerVisualTarget::ChromeClose,
        ProjectManagerVisualTarget::SettingsLanguage,
        ProjectManagerVisualTarget::ProjectListScrollbarThumb,
    };
    for (const auto target : kTargets) {
        if (ProjectManagerVisualTargetId(target) == id) {
            return Result<ProjectManagerVisualTarget>::Ok(target);
        }
    }
    return Result<ProjectManagerVisualTarget>::Err(
        ErrorCode::InvalidData, "Unknown Project Manager visual target: " + std::string(id),
        duct::ErrorSubsystem::Editor);
}

auto ProjectManagerVisualTargetId(ProjectManagerVisualTarget target) noexcept -> std::string_view {
    switch (target) {
    case ProjectManagerVisualTarget::ChromeMinimize:
        return "chrome.minimize";
    case ProjectManagerVisualTarget::ChromeMaximize:
        return "chrome.maximize";
    case ProjectManagerVisualTarget::ChromeClose:
        return "chrome.close";
    case ProjectManagerVisualTarget::SettingsLanguage:
        return "settings.language";
    case ProjectManagerVisualTarget::ProjectListScrollbarThumb:
        return "projects.scrollbar.thumb";
    }
    return "unknown";
}

auto InitializeProjectManagerPreviewScenario(ProjectManagerPreviewScenario scenario,
                                             ProjectManagerSurfaceState& state) -> Result<void> {
    state = ProjectManagerSurfaceState{};
    switch (scenario) {
    case ProjectManagerPreviewScenario::Projects:
        break;
    case ProjectManagerPreviewScenario::TemplatesAll:
        state.activeTab = 1;
        break;
    case ProjectManagerPreviewScenario::TemplatesBuiltIn:
        state.activeTab = 1;
        state.templateFilter = 1;
        break;
    case ProjectManagerPreviewScenario::TemplatesCustom:
        state.activeTab = 1;
        state.templateFilter = 2;
        break;
    case ProjectManagerPreviewScenario::Settings:
        state.settingsOpen = true;
        break;
    case ProjectManagerPreviewScenario::NewProject:
        state.newProjectOpen = true;
        break;
    case ProjectManagerPreviewScenario::SaveTemplate:
        state.saveTemplateOpen = true;
        break;
    case ProjectManagerPreviewScenario::RemoveProjectConfirmation:
        state.confirmationOpen = true;
        state.pendingConfirmation = ProjectManagerConfirmation::RemoveProject;
        break;
    case ProjectManagerPreviewScenario::DeleteTemplateConfirmation:
        state.activeTab = 1;
        state.templateFilter = 2;
        state.confirmationOpen = true;
        state.pendingConfirmation = ProjectManagerConfirmation::DeleteCustomTemplate;
        break;
    case ProjectManagerPreviewScenario::ProjectsEmpty:
        break;
    case ProjectManagerPreviewScenario::RecentIndexError:
        state.operationFeedbackOpen = true;
        break;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
