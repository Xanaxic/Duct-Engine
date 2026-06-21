#pragma once

#include "engine/ecs/system.h"

#include <cstdint>

namespace duct::scene_renderer {

class RenderEnvironmentSystem final : public duct::ecs::System {
  public:
    explicit RenderEnvironmentSystem(duct::ecs::World& world);
    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> duct::ecs::SystemAccess override;

  private:
    enum class LoggedIssue : std::uint8_t {
        None,
        MultipleActiveEnvironments,
        NullEnvironmentRef,
    };

    [[nodiscard]] auto ShouldLogIssue(LoggedIssue issue, std::uint32_t activeCount) noexcept
        -> bool;
    void ClearLoggedIssue() noexcept;

    LoggedIssue lastLoggedIssue_ = LoggedIssue::None;
    std::uint32_t lastLoggedActiveEnvironmentCount_ = 0;
};

} // namespace duct::scene_renderer
