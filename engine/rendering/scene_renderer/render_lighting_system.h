#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/system.h"

#include <array>
#include <cstdint>
#include <unordered_map>

namespace duct::scene_renderer {

struct RenderLightingData;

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

    [[nodiscard]] auto ShouldLogIssue(LoggedIssue issue, std::uint32_t lightCount) noexcept -> bool;
    void ClearLoggedIssue() noexcept;
    void CollectLocalLights(RenderLightingData& data);

    // At most one current diagnostic per (SceneEntityId, kind); cleared on recovery or removal.
    std::unordered_map<core::SceneEntityId, std::array<const char*, 3>, core::SceneEntityIdHash>
        lastLocalLightIssues_;
    LoggedIssue lastLoggedIssue_ = LoggedIssue::None;
    std::uint32_t lastLoggedDirectionalLightCount_ = 0;
};

} // namespace duct::scene_renderer
