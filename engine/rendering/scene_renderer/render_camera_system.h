#pragma once

#include "engine/ecs/system.h"

namespace duct::scene_renderer {

class RenderCameraSystem final : public duct::ecs::System {
  public:
    explicit RenderCameraSystem(duct::ecs::World& world);
    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> duct::ecs::SystemAccess override;
};

} // namespace duct::scene_renderer
