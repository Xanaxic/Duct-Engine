#pragma once

#include "engine/ecs/system.h"

#include <cstdint>

namespace duct::scene_renderer {

class RenderLightingSystem final : public duct::ecs::System {
public:
    explicit RenderLightingSystem(duct::ecs::World& world);
    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> duct::ecs::SystemAccess override;

private:
    enum class LoggedIssue : std::uint8_t {
        None,
        MultipleDirectionalLights,
        DegenerateDirection,
        NonFiniteData,
        NegativeValuesClamped,
    };

    [[nodiscard]] auto ShouldLogIssue(LoggedIssue issue, std::uint32_t lightCount) noexcept
        -> bool;
    void ClearLoggedIssue() noexcept;

    LoggedIssue lastLoggedIssue_ = LoggedIssue::None;
    std::uint32_t lastLoggedDirectionalLightCount_ = 0;
};

} // namespace duct::scene_renderer
