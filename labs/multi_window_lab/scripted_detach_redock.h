#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <string_view>

namespace duct::multi_window_lab {

enum class ScriptedScenarioState : std::uint8_t {
    Disabled,
    Warmup,
    DetachRequested,
    WaitingForAuxiliary,
    RedockRequested,
    WaitingForRetirement,
    Complete,
    Failed,
};

struct ScriptedScenarioSnapshot {
    ScriptedScenarioState state = ScriptedScenarioState::Disabled;
    std::uint32_t completedCycles = 0;
    std::uint32_t requestedCycles = 0;
    std::uint32_t framesInState = 0;
    std::string_view diagnostic{};
};

// Lab-only deterministic driver. All Dear ImGui internal API coupling is
// confined to the .cpp and guarded by an exact IMGUI_VERSION_NUM check.
class ScriptedDetachRedock final {
  public:
    void Start(std::uint32_t cycles) noexcept;
    void Stop() noexcept;

    [[nodiscard]] auto Tick(std::uint32_t dockspaceId, float mainX, float mainY, float mainWidth,
                            float mainHeight) -> Result<void>;

    [[nodiscard]] auto Snapshot() const noexcept -> ScriptedScenarioSnapshot;
    [[nodiscard]] bool IsComplete() const noexcept;
    [[nodiscard]] bool IsFailed() const noexcept;

  private:
    void Transition(ScriptedScenarioState state, std::string_view diagnostic) noexcept;

    ScriptedScenarioState state_ = ScriptedScenarioState::Disabled;
    std::uint32_t requestedCycles_ = 0;
    std::uint32_t completedCycles_ = 0;
    std::uint32_t framesInState_ = 0;
    std::string_view diagnostic_{};
};

[[nodiscard]] auto ScriptedScenarioStateName(ScriptedScenarioState state) noexcept -> const char*;

} // namespace duct::multi_window_lab
