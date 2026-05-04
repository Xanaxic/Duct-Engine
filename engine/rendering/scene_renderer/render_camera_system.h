#pragma once

#include "engine/ecs/system.h"

namespace duct::scene_renderer {

class RenderCameraSystem final : public duct::ecs::System {
public:
    explicit RenderCameraSystem(duct::ecs::World& world);
    void OnUpdate() override;
};

} // namespace duct::scene_renderer
