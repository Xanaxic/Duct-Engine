#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::editor {

auto ParseProjectManagerVisualPreviewScenario(std::string_view id)
    -> Result<ProjectManagerVisualPreviewScenario> {
    constexpr ProjectManagerVisualPreviewScenario kScenarios[] = {
        ProjectManagerVisualPreviewScenario::Projects,
        ProjectManagerVisualPreviewScenario::TemplatesAll,
        ProjectManagerVisualPreviewScenario::TemplatesBuiltIn,
        ProjectManagerVisualPreviewScenario::TemplatesCustom,
        ProjectManagerVisualPreviewScenario::Settings,
        ProjectManagerVisualPreviewScenario::NewProject,
        ProjectManagerVisualPreviewScenario::SaveTemplate,
        ProjectManagerVisualPreviewScenario::RemoveProjectConfirmation,
        ProjectManagerVisualPreviewScenario::DeleteTemplateConfirmation,
    };
    for (const auto scenario : kScenarios) {
        if (ProjectManagerVisualPreviewScenarioId(scenario) == id) {
            return Result<ProjectManagerVisualPreviewScenario>::Ok(scenario);
        }
    }
    return Result<ProjectManagerVisualPreviewScenario>::Err(
        ErrorCode::InvalidData,
        "Unknown Project Manager visual preview scenario: " + std::string(id),
        duct::ErrorSubsystem::Editor);
}

auto ProjectManagerVisualPreviewScenarioId(ProjectManagerVisualPreviewScenario scenario) noexcept
    -> std::string_view {
    switch (scenario) {
    case ProjectManagerVisualPreviewScenario::Projects:
        return "projects";
    case ProjectManagerVisualPreviewScenario::TemplatesAll:
        return "templates-all";
    case ProjectManagerVisualPreviewScenario::TemplatesBuiltIn:
        return "templates-built-in";
    case ProjectManagerVisualPreviewScenario::TemplatesCustom:
        return "templates-custom";
    case ProjectManagerVisualPreviewScenario::Settings:
        return "settings";
    case ProjectManagerVisualPreviewScenario::NewProject:
        return "new-project";
    case ProjectManagerVisualPreviewScenario::SaveTemplate:
        return "save-template";
    case ProjectManagerVisualPreviewScenario::RemoveProjectConfirmation:
        return "remove-project-confirmation";
    case ProjectManagerVisualPreviewScenario::DeleteTemplateConfirmation:
        return "delete-template-confirmation";
    }
    return "unknown";
}

auto InitializeProjectManagerVisualPreviewScenario(ProjectManagerVisualPreviewScenario scenario,
                                                   ProjectManagerVisualPreviewState& state)
    -> Result<void> {
    state = ProjectManagerVisualPreviewState{};
    switch (scenario) {
    case ProjectManagerVisualPreviewScenario::Projects:
        break;
    case ProjectManagerVisualPreviewScenario::TemplatesAll:
        state.activeTab = 1;
        break;
    case ProjectManagerVisualPreviewScenario::TemplatesBuiltIn:
        state.activeTab = 1;
        state.templateFilter = 1;
        break;
    case ProjectManagerVisualPreviewScenario::TemplatesCustom:
        state.activeTab = 1;
        state.templateFilter = 2;
        break;
    case ProjectManagerVisualPreviewScenario::Settings:
        state.settingsOpen = true;
        break;
    case ProjectManagerVisualPreviewScenario::NewProject:
        state.newProjectOpen = true;
        break;
    case ProjectManagerVisualPreviewScenario::SaveTemplate:
        state.saveTemplateOpen = true;
        break;
    case ProjectManagerVisualPreviewScenario::RemoveProjectConfirmation:
        state.confirmationOpen = true;
        state.pendingConfirmation = ProjectManagerVisualConfirmation::RemoveProject;
        break;
    case ProjectManagerVisualPreviewScenario::DeleteTemplateConfirmation:
        state.activeTab = 1;
        state.templateFilter = 2;
        state.confirmationOpen = true;
        state.pendingConfirmation = ProjectManagerVisualConfirmation::DeleteCustomTemplate;
        break;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
