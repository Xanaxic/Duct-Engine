#pragma once

#include "engine/ui/editor_surfaces/project_manager_visual_preview_intent.h"

#include <cstdint>
#include <optional>

namespace duct::editor {

enum class ProjectManagerVisualMockIntentStatus : std::uint8_t {
    Unavailable,
};

struct ProjectManagerVisualMockIntentOutcome {
    ProjectManagerVisualExternalIntent intent;
    ProjectManagerVisualMockIntentStatus status = ProjectManagerVisualMockIntentStatus::Unavailable;
};

class ProjectManagerVisualMockIntentHandler {
  public:
    [[nodiscard]] auto Handle(ProjectManagerVisualExternalIntent intent)
        -> ProjectManagerVisualMockIntentStatus;

    [[nodiscard]] auto LastOutcome() const noexcept
        -> const std::optional<ProjectManagerVisualMockIntentOutcome>&;

  private:
    std::optional<ProjectManagerVisualMockIntentOutcome> lastOutcome_;
};

} // namespace duct::editor
