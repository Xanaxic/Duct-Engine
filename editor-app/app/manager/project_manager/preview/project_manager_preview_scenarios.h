#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface.h"

#include <cstdint>
#include <string_view>

namespace duct::editor {

enum class ProjectManagerPreviewScenario : std::uint8_t {
    Projects,
    TemplatesAll,
    TemplatesBuiltIn,
    TemplatesCustom,
    Settings,
    NewProject,
    SaveTemplate,
    RemoveProjectConfirmation,
    DeleteTemplateConfirmation,
    ProjectsEmpty,
    RecentIndexError,
};

[[nodiscard]] auto ParseProjectManagerPreviewScenario(std::string_view id)
    -> Result<ProjectManagerPreviewScenario>;
[[nodiscard]] auto ProjectManagerPreviewScenarioId(ProjectManagerPreviewScenario scenario) noexcept
    -> std::string_view;
[[nodiscard]] auto InitializeProjectManagerPreviewScenario(ProjectManagerPreviewScenario scenario,
                                                           ProjectManagerSurfaceState& state)
    -> Result<void>;

} // namespace duct::editor
