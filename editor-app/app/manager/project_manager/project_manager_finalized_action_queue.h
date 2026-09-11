#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_intent.h"

#include <cstdint>
#include <vector>

namespace duct::editor::project_manager {

// Owns surface intents across the Draw -> UI finalize boundary. The explicit state machine
// prevents filesystem/platform actions from observing an aborted or unfinalized UI frame.
class FinalizedActionQueue final {
  public:
    [[nodiscard]] auto BeginFrame() -> Result<void>;
    [[nodiscard]] auto Stage(ExternalIntent intent) -> Result<void>;
    [[nodiscard]] auto AbortFrame() -> Result<void>;
    [[nodiscard]] auto FinalizeFrame() -> Result<void>;
    [[nodiscard]] auto ConsumeFinalized() -> Result<std::vector<ExternalIntent>>;

  private:
    enum class State : std::uint8_t {
        Idle,
        Collecting,
        Finalized,
    };

    State state_ = State::Idle;
    std::vector<ExternalIntent> intents_;
};

} // namespace duct::editor::project_manager
