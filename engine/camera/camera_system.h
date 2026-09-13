#pragma once

#include "engine/ecs/system.h"

namespace duct::camera {

class CameraSystem final : public duct::ecs::System {
  public:
    explicit CameraSystem(duct::ecs::World& world);
    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> duct::ecs::SystemAccess override;
};

} // namespace duct::camera
