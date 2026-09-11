#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface.h"

#include <cstdint>
#include <string_view>

namespace duct::editor::project_manager {

enum class PreviewScenario : std::uint8_t {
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

enum class VisualTarget : std::uint8_t {
    ChromeMinimize,
    ChromeMaximize,
    ChromeClose,
    SettingsLanguage,
    ProjectListScrollbarThumb,
};

[[nodiscard]] auto ParsePreviewScenario(std::string_view id) -> Result<PreviewScenario>;
[[nodiscard]] auto PreviewScenarioId(PreviewScenario scenario) noexcept -> std::string_view;
[[nodiscard]] auto ParseVisualTarget(std::string_view id) -> Result<VisualTarget>;
[[nodiscard]] auto VisualTargetId(VisualTarget target) noexcept -> std::string_view;
[[nodiscard]] auto InitializePreviewScenario(PreviewScenario scenario, SurfaceState& state)
    -> Result<void>;

} // namespace duct::editor::project_manager
