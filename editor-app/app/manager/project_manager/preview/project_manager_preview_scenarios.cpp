#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::editor::project_manager {

auto ParsePreviewScenario(std::string_view id) -> Result<PreviewScenario> {
    constexpr PreviewScenario kScenarios[] = {
        PreviewScenario::Projects,
        PreviewScenario::TemplatesAll,
        PreviewScenario::TemplatesBuiltIn,
        PreviewScenario::TemplatesCustom,
        PreviewScenario::Settings,
        PreviewScenario::NewProject,
        PreviewScenario::SaveTemplate,
        PreviewScenario::RemoveProjectConfirmation,
        PreviewScenario::DeleteTemplateConfirmation,
        PreviewScenario::ProjectsEmpty,
        PreviewScenario::RecentIndexError,
    };
    for (const auto scenario : kScenarios) {
        if (PreviewScenarioId(scenario) == id) {
            return Result<PreviewScenario>::Ok(scenario);
        }
    }
    return Result<PreviewScenario>::Err(ErrorCode::InvalidData,
                                        "Unknown Project Manager visual preview scenario: " +
                                            std::string(id),
                                        duct::ErrorSubsystem::Editor);
}

auto PreviewScenarioId(PreviewScenario scenario) noexcept -> std::string_view {
    switch (scenario) {
    case PreviewScenario::Projects:
        return "projects";
    case PreviewScenario::TemplatesAll:
        return "templates-all";
    case PreviewScenario::TemplatesBuiltIn:
        return "templates-built-in";
    case PreviewScenario::TemplatesCustom:
        return "templates-custom";
    case PreviewScenario::Settings:
        return "settings";
    case PreviewScenario::NewProject:
        return "new-project";
    case PreviewScenario::SaveTemplate:
        return "save-template";
    case PreviewScenario::RemoveProjectConfirmation:
        return "remove-project-confirmation";
    case PreviewScenario::DeleteTemplateConfirmation:
        return "delete-template-confirmation";
    case PreviewScenario::ProjectsEmpty:
        return "projects-empty";
    case PreviewScenario::RecentIndexError:
        return "recent-index-error";
    }
    return "unknown";
}

auto ParseVisualTarget(std::string_view id) -> Result<VisualTarget> {
    constexpr VisualTarget kTargets[] = {
        VisualTarget::ChromeMinimize,
        VisualTarget::ChromeMaximize,
        VisualTarget::ChromeClose,
        VisualTarget::SettingsLanguage,
        VisualTarget::ProjectListScrollbarThumb,
    };
    for (const auto target : kTargets) {
        if (VisualTargetId(target) == id) {
            return Result<VisualTarget>::Ok(target);
        }
    }
    return Result<VisualTarget>::Err(ErrorCode::InvalidData,
                                     "Unknown Project Manager visual target: " + std::string(id),
                                     duct::ErrorSubsystem::Editor);
}

auto VisualTargetId(VisualTarget target) noexcept -> std::string_view {
    switch (target) {
    case VisualTarget::ChromeMinimize:
        return "chrome.minimize";
    case VisualTarget::ChromeMaximize:
        return "chrome.maximize";
    case VisualTarget::ChromeClose:
        return "chrome.close";
    case VisualTarget::SettingsLanguage:
        return "settings.language";
    case VisualTarget::ProjectListScrollbarThumb:
        return "projects.scrollbar.thumb";
    }
    return "unknown";
}

auto InitializePreviewScenario(PreviewScenario scenario, SurfaceState& state) -> Result<void> {
    state = SurfaceState{};
    switch (scenario) {
    case PreviewScenario::Projects:
        break;
    case PreviewScenario::TemplatesAll:
        state.activeTab = 1;
        break;
    case PreviewScenario::TemplatesBuiltIn:
        state.activeTab = 1;
        state.templateFilter = 1;
        break;
    case PreviewScenario::TemplatesCustom:
        state.activeTab = 1;
        state.templateFilter = 2;
        break;
    case PreviewScenario::Settings:
        state.settingsOpen = true;
        break;
    case PreviewScenario::NewProject:
        state.newProjectOpen = true;
        break;
    case PreviewScenario::SaveTemplate:
        state.saveTemplateOpen = true;
        break;
    case PreviewScenario::RemoveProjectConfirmation:
        state.confirmationOpen = true;
        state.pendingConfirmation = Confirmation::RemoveProject;
        break;
    case PreviewScenario::DeleteTemplateConfirmation:
        state.activeTab = 1;
        state.templateFilter = 2;
        state.confirmationOpen = true;
        state.pendingConfirmation = Confirmation::DeleteCustomTemplate;
        break;
    case PreviewScenario::ProjectsEmpty:
        break;
    case PreviewScenario::RecentIndexError:
        state.operationFeedbackOpen = true;
        break;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::project_manager
