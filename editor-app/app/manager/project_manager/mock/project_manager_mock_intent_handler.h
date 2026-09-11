#pragma once

#include "engine/ui/editor_surfaces/project_manager_surface_intent.h"

#include <cstdint>
#include <optional>

namespace duct::editor::project_manager {

enum class MockIntentStatus : std::uint8_t {
    Unavailable,
};

struct MockIntentOutcome {
    ExternalIntent intent;
    MockIntentStatus status = MockIntentStatus::Unavailable;
};

class MockIntentHandler {
  public:
    [[nodiscard]] auto Handle(ExternalIntent intent) -> MockIntentStatus;

    [[nodiscard]] auto LastOutcome() const noexcept -> const std::optional<MockIntentOutcome>&;

  private:
    std::optional<MockIntentOutcome> lastOutcome_;
};

} // namespace duct::editor::project_manager
