#pragma once

#include "engine/ui/editor_surfaces/project_manager_surface_intent.h"

#include <cstdint>
#include <optional>

namespace duct::editor {

enum class ProjectManagerMockIntentStatus : std::uint8_t {
    Unavailable,
};

struct ProjectManagerMockIntentOutcome {
    ProjectManagerExternalIntent intent;
    ProjectManagerMockIntentStatus status = ProjectManagerMockIntentStatus::Unavailable;
};

class ProjectManagerMockIntentHandler {
  public:
    [[nodiscard]] auto Handle(ProjectManagerExternalIntent intent)
        -> ProjectManagerMockIntentStatus;

    [[nodiscard]] auto LastOutcome() const noexcept
        -> const std::optional<ProjectManagerMockIntentOutcome>&;

  private:
    std::optional<ProjectManagerMockIntentOutcome> lastOutcome_;
};

} // namespace duct::editor
