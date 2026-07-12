#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_surface.h"

#include <cstdint>
#include <string_view>

namespace duct::editor {

enum class ProjectManagerVisualPreviewScenario : std::uint8_t {
    Projects,
    TemplatesAll,
    TemplatesBuiltIn,
    TemplatesCustom,
    Settings,
    NewProject,
    SaveTemplate,
    RemoveProjectConfirmation,
    DeleteTemplateConfirmation,
};

[[nodiscard]] auto ParseProjectManagerVisualPreviewScenario(std::string_view id)
    -> Result<ProjectManagerVisualPreviewScenario>;
[[nodiscard]] auto
ProjectManagerVisualPreviewScenarioId(ProjectManagerVisualPreviewScenario scenario) noexcept
    -> std::string_view;
[[nodiscard]] auto
InitializeProjectManagerVisualPreviewScenario(ProjectManagerVisualPreviewScenario scenario,
                                              ProjectManagerVisualPreviewState& state)
    -> Result<void>;

} // namespace duct::editor
