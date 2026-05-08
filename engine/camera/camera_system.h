#pragma once

#include "engine/ecs/system.h"

namespace duct::camera {

class CameraSystem final : public duct::ecs::System {
public:
    explicit CameraSystem(duct::ecs::World& world);
    void OnUpdate() override;
};

} // namespace duct::camera
